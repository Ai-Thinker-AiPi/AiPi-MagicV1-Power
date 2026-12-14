# AiPi-MagicV1 · Power 板 GPIO 分配表

> 版本 v1.0 ｜ 2026-12-11
> 依据：立创EDA 专业版工程 `AiPi-MagicV1 / Power_Board` 图页 **Power / MAIN** 实时网表（`Protel2` 格式，79 个网络逐脚核对）
> MCU：**U8 = CH32V203G6U6**（WCH 沁恒，QFN-28 4×4 mm，青稞 V4B RISC-V，144 MHz，32 KB Flash / 10 KB SRAM，3.3 V）
> 说明：本表为**当前图面实际连接**，以网表为准；PDF/看图时的最终形态以图面为准。

---

## 一、引脚级分配（29 脚全列）

| 脚 | 引脚名（符号） | 网络名 | 方向 | 功能 | 外围 / 备注 |
|---|---|---|---|---|---|
| 1 | BOOT0/PB8 | `$1N146` | 输入 | 启动模式 | R18 10 kΩ 下拉到 GND → 从 Flash 启动 |
| 2 | OSC_IN/PD0 | `OSC_IN` | 时钟 | 8 MHz 晶振 | X1（8 MHz）+ C17 15 pF |
| 3 | OSC_OUT/PD1 | `OSC_OUT` | 时钟 | 8 MHz 晶振 | X1 + C16 15 pF |
| 4 | NRST | `NRST` | 复位 | 系统复位 | R21 10 kΩ 上拉 MCU_3V3 + C15 100 nF |
| 5 | VDDA | `$1N143` | 电源 | 模拟电源 | L1 磁珠 BLM15AX601SN1D ← MCU_3V3，C22 100 nF |
| 6 | PA0/WKUP/ADC0 | `CH1_ADC` | AIN | **CH1 电流采样** | R25 1 kΩ ← U23(INA180A3) OUT |
| 7 | PA1/ADC1 | `EXP_ADC` | AIN | **外部 ADC 采样** | R40 10 kΩ ← Q2(PMOS)，R41 10 kΩ ↓GND，由 PB0 使能 |
| 8 | PA2/ADC2 | `$1N370` | DO | **USART2_TX**（通讯串口 TX） | R43 100 Ω → `EXT_TXD` → U36-5 |
| 9 | PA3/ADC3 | `$1N371` | DI | **USART2_RX**（通讯串口 RX） | R44 100 Ω → `EXT_RXD` → U36-3 |
| 10 | PA4/ADC4 | `CH6_ADC` | AIN | **CH6 电流采样** | R35 1 kΩ ← U28(INA180A3) OUT |
| 11 | PA5/ADC5 | `CH5_ADC` | AIN | **CH5 电流采样** | R33 1 kΩ ← U27 OUT |
| 12 | PA6/ADC6 | `CH4_ADC` | AIN | **CH4 电流采样** | R31 1 kΩ ← U26 OUT |
| 13 | PA7/ADC7 | `CH3_ADC` | AIN | **CH3 电流采样** | R29 1 kΩ ← U25 OUT |
| 14 | PB0/ADC8 | `EXP_ADC_EN` | DO | **外部 ADC 使能（高有效）** | R39 1 kΩ → Q3(SS8050 NPN) 基极；R42 10 kΩ ↓GND（复位默认关） |
| 15 | PB1/ADC9 | `CH2_ADC` | AIN | **CH2 电流采样** | R27 1 kΩ ← U24(INA180A3) OUT |
| 16 | VSS | `GND` | 地 | 数字地 | — |
| 17 | VDD | `MCU_3V3` | 电源 | 3.3 V 主供电 | LDO1 ME6211C33（+5 V → 3.3 V），C13 10 µF + C12 100 nF |
| 18 | PA9 | `LOG_TXD` | DO | **调试串口 TX**（USART1_TX，单向） | 仅网络标号，板上未引出器件（见 §六-④） |
| 19 | PA10/PA11/USB1DM | `PA10` | DO | **CH4 负载开关使能** | → U5(SY6280AAC) EN，R12 10 kΩ ↓GND |
| 20 | PA12/USB1DP | `PA12` | DO | **CH6 负载开关使能** | → U7(SY6280AAC) EN，R16 10 kΩ ↓GND |
| 21 | PA13/SWDIO | `SWDIO` | IO | SWD 数据 | 板上焊盘引出，WCH-LinkE 可烧录（见 §六-④） |
| 22 | PA14/SWCLK | `SWCLK` | IO | SWD 时钟 | 板上焊盘引出（见 §六-④） |
| 23 | PA15 | `PA15` | DO | **CH5 负载开关使能** | → U6(SY6280AAC) EN，R13 10 kΩ ↓GND |
| 24 | PB3 | `PB3` | DO | **CH3 负载开关使能** | → U4(SY6280AAC) EN，R10 10 kΩ ↓GND |
| 25 | PB4 | `PB4` | DO | **CH2 负载开关使能** | → U3(SY6280AAC) EN，R7 10 kΩ ↓GND |
| 26 | PB5 | `BAT_VCC_EN` | DO/IO | **VBUS→+5 V 通路使能** | → U13(AP22814BW5-7) EN；VBUS 经 R5 10 kΩ / R4 100 kΩ 分压自使能（≈4.5 V） |
| 27 | PB6 | `PB6` | DI | **U13 故障标志 FLG**（开漏，低有效） | R3 10 kΩ 上拉到 VBUS |
| 28 | PB7 | `PB7` | DO | **CH1 负载开关使能** | → U2(SY6280AAC) EN，R6 10 kΩ ↓GND |
| 29 | VSS（EP 散热焊盘） | `GND` | 地 | 数字地 | — |

> **方向缩写**：AIN = 模拟输入；DO = 数字输出；DI = 数字输入；IO = 双向。

---

## 二、按功能归类

### 2.1 六路 5 V 输出通道（使能 + 电流采样一一对应）

| 通道 | 负载开关 | EN 引脚（脚） | 分流电阻 | INA180 | 采样网络 | ADC 引脚（通道） | 串联电阻 |
|---|---|---|---|---|---|---|---|
| CH1 | U2 SY6280AAC | **PB7**（28） | R22 10 mΩ | U23 A3 | `CH1_ADC` | **PA0**（ADC_IN0，6） | R25 1 kΩ |
| CH2 | U3 SY6280AAC | **PB4**（25） | R26 10 mΩ | U24 A3 | `CH2_ADC` | **PB1**（ADC_IN9，15） | R27 1 kΩ |
| CH3 | U4 SY6280AAC | **PB3**（24） | R28 10 mΩ | U25 A3 | `CH3_ADC` | **PA7**（ADC_IN7，13） | R29 1 kΩ |
| CH4 | U5 SY6280AAC | **PA10**（19） | R30 10 mΩ | U26 A3 | `CH4_ADC` | **PA6**（ADC_IN6，12） | R31 1 kΩ |
| CH5 | U6 SY6280AAC | **PA15**（23） | R32 10 mΩ | U27 A3 | `CH5_ADC` | **PA5**（ADC_IN5，11） | R33 1 kΩ |
| CH6 | U7 SY6280AAC | **PA12**（20） | R34 10 mΩ | U28 A3 | `CH6_ADC` | **PA4**（ADC_IN4，10） | R35 1 kΩ |

每路拓扑：`+5 V → SY6280AAC(OUT=5V_CHn) → 10 mΩ 分流 → 5V_CHn+`；INA180 跨接分流两端（IN+=`5V_CHn`，IN−=`5V_CHn+`），GAIN=100（A3 后缀），输出经 1 kΩ 串阻进 ADC。

> ⚠️ 2026-12-14 网表复核：100 nF 的 C48 等实际接在 **INA180 OUT 与 GND**（$2N6，R25 的放大器侧），1 kΩ 的 ADC 侧没有电容。TI INA180 手册（ZHCSG97H §7.5）最大容性负载（无持续振荡）为 **1 nF**，100 nF 直挂输出超出 100 倍，可能振荡/振铃；建议改板把 RC 移到 R25 之后或按手册降容并实测。固件过采样不能消除模拟振荡。
10 mΩ × 100 倍 → 1 A 对应约 **1.0 V** 采样电压。

### 2.2 模拟量（8 路，占满全部可用 ADC 脚）

| 用途 | 引脚 | 说明 |
|---|---|---|
| CH1–CH6 电流采样 | PA0 / PB1 / PA7 / PA6 / PA5 / PA4 | 见 §2.1（顺序即 CH1→CH6） |
| 外部 ADC | PA1（`EXP_ADC`） | 经 Q2(PMOS) 门控后由 R40/R41 1:1 分压接入，供 U12 POGO 座（`EXP_VCC_ADC`）外接信号采样 |
| 外部 ADC 使能 | PB0（`EXP_ADC_EN`） | 高电平 → Q3 导通 → Q2 栅极拉低 → 分压电路接通；R42 下拉保证复位默认关断 |

### 2.3 串口

| 接口 | 引脚 | 说明 |
|---|---|---|
| 通讯串口 USART2 | PA2 = TX，PA3 = RX | 经 100 Ω 串阻到 `EXT_TXD` / `EXT_RXD` → 板间接口 U36-5 / U36-3 |
| 调试串口 USART1 | PA9 = TX（`LOG_TXD`） | 单向输出，仅网络标号，无板上引出器件 |

### 2.4 调试与系统

| 项 | 引脚 | 说明 |
|---|---|---|
| SWD | PA13 = SWDIO，PA14 = SWCLK | 板上焊盘引出，已可烧录；网表里仍只有网络标号，见 §六-④ |
| 复位 | NRST（4） | R21 上拉 + C15，网表内无外部复位按键 |
| 启动 | BOOT0/PB8（1） | R18 下拉，固定从 Flash 启动，无跳线/按键 |
| 时钟 | PD0/PD1（2/3） | 8 MHz 无源晶振 X1 + 15 pF 负载电容 |

### 2.5 板间 / 对外接口

| 器件 | 型号 | 连接 |
|---|---|---|
| U36 | 2×4P 1.27 mm 立贴排座 | 1=GND，2=`+5V`，3=`EXT_RXD`，4=`WS2812_EN`，5=`EXT_TXD`，6=`WS2812_DIN`，7=`D+`，8=`D-` |
| U12 | 3P POGO 弹簧针座 | 1=`+5V`，2=GND，3=`EXP_VCC_ADC`（外部 ADC 输入） |
| USB1 | Type-C 16P 母座 | VBUS / D+ / D− / CC1 / CC2；D± 仅经 U36 转出，**不接 MCU** |
| U13 | AP22814BW5-7 负载开关 | VBUS → `+5V`，EN=`BAT_VCC_EN`，FLG=PB6 |
| LDO1 | ME6211C33M5G | `+5V` → `MCU_3V3` |
| U11 + L3 + D3 | SY8205 降压 + 4.7 µH + SS56 | `VIN`（XT30 电池）→ `BAT_5V` → SS56 → `+5V`（与 USB 通路二极管或） |
| U9 | SY6280AAC | `+5V` → `WS2812_VDD`，EN=`WS2812_EN`（U36-4 驱动，R36 10 kΩ 上拉默认常开） |
| H1/H2/H3 | 1P 通孔焊针 | `WS2812_VDD` / `WS2812_DIN` / `GND`（灯条接线） |

---

## 三、引脚占用统计

| 类别 | 数量 | 引脚 |
|---|---|---|
| 数字输出 | 8 | PB7、PB4、PB3、PA10、PA15、PA12（6 路 EN）、PB0（EXP_ADC_EN）、PB5（BAT_VCC_EN） |
| 数字输入 | 2 | PB6（FLG）、PA3（USART2_RX） |
| 模拟输入 | 8 | PA0、PA1、PA4、PA5、PA6、PA7、PB0(复用)、PB1 |
| 串口输出 | 2 | PA2（USART2_TX）、PA9（USART1_TX/LOG） |
| 调试 | 2 | PA13、PA14 |
| 系统 | 8 | BOOT0/PB8、PD0、PD1、NRST、VDDA、VDD、VSS（16）、VSS/EP（29） |

**占用率 100%**：除 BOOT0/PB8（固定下拉）外已无空闲 GPIO；新增功能必须置换现有功能。
手册标称 G6U6 档位 24 个 GPIO，本封装中 PA10 与 PA11 共用脚 19 一个焊盘（USB1_DM，见 §六-③），
因此可用 GPIO 焊盘数正好 24：PA0–PA7、PA9–PA15（其中 PA10/PA11 合一）、PB0/PB1、PB3–PB8、PD0/PD1。

---

## 四、网表核对摘录

以下为导出网表逐脚核对结果（只列 MCU 相关网络）：

```
CH1_ADC    : U8:6   R25:2
EXP_ADC    : U8:7   R40:2  R41:1
$1N370     : U8:8   R43:2
$1N371     : U8:9   R44:2
CH6_ADC    : U8:10  R35:2
CH5_ADC    : U8:11  R33:2
CH4_ADC    : U8:12  R31:2
CH3_ADC    : U8:13  R29:2
EXP_ADC_EN : U8:14  R39:1  R42:1
CH2_ADC    : U8:15  R27:2
MCU_3V3    : U8:17  C12:2  C13:2  L1:1  R21:2  LDO1:5  C14:2
LOG_TXD    : U8:18
PA10       : U8:19  R12:1  U5:4      → 5V_CH4 使能
PA12       : U8:20  R16:1  U7:4      → 5V_CH6 使能
SWDIO      : U8:21
SWCLK      : U8:22
PA15       : U8:23  R13:1  U6:4      → 5V_CH5 使能
PB3        : U8:24  R10:1  U4:4      → 5V_CH3 使能
PB4        : U8:25  R7:1   U3:4      → 5V_CH2 使能
BAT_VCC_EN : U8:26  R5:1   R4:2  U13:4
PB6        : U8:27  R3:1   U13:3
PB7        : U8:28  R6:1   U2:4      → 5V_CH1 使能
$1N146     : U8:1   R18:1
OSC_IN     : U8:2   X1:1  C17:1
OSC_OUT    : U8:3   X1:3  C16:2
NRST       : U8:4   R21:1  C15:2
$1N143     : U8:5   L1:2  C22:1
```

通道 ↔ 采样无错位：`5V_CHn` → `Un+21` INA180 → `R(25/27/29/31/33/35)` → `CHn_ADC` → U8 对应脚。

---

## 五、与 2026-11-24《Power_Board_MCU引脚重分配方案》的差异

该方案文件记录的是当时的改脚结论，**当前图面已再次调整**，以本表为准。主要差异：

| 项 | 11-24 方案 | 当前图面（本表） |
|---|---|---|
| CH1 / CH2 采样 | PA1 / PA0 | **PA0 / PB1** |
| CH3 采样 | PB1 | **PA7** |
| CH4 / CH5 / CH6 采样 | PA4 / PA5 / PA6 | **PA6 / PA5 / PA4** |
| 外部 ADC | PA7（`EXP_ADC`） | **PA1**（`EXP_ADC`，PA7 改作 CH3 采样） |
| 外部 ADC 使能 | PA10 | **PB0** |
| `BAT_VCC_EN` | PB0 | **PB5** |
| 故障回读（U13 FLG） | PA12（网络名 `PA12`） | **PB6** |
| CH4 / CH5 / CH6 EN | — | **PA10 / PA15 / PA12** |
| EXT 串口 | 直接接 MCU 脚 | 串 100 Ω（R43/R44）后出 U36 |

即：11-24 之后又做了一轮整体重排（MAIN 页最后更新 2026-11-29 15:17）。

---

## 六、待确认 / 遗留项

| # | 项 | 说明 | 建议 |
|---|---|---|---|
| ① | **6 路 5V 输出的负载侧未接连接器** | `5V_CH1+`…`5V_CH6+` 网表成员仅「INA180 IN− + 分流电阻 + 测试点（TP1/TP21/TP23/TP25/TP27/TP29）」；六路 PH2.0 座 U17–U22 的 pin1 全部接在 `VIN` 上 | 确认 5V 通道输出是否另有 PCB 焊盘/后续版本补连；若本意是经 U17–U22 输出，需改接 |
| ② | **PB5 / PB6 电平域** | `BAT_VCC_EN` 由 VBUS 经 R5 10 kΩ / R4 100 kΩ 分压得 ≈4.5 V；PB6 由 R3 10 kΩ 上拉到 VBUS（5 V）。v0.2.0 固件把 PB5 当高阻输入读 VBUS 在位，仅 VBUS 在位才解释 PB6 FLG | 确认 CH32V203 该两脚是否属 5 V 耐受（FT）脚并实测注入电流；否则需改为 3.3 V 域上拉/分压 |
| ③ | **脚 19 的 GPIO 编号** | 符号名 `PA10/PA11/USB1DM`，网络名 `PA10`；该封装 PA10 与 PA11 共用同一焊盘（USB1_DM） | 固件初始化前按 G6U6 数据手册/实物确认实际寄存器是 PA10 还是 PA11 |
| ④ | **SWD / 日志口的引出** | `SWDIO` / `SWCLK` 网表里仍只有 MCU 一端（板上是焊盘，无排针符号）；2026-12-11 已确认可用 WCH-LinkE 烧录。`LOG_TXD`（PA9）仍无引出 | SWD 已可用；若要取日志口信号，补一个测试点 |
| ⑤ | **网络命名** | 6 路 EN 的网络名直接用了引脚名（`PA15`、`PB3`…`PB7`、`PA10`、`PA12`）；PA2/PA3 到串阻的网络是自动名（`$1N370`/`$1N371`） | 建议改为 `EN_CH1`…`EN_CH6`、`UART2_TX`/`UART2_RX`，便于读图与固件对齐 |
| ⑥ | **悬空网络端口** | MAIN 页残留 `POWER_ERR`、`VOUT_CH1`…`VOUT_CH6` 端口（网表中不存在对应网络，11-24 方案时期的遗留） | 删除或接到实际网络 |
| ⑦ | `BAT_VCC` 网络名易误读 | 该网络仅连接 U11-6 与 C20 1 µF，是降压芯片控制脚的去耦点，**不是电池输出** | 改名（如 `U11_VCC`），避免固件/维修误判 |
