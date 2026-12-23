<p align="left">
  <a href="README.md"><img src="https://img.shields.io/badge/lang-English-2f6f9f?style=flat-square" alt="English"></a>
</p>

<p align="center">
  <img src="https://github.com/Ai-Thinker-AiPi/.github/raw/main/profile/assets/logo-aipi-dark.png" alt="Ai-Thinker AiPi" width="420">
</p>

<h1 align="center">AiPi-MagicV1-Power</h1>

<p align="center"><em>小安派魔盒 1 代（AiPi-MagicV1）Power 板程序代码</em></p>

---

**Power 板，开放固件。** 本仓是 AiPi-MagicV1 Power 板的 MIT 许可 CH32V203G6U6 固件：控制六路 5 V 负载开关，通过 INA180A3 高边电流检测放大器测量每路电流，门控一路外部 ADC 输入，经 DDCP 向主控主动报告负载事件，并提供可在主机上测试的测量核心。硬件引脚与网表细节见 [docs/gpio-allocation.md](docs/gpio-allocation.md)，完整工具手册见 [docs/tools.md](docs/tools.md)。

## 一、概述

- **六路负载开关：** U2–U7 SY6280AAC，高有效 EN 为 PB7/PB4/PB3/PA10/PA15/PA12，由 `axk_power_ch_set/set_mask` 控制。
- **六路电流检测：** R22/R26/R28/R30/R32/R34 = **10 mΩ ±1%**（RE1206F1R010），U23–U28 = **INA180A3IDBVR**（固定增益 **100 V/V**，V+ 接 +5 V）；输出经 1 kΩ/100 nF 到 ADC 引脚 PA0/PB1/PA7/PA6/PA5/PA4。
- **外部 ADC：** PA1 经 R40/R41 1:1 分压，PB0 高有效门控 Q3/Q2；固件等待至少 1 个 RTOS tick（200 Hz 下为 5 ms，满足 2 ms 要求）。
- **USB 输入 U13：** PB5 由 VBUS 分压自使能，固件把 PB5 当高阻输入读取 **VBUS 在位**，不驱动 EN；PB6 读 U13 FLG（低有效），仅 VBUS 在位时解释为故障。**六路 SY6280 没有故障回读脚。**
- **电流测量（`User/axk_power_math.c`）：** ADC1 12 位，VDDA 标称 3300 mV，ADCCLK 7.5 MHz，采样时间 **239.5 周期**；按 WCH 官方流程关闭内部缓冲校准、`Get_CalibrationValue` 偏移补偿、校准后打开内部缓冲。换道首样丢弃。v0.2.16 正常读取沿用 **64 轮 × 6 路交错扫描，每路 512 个有效样、分布约 116 ms**（每次换道丢弃 1 次 + 连续 8 个有效样），普通算术平均后 Q16 换算；另提供最近 **12 个快照的 3 s 滑动平均**（DDCP 只读索引 12–17）以及**同一 3 s 窗口的最大值（18–23）和最小值（24–29）**。本板四点台架校准系数（`s_axk_cur_cal[]`）**只在 `AXK_POWER_BENCH_CALIBRATION=ON` 时编译**，默认发布只使用标称规格书公式。启动零漂校准与外部 ADC 仍用原 256 次批量读取。
  `Vout = ADC 码 × VREF / 4096`，`I = (Vout − Vzero) / (Rshunt × Gain)`。
  标称 10 mΩ × 100 = 1 V/A，故放大器输出 1 µV 对应 1 µA；固件按 µA 计算后再四舍五入为 mA。**整数 mV 不再直接当 mA。**
- **满轨：** ADC 正满轨（码 4095，输出约 ≥3.30 V）单列在 `overrange_mask`，不当作有效电流；host 读饱和电流通道或外部 ADC 时返回 `-32005`。
- **调试/通信：** USART1/PA9/115200 只发日志；USART2/PA2-PA3/115200 8N1 为 DDCP 总线：RXNE 中断接收 + 768 B TX 环形队列 / TXE 中断发送。正式构建保持 ASCII 台架命令台与 trace 关闭，总线只出现 JSON。

## 二、引脚与电源拓扑

完整表（按当前网表核对）见 **[docs/gpio-allocation.md](docs/gpio-allocation.md)**，摘要：

| 功能 | 引脚 |
|---|---|
| CH1–CH6 负载使能 | PB7、PB4、PB3、PA10、PA15、PA12 |
| CH1–CH6 电流采样 | PA0、PB1、PA7、PA6、PA5、PA4（ADC_IN0/9/7/6/5/4） |
| 外部 ADC / 使能 | PA1（`EXP_ADC`）、PB0（`EXP_ADC_EN`，高有效） |
| DDCP USART2 | PA2 = TX → EXT_TXD，PA3 = RX → EXT_RXD |
| 日志 USART1 | PA9 = LOG_TXD，只发 |
| USB 输入开关 | PB5 = VBUS_EN（分压自使能并作为 VBUS 在位输入）、PB6 = U13 FLG |
| 调试 / 时钟 | PA13 SWDIO、PA14 SWCLK；PD0/PD1 8 MHz X1 |

+5 V 由 USB（U13）与电池（U11 SY8205 → D3 SS56）汇流；LDO1 ME6211C33 供 MCU_3V3 与 VDDA。引脚占用率 100%：除固定下拉的 BOOT0/PB8 外无空闲 GPIO。

## 三、源码结构

```
CMakeLists.txt               CMake 入口（默认发布配置；可选台架开关）
User/main.c                  任务、定周期调度、看门狗、启动失败处理
User/axk_board.h             板级常量（引脚、Rshunt/Gain、VREF）
User/axk_clock.c/.h          120 MHz / HSE 优先 + HSI 回落 + 实际时钟源
User/axk_power_ch.c/.h       六路命令态、校准锁、VBUS/FLG、输入引脚
User/axk_power_adc.c/.h      ADC 最高精度设置 / 硬件校准 / 过采样累加 / 外部门控
User/axk_power_math.c/.h     纯整数 Q16 V→I 算法与 tick 向上取整（宿主可测）
User/axk_power_current.c/.h  零漂校准、电流换算、原子遥测快照、健康状态
User/axk_ddcp_line.c/.h      USART2 行分帧、RX 双缓冲、TX 中断环形队列
User/axk_power_ddcp.c/.h     DDCP 8 条能力、扩展只读状态、负载在位事件
User/axk_console.c/.h        可选台架 ASCII 命令台（默认禁用）
User/FreeRTOSConfig.h        FreeRTOS：heap 4608 B、tick 200 Hz、栈溢出检查等
docs/                        固件 / 构建 / DDCP / GPIO / 工具说明
tools/host_tests/            主机侧算法断言测试（无需板子）
tools/ddcp_selftest/         DDCP v1.6.3+local-fixes 元数据/分页应答断言自检（主机侧）
third_party/ddcp/            AiPi-Magic-DDCP 子模块 v1.6.3+local-fixes
tools/toolchain/             WCH RISC-V GCC 工具链子模块
```

## 四、构建

在 WSL2 Ubuntu 20.04（x86_64）中：

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
git submodule update --init --recursive
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

默认配置用于发布/通用构建。台架选项可按需开启，但**不要把调试配置做正式发布**：

```bash
cmake -B build-bench -G "Unix Makefiles" -DAXK_POWER_BENCH_CONSOLE=ON    # 仅台架：USART2 允许 ASCII
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON     # 仅额外 32 B 总线 trace
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63 -DAXK_POWER_BENCH_CALIBRATION=ON
# ^ 仅本板校准台：自动导通六路 + 本板台架系数
```

正式发布的 `AXK_POWER_BENCH_CALIBRATION=OFF`：**不会**编入本板系数；只有针对该特定板的构建才应开启。

当前默认尺寸（v0.2.16 + LTO，2026-12-23 构建）：`.bin 30788 B / 32768 B = 94.0%`；RAM `.data 156 + .bss 9772（GNU size 含 .stack）= 9928 B / 10240 B = 97.0%`（余 312 B）。`readelf` 分段为 `.bss` 8236 + `.stack` 1536 + `.data` 156 = 9928 B。只开 console 余 164 B，只开 32 B trace 余 152 B，两者同开仍可链接但仅余 4 B；这些调试构建只应短时诊断使用。v0.2.16 起插拔边沿改为相对跟踪基线的电流变化量（≥+3mA 连续2拍插入；≤−3mA 且回到≤2mA空载带连续2拍拔出），不再用 7/5mA绝对门限；见 `docs/firmware.md` §1.3。DDCP v1.6.3+local-fixes 增加工具元数据、分页与 `working_current`（v1.6.3 的manifest/get因代码+静态manifest超出32KB Flash，在Power上关闭，主机使用generic显示）：`serverInfo.name="power"`，显示名 `power.ch1`…`power.ch6`、`power.read`、`power.mask`；Power全部能力按实测工作电流数据声明`working_current=20` mA（用户提供的真实测试数据）。全字段 `tools/list` 分 3 页（496/496/345 B）。旧 v1.5 客户端不会跟随 `nextCursor`，只能看到第一页3条。 v0.2.15把Power的DDCP分页scratch上限设为3条（原栈上tools[8]=784B），LTO处理帧1008B→512B；实测`[STK]` bus余量由100字恢复到**224字**（43.8%，总512字），heap仍368B。详见 **[docs/build.md](docs/build.md)**。

## 五、验证与烧录

```bash
bash tools/host_tests/run.sh          # V→I / 过采样 / tick 断言（gcc）
bash tools/ddcp_selftest/run.sh       # DDCP v1.6.3+local-fixes 元数据/分页与错误码断言
tools/flash.sh                        # WCH-LinkE + 定制 OpenOCD，烧录并校验 build/...elf
tools/monitor.sh                      # SWD 秒级观察掩码 / 电流 / 外部 ADC / 满轨
```

主机测试不等于上板验证：ADC 精度、INL/增益/温漂和短路限流仍需按 **[docs/firmware.md](docs/firmware.md)** 的清单上板实测。所有构建/测试/烧录选项及安全注意见 **[docs/tools.md](docs/tools.md)**。

## 六、已知硬件边界（固件不能单独消除）

- **C48 等 100 nF 电容接在 INA180 输出脚与地（R25 的放大器侧）**：TI INA180 数据手册规定最大稳定容性负载 1 nF。100 nF 直接挂在输出可能使 INA180 振荡/不稳定，需把 RC 移到 R25 之后或降低容值并实测；固件过采样不能修复振荡。
- PB5/PB6 的 5 V 电平域是否属 FT 引脚仍需查原厂脚表并实测；纯电池 VBUS=0 时 PB6 的实际电平/FLG 语义需实测。
- `docs/gpio-allocation.md` 仍记录六路 5 V 输出负载侧网络（PH2.0 pin1 接 VIN 而非 5V_CHn+）疑点，属硬件待确认项。
- 六路限流由 SY6280 硬件实现（RSET 3.9 kΩ，手册公式 Ilim≈6800/3900=1.744 A，保护点需按 RSET 曲线实测）；固件约 250 ms 周期只做电流监测/满轨标识，不做短路型快速关断。若产品要求固件过流切断，须先定阈值、响应和恢复语义。
- **绝对电流精度：** 分流电阻/INA 增益均约 ±1%，VREF 为 LDO 标称值且随温漂；零漂校准只在全关注入 0 V 共模，不能完全代表带载共模。当前测试板已用恒流 14/40/200/1500 mA 四点做台架标定，但可选系数仅对该板有效，不保证跨板或跨温度。v0.2.5 扫描改动后，呼吸灯动态工况尚未重新验证，因此不作为精度声明。

协议、日志、任务参数见 **[docs/ddcp-integration.md](docs/ddcp-integration.md)** 与 **[docs/firmware.md](docs/firmware.md)**。

许可证：[MIT](LICENSE)。WCH/FreeRTOS 上游文件保留各自版权声明。
