/**
 * @file    user_config.h
 * @brief   用户区可调配置：灯控引脚、PWM 亮度、角色、节拍与存储
 * @depend  asm/gpio.h、asm/mcpwm.h
 */

#ifndef __USER_CONFIG_H__
#define __USER_CONFIG_H__

#include "asm/gpio.h"
#include "asm/mcpwm.h"

// RGB PWM：引脚/通道映射与时基参数；说明见 docs/程序框架.md

#define USER_RGB_PWM_FREQ_HZ  2000  // PWM 载波频率（Hz）
#define USER_RGB_PWM_DUTY_MAX 10000 // mcpwm_set_duty 的满量程

#define USER_RGB_PWM_CH_MASK 0x07 // 参与输出的时基通道掩码（R/G/B 三路）

#define USER_RGB_PIN_R IO_PORTA_01 // 红通道输出（经 NMOS 驱动）
#define USER_RGB_PIN_G IO_PORTA_00 // 绿通道输出（经 NMOS 驱动）
#define USER_RGB_PIN_B IO_PORTA_02 // 蓝通道输出（经 NMOS 驱动）

#define USER_RGB_CH_R pwm_ch1 // 红通道对应的 MCPWM 通道
#define USER_RGB_CH_G pwm_ch0 // 绿通道对应的 MCPWM 通道
#define USER_RGB_CH_B pwm_ch2 // 蓝通道对应的 MCPWM 通道

// 亮度：协议档位/百分比 → 输出系数（映射见 light/rgb_pwm.c）

#define USER_LED_BRIGHTNESS_MIN         25  // 最低输出系数（0% 档仍保留微亮）
#define USER_LED_BRIGHTNESS_FULL        255 // 满亮度输出系数（100% 档）
#define USER_LED_BRIGHTNESS_MAX_PERCENT 100 // 百分比上限

#define USER_DEFAULT_BRIGHTNESS_PERCENT 100 // 上电默认亮度百分比（白灯）

// CAN：SIT2515 挂在 GPIO 软 SPI 上（无 INT，靠轮询）

#define USER_CAN_PIN_CS   IO_PORTA_07 // 片选，空闲高
#define USER_CAN_PIN_SCK  IO_PORTB_06 // SPI 时钟，空闲低
#define USER_CAN_PIN_MOSI IO_PORTB_07 // 主出从入（接 SIT2515 SI）
#define USER_CAN_PIN_MISO IO_PORTB_05 // 主入从出（接 SIT2515 SO，输入上拉）

// CAN 工作模式：0=交付 Normal+ACK（保留 ACK，仍不发应用帧）；1=可选 Listen-only（不 ACK/错误帧）
#ifndef USER_CAN_SILENT_MODE
#define USER_CAN_SILENT_MODE 0
#endif
#if (USER_CAN_SILENT_MODE != 0) && (USER_CAN_SILENT_MODE != 1)
#error "USER_CAN_SILENT_MODE must be 0 or 1"
#endif

// 灯控：默认速度、声控超时/节拍与开机自检（时长/亮度参数见 light/light_ctrl.c）
#define USER_LIGHT_DEFAULT_SPEED                                               \
    100 // 非声控恢复且未收到 B4 时的默认速度（0~100）
#define USER_LIGHT_SOUND_TIMEOUT_MS 1000 // mode5 无有效数据超时，超时只门控输出
#define USER_LIGHT_SOUND_BEAT_SLOW_MS 1600 // B4=0 时的一拍时长（ms）
#define USER_LIGHT_SOUND_BEAT_FAST_MS 200  // B4=100 时的一拍时长（ms）
#define USER_LIGHT_SELFTEST_STEP_MS   300  // 开机自检每种颜色的时长（ms）

// 产品角色：B1.7 底盘位全设备/全模式忽略，仅 BODY（B1.6）

// 低功耗开关：1=允许芯片进入低功耗；0=不进入低功耗（当前产品不需要低功耗）
#define USER_LOWPOWER_ENABLE 0

// 节拍与存储：存盘布局/防抖说明见 docs/存盘与上下电行为.md

#define USER_TICK_MS          10   // 主循环节拍周期（ms）；定时器只负责 post
#define USER_SAVE_DEBOUNCE_MS 3000 // 生效状态变化后等待落盘的防抖窗口（ms）

// syscfg 存储项 ID（用户区专用，勿与 SDK 占用冲突）
#define USER_LIGHT_SAVE_ID 15

// 蓝牙名默认覆盖：蓝牙名/schema/构建戳任一变化，升级后首启重写蓝牙名
#define USER_CFG_SCHEMA_VER      0x0100
#define USER_CFG_BUILD_STAMP     (__DATE__ " " __TIME__) // 构建自动刷新，见板级 Makefile
#define USER_CFG_BUILD_STAMP_LEN 24
#define CFG_USER_CFG_STAMP       44 // 用户自定义区；未被 user_cfg_id.h 占用
#define USER_CFG_BT_NAME         "CAN_RGB" // 换产品只改这里 + 重编
#define USER_CFG_BT_NAME_STORE_LEN 32 // CFG_BT_NAME 存储长度，对齐 LOCAL_NAME_LEN

#endif /* __USER_CONFIG_H__ */
