<p align="center">
  <img src="https://github.com/Ai-Thinker-AiPi/.github/raw/main/profile/assets/logo-aipi-dark.png" alt="Ai-Thinker AiPi" width="420">
</p>

<h1 align="center">AiPi-MagicV1-Power</h1>

<p align="center"><em>Power board program code for AiPi-MagicV1 (Magic Box Gen 1)</em></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="License"></a>
  <img src="https://img.shields.io/badge/MCU-CH32V203G6U6-d73a4a?style=flat-square" alt="MCU">
  <img src="https://img.shields.io/badge/RTOS-FreeRTOS%20V10.4.6-0f766e?style=flat-square" alt="RTOS">
  <img src="https://img.shields.io/badge/build-WSL2%20%2B%20CMake-2563eb?style=flat-square" alt="Build">
</p>

---

**English summary.** Firmware for the AiPi-MagicV1 **Power board** — a CH32V203G6U6 (RISC-V,
QFN-28) supervisor that switches six 5 V output channels, samples their current through INA180
amplifiers, gates an external ADC input, and talks to the rest of the product over USART2.
The tree currently holds the imported CH32V203 FreeRTOS bring-up template (two demo tasks +
UART log); product logic comes next. Build happens in WSL2 with CMake, using the RISC-V toolchain
carried as the `tools/toolchain` git submodule — no MounRiver Studio needed.
Pin assignment: [docs/gpio-allocation.md](docs/gpio-allocation.md) · Build guide: [docs/build.md](docs/build.md).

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
| 调试串口 USART1 | PA9 = `LOG_TXD`（单向，115200） |
| VBUS→+5V 通路 | PB5（`BAT_VCC_EN`）、PB6（`U13 FLG` 故障回读） |
| 调试 / 时钟 / 复位 | PA13/PA14（SWD）、PD0/PD1（8 MHz）、NRST |

> 引脚占用率 100%：除 BOOT0/PB8（固定下拉）外无空闲 GPIO。

## 4. 源码结构

当前树为 **CH32V203 FreeRTOS 模板工程**（MounRiver 生成）：两个 demo 任务翻转 PA0/PA1 并打串口日志，
只有板级最小系统，**尚无产品逻辑**。

```
CMakeLists.txt       构建入口（工具链指向 tools/toolchain 子模块）
User/                应用层：main.c、中断向量表、系统时钟、FreeRTOSConfig.h
Core/                core_riscv.c/h（CSR 访问、中断使能）
Peripheral/          CH32V20x 标准外设库（inc/ + src/）
Startup/             startup_ch32v20x_D6.S（D6 = CH32V203 系列）
Ld/Link.ld           链接脚本（已改为 32K Flash / 10K RAM）
Debug/               printf 重定向到 USART1（PA9）
FreeRTOS/            FreeRTOS Kernel V10.4.6 + RISC-V 移植层 + heap_4
tools/toolchain/     工具链子模块（见 docs/build.md）
docs/                硬件文档（GPIO 分配、构建说明）
```

`.cproject` / `.project` / `.template` / `FreeRTOS.launch` 是 MounRiver Studio / Eclipse 的工程文件，
仅作参考保留；**支持的构建路径是 CMake + WSL**。

> ⚠️ 模板 demo 翻转的是 **PA0 / PA1**，在本板上分别是 `CH1_ADC`（CH1 采样）和 `EXP_ADC`（外部 ADC）。
> 上板跑 demo 前先把这段改成实际负载开关 EN（如 PB7 / PB4），或只验证串口输出。

## 5. 构建

在 WSL2（Ubuntu 20.04 x86_64）里：

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

产物在 `build/`：`.elf`（调试）、`.hex`（烧录）、`.bin`、`.map`、`.lst`。

工具链：xPack RISC-V GCC 12.5.0（前缀 `riscv-none-elf-`），以子模块
`tools/toolchain` 引入（<https://github.com/Ai-Thinker-AIoT/Ai-Thinker-WCH-Toolchain.git>）。
详细说明、与上游模板的差异（ISA、链接脚本、堆大小）与 RAM 预算见 **[docs/build.md](docs/build.md)**。

## 6. 烧录与调试（待定）

SWD（PA13/PA14）烧录，需 WCH-Link/WCH-LinkE 类调试器。**注意**：原理图上 `SWDIO`/`SWCLK` 目前只有
网络标号、未接排针或测试点（[gpio-allocation.md §六-④](docs/gpio-allocation.md)），首版烧录前需确认
板上是否有 SWD 测试盘。串口日志走 USART1 / PA9 / 115200。

## 7. 仓库状态

| 项 | 状态 |
|---|---|
| 硬件文档（GPIO 分配、构建说明） | ✅ |
| 固件源码 | ✅ 已导入 CH32V203 FreeRTOS 模板，可在 WSL 编译 |
| 产品逻辑（六路开关/采样/串口协议） | ⬜ 待开发 |
| 烧录流程 | ⬜ 待调试器方案确定 |

## 8. 相关仓库与文档

| 内容 | 位置 |
|---|---|
| 主控 / 产品程序 | `Ai-Thinker-AiPi/AiPi-MagicV1-RTOS` |
| 内核与平台层 | `Ai-Thinker-AiPi/AiPi-OS` |
| 本板原理图 | 立创EDA 专业版工程 `AiPi-MagicV1 / Power_Board`（图页 `Power / MAIN`、`Power / INA180X6`） |

## 9. 许可证

[MIT](LICENSE) © Ai-Thinker AiPi

`FreeRTOS/`、`Peripheral/`、`Startup/`、`Core/`、`Debug/` 来自 WCH / FreeRTOS 官方发行物，
各自保留原版权声明。
