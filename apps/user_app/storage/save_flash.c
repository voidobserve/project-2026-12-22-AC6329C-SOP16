/**
 * @file    save_flash.c
 * @brief   掉电记忆实现：单条 syscfg 记录、CRC 校验与防抖落盘
 * @depend  storage/save_flash.h、syscfg_id.h、asm/crc16.h、user_config.h
 */

#include "system/includes.h"
#include "storage/save_flash.h"
#include "syscfg_id.h"
#include "asm/crc16.h"
#include "user_config.h"

#define LIGHT_SAVE_MAGIC                                                       \
    0x4C535431u // 记录魔数（"LST1"），区分本记录与旧/空白数据
#define LIGHT_SAVE_VERSION                                                     \
    1 // 记录布局/语义版本；改字段必须递增，旧记录会回白灯
#define LIGHT_SAVE_FLAG_ON 0x01 // flags bit0：当前是否亮

// 紧凑布局：此结构就是持久化格式；改字段/顺序要同步 state_to_record/record_valid 与版本号
#pragma pack(1)
typedef struct
{
    u32 magic;      // LIGHT_SAVE_MAGIC
    u8 version;     // LIGHT_SAVE_VERSION
    u8 len;         // 必须等于 sizeof(light_save_t)
    u8 flags;       // 仅 bit0 有效（亮/灭）
    u8 mode;        // 只允许 1/2/3（占位模式不落盘）
    u8 level;       // 0~5
    u8 rgb[3];      // R/G/B
    u8 speed;       // 0~100（模式 1 时也保存）
    u8 music;       // 0~255（保留；当前灯效不用）
    u8 reserved[4]; // 填 0，为将来扩展预留
    u16 crc16;      // 前面所有字节的 CRC16
} light_save_t;
#pragma pack()

static light_state_t saved;   // 最近一次已落盘（或设为基线）的状态
static light_state_t pending; // 防抖窗口内最新的待写状态
static u8 dirty;              // 1=存在待写变化
static u16 debounce_ms;       // 自最近一次变化以来的累计等待时长

/**
 * @brief 比较两个灯态的所有持久化字段是否相同
 * @param a 状态 A（只读）
 * @param b 状态 B（只读）
 * @return 1=相同；0=有差异
 */
static u8 state_equal(const light_state_t *a, const light_state_t *b)
{
    return (a->on == b->on) && (a->mode == b->mode) && (a->level == b->level) &&
           (a->rgb[0] == b->rgb[0]) && (a->rgb[1] == b->rgb[1]) &&
           (a->rgb[2] == b->rgb[2]) && (a->speed == b->speed) &&
           (a->music == b->music);
}

/**
 * @brief 把灯态组装成持久化记录并计算 CRC
 * @param state 待保存灯态（只读）
 * @param rec 输出：组装好的记录
 */
static void state_to_record(const light_state_t *state, light_save_t *rec)
{
    memset(rec, 0, sizeof(*rec));
    rec->magic = LIGHT_SAVE_MAGIC;
    rec->version = LIGHT_SAVE_VERSION;
    rec->len = sizeof(*rec);
    rec->flags = state->on ? LIGHT_SAVE_FLAG_ON : 0;
    rec->mode = state->mode;
    rec->level = state->level;
    rec->rgb[0] = state->rgb[0];
    rec->rgb[1] = state->rgb[1];
    rec->rgb[2] = state->rgb[2];
    rec->speed = state->speed;
    rec->music = state->music;
    rec->crc16 = CRC16(rec, sizeof(*rec) - sizeof(rec->crc16));
}

/**
 * @brief 校验记录的魔数、版本、长度、范围与 CRC
 * @param rec 待校验记录（只读）
 * @param read_len syscfg_read() 返回的实际读取长度
 * @return 1=有效；0=无效（调用方回退白灯）
 * @note 占位模式 4/5 与越界字段一律判无效；旧版本记录也判无效
 */
static u8 record_valid(const light_save_t *rec, int read_len)
{
    if (read_len != (int)sizeof(*rec)) {
        return 0;
    }
    if (rec->magic != LIGHT_SAVE_MAGIC || rec->version != LIGHT_SAVE_VERSION ||
        rec->len != sizeof(*rec)) {
        return 0;
    }
    if (rec->flags & ~LIGHT_SAVE_FLAG_ON) {
        return 0;
    }
    if (rec->mode != 1 && rec->mode != 2 && rec->mode != 3) {
        return 0;
    }
    if (rec->level > 5 || rec->speed > 100) {
        return 0;
    }
    return rec->crc16 == CRC16(rec, sizeof(*rec) - sizeof(rec->crc16));
}

/**
 * @brief 写入一条无效记录，用于 OTA 成功后回白灯
 */
void save_flash_invalidate(void)
{
    light_save_t rec;

    memset(&rec, 0, sizeof(rec)); // 全 0：魔数/长度/CRC 都不过，读取时判无效
    syscfg_write(USER_LIGHT_SAVE_ID, &rec, sizeof(rec));
}

/**
 * @brief 读取并校验记录，有效时恢复灯态并建立基线
 * @param state 输出：恢复的灯态（仅返回 1 时有效）
 * @return 1=记录有效并已恢复；0=无记录/校验失败
 */
u8 save_flash_load(light_state_t *state)
{
    light_save_t rec;
    int ret;

    memset(&rec, 0, sizeof(rec));
    ret = syscfg_read(USER_LIGHT_SAVE_ID, &rec, sizeof(rec));
    if (!record_valid(&rec, ret)) {
        return 0;
    }
    state->on = (rec.flags & LIGHT_SAVE_FLAG_ON) ? 1 : 0;
    state->mode = rec.mode;
    state->level = rec.level;
    state->rgb[0] = rec.rgb[0];
    state->rgb[1] = rec.rgb[1];
    state->rgb[2] = rec.rgb[2];
    state->speed = rec.speed;
    state->music = rec.music;
    saved = *state; // 恢复值即基线，避免随后被当作“变化”重写一遍
    dirty = 0;
    debounce_ms = 0;
    return 1;
}

/**
 * @brief 把给定状态设为“已落盘基线”，不写 flash
 * @param state 基线状态
 */
void save_flash_set_baseline(const light_state_t *state)
{
    saved = *state;
    dirty = 0;
    debounce_ms = 0;
}

/**
 * @brief 每拍通知当前生效状态，必要时开始/重置防抖计时
 * @param state 当前生效状态（只读）
 */
void save_flash_notify(const light_state_t *state)
{
    if (state_equal(state, &saved)) {
        // 已回到基线：撤销待写
        dirty = 0;
        debounce_ms = 0;
        return;
    }
    if (!dirty || !state_equal(state, &pending)) {
        // 新变化：采最新状态并重新开始防抖计时（合并窗口内的中间态）
        pending = *state;
        debounce_ms = 0;
        dirty = 1;
    }
}

/**
 * @brief 每拍推进防抖计时，到窗口后把 pending 写入 syscfg
 * @note 写操作只在任务上下文执行；失败不清脏，稍后重试
 */
void save_flash_tick(void)
{
    light_save_t rec;

    if (!dirty) {
        return;
    }
    debounce_ms += USER_TICK_MS;
    if (debounce_ms < USER_SAVE_DEBOUNCE_MS) {
        return;
    }

    state_to_record(&pending, &rec);
    if (syscfg_write(USER_LIGHT_SAVE_ID, &rec, sizeof(rec)) ==
        (int)sizeof(rec)) {
        saved = pending;
        dirty = 0;
        debounce_ms = 0;
    } else {
        // 写失败：回退窗口余量，稍后重试；期间若状态再变会重新走 notify
        debounce_ms = USER_SAVE_DEBOUNCE_MS - 1000;
    }
}
