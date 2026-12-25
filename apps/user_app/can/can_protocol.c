/**
 * @file    can_protocol.c
 * @brief   CAN 灯控下行帧的 8 字节位域拆包
 * @depend  can/can_protocol.h
 */

#include "system/includes.h"
#include "can/can_protocol.h"

/**
 * @brief 把 CAN 的 8 字节数据区按位域拆成命令结构
 * @param payload CAN 数据区首地址
 * @param length_bytes 数据长度（DLC 必须严格等于 8）
 * @param command 输出：解析结果
 * @return 1=解析成功；0=长度不是 8
 * @note 只拆位域；真值表与模式判定在 light_ctrl_apply()
 */
u8 can_protocol_parse(const u8 *payload, u8 length_bytes,
                      can_light_cmd_t *command)
{
    if (length_bytes != 8u) {
        return 0;
    }

    // B1：Power/Request/Area 与车身、底盘位
    command->power = payload[0] & 0x03;
    command->request = (payload[0] >> 2) & 0x03;
    command->area = (payload[0] >> 4) & 0x03;
    command->body = (payload[0] >> 6) & 0x01;
    command->chassis = (payload[0] >> 7) & 0x01;
    // B3：低 4 位亮度档，高 4 位模式
    command->level = payload[2] & 0x0F;
    command->mode = (payload[2] >> 4) & 0x0F;
    // B4/B5：速度与音乐音量
    command->speed = payload[3];
    command->music = payload[4];
    // B6~B8：R/G/B
    command->rgb[0] = payload[5];
    command->rgb[1] = payload[6];
    command->rgb[2] = payload[7];
    return 1;
}
