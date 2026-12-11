<p align="center">
  <img src="https://github.com/Ai-Thinker-AiPi/.github/raw/main/profile/assets/logo-aipi-dark.png" alt="Ai-Thinker AiPi" width="420">
</p>

<h1 align="center">AiPi-MagicV1-Power</h1>

<p align="center"><em>Power board program code for AiPi-MagicV1 (Magic Box Gen 1)</em></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="License"></a>
  <img src="https://img.shields.io/badge/MCU-CH32V203G6U6-d73a4a?style=flat-square" alt="MCU">
  <img src="https://img.shields.io/badge/status-scaffolding-yellow?style=flat-square" alt="Status">
</p>

---

**English summary.** This repository holds the firmware for the AiPi-MagicV1 **Power board** — a
CH32V203G6U6 (RISC-V, QFN-28) supervisor that switches six 5 V output channels, samples their
current through INA180 amplifiers, gates an external ADC input, and talks to the rest of the
product over USART2. Source code is being migrated from an existing CH32V203 project; at present the
repository carries only documentation and this README. Board-level pin assignment: [docs/gpio-allocation.md](docs/gpio-allocation.md).

## 1. 这块板是什么

AiPi-MagicV1 由三块板组成：**Core**（Ai-M65S-01 / BL618DG 主控）、**Type-C Hub**（接口扩展）、
**Power**（本仓库）。Power 板负责整机供电与负载管理：

- USB-C 与 XT30 电池两路输入，汇流成 `+5V`；
- 六路 5 V 负载输出，每路独立开关 + 高边电流采样，供固件做通断与过流判断；
- 一路外部 ADC 输入（POGO 座），带门控分压，供外部信号采集；
- 灯条供电支路（WS2812）；
- 与产品其余部分通过 2×4P 1.27 mm 板间座（U36）互联：`+5V/GND`、UART、USB D±、灯条信号。

核心器件：**CH32V203G6U6**（WCH 沁恒，青稞 V4B RISC-V，144 MHz，32 KB Flash / 10 KB SRAM，
QFN-28 4×4 mm，3.3 V），8 MHz 无源晶振，SWD 调试。

## 2. 电源与信号拓扑

```mermaid
flowchart LR
  USB["USB-C (USB1)<br/>VBUS / D±"]
  XT["XT30 (CN2)<br/>电池输入"]
  FUSE["F2 保险丝"]
  Q1["Q1 PMOS<br/>反接保护"]
  SW13["U13 AP22814<br/>负载开关"]
  BUCK["U11 SY8205 + L3<br/>降压"]
  D3["D3 SS56"]
  P5["+5V"]
  LDO["LDO1 ME6211C33"]
  MCU["U8 CH32V203G6U6"]
  CH["U2–U7 SY6280AAC ×6<br/>5V_CH1–CH6"]
  INA["U23–U28 INA180A3 ×6<br/>10 mΩ 分流采样"]
  LED["U9 SY6280AAC<br/>WS2812_VDD"]
  HUB["U36 板间座<br/>2×4P 1.27 mm"]

  USB --> SW13 --> P5
  XT --> FUSE --> Q1 --> BUCK --> D3 --> P5
  P5 --> LDO --> MCU
  P5 --> CH --> INA
  P5 --> LED
  USB -- "D±" --> HUB
  MCU -- "USART2 / PB7…" --> HUB
```

`+5V` 由两路二极管/开关汇流：USB 经 U13（`BAT_VCC_EN` / PB5 控制，VBUS 分压默认自使能），
电池经 U11 降压 → `BAT_5V` → SS56。`MCU_3V3` 由 LDO1 从 `+5V` 产生。

## 3. MCU 引脚分配

完整引脚表、六路通道的一一对应关系、网表核对摘录与遗留项见
**[docs/gpio-allocation.md](docs/gpio-allocation.md)**。摘要：

| 功能 | 引脚 |
|---|---|
| CH1–CH6 负载开关使能 | PB7、PB4、PB3、PA10、PA15、PA12 |
| CH1–CH6 电流采样（ADC） | PA0、PB1、PA7、PA6、PA5、PA4 |
| 外部 ADC / 使能 | PA1（`EXP_ADC`）、PB0（`EXP_ADC_EN`，高有效） |
| 通讯串口 USART2 | PA2 = TX → `EXT_TXD`，PA3 = RX → `EXT_RXD` |
| 调试串口 USART1 | PA9 = `LOG_TXD`（单向） |
| VBUS→+5V 通路 | PB5（`BAT_VCC_EN`）、PB6（`U13 FLG` 故障回读） |
| 调试 / 时钟 / 复位 | PA13/PA14（SWD）、PD0/PD1（8 MHz）、NRST |

> 引脚占用率 100%：除 BOOT0/PB8（固定下拉）外无空闲 GPIO。
> 设计口径：六路模拟量与通讯串口共享同一批 ADC 脚，PA2/PA3 让给 USART2，因此八路模拟量
> 必须占满 PA0–PA7 与 PB0/PB1 中剩余的脚位。

## 4. 仓库状态

| 项 | 状态 |
|---|---|
| 硬件文档（GPIO 分配、接口、遗留项） | ✅ 本次初始化 |
| 固件源码 | ⬜ **待引入**（从既有 CH32V203 工程迁移，本次不动代码） |
| 构建脚本 / 工程文件 | ⬜ 待引入 |
| 烧录与调试流程 | ⬜ 待引入后补写 |

预期目录（以实际迁移结果为准）：

```
docs/            硬件与接口文档
src/             应用逻辑（待引入）
bsp/             板级初始化、时钟与引脚（待引入）
drivers/         外设驱动：ADC / USART / GPIO（待引入）
tools/           烧录、日志与测试脚本（待引入）
```

迁移原则：本仓库为**产品仓**，只承载 MagicV1 Power 板的应用与板级适配，不修改上游 SDK /
示例工程源码；对上游的配置覆盖在本仓库内完成。

## 5. 构建与烧录（待补）

预期工具链：WCH 官方 RISC-V 工具链（MounRiver Studio 或 `riscv-none-elf-gcc`，`ch32v20x` 系列
启动文件与链接脚本）+ WCH-LinkE 通过 SWD 烧录。

> ⚠️ 原理图当前 `SWDIO` / `SWCLK` / `LOG_TXD` 仅有网络标号、未接排针或测试点
> （见 [docs/gpio-allocation.md](docs/gpio-allocation.md) §六-④）。首版烧录前需确认板上是否有
> SWD 测试盘。

## 6. 相关仓库与文档

| 内容 | 位置 |
|---|---|
| 主控 / 产品程序 | `Ai-Thinker-AiPi/AiPi-MagicV1-RTOS` |
| 内核与平台层 | `Ai-Thinker-AiPi/AiPi-OS` |
| 本板原理图 | 立创EDA 专业版工程 `AiPi-MagicV1 / Power_Board`（图页 `Power / MAIN`、`Power / INA180X6`） |

## 7. 许可证

[MIT](LICENSE) © Ai-Thinker AiPi
