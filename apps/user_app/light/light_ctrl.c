/**
 * @file    light_ctrl.c
 * @brief   灯控状态机：CAN 真值表、灯效段配置、声控与开机自检
 * @depend  light/light_ctrl.h、light/rgb_pwm.h、WS2812FX.H、ws2812fx_port.h
 */

#include "system/includes.h"
#include "light/light_ctrl.h"
#include "light/rgb_pwm.h"
#include "user_config.h"
#include "WS2812FX.h"
#include "ws2812fx_effect.h"
#include "ws2812fx_port.h"
#include "Adafruit_NeoPixel.H"

// 1 个虚拟像素对应 R/G/B 三路模拟 PWM；NEO_GRB 决定像素缓冲的字节偏移
#define WS2812_LED_COUNT  1
#define WS2812_PIXEL_TYPE NEO_GRB

// 声控 8 色高对比色序：相邻色相跳变 >=120°，整色硬切
static const u8 sound_colors[][3] = {
    {255, 0, 0},   // 红
    {0, 255, 255}, // 青
    {255, 255, 0}, // 黄
    {255, 0, 255}, // 品红
    {0, 255, 0},   // 绿
    {128, 0, 255}, // 紫
    {255, 128, 0}, // 橙
    {0, 0, 255},   // 蓝
};
#define SOUND_COLOR_COUNT (sizeof(sound_colors) / sizeof(sound_colors[0]))

static light_state_t light_state; // 唯一生效灯态
static u8 request_hold;    // Request 保持位：2/3 不改它；上电默认 1，不存盘
static u8 allow_latched;   // Area/body 允许状态（锁存；上电默认 1）
static u8 seg_valid;       // 段配置缓存是否有效（关灯/开灯切换时清零）
static u8 seg_mode;        // 当前段配置对应的模式（seg_valid=0 时无效）
static u32 seg_signature;  // 模式+RGB 签名，变化才重配段
static u8 seg_speed;       // 段速度签名（模式 1 固定不比较）
static u8 seg_scale;       // 上次输出亮度系数（仅亮度变化时也要重发当前帧）
static u8 seg_scale_valid; // seg_scale 是否有效（关灯后清）

static u8 selftest_active;      // 1=开机自检 R/G/B 阶段
static u16 selftest_elapsed_ms; // 自检已运行时间
static u8 mode5_data_seen; // 上电/进入 mode5 后是否收到有效数据（RAM-only）
static u16 mode5_age_ms;   // 距最后一次有效 mode5 数据的时间
static u16 mode5_beat_elapsed_ms; // 当前拍内已过时间
static u8 mode5_color_index;      // 当前颜色序号

/**
 * @brief 把亮度档换算为输出层百分比再取系数
 * @return 当前档位的输出系数
 * @note 只影响输出亮度，不重启动画；0 档走亮度下限而非全灭
 */
static u8 brightness_scale_from_level(void)
{
    return rgb_pwm_brightness_scale((u8)(light_state.level * 20));
}

/**
 * @brief 输出层读取的当前亮度系数
 * @return 0=关灯/自检/声控；否则为当前档位对应的输出系数
 * @note mode5 与自检直接写 PWM，不经过该输出层
 */
u8 light_ctrl_output_scale(void)
{
    if (!light_state.on || selftest_active ||
        light_state.mode == LIGHT_MODE_SOUND) {
        return 0;
    }
    return brightness_scale_from_level();
}

/**
 * @brief 把 R/G/B 分量按 WS2812FX 的 0x00RRGGBB 格式打包
 * @param r 红分量
 * @param g 绿分量
 * @param b 蓝分量
 * @return 打包后的 24 位颜色
 */
static u32 rgb_color(u8 r, u8 g, u8 b)
{
    return ((u32)r << 16) | ((u32)g << 8) | b;
}

/**
 * @brief 把 B4 速度映射为呼吸效果的段速度参数
 * @return 段速度参数（传给 WS2812FX 后作为动画间隔，越大越慢）
 * @note 周期/手感调这里，不要在别处散落系数
 */
static u8 breathing_segment_speed(void)
{
    return (u8)((2000 - (u16)light_state.speed * 15) / 10);
}

/**
 * @brief 把 B4 速度映射为渐变效果的段速度参数
 * @return 段速度参数（WS2812FX 渐变按 speed/100 取间隔并钳位到 SPEED_MIN，越大越慢）
 * @note 色序在 segment_apply()，速度映射在这里，两者分开调
 */
static u16 gradual_segment_speed(void)
{
    // 段间隔 = (返回值*10)/100 ms；B4=0 → 40ms/步，B4=100 → 10ms/步（SPEED_MIN）
    return (u16)(400 - (u16)light_state.speed * 3);
}

/**
 * @brief 把当前模式/颜色/速度写入 WS2812FX 段（不主动复位/触发动画）
 * @note 颜色池必须按 MAX_NUM_COLORS 补零；改渐变颜色池/色序只改这里的
 *       colors[] 与 color_count
 */
static void segment_configure(void)
{
    u32 colors[8] = {0};
    const void *effect;
    u16 speed;
    u8 color_count;

    if (light_state.mode == LIGHT_MODE_BREATHING) {
        // 呼吸：单色（当前 RGB），B4 控制速度
        effect = (const void *)colorful_lights_breathing;
        speed = (u16)breathing_segment_speed() * 10;
        colors[0] = rgb_color(light_state.rgb[0], light_state.rgb[1],
                              light_state.rgb[2]);
        color_count = 1;
    } else if (light_state.mode == LIGHT_MODE_GRADUAL) {
        // 渐变：当前 RGB 与红/绿/蓝交替（当前→红→当前→绿→当前→蓝→当前）；
        // 当前色始终在过渡两端之一，改色后任何相位都能立即看到新颜色
        effect = (const void *)colorful_lights_gradual;
        speed = (u16)gradual_segment_speed() * 10;
        colors[0] = rgb_color(light_state.rgb[0], light_state.rgb[1],
                              light_state.rgb[2]);
        colors[1] = rgb_color(255, 0, 0);
        colors[2] = colors[0];
        colors[3] = rgb_color(0, 255, 0);
        colors[4] = colors[0];
        colors[5] = rgb_color(0, 0, 255);
        color_count = 6;
    } else {
        // 常亮：当前 RGB；段速度只用于定期重画，不随 B4 变化
        effect = (const void *)colorful_lights_static;
        speed = 1000;
        colors[0] = rgb_color(light_state.rgb[0], light_state.rgb[1],
                              light_state.rgb[2]);
        color_count = 1;
    }

    WS2812FX_setSegment_colorsOptions(0, 0, WS2812_LED_COUNT - 1,
                                      (mode_ptr)effect, colors, speed,
                                      NO_OPTIONS);
    WS2812FX_set_coloQty(
        0, color_count); // 必须与有效颜色数一致，否则会取到补 0 的黑色槽
    WS2812FX_running_flag_set();
}

/**
 * @brief 按当前模式完整重配段并从动画起点开始
 * @note 仅模式切换、关灯再开、自检结束等需要“从头”的场景调用
 */
static void segment_apply(void)
{
    segment_configure();
    WS2812FX_resetSegmentRuntime(0);
}

/**
 * @brief 同模式内原地更新颜色/速度，保留呼吸/渐变相位
 * @note 颜色池与段速度已由 segment_configure() 写入；不重置
 *       counter_mode_step/temp_step 等动画进度。Mode2/3 等下一自然拍消费，
 *       不额外推进相位（高频改色不会覆盖 B4 节拍）；Mode1 静态无相位，立即重画
 */
static void segment_update(void)
{
    segment_configure();
    if (light_state.mode == LIGHT_MODE_STATIC) {
        WS2812FX_trigger();
    }
}

/**
 * @brief 填入上电默认态：白灯、常亮、满档（B4/B5 为 RAM 默认）
 * @param default_state 输出：默认状态
 */
void light_ctrl_default_state(light_state_t *default_state)
{
    u32 brightness_percent = USER_DEFAULT_BRIGHTNESS_PERCENT;

    if (brightness_percent > USER_LED_BRIGHTNESS_MAX_PERCENT) {
        brightness_percent = USER_LED_BRIGHTNESS_MAX_PERCENT;
    }
    default_state->on = 1;
    default_state->mode = LIGHT_MODE_STATIC;
    default_state->level = (u8)((brightness_percent * 5u + 50u) /
                                100u); // 百分比→0~5 档（四舍五入）
    default_state->rgb[0] = 255;
    default_state->rgb[1] = 255;
    default_state->rgb[2] = 255;
    default_state->speed = USER_LIGHT_DEFAULT_SPEED;
    default_state->music = 0;
}

/**
 * @brief 初始化灯控与动画引擎，并进入开机自检（首帧 R）
 * @param restored_state 上电状态（有效记录恢复值或默认态）
 * @note 调用前必须已 rgb_pwm_init()；WS2812FX_init() 只在这里调一次；
 *       首次 tick 前就置自检态，避免默认白灯先闪一帧
 */
void light_ctrl_init(const light_state_t *restored_state)
{
    light_state = *restored_state;
    if (!LIGHT_MODE_IS_SUPPORTED(light_state.mode)) {
        light_state.mode = LIGHT_MODE_STATIC;
    }
    if (light_state.mode == LIGHT_MODE_SOUND) {
        light_state.music = 0; // B5 RAM-only：上电无数据
    }
    request_hold = 1;
    allow_latched = 1;
    seg_valid = 0;
    seg_mode = 0;
    seg_scale_valid = 0;
    selftest_active = 1;
    selftest_elapsed_ms = 0;
    mode5_data_seen = 0;
    mode5_age_ms = 0;
    mode5_beat_elapsed_ms = 0;
    mode5_color_index = 0;
    WS2812FX_init(WS2812_LED_COUNT, WS2812_PIXEL_TYPE);
    WS2812FX_setBrightness(
        LED_FULL_BRIGHTNESS); // 颜色按满亮度画，亮度在输出层缩
    WS2812FX_start();
    light_ctrl_tick();
}

/**
 * @brief 应用一条已解析的 CAN 命令：真值表、有效字段与模式判定
 * @param command 已解析的命令
 * @note 只改状态、不出光；Power=2/3 与 Mode=4 整帧忽略；不写 flash
 */
void light_ctrl_apply(const can_light_cmd_t *command)
{
    u8 old_mode;
    u8 sound_frame;

    // Power=2/3 未定义：整帧忽略；Mode=4（用户暂缓）：整帧忽略
    if (command->power > 1u || command->mode == LIGHT_MODE_FLOW) {
        return;
    }

    old_mode = light_state.mode;

    // Request 仅在 Power==1 时有效；2/3 保持上次请求
    if (command->power == 1u) {
        if (command->request == 1u) {
            request_hold = 1;
        } else if (command->request == 0u) {
            request_hold = 0;
        }
    }

    // 模式：1~3、5 可切；0 保持；6~15 忽略模式字段；4 已在上面整帧忽略
    if (command->mode == LIGHT_MODE_STATIC ||
        command->mode == LIGHT_MODE_BREATHING ||
        command->mode == LIGHT_MODE_GRADUAL ||
        command->mode == LIGHT_MODE_SOUND) {
        if (command->mode != light_state.mode) {
            light_state.mode = command->mode;
            if (light_state.mode == LIGHT_MODE_SOUND) {
                mode5_data_seen = 0;
                mode5_age_ms = 0;
                mode5_beat_elapsed_ms = 0;
                mode5_color_index = 0;
            } else {
                mode5_data_seen = 0;
                mode5_age_ms = 0;
            }
        }
    }

    // Level 6~15 未定义：不改变亮度档
    if (command->level <= 5u) {
        light_state.level = command->level;
    }
    // Speed >100 未定义：不改变速度；B4 非声控为动画速度，声控为音频频率
    if (command->speed <= 100u) {
        light_state.speed = command->speed;
    }
    // RGB 只对模式 1~3 显示；声控/未定义模式字段下仅保存，不参与声控输出
    light_state.rgb[0] = command->rgb[0];
    light_state.rgb[1] = command->rgb[1];
    light_state.rgb[2] = command->rgb[2];

    // B5 仅声控有效；有效声控数据帧：Mode=5，或当前已是 mode5 的 Mode=0
    sound_frame = (command->power == 1u) &&
                  (light_state.mode == LIGHT_MODE_SOUND) &&
                  (command->mode == LIGHT_MODE_SOUND ||
                   (command->mode == 0u && old_mode == LIGHT_MODE_SOUND));
    if (sound_frame) {
        if (!mode5_data_seen || mode5_age_ms >= USER_LIGHT_SOUND_TIMEOUT_MS) {
            mode5_beat_elapsed_ms = 0; // 从黑->有数据/超时恢复：重新起拍
        }
        if (command->music == 0u) {
            mode5_beat_elapsed_ms = 0; // 静音后恢复也从拍头开始
        }
        light_state.music = command->music;
        mode5_data_seen = 1;
        mode5_age_ms = 0;
    }

    // Power=0：明确关灯；Request 不参与（仅 Power==1 有效）
    if (command->power == 0u) {
        light_state.on = 0;
        return;
    }

    // Area/body 锁存：Area=1 全开，Area=2 全关；Area=0 看 body；
    // body=0 / Area=3 只保持当前 on/allow，不重新点亮也不关灯
    {
        u8 hold_state = 0;

        if (command->area == 1u) {
            allow_latched = 1;
        } else if (command->area == 2u) {
            allow_latched = 0;
        } else if (command->area == 0u) {
            if (command->body) {
                allow_latched = 1;
            } else {
                hold_state = 1;
            }
        } else { // Area=3 Reserved：不回退 body，保持 on/allow
            hold_state = 1;
        }

        // Request=0 是显式关灯，优先于 body=0/Area=3 的保持
        if (command->request == 0u) {
            light_state.on = 0;
        } else if (!hold_state) {
            light_state.on = (request_hold && allow_latched) ? 1 : 0;
        }
    }
}

/**
 * @brief 声控 mode5 直出 PWM：8 色硬切 + 拍内亮度衰减 + 1s 无数据黑灯
 * @note 只门控输出，不改 light_state.on/mode，不触发存盘；不走 WS2812FX
 */
static void sound_tick(void)
{
    u16 period;
    u8 scale;
    u32 remaining;
    u16 speed;

    seg_valid = 0;
    seg_scale_valid = 0;

    if (!light_state.on || !mode5_data_seen ||
        mode5_age_ms >= USER_LIGHT_SOUND_TIMEOUT_MS ||
        light_state.music == 0u) {
        rgb_pwm_set_rgb_scale(0, 0, 0, 0);
        return;
    }

    speed = light_state.speed;
    if (speed > 100u) {
        speed = 100u;
    }
    period = (u16)(USER_LIGHT_SOUND_BEAT_SLOW_MS -
                   (u32)speed *
                       (USER_LIGHT_SOUND_BEAT_SLOW_MS -
                        USER_LIGHT_SOUND_BEAT_FAST_MS) /
                       100u);
    if (period < USER_LIGHT_SOUND_BEAT_FAST_MS) {
        period = USER_LIGHT_SOUND_BEAT_FAST_MS;
    }

    mode5_beat_elapsed_ms += USER_TICK_MS;
    if (mode5_beat_elapsed_ms >= period) {
        mode5_beat_elapsed_ms %= period;
        mode5_color_index++;
        if (mode5_color_index >= (u8)SOUND_COLOR_COUNT) {
            mode5_color_index = 0;
        }
    }

    remaining = (u32)(period - mode5_beat_elapsed_ms);
    scale = (u8)((u32)light_state.music * remaining / period);
    rgb_pwm_set_rgb_scale(sound_colors[mode5_color_index][0],
                          sound_colors[mode5_color_index][1],
                          sound_colors[mode5_color_index][2], scale);
}

/**
 * @brief 开机自检输出：R→G→B 各 300ms，满亮 255，绕过 on/B3
 */
static void selftest_tick(void)
{
    u16 step = USER_LIGHT_SELFTEST_STEP_MS;
    u16 total = (u16)(step * 3u);

    if (selftest_elapsed_ms < step) {
        rgb_pwm_set_rgb_scale(255, 0, 0, USER_LED_BRIGHTNESS_FULL);
    } else if (selftest_elapsed_ms < (u16)(step * 2u)) {
        rgb_pwm_set_rgb_scale(0, 255, 0, USER_LED_BRIGHTNESS_FULL);
    } else {
        rgb_pwm_set_rgb_scale(0, 0, 255, USER_LED_BRIGHTNESS_FULL);
    }

    selftest_elapsed_ms += USER_TICK_MS;
    if (selftest_elapsed_ms >= total) {
        selftest_active = 0;
        seg_valid = 0;
        seg_scale_valid = 0;
    }
}

/**
 * @brief 周期服务：自检 → mode5 独立路径 → 模式 1~3 的 WS2812FX 路径
 * @note 每拍在任务上下文调用；先推进库时钟再 service，否则动画不前进
 */
void light_ctrl_tick(void)
{
    u32 segment_signature;
    u8 speed_signature;

    run_tick_per_10ms();

    // 1s 超时计时包含自检期间；超时只门控输出，不改 on/mode
    if (light_state.mode == LIGHT_MODE_SOUND && mode5_age_ms < 0xFFFFu) {
        mode5_age_ms += USER_TICK_MS;
    }

    if (selftest_active) {
        selftest_tick();
        return;
    }

    if (light_state.mode == LIGHT_MODE_SOUND) {
        sound_tick();
        return;
    }

    if (!light_state.on || !LIGHT_MODE_IS_EFFECT(light_state.mode)) {
        // 关灯/异常模式：直接输出 0；清段缓存，保证再开时从动画起点重新配置
        seg_valid = 0;
        seg_scale_valid = 0;
        rgb_pwm_set_rgb_scale(0, 0, 0, 0);
        return;
    }

    // 只有模式切换/关灯再开/自检结束才复位进度；同模式内 RGB/速度均原地更新，
    // 保留呼吸/渐变相位。亮度档变化仍只改输出层，不重启动画。
    segment_signature = ((u32)light_state.mode << 24) |
                        ((u32)light_state.rgb[0] << 16) |
                        ((u32)light_state.rgb[1] << 8) | light_state.rgb[2];
    speed_signature = (light_state.mode == 1) ? 0 : light_state.speed;
    if (!seg_valid || light_state.mode != seg_mode) {
        segment_apply();
        seg_mode = light_state.mode;
        seg_signature = segment_signature;
        seg_speed = speed_signature;
        seg_valid = 1;
    } else if (segment_signature != seg_signature ||
               speed_signature != seg_speed) {
        segment_update();
        seg_signature = segment_signature;
        seg_speed = speed_signature;
    }
    {
        u8 scale = brightness_scale_from_level();

        // 只改亮度时不重配段/不复位动画，但要让 WS2812FX 用现有像素再出一次帧
        if (!seg_scale_valid || scale != seg_scale) {
            seg_scale = scale;
            seg_scale_valid = 1;
            WS2812FX_show();
        }
    }
    WS2812FX_service();
}

/**
 * @brief 开机自检是否仍在进行
 * @return 1=自检中；0=已结束
 */
u8 light_ctrl_selftest_active(void)
{
    return selftest_active;
}

/**
 * @brief 取当前生效状态（只读）
 * @return 指向内部状态的常量指针
 */
const light_state_t *light_ctrl_state(void)
{
    return &light_state;
}
