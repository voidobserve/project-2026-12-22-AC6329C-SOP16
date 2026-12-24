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
    u8 power;   // B1[1:0]：1=ON；0=OFF；2/3 未定义（按非 1 关灯）
    u8 request; // B1[3:2]：0=OFF，1=ON，2/3=保持上次请求
    u8 area;    // B1[5:4]：1=全开，2=全关，0/3=回退角色位
    u8 body;    // B1[6]：车身位（角色为 BODY 时作角色位）
    u8 chassis; // B1[7]：底盘位（角色为 CHASSIS 时作角色位）
    u8 level;   // B3[3:0]：亮度档；6~15 忽略
    u8 mode;    // B3[7:4]：1=常亮，2=呼吸，3=渐变，4/5=占位，0=保持，6~15=忽略
    u8 speed;   // B4：速度/音频频率（0~100，>100 钳位）
    u8 music;   // B5：音乐音量（当前灯效不参与）
    u8 rgb[3];  // B6/B7/B8：R/G/B 分量
} can_light_cmd_t;

/**
 * @brief 把 CAN 的 8 字节数据区按位域拆成命令结构
 * @param payload CAN 数据区首地址
 * @param length_bytes 数据长度（少于 8 字节直接失败）
 * @param command 输出：解析结果
 * @return 1=解析成功；0=长度不足
 * @note 只拆位域，不判断 Power/Area 合法性，也不执行任何状态变更
 */
u8 can_protocol_parse(const u8 *payload, u8 length_bytes,
                      can_light_cmd_t *command);

#endif /* __CAN_PROTOCOL_H__ */
