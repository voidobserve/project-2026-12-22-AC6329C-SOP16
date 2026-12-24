/**
 * @file    rgb_pwm.h
 * @brief   三路 RGB 模拟 PWM 输出与亮度换算接口
 */

#ifndef __RGB_PWM_H__
#define __RGB_PWM_H__

#include "typedef.h"

/**
 * @brief 初始化 R/G/B 三路 MCPWM 并打开时基
 * @note 只开通道不够，必须同时打开时基；应在任何出光前调用一次
 */
void rgb_pwm_init(void);

/**
 * @brief 百分比亮度 → 输出层系数
 * @param percent 百分比（0~100）
 * @return 输出层系数；0% 保留亮度下限（不灭灯），100% 为满量程
 */
u8 rgb_pwm_brightness_scale(u8 percent);

/**
 * @brief 按百分比亮度设置 RGB 输出
 * @param r 红分量
 * @param g 绿分量
 * @param b 蓝分量
 * @param percent 百分比（0~100）
 */
void rgb_pwm_set_rgb(u8 r, u8 g, u8 b, u8 percent);

/**
 * @brief 按给定亮度系数设置 RGB 输出
 * @param r 红分量
 * @param g 绿分量
 * @param b 蓝分量
 * @param scale 输出层系数（0=关断；满量程见 USER_LED_BRIGHTNESS_FULL）
 * @note 供灯效输出层使用；每次改占空比会直接写 MCPWM
 */
void rgb_pwm_set_rgb_scale(u8 r, u8 g, u8 b, u8 scale);

#endif /* __RGB_PWM_H__ */
