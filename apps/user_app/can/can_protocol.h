/**
 * @file    can_protocol.h
 * @brief   CAN 灯控下行帧：ID 与 8 字节命令的位域定义
 */

#ifndef __CAN_PROTOCOL_H__
#define __CAN_PROTOCOL_H__

#include "typedef.h"

// 本机只接收这个 29 位扩展帧 ID（协议约定的灯控下行帧）
#define CAN_LIGHT_RX_ID 0x18FF3728u

// 解析后的命令字段（只做位域拆分，取值范围由 light_ctrl_apply 判断）
typedef struct
{
    u8 power;   // B1[1:0]：0=OFF，1=ON；2/3 未定义（整帧忽略）
    u8 request; // B1[3:2]：仅 Power=1 有效；0=OFF，1=ON，2/3 保持/未定义
    u8 area;    // B1[5:4]：1=全开，2=全关，0=No Command，3=Reserved
    u8 body;    // B1[6]：仅 Area=0 时参与；0=命令无效（不关灯）
    u8 chassis; // B1[7]：全设备忽略（保留字段仅解析）
    u8 level;   // B3[3:0]：亮度档 0~5；6~15 忽略
    u8 mode;    // B3[7:4]：1~3 灯效，5=声控，4=整帧忽略，0=保持，6~15 忽略
    u8 speed;   // B4：非声控动画速度；声控不使用（0~100；>100 忽略）
    u8 music;   // B5：仅声控亮度/音乐音量（0~255；非声控忽略）
    u8 rgb[3];  // B6/B7/B8：R/G/B 分量
} can_light_cmd_t;

/**
 * @brief 把 CAN 的 8 字节数据区按位域拆成命令结构
 * @param payload CAN 数据区首地址
 * @param length_bytes 数据长度（DLC 必须严格等于 8）
 * @param command 输出：解析结果
 * @return 1=解析成功；0=长度不是 8
 * @note 只拆位域，不判断 Power/Area 合法性，也不执行任何状态变更
 */
u8 can_protocol_parse(const u8 *payload, u8 length_bytes,
                      can_light_cmd_t *command);

#endif /* __CAN_PROTOCOL_H__ */
