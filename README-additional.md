# 补充说明

> SDK 原始 README 保留在 [README.md](README.md)；工程功能、结构、协议与调试请看 [docs/README.md](docs/README.md)。
> 本文件只做入口与现状，不重复文档正文。

## 这个工程是什么

- AC6329C（SOP16）CAN 灯控盒固件：CAN 从机接收 `0x18FF3728` 扩展帧，控制 1 路 3 通道（R/G/B）模拟 PWM 调光。
- CAN 模块工作在静默模式（Listen-only）：只收帧，不发应用帧，也不回 ACK/错误帧；测试总线上需另有一个会 ACK 的节点。
- 支持常亮、呼吸、渐变三种灯效（动画引擎使用 WS2812FX + Adafruit_NeoPixel 源码适配，物理输出仍为三路 PWM）。
- 支持掉电记忆（`syscfg`/VM 单记录，防抖写）；OTA 成功/全擦后回白灯。
- **模式 4（流水）、模式 5（声控/律动）当前占位：整帧忽略**，等客户确认；本批不做本地 MIC、蓝牙测试盒、低功耗、PCAN 工具。

## 代码入口

| 位置 | 内容 |
|---|---|
| `apps/user_app/user_main.c` | 启动、周期节拍、CAN 接收与业务调度（周期由 `USER_TICK_MS` 决定） |
| `apps/user_app/user_config.h` | 引脚、PWM、亮度、角色、低功耗开关、节拍、存储 ID |
| `apps/user_app/can/` | SIT2515 驱动、CAN 8 字节协议解析 |
| `apps/user_app/light/` | 状态机/真值表、灯效段配置、三路 PWM 输出 |
| `apps/user_app/storage/` | syscfg 掉电记忆 |
| `apps/user_app/ws2812-fx-lib/` | WS2812FX / NeoPixel 源码与平台适配 |
| `apps/spp_and_le/board/bd19/Makefile` | 构建入口（已加入用户区源文件/头文件路径） |

## 构建与下载

- 默认任务：`ac632n_spp_and_le`（VSCode 任务或 `.vscode\winmk.bat ac632n_spp_and_le`）；**不要用 `all`**（会顺带烧录）。
- 编译产物：`cpu/bd19/tools/app.bin`、`sdk.elf`、`download/data_trans/update.ufw`。
- 下载：构建脚本自动调用 `cpu/bd19/tools/download/data_trans/download.bat`（当前带 `-format all -key ...`，全擦并写 key；用户改动保留）。日志出现 `Device offline, only package the file.` 表示未下载。
- flash 配置：现场有 256K/512K 两种样机；当前 `CONFIG_FLASH_SIZE=FLASH_SIZE_256K`，**不定义 `-DCONFIG_256K_FLASH`**（蓝牙已关，app 65,736B；`FLASH_BIN_SIZE 0x14000`、`FLASH_NEED_SIZE 0x1f000`、VM 0xa000，两板通用）。若要保留 SDK 蓝牙演示，256K 板需加 `-DCONFIG_256K_FLASH`；或改用 512K+ 配置。
- OTA：`CONFIG_APP_OTA_ENABLE=0`（与SDK 默认示例一致），RCSP/BLE OTA 未启用；蓝牙关闭后 BLE/EDR/BLE RCSP 升级项 FAIL（不可用），UART/USB HID 升级空间 PASS。
- 串口打印：`TCFG_UART0_ENABLE` 已开；TX=`IO_PORT_DP`（USB0DP / 12脚）、RX 不接、波特率 `1500000`（原 15000000 已修正）；15:32/16:19 日志已确认 `[can] init ...` / `[user] ready`；静默版预期 `[can] init stat=60 ...`。
- 蓝牙：板级 `TCFG_USER_BLE_ENABLE=0`、`TCFG_USER_EDR_ENABLE=0`；`app_config.h` `CONFIG_APP_MULTI=0`、`CONFIG_APP_IDLE=1`；`app_idle.c` 去掉演示定时器。`user_init/user_main` 已拆分（`app_main` 创建 `user_main`）。
- 下载后上电默认白灯（VM 被全擦），再用 PcanView 发帧测试，见 [docs/调试手册.md](docs/调试手册.md)。

## 文档与状态

- 文档索引：[docs/README.md](docs/README.md)
- 协议唯一事实源：[docs/CAN协议.md](docs/CAN协议.md)
- 测试步骤与示例帧：[docs/调试手册.md](docs/调试手册.md)
- 当前状态：2026-12-23 18:02 静默模式版编译通过（256K 配置、关蓝牙/idle、`user_init/user_main` 拆分、两路审阅 P1 修复、`USER_LOWPOWER_ENABLE=0` 关闭低功耗、去除睡眠 `>`/`<` 调试打印、头文件保护宏统一、用户区命名整理、WS2812FX、对齐、中文注释、UART 1.5M、CAN Listen-only）；用户已上板实测（**静默模式改动前的 Normal+ACK 版**）：PcanView 测试帧 1~7 项逐项有响应、每 50ms 重复发送不重启动画、掉电保存（保持当前模式）通过；静默版构建时设备离线未下载，**静默模式待客户在带 ACK 节点的总线上验证**；其余项待客户反馈（详见 [docs/README.md](docs/README.md) 的“状态与验证口径”）。
- 硬件最终态（终端电阻、Pin1、电平、隔离、DC-DC 等）未定；软件按旧板/当前引脚配置。
- 已提交基线 `7fb87fb`（用户要求“先提交”）；本轮收口改动已随本次提交入库；`docs/` 已按当前代码与实测更新；开发记录见 `02-开发记录/开发记录.md`；内部交接由 `.agents/` 维护。
