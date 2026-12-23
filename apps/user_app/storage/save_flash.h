/**
 * @file    save_flash.h
 * @brief   掉电记忆：生效灯态的 syscfg 读写与防抖落盘接口
 * @depend  light/light_ctrl.h
 */

#ifndef _SAVE_FLASH_H_
#define _SAVE_FLASH_H_

#include "typedef.h"
#include "light/light_ctrl.h"

/**
 * @brief 写入一条无效记录，用于 OTA 成功后回白灯
 * @note 全 0 记录在 record_valid() 中判为无效；写失败不阻塞启动（调用方会跳过 load）
 */
void save_flash_invalidate(void);

/**
 * @brief 读取并校验记录，有效时恢复灯态并建立基线
 * @param state 输出：恢复的灯态（仅返回 1 时有效）
 * @return 1=记录有效并已恢复；0=无记录/校验失败
 * @note 不在本函数写 flash；成功后内部把基线同步为恢复值
 */
u8 save_flash_load(light_state_t *state);

/**
 * @brief 把给定状态设为“已落盘基线”，不写 flash
 * @param state 基线状态
 * @note 无记录上电用默认白灯时调用，避免首启额外写 VM
 */
void save_flash_set_baseline(const light_state_t *state);

/**
 * @brief 每拍通知当前生效状态，必要时开始/重置防抖计时
 * @param state 当前生效状态（只读）
 * @note 与基线相同会清脏；防抖窗口内变化只更新 pending；不在这里写 flash
 */
void save_flash_notify(const light_state_t *state);

/**
 * @brief 每拍推进防抖计时，到窗口后把 pending 写入 syscfg
 * @note 只在任务上下文调用；写失败保留脏标记并回退计时后重试
 */
void save_flash_tick(void);

#endif /* _SAVE_FLASH_H_ */
