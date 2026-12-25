/**
 * @file    sit2515.h
 * @brief   SIT2515 接收接口与 CAN 帧描述
 */

#ifndef __SIT2515_H__
#define __SIT2515_H__

#include "typedef.h"

// 一帧 CAN 数据：只负责搬运，过滤由调用方做
typedef struct
{
    u32 id;     // 29 位扩展 ID（标准帧按低 11 位解释）
    u8 len;     // 原始 DLC（0~15；协议要求 8，由调用方过滤）
    u8 data[8]; // 数据区（不足 8 字节时尾部为 0）
    u8 ext;     // 1=扩展帧（IDE）
    u8 rtr;     // 1=远程帧（RTR）
} can_frame_t;

/**
 * @brief 初始化 SIT2515 为 500 kbps；默认 Listen-only，测试宏可切 Normal+ACK
 * @note 会配置并占用 SPI 引脚；只在启动任务调用，内部有等待复位/模式切换的延时
 */
void sit2515_init(void);

/**
 * @brief 从 RX0/RX1 取一帧并清对应接收标志
 * @param frame 输出：帧内容
 * @return 1=取到一帧；0=当前没有待处理帧
 * @note 不按 ID/帧型过滤，调用方负责判 `ext/rtr/len/id`；读缓冲后才清标志
 */
u8 sit2515_poll(can_frame_t *frame);

#endif /* __SIT2515_H__ */
