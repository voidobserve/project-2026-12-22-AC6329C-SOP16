/**
 * @file    sit2515.c
 * @brief   SIT2515 接收驱动：GPIO 软 SPI、初始化与 RX0/RX1 轮询
 * @depend  can/sit2515.h、user_config.h
 */

#include "system/includes.h"
#include "can/sit2515.h"
#include "user_config.h"

// SIT2515 寄存器（与 MCP2515 兼容）
#define REG_CANSTAT  0x0E // 状态：OPMODE[7:5]
#define REG_CANCTRL  0x0F // 模式控制：REQOP[7:5]
#define REG_CNF3     0x28 // 位定时 3
#define REG_CNF2     0x29 // 位定时 2
#define REG_CNF1     0x2A // 位定时 1
#define REG_CANINTE  0x2B // 中断使能（本驱动只轮询，保持关闭）
#define REG_CANINTF  0x2C // 中断标志：RX0IF/RX1IF 等
#define REG_RXB0CTRL 0x60 // RX0 控制：RXM[6:5]
#define REG_RXB1CTRL 0x70 // RX1 控制：RXM[6:5]
#define REG_RXM0SIDH 0x20 // 屏蔽 0：SIDH，全 0 表示不屏蔽
#define REG_RXM0SIDL 0x21
#define REG_RXM0EID8 0x22
#define REG_RXM0EID0 0x23
#define REG_RXM1SIDH 0x24 // 屏蔽 1
#define REG_RXM1SIDL 0x25
#define REG_RXM1EID8 0x26
#define REG_RXM1EID0 0x27

// SPI 指令字
#define CMD_RESET 0xC0 // 软复位
#define CMD_READ  0x03 // 读寄存器
#define CMD_WRITE 0x02 // 写寄存器
#define CMD_BIT_MODIFY                                                         \
    0x05                // 位修改：只改指定掩码位，避免覆盖期间新到的 RX 标志
#define CMD_RD_RX0 0x90 // 从 RX0 首地址连续读
#define CMD_RD_RX1 0x94 // 从 RX1 首地址连续读

// CANINTF 中的接收标志位与 RX 控制字
#define INT_RX0      0x01
#define INT_RX1      0x02
#define RXB_CTRL_ALL 0x60 // RXM=11：接收任意有效报文，由软件再按 ID 过滤
// REQOP/OPMODE=011：Listen-only 静默模式；只接收，不发送（含 ACK/错误帧）
#define SIT2515_MODE_LISTEN_ONLY 0x60
// REQOP/OPMODE=000：Normal；交付默认（保留 ACK；本驱动仍不发应用帧）
#define SIT2515_MODE_NORMAL 0x00

// 软 SPI 半位延时：GPIO 翻转本身已占若干周期；这里给足 SIT2515 采样余量
#define SPI_DELAY() delay(1)

/**
 * @brief 拉低片选
 */
static void cs_low(void)
{
    gpio_write(USER_CAN_PIN_CS, 0);
}

/**
 * @brief 拉高片选
 */
static void cs_high(void)
{
    gpio_write(USER_CAN_PIN_CS, 1);
}

/**
 * @brief 配置软 SPI 四根引脚：CS/SCK/MOSI 输出，MISO 输入上拉
 * @note 片选/时钟的默认电平必须与从机空闲态一致（CS 高、SCK 低）
 */
static void pins_init(void)
{
    gpio_set_die(USER_CAN_PIN_CS, 1);
    gpio_set_pull_up(USER_CAN_PIN_CS, 0);
    gpio_set_pull_down(USER_CAN_PIN_CS, 0);
    gpio_set_direction(USER_CAN_PIN_CS, 0);
    gpio_write(USER_CAN_PIN_CS, 1);

    gpio_set_die(USER_CAN_PIN_SCK, 1);
    gpio_set_pull_up(USER_CAN_PIN_SCK, 0);
    gpio_set_pull_down(USER_CAN_PIN_SCK, 0);
    gpio_set_direction(USER_CAN_PIN_SCK, 0);
    gpio_write(USER_CAN_PIN_SCK, 0);

    gpio_set_die(USER_CAN_PIN_MOSI, 1);
    gpio_set_pull_up(USER_CAN_PIN_MOSI, 0);
    gpio_set_pull_down(USER_CAN_PIN_MOSI, 0);
    gpio_set_direction(USER_CAN_PIN_MOSI, 0);
    gpio_write(USER_CAN_PIN_MOSI, 0);

    gpio_set_die(USER_CAN_PIN_MISO, 1);
    gpio_set_pull_up(USER_CAN_PIN_MISO, 1);
    gpio_set_pull_down(USER_CAN_PIN_MISO, 0);
    gpio_set_direction(USER_CAN_PIN_MISO, 1);
}

/**
 * @brief 软 SPI 收发一字节（Mode 0：SCK 空闲低，上升沿采样）
 * @param tx_byte 待发送字节
 * @return 同一次时钟采到的字节
 * @note 逐位翻转 GPIO；不依赖硬件 SPI 外设，时序由 SPI_DELAY() 保证
 */
static u8 spi_transfer(u8 tx_byte)
{
    u8 rx_byte = 0;
    u8 bit_index;

    for (bit_index = 0; bit_index < 8; bit_index++) {
        gpio_write(USER_CAN_PIN_SCK, 0);
        SPI_DELAY();
        gpio_write(USER_CAN_PIN_MOSI, (tx_byte & 0x80) ? 1 : 0);
        SPI_DELAY();
        gpio_write(USER_CAN_PIN_SCK, 1);
        SPI_DELAY();
        rx_byte = (u8)((rx_byte << 1) | (gpio_read(USER_CAN_PIN_MISO) ? 1 : 0));
        tx_byte <<= 1;
    }
    gpio_write(USER_CAN_PIN_SCK, 0);
    SPI_DELAY();
    return rx_byte;
}

/**
 * @brief 读一个寄存器
 * @param register_addr 寄存器地址
 * @return 读到的值
 */
static u8 reg_read(u8 register_addr)
{
    u8 value;

    cs_low();
    spi_transfer(CMD_READ);
    spi_transfer(register_addr);
    value = spi_transfer(0);
    cs_high();
    return value;
}

/**
 * @brief 写一个寄存器
 * @param register_addr 寄存器地址
 * @param value 待写值
 */
static void reg_write(u8 register_addr, u8 value)
{
    cs_low();
    spi_transfer(CMD_WRITE);
    spi_transfer(register_addr);
    spi_transfer(value);
    cs_high();
}

/**
 * @brief 原子清除寄存器中指定掩码位（MCP2515 BIT MODIFY）
 * @param register_addr 寄存器地址
 * @param mask 要清 0 的位
 * @note 读完 RX 缓冲后只清本帧标志；期间另一缓冲新置的标志不会被写回覆盖
 */
static void reg_bit_clear(u8 register_addr, u8 mask)
{
    cs_low();
    spi_transfer(CMD_BIT_MODIFY);
    spi_transfer(register_addr);
    spi_transfer(mask);
    spi_transfer(0x00);
    cs_high();
}

/**
 * @brief 发软件复位命令并等待芯片进入默认配置态
 */
static void reset_chip(void)
{
    cs_low();
    spi_transfer(CMD_RESET);
    cs_high();
    os_time_dly(1);
}

/**
 * @brief 从指定 RX 缓冲连续读出 SIDH…DLC+D0..D7
 * @param use_rx1 0=RX0，1=RX1
 * @param rx_buffer 输出缓冲（至少读 length_bytes 字节）
 * @param length_bytes 要读的字节数
 */
static void rx_read_buf(u8 use_rx1, u8 *rx_buffer, u8 length_bytes)
{
    u8 byte_index;

    cs_low();
    spi_transfer(use_rx1 ? CMD_RD_RX1 : CMD_RD_RX0);
    for (byte_index = 0; byte_index < length_bytes; byte_index++) {
        rx_buffer[byte_index] = spi_transfer(0);
    }
    cs_high();
}

/**
 * @brief 初始化 SIT2515：引脚、复位、位定时、接收滤波与 CAN 工作模式
 * @note 只在启动任务调用；8 MHz 晶振下按 CNF1/2/3 配置为 500 kbps；
 *       交付默认 Normal+ACK（只回 ACK，不发应用帧）；宏置 1 时 Listen-only；
 *       不配置发送邮箱、不开启中断（驱动只轮询）
 */
void sit2515_init(void)
{
    u8 status;

    pins_init();
    reset_chip();

    // 位定时：8 MHz 晶振，500 kbps，采样点由 CNF1/CNF2/CNF3 共同决定
    reg_write(REG_CNF1, 0x00);
    reg_write(REG_CNF2, 0x90);
    reg_write(REG_CNF3, 0x02);

    // 关中断、RX0/RX1 均接收全部有效帧、屏蔽位全 0、清旧标志
    reg_write(REG_CANINTE, 0x00);
    reg_write(REG_RXB0CTRL, RXB_CTRL_ALL);
    reg_write(REG_RXB1CTRL, RXB_CTRL_ALL);
    reg_write(REG_RXM0SIDH, 0x00);
    reg_write(REG_RXM0SIDL, 0x00);
    reg_write(REG_RXM0EID8, 0x00);
    reg_write(REG_RXM0EID0, 0x00);
    reg_write(REG_RXM1SIDH, 0x00);
    reg_write(REG_RXM1SIDL, 0x00);
    reg_write(REG_RXM1EID8, 0x00);
    reg_write(REG_RXM1EID0, 0x00);
    reg_write(REG_CANINTF, 0x00);

    // 交付默认 Normal+ACK；宏置 1 时 Listen-only（不 ACK/错误帧）
    {
        u8 canctrl = USER_CAN_SILENT_MODE ? SIT2515_MODE_LISTEN_ONLY
                                          : SIT2515_MODE_NORMAL;

        reg_write(REG_CANCTRL, canctrl);
        os_time_dly(1);
        status = reg_read(REG_CANSTAT);
        if ((status & 0xE0) != canctrl) {
            // 若未进入目标模式，再请求一次并回读（运行期错误恢复未做）
            reg_write(REG_CANCTRL, canctrl);
            os_time_dly(1);
            status = reg_read(REG_CANSTAT);
        }
    }
    printf("[can] init stat=%02x mode=%s cnf=%02x/%02x/%02x\n", status,
           USER_CAN_SILENT_MODE ? "listen" : "NORMAL-ACK",
           reg_read(REG_CNF1), reg_read(REG_CNF2), reg_read(REG_CNF3));
}

/**
 * @brief 从 RX0/RX1 取一帧并清对应接收标志
 * @param frame 输出：帧内容
 * @return 1=取到一帧；0=当前没有待处理帧
 * @note 不按 ID/帧型过滤；读完 RX 缓冲后用 BIT MODIFY 只清本帧标志，
 *       避免快照写回误清读缓冲期间新到的另一 RX 标志
 */
u8 sit2515_poll(can_frame_t *frame)
{
    u8 interrupt_flags;
    u8 rx_flag;
    u8 rx_buffer[13]; // SIDH,SIDL,EID8,EID0,DLC,D0..D7
    u8 byte_index;

    interrupt_flags = reg_read(REG_CANINTF);
    if (interrupt_flags & INT_RX0) {
        rx_flag = INT_RX0;
    } else if (interrupt_flags & INT_RX1) {
        rx_flag = INT_RX1;
    } else {
        return 0;
    }

    rx_read_buf(rx_flag == INT_RX1, rx_buffer, sizeof(rx_buffer));
    reg_bit_clear(REG_CANINTF, rx_flag);

    // 拼 29 位扩展 ID：SIDH[7:0]→28:21，SIDL[7:5]→20:18，SIDL[1:0]→17:16，EID8/EID0→15:0
    frame->id = ((u32)rx_buffer[0] << 21) | ((u32)(rx_buffer[1] & 0xE0) << 13) |
                ((u32)(rx_buffer[1] & 0x03) << 16) | ((u32)rx_buffer[2] << 8) |
                rx_buffer[3];
    frame->ext = (rx_buffer[1] & 0x08) ? 1 : 0; // IDE 在 SIDL bit3
    frame->rtr = (rx_buffer[4] & 0x40) ? 1 : 0; // RTR 在 DLC bit6
    frame->len =
        rx_buffer[4] & 0x0F; // 原始 DLC（0~15）；由调用方按协议严格判 8
    for (byte_index = 0; byte_index < 8; byte_index++) {
        frame->data[byte_index] = rx_buffer[5 + byte_index];
    }
    return 1;
}
