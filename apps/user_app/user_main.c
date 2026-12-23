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
static void can_poll_tick(void)
{
    can_frame_t frame;
    can_light_cmd_t cmd;
    u8 n;

    for (n = 0; n < 4; n++) {
        if (!sit2515_poll(&frame)) {
            break;
        }
        if (!frame.ext || frame.rtr || frame.len < 8) {
            continue;
        }
        if (frame.id != CAN_LIGHT_RX_ID) {
            continue;
        }
        if (!can_protocol_parse(frame.data, frame.len, &cmd)) {
            continue;
        }
        light_ctrl_apply(&cmd);
    }
}

/**
 * @brief 一个节拍的全部业务：收帧 → 状态/灯效 → 存盘
 * @note 顺序不可换：先应用命令再出光，最后按生效状态通知存盘；全在任务上下文
 */
static void app_tick_10ms(void)
{
    can_poll_tick();
    light_ctrl_tick();
    save_flash_notify(light_ctrl_state());
    save_flash_tick();
}

/**
 * @brief 上电初始化灯控：读记忆/OTA 复位并输出首帧
 *
 * OTA 成功先写无效记录（回白灯）；读记录失败用默认白灯且不主动写 flash，
 * 这样首次上电不会额外消耗一次 VM 写。
 */
static void user_light_boot(void)
{
    light_state_t state;
    u8 ota_reset;

    rgb_pwm_init();
    // update_result_get() 读取后会清升级标志；须在 app_main 的升级收尾之后调用
    ota_reset = (update_result_get() == UPDATA_SUCC) ? 1 : 0;
    if (ota_reset) {
        save_flash_invalidate();
    }
    if (ota_reset || !save_flash_load(&state)) {
        light_ctrl_default_state(&state);
        save_flash_set_baseline(&state);
    }
    light_ctrl_init(&state);
}

/**
 * @brief 用户任务入口：启动灯控/CAN/节拍并进入主循环
 * @param p_param 未使用
 */
void user_init(void *p_param)
{
    (void)p_param;

    user_light_boot();
    sit2515_init();
    os_sem_create(&tick_sem, 0);
    sys_s_hi_timer_add(NULL, tick_handler, USER_TICK_MS);
    printf("[user] ready\n");

    while (1) {
        // 超时 0 表示一直等，直到 tick_handler 释放信号量
        os_sem_pend(&tick_sem, 0);
        app_tick_10ms();
    }
}
