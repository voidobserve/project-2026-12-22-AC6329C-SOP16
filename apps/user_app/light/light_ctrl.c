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

static light_state_t state; // 唯一生效灯态
static u8 request_hold;     // Request 保持位：2/3 不改它；上电默认 1，不存盘
static u8 seg_valid;        // 段配置缓存是否有效（关灯/开灯切换时清零）
static u32 seg_sig;         // 模式+RGB 签名，变化才重配段
static u8 seg_speed;        // 段速度签名（模式 1 固定不比较）

/**
 * @brief 把亮度档换算为输出层百分比再取系数
 * @return 当前档位的输出系数
 * @note 只影响输出亮度，不重启动画；0 档走亮度下限而非全灭
 */
static u8 brightness_scale_from_level(void)
{
    return rgb_pwm_brightness_scale((u8)(state.level * 20));
}

/**
 * @brief 输出层读取的当前亮度系数
 * @return 0=关灯；否则为当前档位对应的输出系数
 */
u8 light_ctrl_output_scale(void)
{
    if (!state.on) {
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
 * @brief 把 B4 速度映射为呼吸效果的段速度
 * @return 呼吸动画的段速度（越大越快）
 * @note 周期/手感调这里，不要在别处散落系数
 */
static u8 breathing_speed(void)
{
    return (u8)((2000 - (u16)state.speed * 15) / 10);
}

/**
 * @brief 把 B4 速度映射为渐变效果的段速度
 * @return 渐变动画的段速度（越大越快）
 * @note 色序在 segment_apply()，速度映射在这里，两者分开调
 */
static u8 gradual_speed(void)
{
    return (u8)((800 - (u16)state.speed * 6) / 10);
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

    if (state.mode == 2) {
        // 呼吸：单色（当前 RGB），B4 控制速度
        effect = (const void *)colorful_lights_breathing;
        speed = (u16)breathing_speed() * 10;
        colors[0] = rgb_color(state.rgb[0], state.rgb[1], state.rgb[2]);
        color_count = 1;
    } else if (state.mode == 3) {
        // 渐变：当前 RGB → 红 → 绿 → 蓝 → 当前 RGB；B4 控制速度
        effect = (const void *)colorful_lights_gradual;
        speed = (u16)gradual_speed() * 10;
        colors[0] = rgb_color(state.rgb[0], state.rgb[1], state.rgb[2]);
        colors[1] = rgb_color(255, 0, 0);
        colors[2] = rgb_color(0, 255, 0);
        colors[3] = rgb_color(0, 0, 255);
        color_count = 4;
    } else {
        // 常亮：当前 RGB；段速度只用于定期重画，不随 B4 变化
        effect = (const void *)colorful_lights_static;
        speed = 1000;
        colors[0] = rgb_color(state.rgb[0], state.rgb[1], state.rgb[2]);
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
 * @param s 输出：默认状态
 */
void light_ctrl_default_state(light_state_t *s)
{
    s->on = 1;
    s->mode = 1;
    s->level = 5;
    s->rgb[0] = 255;
    s->rgb[1] = 255;
    s->rgb[2] = 255;
    s->speed = 100;
    s->music = 255;
}

/**
 * @brief 初始化灯控与动画引擎，并输出首帧
 * @param restored 上电状态（有效记录恢复值或默认态）
 * @note 调用前必须已 rgb_pwm_init()；WS2812FX_init() 只在这里调一次
 */
void light_ctrl_init(const light_state_t *restored)
{
    state = *restored;
    // 旧记录/异常值兜底：当前只实现连续模式，其他回退到常亮
    if (state.mode < 1 || state.mode > 3) {
        state.mode = 1;
    }
    request_hold = 1;
    seg_valid = 0;
    WS2812FX_init(WS2812_LED_COUNT, WS2812_PIXEL_TYPE);
    WS2812FX_setBrightness(
        LED_FULL_BRIGHTNESS); // 颜色按满亮度画，亮度在输出层缩
    WS2812FX_start();
    light_ctrl_tick();
}

/**
 * @brief 应用一条已解析的 CAN 命令：真值表、有效字段与占位模式判定
 * @param cmd 已解析的命令
 * @note 只改状态、不出光；模式 4/5 整帧忽略；不写 flash
 */
void light_ctrl_apply(const can_light_cmd_t *cmd)
{
    // 模式 4（流水）与 5（声控/律动）当前只留占位：整帧忽略，含开关字段
    if (cmd->mode == 4 || cmd->mode == 5) {
        return;
    }

    // Request 保持位：2/3 为无命令，保持原态；0/1 覆盖
    if (cmd->request == 1) {
        request_hold = 1;
    } else if (cmd->request == 0) {
        request_hold = 0;
    }

    // 模式：只接受 1~3；0 保持；6~15 忽略
    if (cmd->mode >= 1 && cmd->mode <= 3 && cmd->mode != state.mode) {
        state.mode = cmd->mode;
    }
    if (cmd->level <= 5) {
        state.level = cmd->level;
    }
    state.speed = (cmd->speed > 100) ? 100 : cmd->speed;
    // 非占位帧都刷新 RGB，是否显示由当前模式决定
    state.rgb[0] = cmd->rgb[0];
    state.rgb[1] = cmd->rgb[1];
    state.rgb[2] = cmd->rgb[2];

    {
        u8 role_on;
#if USER_LAMP_ROLE == USER_LAMP_ROLE_CHASSIS
        role_on = cmd->chassis;
#else
        role_on = cmd->body;
#endif
        u8 allow;

        // Area=1/2 优先于角色位；Area=0/3 才回退到本机角色位
        if (cmd->area == 2) {
            allow = 0;
        } else if (cmd->area == 1) {
            allow = 1;
        } else {
            allow = role_on;
        }
        // Power 只有 1 算 ON；2/3 按不允许处理
        state.on = (cmd->power == 1 && request_hold && allow) ? 1 : 0;
    }
}

/**
 * @brief 周期服务：推进动画、按需重配段，并在关灯时输出 0
 * @note 每拍在任务上下文调用；先推进库时钟再 service，否则动画不前进
 */
void light_ctrl_tick(void)
{
    u32 sig;
    u8 speed;

    run_tick_per_10ms();

    if (!state.on || state.mode < 1 || state.mode > 3) {
        // 关灯：直接输出 0；清段缓存，保证再开时从动画起点重新配置
        seg_valid = 0;
        rgb_pwm_set_rgb_scale(0, 0, 0, 0);
        return;
    }

    // 签名只含模式/RGB/速度；亮度档变化不重启动画（只改输出层亮度）
    sig = ((u32)state.mode << 24) | ((u32)state.rgb[0] << 16) |
          ((u32)state.rgb[1] << 8) | state.rgb[2];
    speed = (state.mode == 1) ? 0 : state.speed;
    if (!seg_valid || sig != seg_sig || speed != seg_speed) {
        segment_apply();
        seg_sig = sig;
        seg_speed = speed;
        seg_valid = 1;
    }
    WS2812FX_service();
}

/**
 * @brief 取当前生效状态（只读）
 * @return 指向内部状态的常量指针
 */
const light_state_t *light_ctrl_state(void)
{
    return &state;
}
