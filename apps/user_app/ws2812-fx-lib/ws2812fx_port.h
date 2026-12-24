/**
 * @file    ws2812fx_port.h
 * @brief   WS2812FX 平台适配：段数量、亮度常量与声控桩声明
 * @depend  typedef.h
 */

#ifndef __WS2812FX_PORT_H__
#define __WS2812FX_PORT_H__

#include "typedef.h"

// 单段（1 个虚拟像素，对应 R/G/B 三路混光）；段索引与颜色数组按此分配
#define LED_SEG_NUM         1
#define LED_SEG_METEOR      1   // 本工程无流星灯；仅满足库里声控/流星分支的判断
#define LED_FULL_BRIGHTNESS 255 // 动画按满亮度运算，亮度在输出层统一缩放

// 动画库引用的流星灯周期状态；本工程不使用流星效果，只给库一个可链接的桩
struct ws2812fx_meteor_state
{
    u32 period_cnt;
};

struct ws2812fx_led_state
{
    struct ws2812fx_meteor_state meteor;
};

extern struct ws2812fx_led_state led_state;

/**
 * @brief 是否处于“效果优先级覆盖”（库内旧工程用）
 * @return 恒 0：本工程不使用该机制
 */
u8 get_effect_p(void);

/**
 * @brief 读取 RGB 灯声控触发标志
 * @return 恒 0：本工程无本地 MIC，声控模式占位
 */
u8 get_sound_triggered_by_colorful_lights(void);

/**
 * @brief 清 RGB 灯声控触发标志
 * @note 空实现；库的 service 每帧会调用
 */
void sound_triggered_by_colorful_lights_clear(void);

/**
 * @brief 读取流星灯声控触发标志
 * @return 恒 0：本工程无流星灯/无 MIC
 */
u8 get_sound_triggered_by_meteor_lights(void);

#endif /* __WS2812FX_PORT_H__ */
