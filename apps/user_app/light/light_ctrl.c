/**
 * @file    light_ctrl.c
 * @brief   灯控状态机：真值表、灯效段配置与周期服务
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

static light_state_t light_state; // 唯一生效灯态
static u8 request_hold;    // Request 保持位：2/3 不改它；上电默认 1，不存盘
static u8 seg_valid;       // 段配置缓存是否有效（关灯/开灯切换时清零）
static u32 seg_signature;  // 模式+RGB 签名，变化才重配段
static u8 seg_speed;       // 段速度签名（模式 1 固定不比较）
static u8 seg_scale;       // 上次输出亮度系数（仅亮度变化时也要重发当前帧）
static u8 seg_scale_valid; // seg_scale 是否有效（关灯后清）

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
 * @return 0=关灯；否则为当前档位对应的输出系数
 */
u8 light_ctrl_output_scale(void)
{
    if (!light_state.on) {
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
 * @brief 按当前模式重新配置 WS2812FX 段并复位动画进度
 * @note 仅在模式/RGB/速度变化或由关到开时调用；颜色池必须按 MAX_NUM_COLORS 补零；
 *       改渐变颜色池/色序只改这里的 colors[] 与 color_count
 */
static void segment_apply(void)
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
        // 渐变：当前 RGB → 红 → 绿 → 蓝 → 当前 RGB；B4 控制速度
        effect = (const void *)colorful_lights_gradual;
        speed = (u16)gradual_segment_speed() * 10;
        colors[0] = rgb_color(light_state.rgb[0], light_state.rgb[1],
                              light_state.rgb[2]);
        colors[1] = rgb_color(255, 0, 0);
        colors[2] = rgb_color(0, 255, 0);
        colors[3] = rgb_color(0, 0, 255);
        color_count = 4;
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
    WS2812FX_resetSegmentRuntime(0);
    WS2812FX_running_flag_set();
}

/**
 * @brief 填入上电默认态：白灯、常亮、满档
 * @param default_state 输出：默认状态
 */
void light_ctrl_default_state(light_state_t *default_state)
{
    u32 brightness_percent = USER_DEFAULT_BRIGHTNESS_PERCENT;
    // u32 brightness_percent = 50;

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
    default_state->speed = 100;
    default_state->music = 255;
}

/**
 * @brief 初始化灯控与动画引擎，并输出首帧
 * @param restored_state 上电状态（有效记录恢复值或默认态）
 * @note 调用前必须已 rgb_pwm_init()；WS2812FX_init() 只在这里调一次
 */
void light_ctrl_init(const light_state_t *restored_state)
{
    light_state = *restored_state;
    // 旧记录/异常值兜底：当前只实现连续模式，其他回退到常亮
    if (!LIGHT_MODE_IS_SUPPORTED(light_state.mode)) {
        light_state.mode = LIGHT_MODE_STATIC;
    }
    request_hold = 1;
    seg_valid = 0;
    seg_scale_valid = 0;
    WS2812FX_init(WS2812_LED_COUNT, WS2812_PIXEL_TYPE);
    WS2812FX_setBrightness(
        LED_FULL_BRIGHTNESS); // 颜色按满亮度画，亮度在输出层缩
    WS2812FX_start();
    light_ctrl_tick();
}

/**
 * @brief 应用一条已解析的 CAN 命令：真值表、有效字段与占位模式判定
 * @param command 已解析的命令
 * @note 只改状态、不出光；模式 4/5 整帧忽略；不写 flash
 */
void light_ctrl_apply(const can_light_cmd_t *command)
{
    // 模式 4（流水）与 5（声控/律动）当前只留占位：整帧忽略，含开关字段
    if (LIGHT_MODE_IS_PLACEHOLDER(command->mode)) {
        return;
    }

    // Request 保持位：2/3 为无命令，保持原态；0/1 覆盖
    if (command->request == 1) {
        request_hold = 1;
    } else if (command->request == 0) {
        request_hold = 0;
    }

    // 模式：只接受 1~3；0 保持；6~15 忽略
    if (LIGHT_MODE_IS_SUPPORTED(command->mode) &&
        command->mode != light_state.mode) {
        light_state.mode = command->mode;
    }
    if (command->level <= 5) {
        light_state.level = command->level;
    }
    light_state.speed = (command->speed > 100) ? 100 : command->speed;
    light_state.music = command->music; // B5 解析并保存；当前灯效不使用
    // 非占位帧都刷新 RGB，是否显示由当前模式决定
    light_state.rgb[0] = command->rgb[0];
    light_state.rgb[1] = command->rgb[1];
    light_state.rgb[2] = command->rgb[2];

    {
        u8 role_on;
#if USER_LAMP_ROLE == USER_LAMP_ROLE_CHASSIS
        role_on = command->chassis;
#else
        role_on = command->body;
#endif
        u8 allow;

        // Area=1/2 优先于角色位；Area=0/3 才回退到本机角色位
        if (command->area == 2) {
            allow = 0;
        } else if (command->area == 1) {
            allow = 1;
        } else {
            allow = role_on;
        }
        // Power 只有 1 算 ON；2/3 按不允许处理
        light_state.on = (command->power == 1 && request_hold && allow) ? 1 : 0;
    }
}

/**
 * @brief 周期服务：推进动画、按需重配段，并在关灯时输出 0
 * @note 每拍在任务上下文调用；先推进库时钟再 service，否则动画不前进
 */
void light_ctrl_tick(void)
{
    u32 segment_signature;
    u8 speed_signature;

    run_tick_per_10ms();

    if (!light_state.on || !LIGHT_MODE_IS_SUPPORTED(light_state.mode)) {
        // 关灯：直接输出 0；清段缓存，保证再开时从动画起点重新配置
        seg_valid = 0;
        seg_scale_valid = 0;
        rgb_pwm_set_rgb_scale(0, 0, 0, 0);
        return;
    }

    // 签名只含模式/RGB/速度；亮度档变化不重启动画（只改输出层亮度）
    segment_signature = ((u32)light_state.mode << 24) |
                        ((u32)light_state.rgb[0] << 16) |
                        ((u32)light_state.rgb[1] << 8) | light_state.rgb[2];
    speed_signature = (light_state.mode == 1) ? 0 : light_state.speed;
    if (!seg_valid || segment_signature != seg_signature ||
        speed_signature != seg_speed) {
        segment_apply();
        seg_signature = segment_signature;
        seg_speed = speed_signature;
        seg_valid = 1;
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
 * @brief 取当前生效状态（只读）
 * @return 指向内部状态的常量指针
 */
const light_state_t *light_ctrl_state(void)
{
    return &light_state;
}
