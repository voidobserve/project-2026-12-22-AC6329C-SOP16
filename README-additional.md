# 补充说明

> SDK 原始 README 保留在 [README.md](README.md)；工程功能、结构、协议与调试请看 [docs/README.md](docs/README.md)。
> 本文件只做入口与现状，不重复文档正文。更新：2026-12-26。通用机制：OTA 成功回新构建默认色（由 `light_ctrl_default_state()` 决定，不是固定白/红）。

## 这个工程是什么

- AC6329C（SOP16）CAN 灯控盒固件：CAN 从节点接收 `0x18FF3728` 扩展帧（DLC 严格 8），控制 1 路 3 通道（R/G/B）模拟 PWM 调光；4 座灯并联、1 个逻辑像素。
- 灯效：Mode 1 常亮、2 呼吸、3 渐变、5 声控/律动；**Mode 4 流水暂缓（整帧忽略）**。Mode 5：`sound_colors[]` 高对比色序、B4 拍速、B5 峰值/拍内衰减、B5=0 全灭不退出、超过 `USER_LIGHT_SOUND_TIMEOUT_MS` 无有效数据黑灯、B4/B5 不存盘（RAM-only）。
- 动画相位（A1，12-25 11:41）：同模式改 RGB / Mode 2/3 改 B4 不重置相位；仅 Mode 1 静态 `WS2812FX_trigger()` 立即重画，Mode 2/3 下一自然拍生效（不额外推进相位、不覆盖 B4 节拍）；仅模式切换/关灯再开/自检结束复位；渐变改当前色交替色池/相位取色；改色可能轻微跳色。用户 12-25 总体反馈基本可（未逐项/未确认版本），专项验收见调试手册。
- 每次上电先 R→G→B 自检（每色 `USER_LIGHT_SELFTEST_STEP_MS`、满亮 `USER_LED_BRIGHTNESS_FULL`），再进入当前状态；自检期间 CAN 照常更新状态，但只输出自检色、不写 flash。首次无记录自检后白灯；上次关灯自检后关灯；Mode 5 自检后无数据黑灯。
- 掉电记忆 v2：`syscfg`/VM 灯态单记录 18 字节，只存 `on/mode/level/RGB`（mode 允许 1/2/3/5）；B4/B5 不存；旧 v1 记录校验失败 → 回白灯；`-format all` 下载会清 VM。另有独立 64 字节完整蓝牙名/升级戳（`CFG_USER_CFG_STAMP`）与蓝牙名记录（`CFG_BT_NAME`），不属于灯态 v2。
- CAN 工作模式：**当前默认 `USER_CAN_SILENT_MODE=0`（Normal+ACK；保留链路层 ACK，可能发错误帧，仍不发应用帧/反馈；单 PCAN/WebUI 可直接控制）**；**可选 `1`=完全静默（不 ACK/错误帧；仅客户明确要求时用，总线上需另有一个 ACK 节点）**。12-26 15:06 用户用宏 1 单 PCAN/WebUI 测试：`stat=60 mode=listen`，只第一帧生效，后续周期/换帧不响应（无节点 ACK 的预期现象，不是静默接收代码坏）；宏 1 + 第二 ACK 节点未测；这是当前默认改为 0（ACK）的原因。**当前源码默认 0，16:25 已按默认 0 重建，当前 `cpu/bd19/tools/` 即 16:25 构建（构建戳 16:25:03；`app.bin` 124,208B、`sdk.elf` 1,960,936B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B；`app.bin`/`sdk.elf` 含 `NORMAL-ACK`、旧测试模式串不在当前包，辅助；正式以串口 `stat=00 mode=NORMAL-ACK` 为准）；16:25 ACK 新包已构建，待用户烧录/实测确认。** 默认色白（测试期间曾临时改红，随后恢复白）。
- **默认固件即蓝牙测试盒固件（12-25 最终方案）**：`ac632n_spp_and_le` = SPP_AND_LE/BLE（`CONFIG_APP_SPP_LE=1`、`CONFIG_APP_IDLE=0`、`CONFIG_APP_MULTI=0`、BLE=1/EDR=0、`CONFIG_APP_OTA_ENABLE=0` 只关 RCSP/JL-OTA）；256K/VM 8K/单备份；**当前 16:25 构建（构建戳 16:25:03）**：`app.bin` 124,208B、`sdk.elf` 1,960,936B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B；`app.bin`/`sdk.elf` 含 `NORMAL-ACK`、旧测试模式串不在当前包（辅助）；16:25 ACK 新包已构建，待用户烧录/实测确认；14:50 宏 0 构建、15:06 宏 1 旧包仅历史；loader 全 PASS；app 含 `spp_le`/`ble_file`/`testbox`/`[cfg] bt name applied`，无 `multi_conn`/`RCSP`；当前默认色白（测试期间曾临时改红，随后恢复白）。
- **蓝牙名默认覆盖（完整蓝牙名；12-26 只改名称重编升级已实测）**：`user_config.h` 提供 `USER_CFG_SCHEMA_VER`、`USER_CFG_BUILD_STAMP`/`USER_CFG_BUILD_STAMP_LEN`、`CFG_USER_CFG_STAMP`、`USER_CFG_BT_NAME`/`USER_CFG_BT_NAME_STORE_LEN`（具体名字/schema 值不进 docs；BT 名为当前名）。`save_flash_bt_name_init()` 由 `app_main()` 在 `start_app()`/BLE 初始化前调用；升级戳缺失或完整蓝牙名/schema/构建戳任一变化 → 写 32 字节零填充 `CFG_BT_NAME` → `bt_set_local_name(USER_CFG_BT_NAME)` → 最后写戳；成功 `[cfg] bt name applied: <name>`，失败 `[cfg] bt name save failed`/`[cfg] stamp save failed` 且不写戳、下次重试；**同构建后续启动沿用 VM 名、不重写**。`cfg_tool.bin`（用户已修改 `cfg_tool.bin`/`cfg_tool_state_complete.lua`/`script.ver`，改动保留）仍是初始配置/其它项，其旧蓝牙名仅初始/旧值，新构建/换产品首启会被 `USER_CFG_BT_NAME` 覆盖；`update.ufw` 不含 cfg_tool/蓝牙名配置（默认名编在固件）；SDK BLE 广播追加 `"(BLE)"`（以实际扫描为准）。**12-26 实测（测试期临时构建，宏 0 ACK）：只改名称重编后升级成功、功能正常，升级后蓝牙名旧→新；升级后设备自动重启、似乎再自动重启一次，之后再上电不再打印 `[cfg]`；14:50 历史白/当前名包未作为最终包验证；当前源码默认 0，16:25 已按默认 0 重建，16:25 ACK 新包已构建；待用户烧录/实测确认**。
- **换产品/构建戳**：改 `USER_CFG_BT_NAME`（换产品只改这一个配置；`USER_CFG_SCHEMA_VER` 非产品配置，仅结构变更时调整）→ 重新构建/升级；板级 Makefile `user_cfg_build_stamp_force` 每次构建强制重编 `save_flash.c` 刷新 `USER_CFG_BUILD_STAMP`（日志 `+CC ...save_flash.c`）；否则增量构建沿用旧戳，升级不触发覆盖。
- **完整蓝牙名记录**：产品身份 = 完整蓝牙名 + schema + 构建戳；升级戳 64 字节（`magic`+`schema_ver`+`reserved`（固定 0）+`bt_name[32]`+`build_stamp[24]`）直接保存完整基础名（零填充，不含 SDK 追加的 `(BLE)`），全名整块比较、无碰撞（名称直接原样比较，不用 `strtol`）；本次重构不兼容旧身份记录（不保留旧身份记录兼容；旧 32 字节戳/缺失 → 首启覆盖，不做迁移）；灯态 v2 布局暂不动（旧 v1 灯态兼容逻辑保留未改）；只改 `USER_CFG_BT_NAME` 重编即可触发；同一蓝牙名不同产品视为同一身份；以后需“同名但不同功能”再引入独立身份字段。
- **旧产物提醒**：旧 12-25 前 `cpu/bd19/tools/app.bin` 无完整蓝牙名/升级戳逻辑，且仍含已移除的旧运行时蓝牙名覆写代码；**不要用旧产物验证蓝牙名/cfg_tool/产品切换，必须重生成**；当前 `tools/` 是 16:25 新构建（非交付包）；14:50 宏 0 包仅历史。
- 调试工具：独立本地 WebUI `can_light_webui` v1.2.0（全协议下行帧/原始 HEX/周期实时调参/快捷场景/Mode 5 扫频与音乐文件/演示模式）；Mock + 自动测试通过，真实模式已打开 PCAN 并成功发帧；用户 12-25 用 USB-CAN 工具 + 电脑反馈“除 Mode 4 外基本可以”（未逐项），逐项目标板清单仍待补；不随固件交付。**交付默认 ACK（宏 0）可直接单 PCAN/WebUI 控制；可选静默宏 1 才需另 ACK 节点**。
- 不做什么：本地 MIC（Mode 5 只用 CAN B4/B5）、低功耗（`USER_LOWPOWER_ENABLE` 当前关闭，值见源码）、产测/电压检测、CAN 发送/反馈、Mode 4 流水、RCSP/JL-OTA APP 升级（`CONFIG_APP_OTA_ENABLE=0`）；蓝牙测试盒 BLE 升级是默认功能，不是不做项。

## 代码入口

| 位置 | 内容 |
|---|---|
| `apps/user_app/user_main.c` | 启动、周期节拍、CAN 接收、自检门控与存盘调度（周期由 `USER_TICK_MS` 决定） |
| `apps/spp_and_le/app_main.c` | 启动：`start_app()`/BLE 初始化前调用 `save_flash_bt_name_init()` 应用默认蓝牙名 |
| `apps/user_app/user_config.h` | 引脚、PWM、亮度、CAN 工作模式（`USER_CAN_SILENT_MODE`）、声控/自检参数、低功耗开关、节拍、存储 ID；完整蓝牙名/schema/构建戳与蓝牙名默认覆盖（`USER_CFG_*`） |
| `apps/user_app/can/` | SIT2515 驱动（原始 DLC）、CAN 8 字节协议解析（严格长度 8） |
| `apps/user_app/light/` | 状态机/真值表、自检、Mode 5 声控、灯效段配置、三路 PWM 输出 |
| `apps/user_app/storage/` | syscfg 灯态 v2 掉电记忆；完整蓝牙名/升级戳与蓝牙名默认覆盖（64 字节 `user_upgrade_stamp_t`、`CFG_USER_CFG_STAMP`、`CFG_BT_NAME`、`save_flash_bt_name_init()`） |
| `apps/user_app/ws2812-fx-lib/` | WS2812FX / NeoPixel 源码与平台适配（仅 Mode 1~3 使用） |
| `apps/spp_and_le/board/bd19/Makefile` | 构建入口（用户区源文件/头文件路径；`user_cfg_build_stamp_force` 每次构建强制重编 `save_flash.c` 刷新构建戳） |

## 构建与下载

- 默认任务：`ac632n_spp_and_le`（VSCode 任务或 `.vscode\winmk.bat ac632n_spp_and_le`）；**不要用 `all`**（会顺带烧录）。默认构建即 `SPP_AND_LE`/BLE 测试盒固件。
- 编译产物：`cpu/bd19/tools/app.bin`、`sdk.elf`、`download/data_trans/update.ufw`。
- **构建状态（关键）**：当前源码默认 0（Normal+ACK、日志 `NORMAL-ACK`）；**16:25 已按默认 0 重建，当前 `cpu/bd19/tools/` 即 16:25 构建**：`app.bin` 124,208B、`sdk.elf` 1,960,936B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B，构建戳 16:25:03；`app.bin`/`sdk.elf` 含 `NORMAL-ACK`、旧测试模式串不在当前包（辅助；正式以串口 `stat=00 mode=NORMAL-ACK` 为准）；**16:25 ACK 新包已构建，待用户烧录/实测确认**。14:50 宏 0 构建与 15:06 宏 1 旧包仅历史；09:28 临时副本仅历史。历史 14:50/15:06 构建配置：`FLASH_BIN_SIZE 0x22000`、`FLASH_NEED_SIZE 0x3f000`、`VM_REAL_SIZE 0x1c000`；256K/VM 8K/单备份；loader 全 PASS。用户自行构建，不准备/不交付现成固件；交付默认宏 0（ACK），仅客户明确要求完全静默才设宏 1。
- 下载/打包：默认 `ac632n_spp_and_le` 的 make **仍调用原 `download.bat`**（带 `-format all -key ...`）；**离线时**正常走 `Device offline, only package the file.`（只打包）；在线且 KEY 匹配时可能按原脚本下载/烧录；KEY 不匹配时可能中止（未下载）。**若只想打包，断开设备/确认 `Device offline`**。
- flash 配置：现场有 256K/512K 两种样机；当前默认/唯一配置 `CONFIG_FLASH_SIZE=FLASH_SIZE_256K`、**不定义 `-DCONFIG_256K_FLASH`**（`FLASH_BIN_SIZE 0x22000`、`FLASH_NEED_SIZE 0x3f000`≈252KB、`VM_REAL_SIZE 0x1c000`；256K 可放，512K 板兼容性未单独验证）；`CONFIG_VM_LEAST_SIZE` 8K、单备份。
- CAN 模式宏：`USER_CAN_SILENT_MODE` 为 **0=Normal+ACK（当前默认；`[can] init stat=00 ... mode=NORMAL-ACK ...`）**、**1=完全静默（可选；`stat=60 ... mode=listen ...`）**；`#ifndef` 允许 `-DUSER_CAN_SILENT_MODE=0/1` 覆盖，非法值 `#error`。**0 是当前默认，1 仅在客户明确要求完全静默时使用（需另 ACK 节点）**；两种模式都不发应用帧/反馈。当前源码默认 0，16:25 已按默认 0 重建，当前 tools 为 16:25 新构建。
- OTA/蓝牙：默认 `CONFIG_APP_SPP_LE=1`、`CONFIG_APP_IDLE=0`、`CONFIG_APP_MULTI=0`、`TCFG_USER_BLE_ENABLE=1`、`TCFG_USER_EDR_ENABLE=0`、`CONFIG_APP_OTA_ENABLE=0`（只关 RCSP/JL-OTA，不是测试盒通道）；测试盒走 `testbox_update.c` BLE 通道。BLE 测试盒/经典蓝牙/BLE RCSP/UART/USB HID loader 检查全 PASS；**12-26 实测（测试期临时构建，宏 0 ACK）：BLE 测试盒升级主链路通过（PC 显示“PC升级成功”，设备重启、似乎再自动重启一次）；只改 `USER_CFG_BT_NAME` 重编后升级名称旧→新、功能正常；OTA 后回新构建默认色（测试期红）/灯态回默认（同文件再次升级与不同构建均验证）；临时红构建验证新默认状态生效后恢复白**；14:50 历史白默认包未作为最终包验证；16:25 已按默认 0 重建，16:25 ACK 新包已构建，待用户烧录/实测确认。⏳ 未测：宏 1 + 第二 ACK 节点、升级中断电/异常断开/重试与 USB 恢复（单备份风险）、旧 32B 戳/旧记录保留 VM 升级专项、写失败重试、长名字 `(BLE)`、其它产品默认项；交付默认宏 0（ACK）。
- 串口打印：`TCFG_UART0_ENABLE` 已开；TX=`IO_PORT_DP`（USB0DP / 12 脚）、RX 不接、波特率 `1500000`；旧版 12-23 日志已确认 `[can] init ...` / `[user] ready`，12-24/12-25 新构建未重抓完整日志。当前默认预期 `[APP]run app>>> spp_le` + BLE 活动（另有 `[SPP_AND_LE]` tag 与 `spp_and_le demo` 行，不是启动应用名）；**12-26 升级实测观察到首启 `[cfg] bt name applied: <name>`，设备重启后不再打印（测试期临时构建，宏 0 ACK）**；`bt name config:` 每次启动打印当前 VM 名（首启旧名、后续当前名）；**当前默认（宏 0）日志 `stat=00 ... mode=NORMAL-ACK`；可选静默宏 1 为 `stat=60 mode=listen`（15:06 已观察）**；14:50 历史包未作为最终包验证，16:25 ACK 新包已构建；待用户烧录/实测确认。
- 蓝牙：当前默认板级 `TCFG_USER_BLE_ENABLE=1`、`TCFG_USER_EDR_ENABLE=0`；`app_config.h` 启用 `CONFIG_APP_SPP_LE=1`、关闭 `CONFIG_APP_IDLE`/`CONFIG_APP_MULTI`；上电跑 `spp_le`（BLE 测试盒通道，`app_main.c` 的 `it.name`），不再以 idle 为默认。`user_init/user_main` 已拆分（`app_main` 创建 `user_main`）；蓝牙名支持固件默认覆盖（完整蓝牙名/schema/构建戳变化首启写 VM+运行时名；同构建后续沿用 VM 名；cfg_tool 仅初始/旧值）；12-26 只改名称重编升级名称旧→新已测（测试期临时构建，宏 0 ACK）；14:50 历史白/当前名包未作为最终包验证；16:25 ACK 新包已构建；待用户烧录/实测确认。
- 下载后先看自检 R→G→B，再按 [docs/调试手册.md](docs/调试手册.md) 发帧测试。

## 文档与状态

- 文档索引：[docs/README.md](docs/README.md)
- 协议唯一事实源：[docs/CAN协议.md](docs/CAN协议.md)
- 测试步骤、CAN 模式与示例帧：[docs/调试手册.md](docs/调试手册.md)
- 灯效/自检/Mode 5：[docs/用户功能与灯效.md](docs/用户功能与灯效.md)
- 存盘 v2 与上下电：[docs/存盘与上下电行为.md](docs/存盘与上下电行为.md)
- 排查与已知坑：[docs/排查与已知坑.md](docs/排查与已知坑.md)
- 程序框架与构建：[docs/程序框架.md](docs/程序框架.md)

**当前状态（2026-12-26）**

- 代码已实现：12-24 的 Mode 5、上电自检、严格 DLC、新真值表（Power/Request/Area/body）、字段级忽略、存盘 v2、底盘位忽略、`USER_CAN_SILENT_MODE` 双模式（**默认 0=Normal+ACK；可选 1=Listen-only**）；12-25 11:41 的动画相位修复（A1）；12-25 最终方案：默认 `ac632n_spp_and_le` 即 SPP_AND_LE/BLE 测试盒固件（`CONFIG_APP_OTA_ENABLE=0` 只关 RCSP）、蓝牙名支持固件默认覆盖（完整蓝牙名/schema/构建戳变化首启写 VM+运行时名；cfg_tool 仅初始/旧值）；Mode 4 仍暂缓（整帧忽略）。
- 用户 12-23 上板实测仅覆盖**静默/新功能之前版本（Normal+ACK 旧版）**：PcanView 测试帧 1~7 项逐项有响应、每 50ms 重复发送不重启动画、掉电保存（保持当前模式）通过。
- 用户 12-25 用 **USB-CAN 工具 + 电脑**实测反馈“除流水（Mode 4，暂缓）外功能基本上都可以了”；**未逐项列明、未确认版本/配置**，Mode 5、自检、严格 DLC、新真值表、存盘 v2、旧 v1 回默认色（当前白）、可选静默/ACK、A1 的逐项结论仍待确认，不能把验收矩阵全部标通过。**12-26 实测对象为测试期临时构建（默认色临时红 + `USER_CFG_BT_NAME` 临时改为新名；宏 0 ACK；非最终交付包）：BLE 测试盒升级主链路通过、只改名称重编后升级名称旧→新且功能正常、OTA 后回新构建默认色（测试期红）/灯态回默认（同文件再次升级与不同构建均验证）；临时红构建验证新默认状态在 OTA 后生效，随后恢复默认白；15:06 用户用宏 1（可选静默）单 PCAN/WebUI 测试：`stat=60 mode=listen`，只第一帧生效，后续周期/换帧不响应（无节点 ACK 预期现象，不是静默接收代码坏）；宏 1 + 第二 ACK 节点未测，这是当前默认改为 0（ACK）的原因。当前源码默认 0（Normal+ACK）已按默认 0 重建（16:25）；当前 `cpu/bd19/tools/` 是 16:25 新构建（构建戳 16:25:03；`sdk.elf` 1,960,936B）；14:50 宏 0 构建（构建戳 14:50:16；`sdk.elf` 1,960,936B）仅历史；16:25 ACK 新包已构建，待用户烧录/实测确认**；单备份中断可能变砖，先保留 USB 恢复路径。⏳ 未测：16:25 ACK 新包烧录/实测确认、宏 1 + 第二 ACK 节点、升级中断电/异常断开/重试与 USB 恢复、旧 32B 戳/旧记录保留 VM 升级专项、写失败重试、长名字 `(BLE)`、其它产品默认项。
- 工具 `can_light_webui` v1.2.0 的 Mock + 自动测试通过，真实模式已打开 PCAN 并成功发帧；**交付默认 ACK（宏 0）可直接单 PCAN/WebUI 控制；可选静默宏 1 需另 ACK 节点**；15:06 宏 1 单 PCAN 只第一帧（无节点 ACK 预期现象）；用户 12-25 用 USB-CAN 工具 + 电脑反馈基本可（未逐项），逐项目标板验收清单仍待补。
- 当前硬件唯一待确认项为 HW-001：样机/旧板 R5=120Ω 实贴，客户要求本节点不带 120Ω（待确认新版 DNP）；旧板 Pin1/电平/隔离/DC-DC 等为既有背景，软件不处理。
- 仓库：本轮改动按用户授权审核后提交，提交记录以 `git log` 为准；无 tag/push；开发记录见工程顶层 [02-开发记录/开发记录.md](../../02-开发记录/开发记录.md)；内部交接由 `.agents/` 维护。另 `cpu/bd19/tools/download/data_trans/cfg_tool.bin`、`script.ver` 为构建生成副本，随构建保留、勿回退。

> 验证口径：代码/构建已完成 ≠ 逐项实机通过。用户 12-25 总体反馈“除 Mode 4 外基本可以”为未逐项、未确认版本的反馈；12-26 实测对象为测试期临时构建（默认红+临时新名，宏 0 ACK），BLE 测试盒升级、只改名称重编后升级、OTA 后回新构建默认色（测试期红）/灯态回默认（同文件与不同构建）已测；15:06 宏 1 单 PCAN 仅第一帧（历史实测；无节点 ACK 预期现象）；当前源码默认 0，16:25 已按默认 0 重建（当前 `cpu/bd19/tools/` 即 16:25 构建；`NORMAL-ACK`）；16:25 ACK 新包已构建，待用户烧录/实测确认；14:50/15:06 仅历史；未测项见上。详见 [docs/README.md](docs/README.md) 的“状态与验证口径”与 [docs/调试手册.md](docs/调试手册.md)。

---

*核对日期：2026-12-26；当前状态与验证边界见 [docs/README.md](docs/README.md)；当前源码默认 0，16:25 已按默认 0 重建（`cpu/bd19/tools` 即 16:25 构建）；16:25 ACK 新包已构建，待用户烧录/实测确认；14:50/15:06 构建仅历史；12-26 实测对象为测试期临时构建（宏 0 ACK）。*
