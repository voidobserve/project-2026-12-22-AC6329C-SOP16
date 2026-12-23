/**
 * @file    can_protocol.c
 * @brief   CAN 灯控下行帧的 8 字节位域拆包
 * @depend  can/can_protocol.h
 */

#include "system/includes.h"
#include "can/can_protocol.h"

/**
 * @brief 把 CAN 的 8 字节数据区按位域拆成命令结构
 * @param data CAN 数据区首地址
 * @param len 数据长度（少于 8 字节直接失败）
 * @param cmd 输出：解析结果
 * @return 1=解析成功；0=长度不足
 * @note 只拆位域；真值表与占位模式判定在 light_ctrl_apply()
 */
u8 can_protocol_parse(const u8 *data, u8 len, can_light_cmd_t *cmd)
{
    if (len < 8) {
        return 0;
    }

    // B1：Power/Request/Area 与车身、底盘位
    cmd->power = data[0] & 0x03;
    cmd->request = (data[0] >> 2) & 0x03;
    cmd->area = (data[0] >> 4) & 0x03;
    cmd->body = (data[0] >> 6) & 0x01;
    cmd->chassis = (data[0] >> 7) & 0x01;
    // B3：低 4 位亮度档，高 4 位模式
    cmd->level = data[2] & 0x0F;
    cmd->mode = (data[2] >> 4) & 0x0F;
    // B4/B5：速度与音乐音量
    cmd->speed = data[3];
    cmd->music = data[4];
    // B6~B8：R/G/B
    cmd->rgb[0] = data[5];
    cmd->rgb[1] = data[6];
    cmd->rgb[2] = data[7];
    return 1;
}
