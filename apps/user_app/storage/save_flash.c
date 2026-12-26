/**
 * @file    save_flash.c
 * @brief   掉电记忆（灯态 v2）与蓝牙名默认覆盖/升级戳
 * @depend  storage/save_flash.h、syscfg_id.h、asm/crc16.h、user_config.h
 */

#include "system/includes.h"
#include "storage/save_flash.h"
#include "syscfg_id.h"
#include "asm/crc16.h"
#include "user_config.h"

#define USER_UPGRADE_STAMP_MAGIC 0x53544D50u // "STMP"

/* 蓝牙名/升级戳：完整蓝牙名、schema 或构建戳变化都在首启触发默认覆盖，后续启动沿用 VM 名 */
#pragma pack(1)
typedef struct
{
    u32 magic;                                       // USER_UPGRADE_STAMP_MAGIC
    u16 schema_ver;                                  // USER_CFG_SCHEMA_VER
    u16 reserved;                                    // 固定 0，便于扩展/对齐
    char bt_name[USER_CFG_BT_NAME_STORE_LEN];         // 完整基础名，零填充，含结尾 0
    char build_stamp[USER_CFG_BUILD_STAMP_LEN];      // USER_CFG_BUILD_STAMP，含结尾 0
} user_upgrade_stamp_t;
#pragma pack()

typedef char user_cfg_stamp_size_check[
    (sizeof(user_upgrade_stamp_t) == 64) ? 1 : -1];
typedef char user_cfg_bt_name_len_check[
    (sizeof(USER_CFG_BT_NAME) <= USER_CFG_BT_NAME_STORE_LEN) ? 1 : -1];
typedef char user_cfg_build_stamp_len_check[
    (sizeof(USER_CFG_BUILD_STAMP) <= USER_CFG_BUILD_STAMP_LEN) ? 1 : -1];

extern void bt_set_local_name(char *name, u8 len);

#define LIGHT_SAVE_MAGIC                                                       \
    0x4C535431u // 记录魔数（"LST1"），区分本记录与旧/空白数据
#define LIGHT_SAVE_VERSION                                                     \
    2 // v2：去 B4/B5；只存 on/mode/level/RGB（旧 v1 记录回白灯）
#define LIGHT_SAVE_FLAG_ON 0x01 // flags bit0：当前是否亮

// 紧凑布局：此结构就是持久化格式；改字段/顺序要同步 state_to_record/record_valid 与版本号
#pragma pack(1)
typedef struct
{
    u32 magic;      // LIGHT_SAVE_MAGIC
    u8 version;     // LIGHT_SAVE_VERSION
    u8 len;         // 必须等于 sizeof(light_save_t)
    u8 flags;       // 仅 bit0 有效（亮/灭）
    u8 mode;        // 只允许 1/2/3/5（Mode4 不落盘）
    u8 level;       // 0~5
    u8 rgb[3];      // R/G/B
    u8 reserved[4]; // B4/B5 不落盘；保留填 0，为将来扩展预留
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
    // B4/B5 不存盘：恢复后为空/默认；非声控使用默认速度，mode5 等新数据
    light_state->speed = USER_LIGHT_DEFAULT_SPEED;
    light_state->music = 0;
}

/**
 * @brief 校验记录的魔数、版本、长度、范围与 CRC
 * @param record 待校验记录（只读）
 * @param read_length_bytes syscfg_read() 返回的实际读取长度
 * @return 1=有效；0=无效（调用方回退白灯）
 * @note Mode4 与越界字段判无效；旧版本记录也判无效（回默认白灯）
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
    if (record->level > 5) {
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

/**
 * @brief 用当前固件的完整蓝牙名、schema 版本与构建戳填充升级戳
 * @param stamp 输出缓冲，由调用方提供
 * @note 先清零，构建戳尾部未用字节固定为 0，整块比较才稳定
 */
static void user_cfg_stamp_fill(user_upgrade_stamp_t *stamp)
{
    memset(stamp, 0, sizeof(*stamp));
    stamp->magic = USER_UPGRADE_STAMP_MAGIC;
    stamp->schema_ver = USER_CFG_SCHEMA_VER;
    stamp->reserved = 0;
    memcpy(stamp->bt_name, USER_CFG_BT_NAME, sizeof(USER_CFG_BT_NAME));
    memcpy(stamp->build_stamp, USER_CFG_BUILD_STAMP,
           sizeof(USER_CFG_BUILD_STAMP));
}

/**
 * @brief 把出厂蓝牙名写入 VM（32 字节零填充）并同步运行时名
 * @return 0=整块写入成功；-1=写入长度不符
 * @note 必须写满存储长度，避免 VM 前缀去重残留旧尾；BLE 初始化晚于本函数，需同步到协议栈
 */
static int user_cfg_bt_name_apply(void)
{
    static u8 name_data[USER_CFG_BT_NAME_STORE_LEN]; // 仅启动单线程调用，避免 app_main 栈告警
    int ret;

    memset(name_data, 0, sizeof(name_data));
    memcpy(name_data, USER_CFG_BT_NAME, sizeof(USER_CFG_BT_NAME) - 1);
    ret = syscfg_write(CFG_BT_NAME, name_data, sizeof(name_data));
    bt_set_local_name((char *)USER_CFG_BT_NAME,
                      (u8)(sizeof(USER_CFG_BT_NAME) - 1));
    return (ret == (int)sizeof(name_data)) ? 0 : -1;
}

/**
 * @brief 写入当前固件的升级戳
 * @return 0=整块写入成功；-1=写入长度不符
 * @note 只在蓝牙名写入成功后写；写失败下次上电重跑（幂等）
 */
static int user_cfg_stamp_save(void)
{
    user_upgrade_stamp_t stamp;
    int ret;

    user_cfg_stamp_fill(&stamp);
    ret = syscfg_write(CFG_USER_CFG_STAMP, (u8 *)&stamp, sizeof(stamp));
    return (ret == (int)sizeof(stamp)) ? 0 : -1;
}

/**
 * @brief 升级/换产品首启应用出厂蓝牙名
 * @note 升级戳缺失/任一字段变化时：写 CFG_BT_NAME -> 更新运行时名 -> 最后写戳；
 *       任一步失败不写戳，下次上电重试；同构建后续启动不改 VM 名
 */
void save_flash_bt_name_init(void)
{
    static user_upgrade_stamp_t stored; // 仅启动单线程调用，避免 app_main 栈告警
    static user_upgrade_stamp_t current;
    int read_length;

    memset(&stored, 0, sizeof(stored));
    read_length = syscfg_read(CFG_USER_CFG_STAMP, (u8 *)&stored,
                              sizeof(stored));
    user_cfg_stamp_fill(&current);
    if (read_length == (int)sizeof(stored) &&
        memcmp(&stored, &current, sizeof(stored)) == 0) {
        return;
    }

    if (user_cfg_bt_name_apply() != 0) {
        printf("[cfg] bt name save failed\n");
        return;
    }
    if (user_cfg_stamp_save() != 0) {
        printf("[cfg] stamp save failed\n");
        return;
    }
    printf("[cfg] bt name applied: %s\n", USER_CFG_BT_NAME);
}
