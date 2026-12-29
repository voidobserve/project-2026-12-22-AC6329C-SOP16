# CAN 协议（灯控下行）

> 本文是当前协议口径（帧格式、位域、指令处理、模式 5 声控、上电自检、示例帧）的唯一事实源；实现入口：`can_protocol.c/.h`、`sit2515.c`、`light_ctrl.c/.h`、`save_flash.c`。
> 依据：客户原协议（2025-05-14）+ 2026-11-30《协议细节回复》（261130）+ 2026-12-24 讨论确认 + 2026-12-29 声控改版需求（亮度随音乐强弱、约 10 秒换色）转达并实现；客户未明确/内部约定标 ❓。
> 更新：2026-12-29（Mode 5 改版：B5 亮度曲线、按累计有效出声时间换色、无数据保持/淡出/超时；B4 不再参与 Mode 5；板级关闭 UART0 调试输出、串口日志当前关闭）。状态：✅ 代码已实现（2026-12-24 固件；2026-12-25 11:41 动画相位修复（A1）；12-25 最终方案：默认 `ac632n_spp_and_le` 即 SPP_AND_LE/BLE 测试盒固件，蓝牙名支持固件默认覆盖（完整蓝牙名/schema/构建戳）与 cfg_tool 初始值；12-29 Mode 5 改版；均非协议位域改动，见 [程序框架.md](程序框架.md)）；❓ 内部约定/客户文档未明确；🚧 用户暂缓（范围差距）；⚠️ 待逐项确认/未实测。
> 验证边界：本文“已实现”指当前代码与配置，**不等于逐项实机通过，也不等于新构建已上板**。12-23 旧版实机只确认“静默/新功能之前 Normal+ACK 旧版”的模式 1~3、50ms 重复帧、掉电保存；12-25 用户用 USB-CAN 工具 + 电脑实测反馈“除流水（Mode 4，暂缓）外功能基本上都可以了”，但**未逐项列明、未确认版本/配置**，且当时是旧 Mode 5（每拍换色/拍内衰减），不能作为 12-29 新 Mode 5 的验收。12-26 用户口述实测对象为测试期临时构建（默认色临时红 + `USER_CFG_BT_NAME` 临时改为新名；宏 0 ACK；非最终交付包）：BLE 测试盒升级主链路通过、只改名称重编后升级名称旧→新且功能正常、OTA 后回新构建默认色（测试期红）/灯态回默认（同文件再次升级与不同构建均验证）；随后恢复默认白。15:06 用户用宏 1（可选静默）单 PCAN/WebUI 测试：`stat=60 mode=listen`，只第一帧生效（无节点 ACK 预期现象，不是静默接收代码坏）；宏 1 + 第二 ACK 节点未测，这是交付默认改为 0（Normal+ACK）的原因。**12-29 客户抓包分析仅为总线数据（未覆盖 B5>0 的声控场景），不证明灯盒执行，也不作为新构建验收。** 当前源码默认 `USER_CAN_SILENT_MODE=0`；**2026-12-29 17:27 已按默认 0 重建，当前 `cpu/bd19/tools/` 即 17:27 构建**（`app.bin` 123,952B、`sdk.elf` 1,958,616B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B，构建字符串含 `Dec 29 2026 17:27:14`；`app.bin` 含 `NORMAL-ACK`，辅助）；**17:27 新构建尚待用户烧录/上板/实测确认**。**板级 `TCFG_UART0_ENABLE` 已关闭，当前默认不输出串口日志**（看不到 `[can] init`/`stat=...`/`[cfg]` 等）；源码默认值/二进制字符串仅作辅助，以总线行为或临时开启日志后的输出为准。16:25 构建与 14:50/15:06 构建仅历史。⏳ 未测：**12-29 新 Mode 5**（B5 亮度曲线与低端输出、保持段是否计入换色时间、颜色保持时长（`USER_LIGHT_SOUND_COLOR_HOLD_MS`，需求约 10 秒）的观感、无数据保持/淡出/超时、B4 不参与）、17:27 新构建烧录/上板/实测确认、宏 1 + 第二 ACK 节点、升级中断电/异常断开/重试/USB 恢复、旧 32B 戳/旧记录保留 VM、写失败重试、长名字 `(BLE)`、其它产品默认项。

---

## 1. 一眼看懂

```text
车机 / CAN 主节点
   │  29 位扩展数据帧，ID = CAN_LIGHT_RX_ID（0x18FF3728），DLC 严格 8
   ▼
SIT2515（RX0 / RX1；**交付默认 Normal+ACK：保留链路层 ACK，仍不发应用帧/反馈；可选 完全静默（宏 1）：不 ACK/错误帧**）
   │  每个 USER_TICK_MS 轮询 sit2515_poll() → poll_can_frames()
   ▼
can_protocol_parse()（长度必须 == 8）→ light_ctrl_apply()：真值表、字段与模式判定 → light_state
   ▼
light_ctrl_tick()
   ├─ 自检中 → selftest_tick()：R→G→B 直出 PWM（每色 USER_LIGHT_SELFTEST_STEP_MS，满亮 USER_LED_BRIGHTNESS_FULL）
   ├─ Mode 5 → sound_tick()：sound_colors[] 高对比色序按累计有效出声时间换色 + B5 固定对比曲线亮度 + 无数据保持/淡出/超时（独立 PWM 路径）
   └─ Mode 1~3 → 同模式 RGB/B4 变化 segment_update()；模式切换/关灯重开/自检结束 segment_apply() → WS2812FX_service() → ws281x_show()（B3 亮度在输出层）
   ▼
R/G/B 三路模拟 PWM
```

- **方向**：只有车机 → 灯控盒。本节点不发送应用帧、不做上报；**交付默认 Normal+ACK（`USER_CAN_SILENT_MODE=0`；保留链路层 ACK，可能发错误帧，仍不发应用帧）**；**可选 完全静默（宏 1；不 ACK/错误帧）**。
- **帧属性**：29 位扩展数据帧、DLC=8、Intel 字节序（低字节低位为 bit0）、事件周期 50ms；只认 `0x18FF3728`。
- **DLC**：Data Length Code（数据长度码），CAN 帧中表示数据区字节数。客户约定 **DLC=8**；本机**严格 `len==8`**：`sit2515_poll()` 保留原始 DLC（0~15），`poll_can_frames()` 与 `can_protocol_parse()` 都拒绝不等于 8 的帧，0~7、9~15 都不再接受（不钳位）。
- **反馈**：原协议的灯→车机 `0x18FF2837` 反馈帧（200ms、灭灯后回传 3 帧）已由 261130 回复取消；不实现、不发送。
- **模式**：1=常亮、2=呼吸、3=渐变、4=流水（🚧 用户暂缓，整帧忽略）、5=声控/律动（✅ 已实现）；模式 0/6~15 为内部约定。
- **上电**：每次上电先自检 R→G→B（每色 `USER_LIGHT_SELFTEST_STEP_MS`，满亮 `USER_LED_BRIGHTNESS_FULL`），再切回当前状态；首次无有效记录 → 自检后白灯常亮；上次保存为关灯 → 自检后保持关灯；保存为 Mode 5 → 自检后因无数据黑灯（等有效帧，B5>0 才亮）。自检期间 CAN 照常收帧并更新状态，但只输出自检色、暂停存盘通知/写 flash；`mode5_age_ms` 照走，颜色计时暂停（`sound_tick()` 不执行）。上电自检/白灯/掉电记忆是用户新增要求，不是客户文档条款。
- **无效/未定义值**：Power=2/3、Mode=4 → 整帧忽略；其余未定义/Reserved 字段值 → 该字段不处理、保持原值（字段级，不是整帧忽略）。
- **CAN 模式**：**当前默认 0=Normal+ACK（保留 ACK，仍不发应用帧/反馈）**；**可选 1=完全静默（不 ACK/错误帧；仅客户明确要求完全静默时用；总线上需另有一个 ACK 节点）**。宏支持 `-DUSER_CAN_SILENT_MODE=0/1` 覆盖、`#error` 检查；串口日志当前关闭（`TCFG_UART0_ENABLE` 关闭）；开启时日志 0 为 `stat=00 mode=NORMAL-ACK cnf=00/90/02`，1 为 `stat=60 mode=listen cnf=00/90/02`。ACK 是链路层，不是应用帧/上报；单 PCAN 用当前默认 ACK 可直接控制。
- **终端电阻**：客户要求本节点不带 120Ω（终端在线束两端）；**当前样机/旧板 R5=120Ω 实贴，联调/交付前要拆掉或确认 DNP**，尚未解决（HW-001）。客户已改板，脚位和功能不变，软件按原脚位/功能，不做处理。

---

## 2. 物理层与驱动

| 项 | 口径 |
|---|---|
| 控制器 | SIT2515（寄存器兼容 MCP2515），外置 8 MHz 晶振；GPIO 软 SPI |
| 位速率 | 500 kbps；`sit2515_init()` 配 `CNF1=0x00` / `CNF2=0x90` / `CNF3=0x02` |
| 工作模式 | **交付默认 0=Normal+ACK**（`CANCTRL=0x00`，保留链路层 ACK，可能发错误帧，仍不发应用帧/反馈）；**可选 1=完全静默**（`CANCTRL=0x60`，不 ACK/错误帧；需另 ACK 节点）。`sit2515_init()` 写入后回读 `CANSTAT` 检查 OPMODE。 |
| 启动日志 | **当前板级 `TCFG_UART0_ENABLE` 关闭，默认不输出串口日志**；临时开启后按宏打印：默认 `[can] init stat=00 mode=NORMAL-ACK cnf=00/90/02`，可选静默 `[can] init stat=60 mode=listen cnf=00/90/02` |
| 引脚 | CS=PA7、SCK=PB6、MOSI=PB7、MISO=PB5（`USER_CAN_PIN_*`）；无 INT 连线 |
| 终端电阻 | **本节点不带 120Ω，终端电阻在线束两端**；当前样机/旧板 R5=120Ω 实贴 → 后续测试/交付前拆掉 R5 或确认 DNP；拆后若台架仅短线 + PCAN，在线束/适配器端补 120Ω，不要靠板载。**HW-001 待硬件处理，未解决。** |
| DLC | 协议要求 **严格 DLC=8**，已实现：`sit2515_poll()` 保留原始 DLC（0~15）；`poll_can_frames()` 对 `len != 8` 丢弃；`can_protocol_parse()` 对长度 `!= 8` 返回 0 |
| 时序 | 客户事件周期 50ms；本机每 `USER_TICK_MS` 轮询一次，`poll_can_frames()` 每拍最多处理固定批次数帧（避免持续帧流饿死灯效与存盘），其余帧留在 RX 缓冲等下一拍 |
| 接收 | 轮询 `CANINTF` 的 RX0IF/RX1IF；读对应 RX 缓冲后用 BIT MODIFY 只清本帧标志；RXM=11 接收全部有效帧，由软件按 ID/帧型/DLC 过滤 |
| 过滤 | 已实现：`ext==1 && rtr==0 && len==8 && id==CAN_LIGHT_RX_ID`；不满足的帧丢弃并继续处理后续帧；不启用硬件验收滤波 |
| 错误处理 | ⚠️ 未实现 EFLG/Bus-Off 检测与自动重初始化；无接收/错误计数、无运行期日志；异常后需重新上电/初始化 |
| 发送 | 无发送代码、无应用帧/上报；交付默认 Normal+ACK 仅参与链路层 ACK（可能发错误帧）；可选 完全静默 不 ACK/错误帧；原 `0x18FF2837` 反馈已取消 |
| CAN 模式宏 | 宏 `USER_CAN_SILENT_MODE`（`user_config.h`）：**默认 0=Normal+ACK（交付默认）**；**1=完全静默（仅客户明确要求）**。支持 `-DUSER_CAN_SILENT_MODE=0/1` 覆盖；取值不是 0/1 时 `#error`；串口日志当前关闭（`TCFG_UART0_ENABLE` 关闭），开启后启动日志打印模式。12-26 15:06 用户用宏 1 单 PCAN/WebUI 测试：只第一帧生效、后续周期/换帧不响应（无节点 ACK 预期现象，不是静默接收代码坏）；宏 1 + 第二 ACK 节点未测；这是交付默认改为 0（ACK）的原因。当前源码默认已改 0，2026-12-29 17:27 已重建，待用户烧录/实测确认。 |

> **构建状态（关键）**：当前源码默认 `USER_CAN_SILENT_MODE=0`（Normal+ACK）；**2026-12-29 17:27 已按默认 0 重建，当前 `cpu/bd19/tools/` 即 17:27 构建**：`app.bin` 123,952B、`sdk.elf` 1,958,616B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B，构建字符串含 `Dec 29 2026 17:27:14`；`app.bin` 含 `NORMAL-ACK`（辅助；正式以源码默认值与总线行为为准，当前串口日志关闭）；**17:27 新构建含 12-29 Mode 5 改版与 UART0 调试输出关闭，尚未见用户烧录/上板/实测确认**。16:25 构建（旧 Mode 5）与 14:50/15:06 构建仅历史；09:28 临时副本仅历史。当前默认色白灯（测试期间曾临时改红，随后恢复白）；旧 12-25 前产物无完整蓝牙名/升级戳逻辑，不能用于验证。测试盒升级/蓝牙名见 [程序框架.md](程序框架.md) 与 [调试手册.md](调试手册.md)；协议/帧格式/位域与 Mode 1~4 语义不变，Mode 5 按当前代码更新。

---

## 3. 帧格式（8 字节）

CAN 数据区固定 8 字节（B1~B8，1 基编号；`payload[0..7]`），Intel 位序：

| 字节 | 位 | 字段 | 客户定义 | 本机口径 / 状态 |
|---|---|---|---|---|
| B1 | `[1:0]` | Power | `0`=OFF；`1`=POWER ON；`2/3` 未定义 | ✅ `0`→关灯；`1`→按 Request/Area 处理；`2/3` 未定义 → **整帧忽略、不改变任何状态**（`light_ctrl_apply()` 最前返回） |
| B1 | `[3:2]` | Request | `0`=OFF；`1`=ON；`2`=No Command；`3`=Not Used | ✅ **仅 `Power==1` 时有效**：`1`→请求开（保持位=1）；`0`→请求关（保持位=0，显式关灯优先）；`2`→No Command，保持上次请求；`3`→Not Used/未定义，字段不处理（保持上次请求）。上电默认保持位=1（首帧 Power=1、Request=2、Area=1 会亮，已确认） |
| B1 | `[5:4]` | Area | `0`=No Command；`1`=ALL area Control；`2`=ALL area OFF；`3`=Reserved | ✅ `1`→全部打开（优先，不看 body）；`2`→全部关闭（不看 body）；`0`→No Command：按客户“其余响应车身”→看 body 位；`3`→Reserved：Area 字段不处理、不回退 body，其他已定义字段照常，灯态保持 |
| B1 | `6` | 车身（body） | `1`=车身氛围灯命令有效；`0`=命令无效 | ✅ 仅在 `Area=0` 时参与：`1`→允许亮；`0`→**保持当前灯态（不关灯）**（已确认，`命令无效` ≠ OFF）；`Area=1/2/3` 不参与 |
| B1 | `7` | 底盘（chassis） | `1`=底盘氛围灯命令有效 | ✅ **全设备、所有模式忽略**；`USER_LAMP_ROLE`/`CHASSIS` 分支已删除；`can_protocol_parse()` 仍解析该位到 `can_light_cmd_t.chassis`，但 `light_ctrl_apply()` 不使用 |
| B2 | 全部 | 保留 | 未使用 | 忽略 |
| B3 | `[3:0]` | Level（亮度档） | `0`=No Command（原表）；`1~5` 档；`6~15` Reserved | ✅ `0`=最小维持（不灭灯）；`1~5` 有效；`6~15` 未定义 → 字段不处理（保持原档）；**Mode 5 不参与**；Mode 4 整帧忽略 |
| B3 | `[7:4]` | Mode（模式） | `0`=No Command；`1` 常亮；`2` 呼吸；`3` 渐变；`4` 流水；`5` 音乐律动；`6~15` Reserved | ✅ 1~3；✅ 5 声控/律动；🚧 4 流水用户暂缓（整帧忽略，客户 C6/C7.3 有要求，属范围差距）；❓ 0 保持模式、其他字段照常；6~15 字段不处理、其他字段照常（内部约定）。当前已是 Mode 5 且 `Power=1` 时，Mode=0 的帧仍是有效声控数据帧（B5 生效，B4 不参与） |
| B4 | `[7:0]` | Speed（速度/音频频率） | `0~100`，100 最快，0 最慢有效；客户原表注：音频 20Hz~20kHz 平均分 100 份 | ✅ **非声控=动画速度**：Mode 1 可写值但显示无效果；Mode 2/3 调动画速度（同模式改 B4 原地生效，不复位相位）；Mode 4 整帧忽略。**Mode 5 不使用 B4**：不决定拍速、换色或亮度；`<=100` 仍写入 `light_state.speed`（RAM-only，不影响声控输出）。`>100` 未定义 → 字段不处理（保持原值，不钳位）。**B4 不存盘，RAM-only**；非声控恢复且未收到新 B4 时用默认速度 `USER_LIGHT_DEFAULT_SPEED` |
| B5 | `[7:0]` | Music（音乐音量） | `0~255`，0xFF 最大 | ✅ **仅声控生效**：Mode 5 的亮度输入；**B5=0 → `sound_tick()` 直接输出全灭、不退出 Mode 5**；B5>0 → 按固定单调对比曲线映射亮度（`USER_LIGHT_SOUND_CURVE_BIAS`/`USER_LIGHT_SOUND_CURVE_DIV`，无时间项、不再逐拍衰减）；**非声控模式忽略 B5，不调亮度**（亮度用 B3）；Mode 6~15 的 B5 永不生效；当前是 Mode 5 且 `Power=1` 时的 Mode=0 帧也算有效声控帧。**B5 不存盘，RAM-only**；上电后为空/0 → 灭灯 |
| B6 | `[7:0]` | R | `0~255` | 客户口径：Mode 1~4 取帧值；Mode 5 自主。本机：Mode 1~3 取帧值；Mode 4 整帧忽略；Mode 5 输出用内部色序，帧 RGB 仍写入 `light_state.rgb` 但不参与输出 |
| B7 | `[7:0]` | G | `0~255` | 同上 |
| B8 | `[7:0]` | B | `0~255` | 同上 |

### 模式 1~5 效果口径

| 模式 | RGB | 亮度/速度 |
|---|---|---|
| 1 常亮 | 取协议 RGB，不做颜色循环 | B3 亮度；B4 可写值但静态无显示影响 |
| 2 呼吸 | 取当前协议 RGB，不做颜色循环 | B3 亮度、B4 呼吸速度；同模式改 RGB/B4 经 `segment_update()` 保留相位 |
| 3 渐变 | 取当前协议 RGB；颜色池由 `segment_configure()` 的 `colors[]` 决定（`colors[0]` 当前 RGB，其余内部固定色），按相位现算两端混合并循环 | B3 亮度、B4 渐变速度；同模式改 RGB/B4 经 `segment_update()` 保留相位 |
| 4 流水 | 取协议 RGB、不循环 | 🚧 用户暂缓（客户 C6/C7.3 有要求，属范围差距）；**整帧忽略** |
| 5 声控/律动 | **RGB 自主**（`sound_colors[]` 高对比色序，按累计有效出声时间换色） | **B5 亮度（固定单调对比曲线）**；B4 不参与；B3 不参与；无数据保持 `USER_LIGHT_SOUND_HOLD_MS` → 淡出 `USER_LIGHT_SOUND_FADE_MS` → `USER_LIGHT_SOUND_TIMEOUT_MS` 输出黑灯 |

> **同模式改色/调速不复位（A1，12-25 11:41）**：Mode 1~3 同模式内改 RGB、Mode 2/3 改 B4 → `segment_update()` 原地更新：只更新 `colors[]`/段速度；**仅 Mode 1 静态额外 `WS2812FX_trigger()` 立即重画，Mode 2/3 不 trigger，由下一次自然到期 `WS2812FX_service()` 消费**（改色下一自然拍进入新色池；端点拍当前色权重为 0，随后逐步显现；不额外推进相位、不覆盖 B4 节拍）。保留呼吸/渐变相位；**只有模式切换、关灯再开、自检结束**才 `segment_apply()` 完整重配并从起点开始。Mode 1 的 B4 仍无视觉影响；亮度变化只改输出层（不重配段）。改色瞬间可能有轻微跳色（见 [排查与已知坑.md](排查与已知坑.md)）。

---

## 4. 指令处理与真值表

> 灯态用锁存的 `on` 与 `allow_latched`（不是每帧局部变量）：`allow_latched` 上电初值=1；`on` 初值按恢复态/默认态（首次白灯=1）；`request_hold` 上电默认 1、不存盘。**显式关灯（Power=0 / Request=0）优先于 body=0 / Area=3 的保持。**

### 4.1 处理顺序

`light_ctrl_apply()` 按以下顺序处理一条命令（`light_ctrl_apply()` 只改状态、不出光、不写 flash）：

1. **整帧过滤**：`Power > 1`（即 2/3）或 `Mode == 4` → **整帧忽略**，不更新任何字段、不改变当前灯态（含 Power/Request/Area）。
2. **Request（仅 `Power==1`）**：`1` → `request_hold=1`；`0` → `request_hold=0`；`2/3` → 保持 `request_hold`。`Power==0` 时不更新保持位。
3. **Mode**：`1/2/3/5` → 切换到该模式（进入 Mode 5 时清空 `mode5_data_seen`/`mode5_age_ms`/`mode5_color_elapsed_ms`/`mode5_color_index`；离开 Mode 5 时清 `mode5_data_seen`/`mode5_age_ms`）；`0` 或 `6~15` → 保持当前模式（其他已定义字段照常）；`4` 已在最前整帧忽略。
4. **Level / Speed / RGB**：Level `0~5` 写入；`6~15` 保持原值。Speed `0~100` 写入；`>100` 保持原值。RGB 总是写入 `light_state.rgb`（Mode 5 不用于输出）。
5. **声控有效帧判定**（仅 `Power==1`）：通过整帧过滤后，当前模式已是 Mode 5 且（`Mode==5`，或 `Mode==0` 且本帧之前就是 Mode 5）→ 更新 `music`、`mode5_data_seen=1`、`mode5_age_ms=0`；**B5=0 的帧也算有效帧**（刷新超时，但输出全灭、颜色计时暂停）。有效帧只刷新亮度/超时，不清 `mode5_color_index`/`mode5_color_elapsed_ms`（仅进入 Mode 5/初始化清零）。
6. **`Power==0`**：`on=0` 并返回；本帧不参与 Area/body 计算，Request 不更新，B5 不更新（有效声控帧要求 `Power==1`）。**注意**：Mode/Level/Speed/RGB 已在前面的步骤更新，所以 `Power=0` 帧若带非 0 的 Mode/Level/RGB，会先写入状态再关灯；下次点亮会沿用这些字段。
7. **`Power==1` 的 Area/body 与灯态**：
   - `Area=1` → `allow_latched=1`（不看 body）；
   - `Area=2` → `allow_latched=0`（不看 body）；
   - `Area=0` → `body=1` → `allow_latched=1`；`body=0` → **不改变 `allow_latched`/`on`（保持上一灯态）**；
   - `Area=3` → Reserved：**不改变 `allow_latched`/`on`（保持上一灯态），不回退 body**；
   - `Request==0` → `on=0`（显式关灯，即使 Area=1）；
   - 否则若 Area/body 是保持状态（`Area=0 && body=0` 或 `Area=3`）→ `on` 不变；
   - 否则 `on = request_hold && allow_latched`。

> 说明：`allow_latched` 在 `Request==0` 的帧里仍按 Area/body 规则更新（例如 Area=1 会置 1、Area=2 置 0），但 `on` 被显式关灯覆盖为 0；之后 `Request=1` 或 `2` 能否重新点亮取决于当时的 `request_hold` 与 `allow_latched`。

### 4.2 真值表（`Power==1` 且通过整帧过滤）

| Request | Area | body | 结果（`on` 为锁存值） |
|---|---|---|---|
| 0 | 任意 | 任意 | 显式关灯：`on=0`，`request_hold=0`；`allow_latched` 仍按 Area/body 更新（Area=1/body=1 → 1，Area=2 → 0，body=0/Area=3 不变） |
| 1 | 1 | 任意 | `request_hold=1`；`allow_latched=1`；`on=1` |
| 1 | 2 | 任意 | `request_hold=1`；`allow_latched=0`；`on=0` |
| 1 | 0 | 1 | `request_hold=1`；`allow_latched=1`；`on=1` |
| 1 | 0 | 0 | `request_hold=1`；保持 `on`/`allow_latched` 不变（body=0 命令无效，不关灯） |
| 1 | 3 | 任意 | `request_hold=1`；保持 `on`/`allow_latched` 不变（Area Reserved 不回退 body） |
| 2/3 | 1 | 任意 | `request_hold` 保持；`allow_latched=1`；`on=request_hold` |
| 2/3 | 2 | 任意 | `request_hold` 保持；`allow_latched=0`；`on=0` |
| 2/3 | 0 | 1 | `request_hold` 保持；`allow_latched=1`；`on=request_hold` |
| 2/3 | 0 | 0 | `request_hold` 保持；保持 `on`/`allow_latched` 不变 |
| 2/3 | 3 | 任意 | `request_hold` 保持；保持 `on`/`allow_latched` 不变 |

> `Power=0` → 关灯；`Power=2/3` → 整帧忽略。`Power=0` 时 Request 不更新保持位。上电默认 `request_hold=1`，首帧 `Power=1、Request=2、Area=1` 会开（已确认）。`on` 用锁存状态，`Power=0`/`Request=0` 显式关灯优先。
>
> `Power=0` 关灯后，若再来 `Power=1、Request=2、Area=0、body=0`，因为 body=0 走“保持”，`on` 仍为 0（不会因旧 `request_hold/allow_latched` 自动亮）；要亮请给 `Area=1` 或 `body=1`，且需 `request_hold=1`（若之前被 `Request=0` 置 0，要先给 `Request=1`）。
>
> `Request=0` 后再来 `Request=2/3`：`request_hold` 仍为 0，`Area=1/body=1` 也只会得到 `on=0`；需要 `Request=1`（或 `Power=1` 且 `Request=1`）才能重新请求开。

### 4.3 边界与内部约定

| 情况 | 口径 / 状态 |
|---|---|
| Power `2/3` | ✅ **整帧忽略，不改变状态**，等下一有效帧 |
| Mode `4` | 🚧 用户此前决定：**整帧忽略、保持当前状态（含 Power/Request/Area）**；客户 C6/C7.3 有要求，属范围差距；不展开实现 |
| Request `2/3` | `2`=No Command 保持；`3`=Not Used/未定义也保持；仅 `Power==1` 有效；上电默认保持位=1（❓ 内部约定） |
| `Power=0` 时的 Request / Area / body / B5 | 不参与：Request 不更新保持位，Area/body 不计算，B5 不更新；但同帧 Mode（1~3/5）、Level、Speed、RGB 会先更新 |
| Area `0` | 看 body 位；body=1 开；body=0 不改变 `allow_latched`/`on`，保持上一灯态（命令无效 ≠ 关灯） |
| Area `3` | Reserved；仅忽略 Area，不回退 body，不改变 `allow_latched`/`on`，保持上一灯态；其他字段照常 |
| body `0` | 仅在 Area=0 时生效；命令无效 → 不改变 `allow_latched`/`on`，保持上一灯态；不是“关灯”命令 |
| Level `6~15` | 未定义 → 字段不处理（保持原档，不是 0 档） |
| Speed `>100` | 未定义 → 字段不处理（保持原速，不钳位）；`0` 合法且最慢 |
| Mode `6~15` | 未定义 → 不处理模式字段；同帧其他已定义字段仍生效（内部约定）；此帧的 B5 不生效 |
| Mode `0` | No Command → 保持当前模式；同帧其他字段仍生效；当前为 Mode 5 且 `Power=1` 时，本帧是有效声控帧（B5 生效，B5=0 也刷新超时）；当前不是 Mode 5 时 B5 忽略 |
| Mode `5` | ✅ 已实现（12-29 改版）；B4、B3、RGB 不参与输出；B5 控亮度；颜色按累计有效出声时间切换；见 [用户功能与灯效.md](用户功能与灯效.md) 的 Mode 5 说明与 `light_ctrl.c` 的 `sound_tick()` |
| DLC != 8 | ✅ 丢弃（0~7、9~15 全部；不截断、不钳位）；`sit2515_poll()` 保留原始 DLC |
| 标准帧 / 远程帧 / 其它 ID | ✅ 丢弃；只接受 `ext=1`、`rtr=0`、`id=0x18FF3728`、`len=8` |
| 重复同一帧 | Mode 1~3：有效状态不变 → 不重启动画；`light_ctrl_tick()` 用 `seg_mode`/`seg_signature`/`seg_speed` 判断是否需要更新。Mode 5：连续同值帧只刷新 `mode5_data_seen`/`mode5_age_ms`，不重置颜色计时/颜色索引 |
| 同模式改 RGB / Mode 2/3 改 B4 | ✅ `segment_update()` 只更新 `colors[]`/段速度；Mode 1 静态额外 `WS2812FX_trigger()` 立即重画，Mode 2/3 不 trigger、下一自然拍生效；保留呼吸/渐变相位，不额外推进相位/不覆盖 B4 节拍；改色可能轻微跳色；Mode 1 的 B4 不参与 `seg_speed` 比较 |
| 模式切换 / 关灯再开 / 自检结束 | ✅ `segment_apply()`（`segment_configure()` + `WS2812FX_resetSegmentRuntime(0)`）完整重配并从动画起点开始 |
| 掉线/超时 | Mode 1~3：保持最后状态，不自动灭灯；**Mode 5：最后有效帧后 `USER_LIGHT_SOUND_HOLD_MS` 内保持最后亮度，随后 `USER_LIGHT_SOUND_FADE_MS` 线性淡出，到 `USER_LIGHT_SOUND_TIMEOUT_MS` 输出 0**；超时只门控输出，不退出 Mode 5、不改 `on`/`mode`、不写盘；新有效帧到达后恢复。B4/B5 RAM-only，上电无数据时灭灯 |
| 首次上电 | 自检后无记录 → 白灯常亮；之后除非收到有效指令，否则保持当前模式/状态；无效帧不改状态 |
| 旧 v1 存盘记录 | 校验失败 → 按无记录处理：自检后白灯；详见 [存盘与上下电行为.md](存盘与上下电行为.md) |

---

## 5. 声控/律动模式（Mode 5）

> 状态：✅ 代码已实现（12-29 改版：B5 亮度曲线、按累计有效出声时间换色、无数据保持/淡出/超时；B4 不再参与）；⚠️ **12-29 改版尚未见上板/实测确认**；12-25 用户总体反馈针对旧 Mode 5（每拍换色/拍内衰减，且未逐项/未确认版本），不能作为新语义验收。实现入口：`light_ctrl.c` 的 `sound_tick()`、`light_ctrl_apply()`；参数宏见 `user_config.h` 的 `USER_LIGHT_SOUND_*`。

### 5.1 输入与有效数据帧

| 字段 | 作用 |
|---|---|
| Power / Request / Area / Mode | **全局控制，仍响应**（开关、区域、进入/退出 Mode 5）；Mode=5 进入；Mode=0 保持；Mode=1~3 退出；Mode=4 整帧忽略；Power=2/3 整帧忽略 |
| **B4** | **Mode 5 不使用**：不决定拍速/换色/亮度；`0~100` 仍按字段规则写入 `light_state.speed`（RAM-only，不存盘；`>100` 忽略保持原值）。B4 仍用于 Mode 2/3 动画速度；Mode 1 无视觉影响；Mode 4 整帧忽略 |
| **B5** | **Mode 5 亮度输入**：0~255；**B5=0 → `sound_tick()` 直接输出全灭，不退出 Mode 5**；B5>0 → 按固定单调对比曲线映射亮度（`USER_LIGHT_SOUND_CURVE_BIAS`/`USER_LIGHT_SOUND_CURVE_DIV`），不再随时间衰减；不存盘 |
| B3 Level | **不参与**（仅 Mode 1~4 使用；C3 的“以上模式”不含声控模式） |
| B6~B8 RGB | **不参与输出**；颜色由设备内部色序自主切换；帧 RGB 仍写入状态但不用于声控输出 |
| B1.7 底盘 | 全模式忽略（同全局口径） |

**有效声控数据帧**（同时满足）：通过 ID/帧型/DLC 过滤、`Power==1`，且：

- `Mode==5`（进入或保持 Mode 5）；或
- **当前已经是 Mode 5** 且本帧 `Mode==0`（保持模式下的声控数据帧）。

`Mode==0` 且当前不是 Mode 5 → 不会进入 Mode 5，B5 被忽略（B4 仍按非声控速度写入）。`Power==0`、`Power=2/3`、`Mode=4` 都不是有效声控数据帧，不刷新 B4/B5/超时；当前已是 Mode 5 但 `Mode=6~15` 的帧也不是有效声控帧（B5 不生效）。B5=0 的帧**算**有效数据帧：刷新超时计时，但输出全黑、颜色计时暂停。是否真正出光还受 `on`（真值表）门控：Area=2 或 Request=0 把 `on` 置 0 时，即使数据有效也黑。

### 5.2 灯效、颜色与恢复

- **颜色自主、按累计有效出声时间换色**：`sound_colors[]` 定义多色高对比色序（相邻颜色肉眼明显区分、整色硬切，不做近似色连续渐变）；颜色数/色值见 `light_ctrl.c` 的 `sound_colors[]`。进入 Mode 5 时 `mode5_color_index=0`、`mode5_color_elapsed_ms=0`，从 `sound_colors[0]` 开始；**不再每拍换色**。`sound_tick()` 在有效出声段每拍把 `mode5_color_elapsed_ms` 累加 `USER_TICK_MS`，累计达到 `USER_LIGHT_SOUND_COLOR_HOLD_MS` 时切换到下一色（扣除阈值、保留余量）并循环；未到阈值保持当前色。
- **颜色计时何时走/停**：仅在 `on=1`、`mode5_data_seen=1`、`mode5_age_ms <= USER_LIGHT_SOUND_HOLD_MS` 且 `B5>0`、自检已结束（`sound_tick()` 被调用）时累计。**最后一次有效帧后仍在 `USER_LIGHT_SOUND_HOLD_MS` 的保持段内时，颜色计时仍继续累计**（代码现状，属新体验，待实机确认）；进入淡出段（`mode5_age_ms > USER_LIGHT_SOUND_HOLD_MS`）后暂停；`B5=0`、`on=0`、自检期间（`sound_tick()` 不执行）也暂停。暂停期间颜色不变，恢复有效出声后从已累计值继续（不清零）；只有进入 Mode 5/初始化才清零计数与颜色索引。
- **B5 亮度**：`sound_tick()` 先门控：`!on`、`!mode5_data_seen`、`mode5_age_ms >= USER_LIGHT_SOUND_TIMEOUT_MS` 或 `music==0` → 输出 0。门控通过后按固定单调对比曲线映射 `music`（`USER_LIGHT_SOUND_CURVE_BIAS`/`USER_LIGHT_SOUND_CURVE_DIV` 的二次项，无时间项）得到亮度系数；**不再逐拍衰减**；不经过 B3 亮度映射，`rgb_pwm_set_rgb_scale(color, scale)` 直接接收该系数。曲线低端可能接近/等于 0（B5=0 另有前置门控）；颜色计时按 B5>0 判定，低端即使映射为 0 仍累计。观感待实机确认。
- **无数据保持、淡出与超时**：`mode5_age_ms` 在 `light_ctrl_tick()` 每拍累加（当前模式为 Mode 5 时，**包括自检期间**），到 `USER_LIGHT_SOUND_TIMEOUT_MS` 后饱和；收到有效声控帧时清零。`mode5_age_ms <= USER_LIGHT_SOUND_HOLD_MS` → 保持最后亮度（按最后 B5 曲线值）；`mode5_age_ms > USER_LIGHT_SOUND_HOLD_MS` → 按剩余窗口线性淡出（`scale * (TIMEOUT - age) / FADE_MS`）；`>= USER_LIGHT_SOUND_TIMEOUT_MS` → 输出 0。超时只门控输出：**不改 `on`/`mode`、不触发存盘、不退出 Mode 5**；收到新的有效帧后恢复。B5=0 帧刷新超时但输出仍黑、颜色计时暂停。
- **独立 PWM 路径**：Mode 5 不走 `segment_apply()`/`WS2812FX_service()/ws281x_show()`；`sound_tick()` 每拍直接调用 `rgb_pwm_set_rgb_scale()`，并清 `seg_valid/seg_scale_valid`。它不改 `light_state.on`/`mode`，不触发存盘；`light_ctrl_output_scale()` 在 Mode 5 返回 0（不会与 WS2812FX 输出层冲突）。B4/B5 变化不触发段重置；颜色切换只由 `sound_tick()` 内部计时决定。
- **掉电恢复**：Mode 5 的 `on`、`mode` 参与存盘（save v2）；**B4、B5 不存盘，只作运行期参数（RAM-only）**；`mode5_data_seen`/`mode5_age_ms`/`mode5_color_elapsed_ms`/`mode5_color_index` 也不存盘。上电恢复 Mode 5 后 `record_to_state()` 显式给 `speed=USER_LIGHT_DEFAULT_SPEED`、`music=0`，`light_ctrl_init()` 清声控数据标志/计时/颜色索引；自检后因无数据黑灯，直到上位机发来有效帧（B5>0）。历史存盘/旧记录中的 B4/B5 不参与恢复；旧 v1 记录整体判无效回白灯。
- **4 座灯并联、1 个逻辑像素**：整灯同色同亮度，不做逐灯流水。
- **无本地 MIC**：Mode 5 仅由 CAN 的 B5 等数据驱动（B4 不参与），不做本地拾音/音频分析。
- **Mode 4（流水）** 仍 🚧 用户暂缓；整帧忽略，不在本轮实现。

---

## 6. 上电自检与默认状态

> 重要：**上电自检、首次上电白灯、掉电记忆/Mode 5 无数据黑灯是用户新增要求/内部口径，不是客户三份文档的要求**（客户原协议/回复/规格书均无“上电自检”条款）。

- **每次上电都自检**（不是只在首次或软开机）：R → G → B 纯色，顺序固定；每色 `USER_LIGHT_SELFTEST_STEP_MS`，自检窗口 = 3 × 该宏（按 `USER_TICK_MS` 节拍；不要求严格到毫秒）。
- **自检亮度满亮**：`selftest_tick()` 直接调用 `rgb_pwm_set_rgb_scale(..., USER_LED_BRIGHTNESS_FULL)`，**绕过 `on` 与 B3 亮度映射**，不使用 `light_ctrl_output_scale()`；不修改原亮度映射。
- **独立输出、不与正常路径同拍**：`light_ctrl_init()` 在首次 tick 前就置 `selftest_active=1`，避免白灯先闪一帧；`light_ctrl_tick()` 检测到自检后调用 `selftest_tick()` 并 **return**，不调用 `WS2812FX_service()/ws281x_show()`，也不走 `sound_tick()`。自检结束时清 `seg_valid`/`seg_scale_valid`，下一拍按当前状态重新配段/出光。
- **自检期间 CAN 照常**：`user_main.c` 的 `run_app_tick()` 仍先 `poll_can_frames()` + `light_ctrl_apply()` 更新状态（可切模式/改亮度/改 RGB/写 B4/B5），但输出保持 R/G/B 自检色；`light_ctrl_selftest_active()` 为真时**跳过 `save_flash_notify()`/`save_flash_tick()`**，自检期间不写 flash（OTA 复位后的无效记录在自检前已处理）。自检结束后按最新状态输出并恢复存盘通知。
- **Mode 5 计时在自检期间照走**：`mode5_age_ms` 的累加在自检判断之前；自检期间没有有效数据则结束后可能已超时黑灯，自检期间有数据则按最近数据计时。颜色计时在自检期间暂停（`sound_tick()` 不执行）；进入 Mode 5 时的颜色索引/计时清零不受自检影响。
- **自检结束后**：
  - 无有效记录（首次/全擦/旧 v1/CRC 失败）→ 白灯常亮满档（`light_ctrl_default_state()`：白灯、Mode 1、默认亮度百分比、`USER_LIGHT_DEFAULT_SPEED`、`music=0`）；
  - 有有效记录 → 恢复上次 `on/mode/level/RGB`（含上次关灯、Mode 5）；**上次保存为关灯 → 自检后仍关灯**（自检仍然先跑）；保存为 Mode 5 → 自检后黑灯（无有效声控数据；B5=0 也黑），直到有效数据（B5>0）；
- 刚 OTA 成功 → `save_flash_invalidate()` 使记录无效 → 自检后回新构建默认色（当前白；测试期临时红→红）；**12-26 实测（测试期临时构建，宏 0 ACK）：同文件再次升级与不同构建升级均回新构建默认色（测试期红）并重置灯态；与完整蓝牙名/升级戳无关；之后不再打印 `[cfg]` 仍可重置；测试期间临时红构建验证新默认状态生效后恢复白，当前默认白**。默认固件含 BLE 测试盒通道，`CONFIG_APP_OTA_ENABLE=0` 只关 RCSP/JL-OTA。
- **亮度映射（正常灯效，Mode 1~3）**：`brightness_scale_from_level()` 把 B3 档 0~5 映射为亮度百分比，再经 `rgb_pwm_brightness_scale()` 得到输出系数；0 档走 `USER_LED_BRIGHTNESS_MIN`（最小维持），非 0 档线性到 `USER_LED_BRIGHTNESS_FULL`（上限 `USER_LED_BRIGHTNESS_MAX_PERCENT`）。自检直接使用 `USER_LED_BRIGHTNESS_FULL`，不改变该映射；Mode 5 的 B5 系数也不经过该映射。具体数值/曲线见函数与 `user_config.h` 宏。
- 具体上电现象与验收步骤见 [调试手册.md](调试手册.md)；存盘/恢复细节见 [存盘与上下电行为.md](存盘与上下电行为.md)。

---

## 7. 示例帧（ID `0x18FF3728`，扩展帧，DLC=8；构造测试帧，非厂家实测）

| 用途 | 数据（hex，B1→B8） | 解析 / 预期 |
|---|---|---|
| 常亮橙 3 档，Area=0 走 body=1 | `45 00 13 00 00 FF 80 00` | B1=0x45：Power1/Req1/Area0/body1；B3=0x13：Mode1/Level3；RGB=FF 80 00；允许亮 |
| 常亮绿 5 档，Area=1 | `15 00 15 00 00 00 FF 00` | B1=0x15：Power1/Req1/Area1；Mode1/Level5；RGB 绿；开、满档 |
| 常亮蓝 0 档（最小维持） | `15 00 10 00 00 00 00 FF` | Level=0 不是关灯，输出最小维持 |
| 呼吸 3 档，速度 100，B5=255（非声控忽略） | `D5 00 23 64 FF D0 50 20` | B1=0xD5：Power1/Req1/Area1（body/chassis 位不参与）；Mode2/Level3；B4=100；RGB D0 50 20 |
| 渐变 3 档，速度 50 | `15 00 33 32 00 00 80 FF` | Mode3/Level3；B4=50；RGB(0,128,255) |
| 律动（Mode 5），B4=50、B5=128 | `15 00 50 32 80 00 00 00` | Power1/Req1/Area1；Mode5；**B4=50 不参与**（仍写入 `speed`，RAM-only）；B5=128 按固定对比曲线输出亮度；Level/RGB 不参与；**持续发送才保持亮**；单帧后先保持 `USER_LIGHT_SOUND_HOLD_MS`、再淡出 `USER_LIGHT_SOUND_FADE_MS`，到 `USER_LIGHT_SOUND_TIMEOUT_MS` 黑；颜色按 `USER_LIGHT_SOUND_COLOR_HOLD_MS` 累计切换，不每拍换色 |
| 律动静音（Mode 5，B5=0） | `15 00 50 00 00 00 00 00` | Power1/Req1/Area1/Mode5/B5=0：**立即输出全灭、不退出 Mode 5**；仍是有效声控帧（刷新 `mode5_age_ms`）；颜色计时暂停；之后 B5>0 的有效帧恢复，颜色从暂停处继续 |
| 流水（Mode 4） | `15 00 43 00 00 FF 00 00` | 🚧 **整帧忽略、保持原状**（含 Power/Request/Area）；客户有要求，属范围差距 |
| 区域全关 | `25 00 00 00 00 00 00 00` | Area=2 → 关、allow=0；同帧 Level=0/B4=0/RGB=0 会写入状态；重开请发完整帧 |
| 电源关 | `00 00 00 00 00 00 00 00` | Power=0 → 关；Request 不参与；同帧 Level=0/B4=0/RGB=0 会写入状态 |
| 显式 Request=0 关灯（Area=1） | `11 00 15 00 00 00 FF 00` | Power1/Req0/Area1：`on=0`，`request_hold=0`；即使 Area=1 也关 |
| **Power=2（未定义）** | `16 00 15 00 00 00 FF 00` | Power=2 → **整帧忽略：不关灯、不改任何状态**（此前开就保持开） |
| body=0（Area=0） | `09 00 15 00 00 FF 00 00` | Power1/Req2/Area0/body0：**保持上一灯态**（不是关灯）；Mode/Level/RGB 等其他字段照常写入 |
| Area=3 Reserved | `35 00 15 00 00 00 FF 00` | Power1/Req1/Area3：仅忽略 Area、不回退 body、保持 `on`/`allow`；Mode/Level/RGB 等其他字段照常 |
| 首帧 Request=2 | `49 00 13 00 00 FF 80 00` | Power1/Req2/Area0/body1：上电默认保持位=1，会亮（已确认可不管） |
| Level>5、B4>100 字段忽略 | `15 00 16 65 00 00 FF 00` | Mode1/Level6（忽略，保持原档）/B4=101（忽略，保持原速）/RGB 绿；不是钳位成 5/100 |
| 非声控 B5 忽略 | `15 00 15 00 FF 00 FF 00` | Mode1/Level5/B4=0/B5=255；B5 不参与亮度，RGB 绿 |
| 当前 Mode 5 下的 Mode 0 数据帧 | `15 00 00 32 80 00 00 00` | Power1/Req1/Area1/Mode0/B4=50/B5=128：若当前是 Mode 5 → 有效声控帧，B5 生效（B4 不参与）；若当前是 Mode 1~3 → 保持原模式，B5 忽略、B4 更新速度 |

> **注意关灯帧的其它字段**：`00 00 00 00 00 00 00 00`、`25 00 00 00 00 00 00 00` 的 B3（Mode=0/Level=0）、B4=0、B6~B8=0 也会按字段规则更新（Mode=0 不改当前模式，Level 变 0 档、RGB 变黑、速度变 0）；之后只发 `Area=1` 而不带 Level/RGB 时，可能停在 0 档黑色。重开请发完整帧（如 `15 00 15 00 00 00 FF 00` 常亮绿 5 档）。
>
> 上表只做速查；完整测试顺序、PcanView 与 `can_light_webui` 工具用法见 [调试手册.md](调试手册.md)。

---

## 8. 接收路径与实现状态

### 8.1 接收路径

| 阶段 | 位置 | 说明 |
|---|---|---|
| 总线 | SIT2515 | RX0/RX1 有帧；`CANINTF` 轮询（无 INT 线） |
| 读帧 | `sit2515_poll()` | 读 13 字节；组 29 位 ID；解析 `ext`/`rtr`/原始 `len`（0~15）；data 固定拷 8 字节；读缓冲后用 BIT MODIFY 只清本帧标志；**不做 ID/帧型过滤** |
| 过滤 | `poll_can_frames()` | 丢弃 `ext!=1` / `rtr!=0` / `len!=8` / `id!=CAN_LIGHT_RX_ID` 的帧并继续下一帧；每拍最多处理固定批次数帧（循环上限） |
| 解析 | `can_protocol_parse()` | `length_bytes != 8` 返回 0；按位域拆到 `can_light_cmd_t`；只拆位域，不做合法性判定 |
| 应用 | `light_ctrl_apply()` | 整帧过滤（Power 2/3、Mode 4）→ Request/Mode/Level/Speed/RGB → 声控有效帧 → Power=0 → Area/body 真值表；只改状态、不出光、不写 flash |
| 周期服务 | `user_main.c` `run_app_tick()` | `poll_can_frames()` → `light_ctrl_tick()` → 非自检时 `save_flash_notify()` + `save_flash_tick()` |

### 8.2 实现状态（2026-12-29）

**已实现（2026-12-24 固件；12-25 11:41 动画相位修复；12-29 Mode 5 改版）**

- ✅ **Mode 5 声控/律动（12-29 改版）**：`sound_colors[]` 高对比色序、进入从 `sound_colors[0]` 开始、按 `mode5_color_elapsed_ms` 累计有效出声时间到 `USER_LIGHT_SOUND_COLOR_HOLD_MS` 换色（不再每拍换色；保持段仍累计，淡出/静音/关灯/自检/未见过有效数据时暂停）、B5 固定单调对比曲线亮度（不再逐拍衰减）、B5=0 立即全灭不退出、无数据保持 `USER_LIGHT_SOUND_HOLD_MS` → 淡出 `USER_LIGHT_SOUND_FADE_MS` → `USER_LIGHT_SOUND_TIMEOUT_MS` 输出 0、B4 不参与、B4/B5 RAM-only、Mode 5 掉电恢复后无数据黑灯；
- ✅ **上电自检**：每次上电 R→G→B，每色 `USER_LIGHT_SELFTEST_STEP_MS`、满亮 `USER_LED_BRIGHTNESS_FULL`、自检窗口为 3×该宏；自检期间 CAN 照常更新状态但不出光、暂停存盘通知；Mode 5 的 `mode5_age_ms` 照走、颜色计时暂停；结束清段缓存；
- ✅ **DLC 严格 8**：`sit2515` 保留原始 DLC，`poll_can_frames()`/`can_protocol_parse()` 都拒 `len!=8`；
- ✅ **新真值表**：Power=2/3 整帧忽略；Power==1 时 Request 有效（0/1/2/3）；Area/body 锁存（Area=1 全开、2 全关、0→body、3 保持；body=0 保持、不回退）；显式 Power=0/Request=0 优先；
- ✅ **字段级忽略**：Mode 0/6~15、Level 6~15、B4>100 保持原值（不钳位）；B5 仅声控生效（Mode 5 亮度）；B4 非声控=动画速度、Mode 5 不使用、默认 `USER_LIGHT_DEFAULT_SPEED`、>100 忽略；
- ✅ **底盘位**：全设备/全模式忽略，`USER_LAMP_ROLE`/`CHASSIS` 宏与分支已删除；
- ✅ **存盘 v2**：固定 18 字节（`sizeof(light_save_t)`，`#pragma pack(1)`；magic/version=2/len/flags/mode/level/rgb[3]/reserved[4]/crc16；去掉 speed/music）；mode 白名单 1/2/3/5；旧 v1 记录校验失败 → 回白灯；恢复 `speed=USER_LIGHT_DEFAULT_SPEED`、`music=0`；
- ✅ **`USER_CAN_SILENT_MODE`**：**当前默认 0=Normal+ACK**（保留链路层 ACK，仍无应用帧/反馈；开启日志时 `stat=00`、`mode=NORMAL-ACK`）；**可选 1=完全静默**（不 ACK/错误帧；开启日志时 `stat=60`、`mode=listen`；仅客户明确要求完全静默，需另 ACK 节点）；支持 `-D` 覆盖、`#error` 检查；12-26 15:06 宏 1 单 PCAN 只第一帧（无节点 ACK 预期现象）；宏 1 + 第二 ACK 节点未测；**板级 `TCFG_UART0_ENABLE` 已关闭，当前默认无串口日志**；当前源码默认 0，17:27 已按默认 0 重建，当前 `cpu/bd19/tools/` 是 17:27 构建，17:27 新包待用户烧录/实测确认；
- ✅ **动画相位修复（A1，12-25 11:41 构建）**：同模式改 RGB / Mode 2/3 改 B4 走 `segment_update()`：仅更新 `colors[]`/段速度，Mode 1 静态额外 `WS2812FX_trigger()` 立即重画，Mode 2/3 不 trigger、由下一次自然 service 消费；保留呼吸/渐变相位、不覆盖 B4 节拍；仅模式切换、关灯再开、自检结束用 `segment_apply()`（configure + `WS2812FX_resetSegmentRuntime(0)`）完整复位；`seg_mode` 跟踪已应用模式；`colorful_lights_gradual()` 改无静态颜色缓存的相位取色，色池为当前色与内部固定色交替（当前色位于每个过渡的一端；`color_count`/`colors[]` 见 `segment_configure()`），每段步数由 `COLORFUL_GRADUAL_STEPS_PER_TRANSITION` 控制，整轮步数=颜色数×该宏；改色瞬间可能轻微跳色；**用户 12-25 总体反馈基本可（未逐项/未确认版本），专项验收仍待确认**；
- 🚧 **Mode 4 流水**：按用户此前决定继续整帧忽略（客户 C6/C7.3 有要求，属范围差距；未展开）。

**仍未做 / 未验证 / 待确认**

- ⚠️ **逐项实机确认待补**：12-23 用户实机只覆盖**静默/新功能之前版本（Normal+ACK）**的模式 1~3、50ms 重复帧、掉电保存；12-25 用户 USB-CAN + 电脑反馈“除 Mode 4 外基本可以”，但未逐项列明、未确认版本/配置，且当时是旧 Mode 5（每拍换色/拍内衰减）；**12-29 Mode 5 改版与 17:27 新构建尚未见用户烧录/上板/实测确认；12-29 客户抓包分析仅为总线数据（未覆盖 B5>0 的声控场景），不证明灯盒执行、也不作为新构建验收**；新 Mode 5（B5 曲线/低端、保持段是否计入换色、`USER_LIGHT_SOUND_COLOR_HOLD_MS` 需求约 10 秒的换色观感、保持/淡出/超时）、自检、严格 DLC、新真值表、存盘 v2、可选静默/ACK、A1 的逐项结论仍待确认，不能把验收矩阵全部标通过。
- ⚠️ **默认即蓝牙测试盒固件（非协议改动）**：`ac632n_spp_and_le` 默认 SPP_AND_LE/BLE（`CONFIG_APP_SPP_LE=1`、`CONFIG_APP_IDLE=0`、`CONFIG_APP_MULTI=0`、BLE=1/EDR=0、`CONFIG_APP_OTA_ENABLE=0` 只关 RCSP/JL-OTA，测试盒走 `testbox_update.c` BLE 通道）、256K/VM 8K/单备份、`update.ufw` 366,752B；蓝牙名支持固件默认覆盖（产品身份=完整蓝牙名+schema+构建戳；`USER_CFG_SCHEMA_VER`/`USER_CFG_BUILD_STAMP`/`USER_CFG_BT_NAME` 首启写 VM+`bt_set_local_name`，同构建后续沿用 VM 名；换产品只改 `USER_CFG_BT_NAME` 重编；`cfg_tool.bin` 仅初始/旧值；广播追加 `(BLE)`，`update.ufw` 不含 cfg_tool/蓝牙名配置）；**12-26 实测（测试期临时构建，宏 0 ACK）：BLE 测试盒升级主链路通过、只改名称重编后名称旧→新、OTA 后回新构建默认色（测试期红）/灯态回默认（同文件与不同构建均验证）**；14:50 历史白/当前名包未作为最终包验证；当前 17:27 新构建（含 Mode 5 改版、UART0 日志关闭）已生成，待用户烧录/实测确认；板级串口日志当前关闭，`[cfg]` 等日志需临时开启 UART0 才能观察；⏳ 未测：宏 1 + 第二 ACK 节点、升级中断电/异常断开/重试与 USB 恢复、旧 32B 戳/旧记录保留 VM 升级专项、写失败重试、长名字 `(BLE)`、其它产品默认项；协议帧/位域/模式判定不变。
- ⚠️ **构建状态**：当前源码默认 `USER_CAN_SILENT_MODE=0`（Normal+ACK）；**2026-12-29 17:27 已按默认 0 重建，当前 `cpu/bd19/tools/` 即 17:27 构建**（`app.bin` 123,952B、`sdk.elf` 1,958,616B、`update.ufw` 366,752B、`jl_isd.fw` 366,560B；构建字符串含 `Dec 29 2026 17:27:14`；`app.bin` 含 `NORMAL-ACK`，辅助；串口日志当前关闭）；**17:27 新构建尚未见用户烧录/上板/实测确认**；16:25 构建（旧 Mode 5）与 14:50 宏 0 构建、15:06 宏 1 旧包仅历史。
- ⚠️ **HW-001**：当前样机/旧板 R5=120Ω 实贴；客户要求本节点不带 120Ω；待硬件拆/确认 DNP，未解决。
- ⚠️ **CAN 错误处理**：未做 EFLG/Bus-Off 检测与自动重初始化、无接收/错误计数、无硬件验收滤波；混合总线高负载可能丢目标帧，异常后需重新上电。
- ⚠️ **日志**：**板级 `TCFG_UART0_ENABLE` 已关闭，当前默认不输出串口日志**；即使临时开启，除初始化 `[can] init stat=... mode=... cnf=...` 外无接收/错误日志；排查靠逻辑分析仪/PCAN 侧、工具或实测现象。
- ⚠️ **OTA / 旧记录升级**：默认 `CONFIG_APP_OTA_ENABLE=0`（只关 RCSP/JL-OTA，不是测试盒通道）、默认 SPP_AND_LE/BLE 测试盒通道；**12-26 实测（测试期临时构建，宏 0 ACK）：OTA 后回新构建默认色（测试期红）/灯态回默认，同文件再次升级与不同构建均重置；与完整蓝牙名/升级戳记录无关；测试期间临时红构建验证新默认状态生效后恢复白，当前默认白**；14:50 历史白/当前名包未作为最终包验证；当前 17:27 新构建已生成，待用户烧录/实测确认；旧 v1 记录升级回默认色（当前白）、旧 32B 戳/旧记录保留 VM 升级专项未逐项确认（当前 `-format all` 下载会清 VM，默认不会留下旧记录）。
- ⚠️ **工具验证**：`can_light_webui` v1.2.0 的 Mock + 无头/自动测试通过；真实模式已打开 PCAN_USBBUS1 并成功发帧（曾见 0 ACK 错误、少量总线错误）；**交付默认 ACK（宏 0）可直接单 PCAN/WebUI 控制；可选静默宏 1 需另 ACK 节点**；15:06 宏 1 单 PCAN 只第一帧（无节点 ACK 预期现象）；但**未见目标灯板完成灯效/ACK/超时等逐项验收**；工具说明见 [调试手册.md](调试手册.md) 与 [README.md](README.md)。
- ❓ **内部约定**：Mode 0/6~15 的“字段级忽略/其他字段照常”、Request=3 按保持、Area=3 保持等为 2026-12-24 确认的内部口径；客户文档未逐条写明。Mode 4 用户已暂缓：整帧忽略、保持当前状态、不展开（范围差距）；颜色保持时长、亮度曲线、保持/淡出、色序手感可实机调（参数见 `user_config.h` 与 `light_ctrl.c`）；保持段是否计入换色时间、B5 低端输出属新体验待实机确认。

---

*核对日期：2026-12-29；协议字段与实现以 `can_protocol.c`、`can_protocol.h`、`sit2515.c`、`light_ctrl.c`、`light_ctrl.h`、`save_flash.c` 为准。本文“已实现”指当前工作区代码与配置，不代表已完成实机验证；当前源码默认 0（Normal+ACK），**2026-12-29 17:27 已按默认 0 重建**（当前 `cpu/bd19/tools/` 即 17:27 构建；`app.bin` 含 `NORMAL-ACK`，辅助；串口日志当前关闭）；**17:27 新构建（含 12-29 Mode 5 改版）尚未见用户烧录/上板/实测确认**；16:25、14:50/15:06 构建仅历史；12-26 实测对象为测试期临时构建（默认红+临时新名，宏 0 ACK，旧 Mode 5）；12-29 客户抓包分析仅为总线数据，不作为新构建验收；验证边界见 [调试手册.md](调试手册.md)。*
