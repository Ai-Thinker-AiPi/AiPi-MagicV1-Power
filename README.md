<p align="center">
  <img src="https://github.com/Ai-Thinker-AiPi/.github/raw/main/profile/assets/logo-aipi-dark.png" alt="Ai-Thinker AiPi" width="420">
</p>

<h1 align="center">AiPi-MagicV1-Power</h1>

<p align="center"><em>Power board firmware for AiPi-MagicV1 (Magic Box Gen 1)</em></p>

**English summary.** Firmware for the AiPi-MagicV1 Power board (CH32V203G6U6, 32 KB Flash / 10 KB SRAM):
six switched 5 V outputs, six INA180A3 high-side current-sense channels with interleaved fast-scan averaging, per-channel offset/gain calibration, a 12-snapshot (3 s) moving-average readout and physical V→I conversion, one gated external ADC input, a DDCP v1.5.2 MCP-server plugin on
USART2, and health/over-range diagnostics. Build with CMake in WSL2 using the bundled RISC-V toolchain.

## 1. 功能与工作方式

- 六路负载开关：U2–U7 SY6280AAC，高有效 EN：PB7/PB4/PB3/PA10/PA15/PA12；`axk_power_ch_set/set_mask`。
- 六路电流：R22/R26/R28/R30/R32/R34 = **10 mΩ ±1%**（RE1206F1R010），U23–U28 = **INA180A3IDBVR**
  （固定增益 **100 V/V**，V+ 接 +5V）；输出经 1 kΩ/100 nF 到 ADC PA0/PB1/PA7/PA6/PA5/PA4。
- 外部 ADC：PA1 经 R40/R41 1:1 分压，PB0 高有效门控 Q3/Q2，固件等待至少 1 个 RTOS tick（200 Hz 下为 5 ms，满足 2 ms 要求）。
- USB 输入 U13：PB5 由 VBUS 分压自使能，固件把 PB5 当高阻输入读取 **VBUS 在位**，不驱动 EN；
  PB6 读 U13 FLG（低有效），仅 VBUS 在位时解释为故障。**六路 SY6280 没有故障回读脚**。
- 电流测量算法（`User/axk_power_math.c`）：ADC1 12 位、VDDA 标称 3300 mV、ADCCLK 7.5 MHz、采样时间
  **239.5 周期**；按 WCH 官方流程关闭内部缓冲校准、`Get_CalibrationValue` 偏移补偿、校准后打开内部缓冲；
  换道首样丢弃；v0.2.5正常读取使用 **64轮×6路交错扫描，每路512个有效样分布约116ms**（每次换道丢弃1次+连续8个有效样），普通算术平均后Q16换算；另提供最近 **12 个快照的3 s滑动平均**（DDCP只读索引12~17），以及**同一3s窗口的最大值(18~23)和最小值(24~29)**（v0.2.4）。台架可选（默认关闭）的 **AXK_POWER_BENCH_CALIBRATION** 才编入本板四点线性校准系数（`s_axk_cur_cal[]`，正式发布为未标定规格书公式）。启动零漂校准与外部ADC仍用原256次批量读取：
  `Vout = ADC码 × VREF / 4096`，`I = (Vout − Vzero) / (Rshunt × Gain)`。
  标称 10 mΩ×100=1 V/A，故 1 µV 输出=1 µA；固件算 µA 后四舍五入 mA。**整数 mV 不再直接当 mA**。
- ADC 正满轨（码 4095，输出约 ≥3.30 V）单列 `overrange_mask`，不当作有效电流；host 读饱和通道/外部 ADC 返回 -32005。
- 调试：USART1/PA9/115200 只发；USART2/PA2-PA3/115200 8N1 为 DDCP 总线，RXNE 中断收 +
  768 B TX 环形队列/TXE 中断发。正式构建默认关闭 ASCII 台架命令台与 trace，总线只出现 JSON。

## 2. 引脚与电源拓扑

完整表以 **[docs/gpio-allocation.md](docs/gpio-allocation.md)** 为准（网表当前值）。摘要：

| 功能 | 引脚 |
|---|---|
| CH1–CH6 使能 | PB7、PB4、PB3、PA10、PA15、PA12 |
| CH1–CH6 电流采样 | PA0、PB1、PA7、PA6、PA5、PA4（ADC_IN0/9/7/6/5/4） |
| 外部 ADC / 使能 | PA1（EXP_ADC）、PB0（EXP_ADC_EN，高有效） |
| DDCP USART2 | PA2=TX→EXT_TXD，PA3=RX→EXT_RXD |
| 日志 USART1 | PA9=LOG_TXD，只发 |
| USB 输入开关 | PB5=VBUS_EN（分压自使能并作为 VBUS 在位输入）、PB6=U13 FLG |
| 调试/时钟 | PA13 SWDIO、PA14 SWCLK；PD0/PD1 8 MHz X1 |

+5V 由 USB（U13）与电池（U11 SY8205→D3 SS56）汇流；LDO1 ME6211C33 供 MCU_3V3 与 VDDA。

## 3. 源码结构

```
CMakeLists.txt               CMake 构建入口（默认发布配置；可选台架开关）
User/main.c                 任务、定周期调度、看门狗、启动失败处理
User/axk_board.h            板级常量（引脚、Rshunt/Gain、VREF）
User/axk_clock.c/.h         120 MHz/HSE 优先 + HSI 回落 + 实际时钟源
User/axk_power_ch.c/.h      六路命令态、校准锁、VBUS/FLG、输入引脚
User/axk_power_adc.c/.h     ADC 最高精度设置/硬件校准/过采样累加/外部门控
User/axk_power_math.c/.h    纯整数 Q16 V→I 算法与 tick 向上取整（宿主可测）
User/axk_power_current.c/.h 零漂校准、电流换算、原子遥测快照、健康状态
User/axk_ddcp_line.c/.h     USART2 行分帧、RX 双缓冲、TX 中断环形队列
User/axk_power_ddcp.c/.h    DDCP 8 条能力、扩展只读状态、负载在位事件
User/axk_console.c/.h       可选台架 ASCII 命令台（默认禁用）
User/FreeRTOSConfig.h       FreeRTOS：heap 4608 B、tick 200 Hz、栈溢出检查等
docs/                       固件/构建/DDCP/GPIO 说明
tools/host_tests/           主机侧算法断言测试（无需板子）
tools/ddcp_selftest/        DDCP v1.5.2 应答断言自检（主机侧）
third_party/ddcp/           AiPi-Magic-DDCP 子模块 v1.5.2
tools/toolchain/            WCH-RISC-V GCC 工具链子模块
```

## 4. 构建

在 WSL2 Ubuntu 20.04（x86_64）中：

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
git submodule update --init --recursive
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

默认（发布/台架通用）配置；台架调试可按需打开但**不要**把 debug 选项做正式发布：

```bash
cmake -B build-bench -G "Unix Makefiles" -DAXK_POWER_BENCH_CONSOLE=ON   # 仅台架：USART2 允许 ASCII
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON   # 仅额外日志 trace
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63 -DAXK_POWER_BENCH_CALIBRATION=ON # 仅本板校准台：自动全开+本板标定
```

当前默认尺寸（v0.2.5，2026-12-15 构建）：`.bin 30924 B / 32768 = 94.4%`；RAM `.data 156 + .bss 9748（GNU含.stack）/10240 = 96.7%`（余336 B；readelf分段 .bss8212+.stack1536+data156=9904）。详细/实测方法见 **[docs/build.md](docs/build.md)**。

## 5. 验证与烧录

```bash
bash tools/host_tests/run.sh          # V→I 算法/过采样/tick 断言（gcc）
bash tools/ddcp_selftest/run.sh       # DDCP v1.5.2 真实应答字节/错误码断言
tools/flash.sh                        # WCH-LinkE + 定制 OpenOCD 烧写 build/...elf 并校验复位
tools/monitor.sh                      # SWD 秒级观察命令态掩码/电流/外部ADC/满轨(OVF)
```

主机侧测试不等于上板验证：ADC 精度、INL/增益/温漂、短路限流仍需按 **[docs/firmware.md](docs/firmware.md)** 的清单上板实测。

## 6. 已知硬件边界（固件不能单独消除）

- **C48 等 100 nF 电容接在 INA180 输出脚与地（R25 的放大器侧）**：TI INA180 数据手册规定
  “最大容性负载（无持续振荡）1 nF”。100 nF 直接挂在输出可能使 INA180 振荡/不稳定，需改板把
  RC 放到 R25 之后或降低容值并实测；固件过采样不能修复振荡。
- PB5/PB6 的 5V 电平域是否属 FT 引脚仍需查原厂脚表并实测；纯电池 VBUS=0 时 PB6 的实际电平/FLG 语义需实测。
- `docs/gpio-allocation.md` 仍记录六路 5V 输出负载侧网络（PH2.0 pin1 接 VIN 而非 5V_CHn+）疑点，属硬件待确认项。
- 六路限流由 SY6280 硬件（RSET 3.9 kΩ，手册公式 Ilim≈6800/3900=1.744 A，保护点需按 RSET 曲线实测）；
  固件约 250 ms 周期只做电流监测/满轨标识，不做短路型快速关断。若产品要求固件过流切断须另定阈值/响应/恢复语义。
- 绝对电流精度未经上板标定：分流电阻/INA 增益均 ±1% 左右、VREF 为 LDO 标称值且随温漂；零漂校准只在全关注入
  0 V 共模，不能完全代表带载共模。定点算法保留过采样小数位，但实际误差需按文档的工装/温区实测。

协议、日志、任务参数见 **[docs/ddcp-integration.md](docs/ddcp-integration.md)** 与 **[docs/firmware.md](docs/firmware.md)**。
许可证：MIT（WCH/FreeRTOS 上游文件保留各自版权声明）。
