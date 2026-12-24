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

static light_state_t saved_light_state;   // 最近一次已落盘（或设为基线）的状态
static light_state_t pending_light_state; // 防抖窗口内最新的待写状态
static u8 is_dirty;                       // 1=存在待写变化
static u16 debounce_elapsed_ms;           // 自最近一次变化以来的累计等待时长

static void state_to_record(const light_state_t *light_state,
                            light_save_t *record);

/**
 * @brief 比较两个灯态的所有持久化字段是否相同
 * @param left_state 状态 A（只读）
 * @param right_state 状态 B（只读）
 * @return 1=相同；0=有差异
 * @note 用 state_to_record() 的打包结果比较，新增持久化字段时只改映射/结构体，不再手抄比较
 */
static u8 state_equal(const light_state_t *left_state,
                      const light_state_t *right_state)
{
    light_save_t ra;
    light_save_t rb;

    state_to_record(left_state, &ra);
    state_to_record(right_state, &rb);
    return memcmp(&ra, &rb, sizeof(ra) - sizeof(ra.crc16)) == 0;
}

/**
 * @brief 把灯态组装成持久化记录并计算 CRC
 * @param light_state 待保存灯态（只读）
 * @param record 输出：组装好的记录
 */
static void state_to_record(const light_state_t *light_state,
                            light_save_t *record)
{
    memset(record, 0, sizeof(*record));
    record->magic = LIGHT_SAVE_MAGIC;
    record->version = LIGHT_SAVE_VERSION;
    record->len = sizeof(*record);
    record->flags = light_state->on ? LIGHT_SAVE_FLAG_ON : 0;
    record->mode = light_state->mode;
    record->level = light_state->level;
    record->rgb[0] = light_state->rgb[0];
    record->rgb[1] = light_state->rgb[1];
    record->rgb[2] = light_state->rgb[2];
    record->speed = light_state->speed;
    record->music = light_state->music;
    record->crc16 = CRC16(record, sizeof(*record) - sizeof(record->crc16));
}

/**
 * @brief 把持久化记录映射回灯态（只做字段搬运，不校验）
 * @param record 已通过 record_valid() 的记录（只读）
 * @param light_state 输出：灯态
 * @note 与 state_to_record() 成对维护；新增字段时两处一起改并递增 LIGHT_SAVE_VERSION
 */
static void record_to_state(const light_save_t *record,
                            light_state_t *light_state)
{
    memset(light_state, 0, sizeof(*light_state));
    light_state->on = (record->flags & LIGHT_SAVE_FLAG_ON) ? 1 : 0;
    light_state->mode = record->mode;
    light_state->level = record->level;
    light_state->rgb[0] = record->rgb[0];
    light_state->rgb[1] = record->rgb[1];
    light_state->rgb[2] = record->rgb[2];
    light_state->speed = record->speed;
    light_state->music = record->music;
}

/**
 * @brief 校验记录的魔数、版本、长度、范围与 CRC
 * @param record 待校验记录（只读）
 * @param read_length_bytes syscfg_read() 返回的实际读取长度
 * @return 1=有效；0=无效（调用方回退白灯）
 * @note 占位模式 4/5 与越界字段一律判无效；旧版本记录也判无效
 */
static u8 record_valid(const light_save_t *record, int read_length_bytes)
{
    if (read_length_bytes != (int)sizeof(*record)) {
        return 0;
    }
    if (record->magic != LIGHT_SAVE_MAGIC ||
        record->version != LIGHT_SAVE_VERSION ||
        record->len != sizeof(*record)) {
        return 0;
    }
    if (record->flags & ~LIGHT_SAVE_FLAG_ON) {
        return 0;
    }
    if (!LIGHT_MODE_IS_SUPPORTED(record->mode)) {
        return 0;
    }
    if (record->level > 5 || record->speed > 100) {
        return 0;
    }
    return record->crc16 ==
           CRC16(record, sizeof(*record) - sizeof(record->crc16));
}

/**
 * @brief 写入一条无效记录，用于 OTA 成功后回白灯
 * @return 1=写入成功；0=重试后仍失败
 */
u8 save_flash_invalidate(void)
{
    light_save_t record;
    u8 attempt;

    memset(&record, 0,
           sizeof(record)); // 全 0：魔数/长度/CRC 都不过，读取时判无效
    for (attempt = 0; attempt < 3; attempt++) {
        if (syscfg_write(USER_LIGHT_SAVE_ID, &record, sizeof(record)) ==
            (int)sizeof(record)) {
            return 1;
        }
    }
    printf("[save] invalidate failed\n");
    return 0;
}

/**
 * @brief 读取并校验记录，有效时恢复灯态并建立基线
 * @param light_state 输出：恢复的灯态（仅返回 1 时有效）
 * @return 1=记录有效并已恢复；0=无记录/校验失败
 */
u8 save_flash_load(light_state_t *light_state)
{
    light_save_t record;
    int read_length;

    memset(&record, 0, sizeof(record));
    read_length = syscfg_read(USER_LIGHT_SAVE_ID, &record, sizeof(record));
    if (!record_valid(&record, read_length)) {
        return 0;
    }
    record_to_state(&record, light_state);
    saved_light_state =
        *light_state; // 恢复值即基线，避免随后被当作“变化”重写一遍
    is_dirty = 0;
    debounce_elapsed_ms = 0;
    return 1;
}

/**
 * @brief 把给定状态设为“已落盘基线”，不写 flash
 * @param light_state 基线状态
 */
void save_flash_set_baseline(const light_state_t *light_state)
{
    saved_light_state = *light_state;
    is_dirty = 0;
    debounce_elapsed_ms = 0;
}

/**
 * @brief 每拍通知当前生效状态，必要时开始/重置防抖计时
 * @param light_state 当前生效状态（只读）
 */
void save_flash_notify(const light_state_t *light_state)
{
    if (state_equal(light_state, &saved_light_state)) {
        // 已回到基线：撤销待写
        is_dirty = 0;
        debounce_elapsed_ms = 0;
        return;
    }
    if (!is_dirty || !state_equal(light_state, &pending_light_state)) {
        // 新变化：采最新状态并重新开始防抖计时（合并窗口内的中间态）
        pending_light_state = *light_state;
        debounce_elapsed_ms = 0;
        is_dirty = 1;
    }
}

/**
 * @brief 每拍推进防抖计时，到窗口后把 pending_light_state 写入 syscfg
 * @note 写操作只在任务上下文执行；失败不清脏，稍后重试
 */
void save_flash_tick(void)
{
    light_save_t record;

    if (!is_dirty) {
        return;
    }
    debounce_elapsed_ms += USER_TICK_MS;
    if (debounce_elapsed_ms < USER_SAVE_DEBOUNCE_MS) {
        return;
    }

    state_to_record(&pending_light_state, &record);
    if (syscfg_write(USER_LIGHT_SAVE_ID, &record, sizeof(record)) ==
        (int)sizeof(record)) {
        saved_light_state = pending_light_state;
        is_dirty = 0;
        debounce_elapsed_ms = 0;
    } else {
        // 写失败：回退窗口余量，稍后重试；期间若状态再变会重新走 notify
        debounce_elapsed_ms = USER_SAVE_DEBOUNCE_MS - 1000;
    }
}
