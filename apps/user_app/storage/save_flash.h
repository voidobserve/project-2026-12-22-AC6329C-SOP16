/**
 * @file    save_flash.h
 * @brief   掉电记忆与产品身份：灯态落盘、蓝牙名默认覆盖接口
 * @depend  light/light_ctrl.h
 */

#ifndef __SAVE_FLASH_H__
#define __SAVE_FLASH_H__

#include "typedef.h"
#include "light/light_ctrl.h"

/**
 * @brief 写入一条无效记录，用于 OTA 成功后回白灯
 * @note 全 0 记录在 record_valid() 中判为无效；内部有限次重试，写失败不阻塞启动
 * @return 1=写入成功；0=重试后仍失败
 */
u8 save_flash_invalidate(void);

/**
 * @brief 读取并校验记录，有效时恢复灯态并建立基线
 * @param light_state 输出：恢复的灯态（仅返回 1 时有效）
 * @return 1=记录有效并已恢复；0=无记录/校验失败
 * @note 不在本函数写 flash；成功后内部把基线同步为恢复值
 */
u8 save_flash_load(light_state_t *light_state);

/**
 * @brief 把给定状态设为“已落盘基线”，不写 flash
 * @param light_state 基线状态
 * @note 无记录上电用默认白灯时调用，避免首启额外写 VM
 */
void save_flash_set_baseline(const light_state_t *light_state);

/**
 * @brief 每拍通知当前生效状态，必要时开始/重置防抖计时
 * @param light_state 当前生效状态（只读）
 * @note 与基线相同会清脏；防抖窗口内变化只更新 pending；不在这里写 flash
 */
void save_flash_notify(const light_state_t *light_state);

/**
 * @brief 每拍推进防抖计时，到窗口后把 pending 写入 syscfg
 * @note 只在任务上下文调用；写失败保留脏标记并回退计时后重试
 */
void save_flash_tick(void);

/**
 * @brief 按完整蓝牙名/schema/构建戳应用出厂蓝牙名：首次启动或升级后重写 CFG_BT_NAME 并同步运行时名
 * @note 必须在 cfg_file_parse() 之后、BLE 初始化之前（app_main 的 start_app 前）调用；
 *       升级戳保存完整 USER_CFG_BT_NAME（32B 零填充）；名称/schema/构建戳任一变化即触发覆盖。
 */
void save_flash_bt_name_init(void);

#endif /* __SAVE_FLASH_H__ */
