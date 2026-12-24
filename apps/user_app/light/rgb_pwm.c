/**
 * @file    rgb_pwm.c
 * @brief   三路 RGB 模拟 PWM：通道映射、亮度换算与占空比输出
 * @depend  light/rgb_pwm.h、user_config.h
 */

#include "asm/mcpwm.h"
#include "light/rgb_pwm.h"
#include "user_config.h"

// 一路 PWM 的通道号与引脚
typedef struct
{
    pwm_ch_num_type channel;
    u8 pin;
} rgb_pwm_pin_t;

// 顺序固定为 R/G/B；改引脚/通道只改 user_config.h 的映射
static const rgb_pwm_pin_t rgb_pwm_pins[] = {
    {USER_RGB_CH_R, USER_RGB_PIN_R},
    {USER_RGB_CH_G, USER_RGB_PIN_G},
    {USER_RGB_CH_B, USER_RGB_PIN_B},
};

/**
 * @brief 颜色分量按亮度系数缩放并换算为 MCPWM 占空比
 * @param value 分量值（0~255）
 * @param scale 亮度系数（0~255）
 * @return 占空比计数值（0~USER_RGB_PWM_DUTY_MAX）
 * @note 两次除法都做四舍五入，减少低亮度截断；全程整数、无浮点
 */
static u16 rgb_pwm_scale_channel(u8 value, u8 scale)
{
    u16 dimmed_value;

    dimmed_value = (u16)(((u32)value * scale + 127) / 255);
    return (u16)(((u32)dimmed_value * USER_RGB_PWM_DUTY_MAX + 127) / 255);
}

/**
 * @brief 百分比亮度 → 输出层系数
 * @param percent 百分比（0~100）
 * @return 输出层系数；0% 保留亮度下限（不灭灯），100% 为满量程
 * @note 曲线集中在函数里，调亮度手感只改这里
 */
u8 rgb_pwm_brightness_scale(u8 percent)
{
    if (percent == 0) {
        return USER_LED_BRIGHTNESS_MIN;
    }
    if (percent > USER_LED_BRIGHTNESS_MAX_PERCENT) {
        percent = USER_LED_BRIGHTNESS_MAX_PERCENT;
    }
    return (u8)((USER_LED_BRIGHTNESS_MIN + 1) +
                (u16)(percent - 1) *
                    (USER_LED_BRIGHTNESS_FULL - USER_LED_BRIGHTNESS_MIN - 1) /
                    (USER_LED_BRIGHTNESS_MAX_PERCENT - 1));
}

/**
 * @brief 初始化 R/G/B 三路 MCPWM 并打开时基
 * @note 只开通道不够，必须同时打开时基；应在任何出光前调用一次
 */
void rgb_pwm_init(void)
{
    struct pwm_platform_data configuration;
    u8 pin_index;

    for (pin_index = 0;
         pin_index < sizeof(rgb_pwm_pins) / sizeof(rgb_pwm_pins[0]);
         pin_index++) {
        configuration.pwm_aligned_mode = pwm_edge_aligned;
        configuration.pwm_ch_num = rgb_pwm_pins[pin_index].channel;
        configuration.frequency = USER_RGB_PWM_FREQ_HZ;
        configuration.duty = 0;
        configuration.h_pin = rgb_pwm_pins[pin_index].pin;
        configuration.l_pin = -1; // 单端输出，不用互补端
        configuration.complementary_en = 0;
        mcpwm_init(&configuration);
    }
    // 打开三路所在时基；漏掉这一步通道有配置但无波形
    mctimer_muilty_chx_open_or_close(USER_RGB_PWM_CH_MASK, 1);
}

/**
 * @brief 按百分比亮度设置 RGB 输出
 * @param r 红分量
 * @param g 绿分量
 * @param b 蓝分量
 * @param percent 百分比（0~100）
 */
void rgb_pwm_set_rgb(u8 r, u8 g, u8 b, u8 percent)
{
    rgb_pwm_set_rgb_scale(r, g, b, rgb_pwm_brightness_scale(percent));
}

/**
 * @brief 按给定亮度系数设置 RGB 输出
 * @param r 红分量
 * @param g 绿分量
 * @param b 蓝分量
 * @param scale 输出层系数（0=关断；满量程见 USER_LED_BRIGHTNESS_FULL）
 * @note 供灯效输出层使用；每次改占空比会直接写 MCPWM
 */
void rgb_pwm_set_rgb_scale(u8 r, u8 g, u8 b, u8 scale)
{
    mcpwm_set_duty(USER_RGB_CH_R, rgb_pwm_scale_channel(r, scale));
    mcpwm_set_duty(USER_RGB_CH_G, rgb_pwm_scale_channel(g, scale));
    mcpwm_set_duty(USER_RGB_CH_B, rgb_pwm_scale_channel(b, scale));
}
