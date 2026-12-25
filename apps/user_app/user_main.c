/**
 * @file    user_main.c
 * @brief   用户任务入口：上电恢复、CAN 收帧、灯效与存盘调度
 * @depend  can/sit2515.h、can/can_protocol.h、light/light_ctrl.h、storage/save_flash.h
 */

#include "system/includes.h"
#include "can/sit2515.h"
#include "can/can_protocol.h"
#include "light/light_ctrl.h"
#include "light/rgb_pwm.h"
#include "storage/save_flash.h"
#include "user_config.h"
#include "update.h"

static OS_SEM tick_sem; // 软件定时器 → 主循环的节拍信号量

/**
 * @brief 周期定时器回调：释放一个节拍信号量
 * @param priv 未使用（定时器框架透传）
 * @note 只做 post；不能在此读 CAN、点灯或写 flash
 */
static void tick_handler(void *priv)
{
    (void)priv;
    os_sem_post(&tick_sem);
}

/**
 * @brief 取一轮 CAN 帧并按协议应用到灯态
 *
 * 每拍最多处理有限批次，避免总线持续有帧时饿死灯效与存盘；
 * 只接受本协议的扩展数据帧，其余帧丢弃后继续取下一帧。
 */
static void poll_can_frames(void)
{
    can_frame_t rx_frame;
    can_light_cmd_t command;
    u8 poll_index;

    for (poll_index = 0; poll_index < 4; poll_index++) {
        if (!sit2515_poll(&rx_frame)) {
            break;
        }
        if (!rx_frame.ext || rx_frame.rtr || rx_frame.len != 8u) {
            continue;
        }
        if (rx_frame.id != CAN_LIGHT_RX_ID) {
            continue;
        }
        if (!can_protocol_parse(rx_frame.data, rx_frame.len, &command)) {
            continue;
        }
        light_ctrl_apply(&command);
    }
}

/**
 * @brief 一个节拍的全部业务：收帧 → 状态/灯效 → 存盘
 * @note 顺序不可换：先应用命令再出光，最后按生效状态通知存盘；全在任务上下文
 */
static void run_app_tick(void)
{
    poll_can_frames();
    light_ctrl_tick();
    if (!light_ctrl_selftest_active()) {
        // 开机自检 900ms 期间照常收帧更新状态，但不出光也不写 flash；
        // 结束后再按最新状态通知存盘，避免自检把旧态/中间态写下去。
        save_flash_notify(light_ctrl_state());
        save_flash_tick();
    }
}

/**
 * @brief 上电初始化灯控：读记忆/OTA 复位并输出首帧
 *
 * OTA 成功先写无效记录（回白灯）；读记录失败用默认白灯且不主动写 flash，
 * 这样首次上电不会额外消耗一次 VM 写。
 */
static void user_light_boot(void)
{
    light_state_t boot_state;
    u8 is_ota_reset;

    rgb_pwm_init();
    // 启动阶段 update_result_get() 已消费并缓存升级结果；不要再读一次，改用不消费的缓存查询
    is_ota_reset = vm_need_recover() ? 1 : 0;
    if (is_ota_reset) {
        save_flash_invalidate();
    }
    if (is_ota_reset || !save_flash_load(&boot_state)) {
        // OTA 复位或记忆读取失败，设置为默认状态并且不主动写 flash
        light_ctrl_default_state(&boot_state);
        save_flash_set_baseline(&boot_state);
    }
    light_ctrl_init(&boot_state);
}

/**
 * @brief 用户初始化：灯控/记忆、CAN 驱动与节拍定时器
 * @param p_param 未使用
 * @note 只做初始化、不进入循环；由 user_main() 在任务启动时调用
 */
void user_init(void *p_param)
{
    (void)p_param;

    user_light_boot();
    sit2515_init();
    os_sem_create(&tick_sem, 0);
    sys_s_hi_timer_add(NULL, tick_handler, USER_TICK_MS);
}

/**
 * @brief 用户主任务：先初始化，再等待节拍调度收帧/灯效/存盘
 * @param p_param 未使用
 * @note 由 app_main 的 task_info_table 以 "user_main" 创建
 */
void user_main(void *p_param)
{
    (void)p_param;

    user_init(p_param);
    printf("[user] ready\n");

    while (1) {
        // 超时 0 表示一直等，直到 tick_handler 释放信号量
        os_sem_pend(&tick_sem, 0);
        run_app_tick();
    }
}
