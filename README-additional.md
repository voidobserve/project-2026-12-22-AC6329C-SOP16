# 补充说明

> SDK 原始 README 保留在 [README.md](README.md)；工程功能、结构、协议与调试请看 [docs/README.md](docs/README.md)。
> 本文件只做入口与现状，不重复文档正文。更新：2026-12-25。

## 这个工程是什么

- AC6329C（SOP16）CAN 灯控盒固件：CAN 从节点接收 `0x18FF3728` 扩展帧（DLC 严格 8），控制 1 路 3 通道（R/G/B）模拟 PWM 调光；4 座灯并联、1 个逻辑像素。
- 灯效：Mode 1 常亮、2 呼吸、3 渐变、5 声控/律动；**Mode 4 流水暂缓（整帧忽略）**。Mode 5：`sound_colors[]` 高对比色序、B4 拍速、B5 峰值/拍内衰减、B5=0 全灭不退出、超过 `USER_LIGHT_SOUND_TIMEOUT_MS` 无有效数据黑灯、B4/B5 不存盘（RAM-only）。
- 动画相位（A1，12-25 11:41，未上板）：同模式改 RGB / Mode 2/3 改 B4 不重置相位；仅 Mode 1 静态 `WS2812FX_trigger()` 立即重画，Mode 2/3 下一自然拍生效（不额外推进相位、不覆盖 B4 节拍）；仅模式切换/关灯再开/自检结束复位；渐变改当前色交替色池/相位取色；改色可能轻微跳色。
- 每次上电先 R→G→B 自检（每色 `USER_LIGHT_SELFTEST_STEP_MS`、满亮 `USER_LED_BRIGHTNESS_FULL`），再进入当前状态；自检期间 CAN 照常更新状态，但只输出自检色、不写 flash。首次无记录自检后白灯；上次关灯自检后关灯；Mode 5 自检后无数据黑灯。
- 掉电记忆 v2：`syscfg`/VM 单记录 18 字节，只存 `on/mode/level/RGB`（mode 允许 1/2/3/5）；B4/B5 不存；旧 v1 记录校验失败 → 回白灯；`-format all` 下载会清 VM。
- CAN 工作模式：交付默认 `USER_CAN_SILENT_MODE=1`（Listen-only，只收，不 ACK/错误帧）；测试变体 `0`（Normal+ACK，仅测试，仍不发应用帧）。**当前工作区宏暂为 0，当前 `update.ufw` 是测试 ACK 版；交付前须改回 1 重建。**
- 调试工具：独立本地 WebUI `can_light_webui` v1.2.0（全协议下行帧/原始 HEX/周期实时调参/快捷场景/Mode 5 扫频与音乐文件/演示模式）；Mock + 自动测试通过，真实模式已打开 PCAN 并成功发帧，但**未见目标灯板完成灯效/ACK/超时等逐项验收**；不随固件交付。真实 PCAN 台架上要灯响应需刷 Normal+ACK 测试固件。
- 不做什么：本地 MIC（Mode 5 只用 CAN B4/B5）、蓝牙控制/测试盒、低功耗（`USER_LOWPOWER_ENABLE` 当前关闭，值见源码）、产测/电压检测、CAN 发送/反馈、Mode 4 流水。

## 代码入口

| 位置 | 内容 |
|---|---|
| `apps/user_app/user_main.c` | 启动、周期节拍、CAN 接收、自检门控与存盘调度（周期由 `USER_TICK_MS` 决定） |
| `apps/user_app/user_config.h` | 引脚、PWM、亮度、CAN 工作模式（`USER_CAN_SILENT_MODE`）、声控/自检参数、低功耗开关、节拍、存储 ID |
| `apps/user_app/can/` | SIT2515 驱动（原始 DLC）、CAN 8 字节协议解析（严格长度 8） |
| `apps/user_app/light/` | 状态机/真值表、自检、Mode 5 声控、灯效段配置、三路 PWM 输出 |
| `apps/user_app/storage/` | syscfg 存盘 v2 掉电记忆 |
| `apps/user_app/ws2812-fx-lib/` | WS2812FX / NeoPixel 源码与平台适配（仅 Mode 1~3 使用） |
| `apps/spp_and_le/board/bd19/Makefile` | 构建入口（已加入用户区源文件/头文件路径） |

## 构建与下载

- 默认任务：`ac632n_spp_and_le`（VSCode 任务或 `.vscode\winmk.bat ac632n_spp_and_le`）；**不要用 `all`**（会顺带烧录）。
- 编译产物：`cpu/bd19/tools/app.bin`、`sdk.elf`、`download/data_trans/update.ufw`。
- **当前构建状态（2026-12-25）**：12-24 16:35 默认静默版构建 exit 0（当时 `app.bin` 66,280B、`update.ufw` 309,408B）；测试 ACK 变体也构建过；12-25 11:41 以宏 0 构建动画相位修复（A1）exit 0 → 当前 `app.bin` 66,312B、`update.ufw` 309,408B、`sdk.elf` 11:41:19；当前 `update.ufw` 是 Normal+ACK 测试版。构建日志为 `Device offline, only package the file.` → **未烧录、未上板**。交付前改回 1 重建并复核 `stat=60 mode=listen`。
- 下载：构建脚本自动调用 `cpu/bd19/tools/download/data_trans/download.bat`（当前带 `-format all -key ...`，全擦并写 key；用户改动保留）；日志出现 `Device offline` 表示未下载。全擦后上电先自检、再白灯。
- flash 配置：现场有 256K/512K 两种样机；当前 `CONFIG_FLASH_SIZE=FLASH_SIZE_256K`，**不定义 `-DCONFIG_256K_FLASH`**（蓝牙已关，app 约 66KB；`FLASH_BIN_SIZE 0x14000`、`FLASH_NEED_SIZE 0x1f000`、VM `0xa000`，两板通用）。若要保留 SDK 蓝牙演示，256K 板需加 `-DCONFIG_256K_FLASH`；或改用 512K+ 配置。
- 测试宏：`USER_CAN_SILENT_MODE` 为 1=Listen-only（`[can] init stat=60 ... mode=listen ...`）、0=Normal+ACK（`stat=00 ... mode=TEST-NORMAL-ACK ...`）；`#ifndef` 允许 `-DUSER_CAN_SILENT_MODE=0/1` 覆盖，非法值 `#error`。1 是交付值，0 仅台架测试。
- OTA：`CONFIG_APP_OTA_ENABLE` 当前关闭（与 SDK 默认示例一致），RCSP/BLE OTA 未启用；蓝牙关闭后 BLE/EDR/BLE RCSP 升级项 FAIL（不可用），UART/USB HID 升级空间 PASS。
- 串口打印：`TCFG_UART0_ENABLE` 已开；TX=`IO_PORT_DP`（USB0DP / 12 脚）、RX 不接、波特率 `1500000`；旧版 12-23 日志已确认 `[can] init ...` / `[user] ready`，12-24/12-25（含 11:41）新构建未重抓。静默版预期 `[can] init stat=60 ...`。
- 蓝牙：板级关闭 `TCFG_USER_BLE_ENABLE`、`TCFG_USER_EDR_ENABLE`；`app_config.h` 关闭 `CONFIG_APP_MULTI`、启用 `CONFIG_APP_IDLE`；`app_idle.c` 去掉演示定时器。`user_init/user_main` 已拆分（`app_main` 创建 `user_main`）。
- 下载后先看自检 R→G→B，再按 [docs/调试手册.md](docs/调试手册.md) 发帧测试。

## 文档与状态

- 文档索引：[docs/README.md](docs/README.md)
- 协议唯一事实源：[docs/CAN协议.md](docs/CAN协议.md)
- 测试步骤、固件变体与示例帧：[docs/调试手册.md](docs/调试手册.md)
- 灯效/自检/Mode 5：[docs/用户功能与灯效.md](docs/用户功能与灯效.md)
- 存盘 v2 与上下电：[docs/存盘与上下电行为.md](docs/存盘与上下电行为.md)
- 排查与已知坑：[docs/排查与已知坑.md](docs/排查与已知坑.md)
- 程序框架与构建：[docs/程序框架.md](docs/程序框架.md)

**当前状态（2026-12-25）**

- 代码已实现：12-24 的 Mode 5、上电自检、严格 DLC、新真值表（Power/Request/Area/body）、字段级忽略、存盘 v2、底盘位忽略、`USER_CAN_SILENT_MODE` 静默/ACK 双变体；12-25 11:41 的动画相位修复（A1，同模式改色/调速不复位、下一自然拍生效、渐变新色池）；Mode 4 仍暂缓（整帧忽略）。
- 用户 12-23 上板实测仅覆盖**静默/新功能之前版本（Normal+ACK 旧版）**：PcanView 测试帧 1~7 项逐项有响应、每 50ms 重复发送不重启动画、掉电保存（保持当前模式）通过。
- **新功能未烧录、未上板**（构建 `Device offline`）；Mode 5、自检、严格 DLC、新真值表、存盘 v2、旧 v1 回白灯、静默/ACK 模式、动画相位修复（A1）均待实机验证。工具 `can_light_webui` v1.2.0 的 Mock + 自动测试通过，真实模式已打开 PCAN 并成功发帧，但未见目标灯板完成灯效/ACK/超时等逐项验收。
- 当前硬件唯一待确认项为 HW-001：样机/旧板 R5=120Ω 实贴，客户要求本节点不带 120Ω（待确认新版 DNP）；旧板 Pin1/电平/隔离/DC-DC 等为既有背景，软件不处理。
- 仓库：`HEAD d82d7da`；截至 2026-12-25 文档更新时，12-24 功能代码、12-25 动画修复与 docs 同步均**未提交**；无 tag/push；开发记录见工程顶层 [02-开发记录/开发记录.md](../../02-开发记录/开发记录.md)；内部交接由 `.agents/` 维护。

> 验证口径：代码已实现 ≠ 实机验证。详见 [docs/README.md](docs/README.md) 的“状态与验证口径”与 [docs/调试手册.md](docs/调试手册.md)。

---

*核对日期：2026-12-25；当前状态与验证边界见 [docs/README.md](docs/README.md)。*
