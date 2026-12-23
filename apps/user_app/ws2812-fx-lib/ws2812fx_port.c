/**
 * @file    ws2812fx_port.c
 * @brief   WS2812FX 平台适配桩：补齐库引用、无本地声控时恒不触发
 * @depend  ws2812fx_port.h
 */

#include "ws2812fx_port.h"

struct ws2812fx_led_state led_state; // 本工程不用流星效果；仅让库内引用可链接

/**
 * @brief 是否处于“效果优先级覆盖”
 * @return 恒 0
 */
u8 get_effect_p(void)
{
    return 0;
}

/**
 * @brief 读取 RGB 灯声控触发标志
 * @return 恒 0（本批无本地 MIC；模式 5 占位）
 */
u8 get_sound_triggered_by_colorful_lights(void)
{
    return 0;
}

/**
 * @brief 清 RGB 灯声控触发标志
 * @note 空实现；留给将来接 MIC 或 CAN 触发后填
 */
void sound_triggered_by_colorful_lights_clear(void)
{
}

/**
 * @brief 读取流星灯声控触发标志
 * @return 恒 0（本工程无流星灯/无 MIC）
 */
u8 get_sound_triggered_by_meteor_lights(void)
{
    return 0;
}
