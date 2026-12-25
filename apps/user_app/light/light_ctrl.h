/**
 * @file    light_ctrl.h
 * @brief   灯控状态、CAN 命令应用与灯效服务接口
 * @depend  can/can_protocol.h
 */

#ifndef __LIGHT_CTRL_H__
#define __LIGHT_CTRL_H__

#include "typedef.h"
#include "can/can_protocol.h"

// 模式取值：1~3 为 WS2812FX 灯效；5 为声控（独立 PWM 路径）；4 为流水（整帧忽略）
#define LIGHT_MODE_STATIC    1u
#define LIGHT_MODE_BREATHING 2u
#define LIGHT_MODE_GRADUAL   3u
#define LIGHT_MODE_FLOW      4u
#define LIGHT_MODE_SOUND     5u
#define LIGHT_MODE_IS_EFFECT(m)                                                \
    ((m) >= LIGHT_MODE_STATIC && (m) <= LIGHT_MODE_GRADUAL)
#define LIGHT_MODE_IS_SUPPORTED(m)                                             \
    (LIGHT_MODE_IS_EFFECT(m) || (m) == LIGHT_MODE_SOUND)

// 当前生效灯态：on/mode/level/rgb 落盘；speed/music 仅 RAM（B4/B5 不存盘）
typedef struct
{
    u8 on;     // 1=亮；0=灭（由真值表算出，不因 mode5 超时/静音改写）
    u8 mode;   // 1=常亮，2=呼吸，3=渐变，5=声控；4 不落盘
    u8 level;  // 亮度档（0~5；0 为最小维持，不是关灯）
    u8 rgb[3]; // 当前 R/G/B
    u8 speed;  // B4：非声控动画速度 / 声控音频频率（0~100；RAM-only）
    u8 music;  // B5：仅声控音乐音量（0~255；RAM-only）
} light_state_t;

/**
 * @brief 填入上电默认态：白灯、常亮、满档
 * @param default_state 输出：默认状态
 */
void light_ctrl_default_state(light_state_t *default_state);

/**
 * @brief 初始化灯控与动画引擎，并输出首帧
 * @param restored_state 上电状态（有效记录恢复值或默认态）
 * @note 必须已在 user_main 中调用过 rgb_pwm_init()；WS2812FX_init() 只在此调用一次
 */
void light_ctrl_init(const light_state_t *restored_state);

/**
 * @brief 应用一条已解析的 CAN 命令：真值表、有效字段与模式判定
 * @param command 已解析的命令
 * @note 只改状态，不出光；真正生效在下一拍 light_ctrl_tick()；
 *       Power=2/3 与 Mode=4 整帧忽略；不写 flash
 */
void light_ctrl_apply(const can_light_cmd_t *command);

/**
 * @brief 周期服务：推进动画、按需重配段，并在关灯时输出 0
 * @note 每拍在任务上下文调用；内部先推进动画库时钟再调 WS2812FX_service()
 */
void light_ctrl_tick(void);

/**
 * @brief 开机自检是否仍在进行
 * @return 1=自检中（此时调用方暂停存盘通知/写 flash）
 * @note 自检期间仍收帧更新状态，但只输出 R/G/B 自检色
 */
u8 light_ctrl_selftest_active(void);

/**
 * @brief 取当前生效状态（只读）
 * @return 指向内部状态的常量指针
 */
const light_state_t *light_ctrl_state(void);

/**
 * @brief 输出层读取的当前亮度系数
 * @return 0=关灯/自检/声控；否则为当前档位对应的输出系数
 * @note 供 neo_pixel.c 的 ws281x_show() 在每次出帧时调用；mode5 不走该输出层
 */
u8 light_ctrl_output_scale(void);

#endif /* __LIGHT_CTRL_H__ */
