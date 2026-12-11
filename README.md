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
Implemented so far: board bring-up, six-channel load-switch control (idempotent), 8-channel ADC
sampling, a bench command console, and a DDCP-compliant line framer on the plugin bus (protocol
semantics come from the `third_party/ddcp` submodule). Build happens in WSL2 with CMake, using the
RISC-V toolchain carried as the `tools/toolchain` git submodule — no MounRiver Studio needed.
Pin assignment: [docs/gpio-allocation.md](docs/gpio-allocation.md) · Firmware guide:
[docs/firmware.md](docs/firmware.md) · Build guide: [docs/build.md](docs/build.md).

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

```
CMakeLists.txt       构建入口（工具链指向 tools/toolchain 子模块）
User/                应用层
  main.c               初始化顺序、FreeRTOS 任务
  axk_board.h          板级引脚/常量/返回码
  axk_power_ch.c       电源开关驱动：六路 EN（幂等）、故障回读
  axk_power_current.c  电流读取驱动：零漂校准、4 次平均、mV→mA、外部 ADC 还原
  axk_power_adc.c      ADC 硬件驱动：通道选择、单次/平均转换、mV 折算
  axk_ddcp_line.c      USART2 按行分帧（DDCP 物理层，512 B / 5 ms 半行）
  axk_console.c        台架 ASCII 命令台 help/stat/ch/mask/adc/cal（DDCP 接入后关闭）
  FreeRTOSConfig.h     内核配置（堆 5 KB，tick 500 Hz）
Core/                core_riscv.c/h（CSR 访问、中断使能）
Peripheral/          CH32V20x 标准外设库（inc/ + src/）
Startup/             startup_ch32v20x_D6.S
Ld/Link.ld           链接脚本（32K Flash / 10K RAM）
Debug/               printf 重定向到 USART1（PA9）
FreeRTOS/            FreeRTOS Kernel V10.4.6 + RISC-V 移植层 + heap_4
third_party/ddcp/    DDCP 协议子模块（纯待办：仓库为空，协议层未接入）
tools/toolchain/     RISC-V 工具链子模块
docs/                硬件与固件文档
```

`.cproject` / `.project` / `.template` / `FreeRTOS.launch` 是 MounRiver Studio / Eclipse 的工程文件，
仅作参考保留；**支持的构建路径是 CMake + WSL**。

## 5. 已实现功能与台架调试

| 能力 | 状态 | 说明 |
|---|---|---|
| 六路负载开关 | ✅ | 幂等 `set/get/set_mask`，上电默认全关 |
| 电流读取 | ✅ | 零漂校准 + 4 次平均，INA180A3 + 10 mΩ → 1 mV = 1 mA，单路/全量两种接口 |
| 外部 ADC | ✅ | PB0 门控 + 2 ms 建立 + 自动关断，实际电压 ×2 |
| 故障回读 | ✅ | U13 `FLG` 低有效已反相，状态行每秒上报 |
| 插件总线分帧 | ✅ | USART2 115200，`\n` 成行，≤512 B，~6 ms 半行丢弃 |
| 台架命令台 | ✅ | `help / stat / ch / mask / adc / cal`，ASCII（仅台架） |
| SWD 监视 | ✅ | `tools/monitor.sh`（无串口也能看掩码/电流/外部 ADC） |
| DDCP 协议层 | 🅿️ 纯待办 | 子模块 `third_party/ddcp` 为空，暂不排期；接缝 `axk_ddcp_line_set_handler()` 已就位 |

日志口每 250 ms 一行状态（联调期 4 Hz）、台架命令清单、DDCP 接缝与已知限制见 **[docs/firmware.md](docs/firmware.md)**。

> ⚠️ 命令台是 ASCII，与 DDCP「总线上只许 JSON」冲突；协议层接入时把
> `AXK_CONSOLE_ENABLE` 置 0。

## 6. 构建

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

## 7. 烧录与调试

SWD 已引出（板上焊盘，SWDIO/PA13、SWCLK/PA14、GND），WCH-LinkE 已映射进 WSL，用 WCH 定制版
OpenOCD 烧录/调试：

```bash
cmake --build build -j              # 出 elf
tools/flash.sh                      # 烧录 build/AiPi-MagicV1-Power.elf（校验 + 复位）
tools/monitor.sh                    # SWD 监视：掩码/故障/六路电流/外部 ADC，每秒一行
tools/gdbserver.sh &                # OpenOCD GDB server，:3333（gdb 调试用）
```

排错与完整命令见 [docs/build.md §5](docs/build.md)。串口日志走 USART1 / PA9 / 115200（只输出）。

> 原理图网表里 `SWDIO`/`SWCLK` 仍只有网络标号（板上是焊盘、无排针符号），改图时补个排针符号更清晰。

## 8. 仓库状态

| 项 | 状态 |
|---|---|
| 硬件文档（GPIO 分配、构建说明） | ✅ |
| 固件工程（可编译、可烧录结构） | ✅ |
| 板级功能（通道/采样/门控/故障） | ✅ 已实现，待在板验证 |
| DDCP 协议层 | 🅿️ 纯待办，暂不排期（分帧层已就绪） |
| 烧录流程 | ✅ WCH-LinkE + OpenOCD（`tools/flash.sh`） |

## 9. 相关仓库与文档

| 内容 | 位置 |
|---|---|
| 主控 / 产品程序 | `Ai-Thinker-AiPi/AiPi-MagicV1-RTOS` |
| 内核与平台层 | `Ai-Thinker-AiPi/AiPi-OS` |
| 设备-插件协议 | `Ai-Thinker-AiPi/AiPi-Magic-DDCP`（本仓库子模块） |
| 本板原理图 | 立创EDA 专业版工程 `AiPi-MagicV1 / Power_Board` |

## 10. 许可证

[MIT](LICENSE) © Ai-Thinker AiPi

`FreeRTOS/`、`Peripheral/`、`Startup/`、`Core/`、`Debug/` 来自 WCH / FreeRTOS 官方发行物，
各自保留原版权声明。
