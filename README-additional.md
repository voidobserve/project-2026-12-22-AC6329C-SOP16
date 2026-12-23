# 补充说明

> SDK 原始 README 保留在 [README.md](README.md)；工程功能、结构、协议与调试请看 [docs/README.md](docs/README.md)。
> 本文件只做入口与现状，不重复文档正文。

## 这个工程是什么

- AC6329C（SOP16）CAN 灯控盒固件：CAN 从机接收 `0x18FF3728` 扩展帧，控制 1 路 3 通道（R/G/B）模拟 PWM 调光。
- 支持常亮、呼吸、渐变三种灯效（动画引擎使用 WS2812FX + Adafruit_NeoPixel 源码适配，物理输出仍为三路 PWM）。
- 支持掉电记忆（`syscfg`/VM 单记录，防抖写）；OTA 成功/全擦后回白灯。
- **模式 4（流水）、模式 5（声控/律动）当前占位：整帧忽略**，等客户确认；本批不做本地 MIC、蓝牙测试盒、低功耗、PCAN 工具。

## 代码入口

| 位置 | 内容 |
|---|---|
| `apps/user_app/user_main.c` | 启动、周期节拍、CAN 接收与业务调度（周期由 `USER_TICK_MS` 决定） |
| `apps/user_app/user_config.h` | 引脚、PWM、亮度、角色、节拍、存储 ID |
| `apps/user_app/can/` | SIT2515 驱动、CAN 8 字节协议解析 |
| `apps/user_app/light/` | 状态机/真值表、灯效段配置、三路 PWM 输出 |
| `apps/user_app/storage/` | syscfg 掉电记忆 |
| `apps/user_app/ws2812-fx-lib/` | WS2812FX / NeoPixel 源码与平台适配 |
| `apps/spp_and_le/board/bd19/Makefile` | 构建入口（已加入用户区源文件/头文件路径） |

## 构建与下载

- 默认任务：`ac632n_spp_and_le`（VSCode 任务或 `.vscode\winmk.bat ac632n_spp_and_le`）；**不要用 `all`**（会顺带烧录）。
- 编译产物：`cpu/bd19/tools/app.bin`、`sdk.elf`、`download/data_trans/update.ufw`。
- 下载：构建脚本自动调用 `cpu/bd19/tools/download/data_trans/download.bat`（当前带 `-format all -key ...`，全擦并写 key；用户改动保留）。日志出现 `Device offline, only package the file.` 表示未下载。
- flash 配置：现场有 256K/512K 两种样机；当前默认 **256K 兼容配置**（`CONFIG_FLASH_SIZE=FLASH_SIZE_256K` + `-DCONFIG_256K_FLASH`），两板通用，已成功下载到 256K 板。若只给 512K 板，可改 `FLASH_SIZE_512K` 并去掉 `-DCONFIG_256K_FLASH`（`FLASH_NEED_SIZE 0x7f000`、VM 0x41000、OTA 检查 PASS）；SDK 默认是 `FLASH_SIZE_1M`，512K 板也能容纳。
- OTA：`CONFIG_APP_OTA_ENABLE=0`（与SDK 默认示例一致），RCSP/BLE OTA 未启用；256K 兼容配置 VM 不足、OTA 检查 FAIL，仅 USB 下载；512K 配置升级空间检查 PASS。
- 串口打印：`TCFG_UART0_ENABLE` 已开；TX=`IO_PORT_DP`（USB0DP / 12脚）、RX 不接、波特率 `1500000`（原 15000000 已修正）；USB-TTL 1.5 Mbps 8N1 观察 `[can] init ...` / `[user] ready`。
- 下载后上电默认白灯（VM 被全擦），再用 PcanView 发帧测试，见 [docs/调试手册.md](docs/调试手册.md)。

## 文档与状态

- 文档索引：[docs/README.md](docs/README.md)
- 协议唯一事实源：[docs/通信与控制.md](docs/通信与控制.md)
- 测试步骤与示例帧：[docs/调试手册.md](docs/调试手册.md)
- 当前状态：代码编译通过（256K 兼容配置、WS2812FX、对齐修复、中文注释、UART 1.5M 修正）；**15:27 已在 256K 样机上下载成功**（全擦 → 白灯）；**未完成上板逐项验证**（详见 [docs/README.md](docs/README.md) 的“状态与验证口径”）。
- 硬件最终态（终端电阻、Pin1、电平、隔离、DC-DC 等）未定；软件按旧板/当前引脚配置。
- 仓库未提交（按用户要求）；`docs/` 已按当前代码更新；开发记录/内部交接由 `.agents/` 维护。
