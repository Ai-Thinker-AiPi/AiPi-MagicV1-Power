# 构建与烧录（WSL2 + CMake + 工具链子模块）

> 目标器：CH32V203G6U6（RV32IMAC，32 KB Flash / 10 KB SRAM）
> 构建机：WSL2 Ubuntu 20.04 x86_64（Linux x64 工具链，不在 Windows 原生 shell 跑）
> 更新：2026-12-15（固件 v0.2.5）

## 1. 子模块

| 子模块 | 路径 | 仓库 | 用途 |
|---|---|---|---|
| 工具链 | `tools/toolchain` | Ai-Thinker-WCH-Toolchain | xPack GNU RISC-V Embedded GCC 12.5.0（prefix `riscv-none-elf-`） |
| 协议 | `third_party/ddcp` | AiPi-Magic-DDCP | DDCP v1.5.2，`a03a856`，已接入插件（8 条能力） |

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
git submodule update --init --recursive
```
工具链必须完整保留 `libexec/gcc/.../cc1`、`riscv-none-elf/bin/{as,ld}` 等，不可只拷 `bin/`。

## 2. 构建

```bash
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

默认是正式/台架通用配置：**console 关闭、debug trace 关闭**。可选台架构建（仅调试，不要作为发布固件）：

```bash
# 仅台架 ASCII 命令台（help/stat/ch/mask/adc/cal；与 DDCP 共 USART2，会输出非 JSON）
cmake -B build-bench -G "Unix Makefiles" -DAXK_POWER_BENCH_CONSOLE=ON
cmake --build build-bench -j

# 仅打开 USART1 的最近一收一发 trace（缓冲从 96 改 80 B×4，省 RAM）
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON
cmake --build build-trace -j

# 无主机独立校准台：上电零点校准完成后自动导通六路(bitmask 0x3F)
# 仅用于已确认接好负载/电源的测试台！正式默认 AXK_POWER_BOOT_ON_MASK=0 保持全关
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63 -DAXK_POWER_BENCH_CALIBRATION=ON
cmake --build build-booton -j
```
默认与单独选项的构建均验证通过；同时开两个选项也恰好能链接但只余约 56 B RAM，不建议长稳用。

可覆盖工具链/ISA（仅用于调试）：
```bash
cmake -B build -G "Unix Makefiles" -DTOOLCHAIN_DIR=/opt/xxx -DTOOLCHAIN_PREFIX=riscv-none-elf-
cmake -B build -G "Unix Makefiles" -DMARCH=rv32imac_zicsr_zifencei
```
CMake 自动用 `tools/toolchain/bin` 下的工具链。与上游模板的差异：`-march=rv32imac_zicsr_zifencei`（xPack 不支持 WCH xw 扩展）、链接脚本 32K Flash/10K RAM、heap 4608 B、CMake 替代 MounRiver。

## 3. 资源占用（2026-12-14 重新构建的默认 ELF，实测自 size）

| 项 | 值 |
|---|---:|
| Flash `.bin` | **30924 B / 32768 B = 94.4%**，余 1844 B |
| `.data` | 156 B |
| `.bss`（readelf，不含 `.stack`） | 8212 B |
| `.stack` | 1536 B（链接脚本 `__stack_size=1536`，与 ISR 共用） |
| **RAM 已用** | **156+8212+1536=9904 /10240 B = 96.7%，余 336 B** |
| FreeRTOS heap（`ucHeap`） | 4608 B（heap_4） |
| 默认 RAM 大对象 | 2×513 B RX 双缓冲、768 B TX 环、564 B `s_axk_ddcp_plugin`、312 B newlib `__sf`、92 B 遥测、约180 B 12点×6路滑动平均状态等 |

- 三任务：idle 128 字（`configMINIMAL_STACK_SIZE`）、`pwr_status` 320 字、`pwr_bus` 512 字；
  `configUSE_TIMERS=0`、tick 200 Hz、`AXK_LOW_POWER=1` 空闲 WFI。
- **动态堆**：静态核算约剩 360 B（ucHeap 对齐损失8 B、heap_4块头16 B；3 TCB×112 B=336 B；三栈块1296+2064+528=3888 B；合计4224 → 4584-4224=360 B）。**2026-12-14 21:29（v0.2.1）上板实测 `heap=368 min=368 bytes`**（与静态推算同量级），没有余量再加新任务/大缓冲。
- `[STK] status=%u bus=%u heap=%u min=%u bytes`（每10 s）：**status/bus 单位是字（高水位余量），heap/min 是字节**。
  v0.2.1（普通256+12点平均）实测空闲水位：`status=106 bus=256 heap=368 min=368 bytes`，即 status 剩106/320字、bus剩256/512字。
  这是空闲负载水位，仍需补最坏路径（tools/list、512 B 最大请求、错误应答、全部 read）压力后复核且留≥25%余量再缩栈；
  旧文档的“空闲608 B/状态384字/总线256字”等是旧构建数据，已废弃。
- v0.2.5 模型：正常读取每250ms周期64轮×6路×（1丢弃+8有效）≈116ms；加上外部ADC约14ms+打印。日志`I=`为512样快速均值，`A=`为12快照≈3s均值。本板µA校准系数在`s_axk_cur_cal[]`，仅`AXK_POWER_BENCH_CALIBRATION=ON`编入。
- 可选台架选项成本（v0.2.5实测GNU size）：默认 `30768/156/9748`；console `31888/156/9896`（RAM余188B）；trace缩短为32B后 `31124/156/9908`（RAM余176B）；两者同开 `32244/156/10056`（仅余28B，可链接但只可短时调试）。默认发布必须两者OFF且BENCH_CALIBRATION OFF。
- 编译器：CMake 仅 `-Wunused`（未默认 -Wall/-Wextra）；严格手测 `-Wall -Wextra -Wshadow -Wundef` 对 User+DDCP 源码无警告。
  `Get_CalibrationValue` 等库函数会带入 newlib `_close/_fstat/...` 5 条“not implemented”链接警告，是 nano.specs 固有，不是本次代码警告。
- 命名宏 `AXK_POWER_DDCP_IDLE_MS` 已与第三方 `AXK_DDCP_IDLE_MS` 隔离，不再重定义警告。

## 4. 主机侧回归（不需要板子）

```bash
bash tools/host_tests/run.sh     # 纯整数 V→I/过采样/tick 断言；gcc -std=c99 -Wall -Wextra -Werror
bash tools/ddcp_selftest/run.sh  # DDCP v1.5.2 插件应答/错误码断言；能力表别名与固件一致
ctest --test-dir <ddcp build>    # 上游 ddcp_core/ddcp_plugin 2/2（子模块单独 CMake）
```
selftest 是断言式（FAIL则退出1），不再是只打印；但仍为 host stub 能力，不替代真实固件/上板。

## 5. 烧录/调试（WCH-LinkE + WCH 定制 OpenOCD）

硬件：SWD 焊盘 SWDIO/PA13、SWCLK/PA14、GND（必要时 NRST）；WCH-LinkE 映射进 WSL 后 `lsusb` 可见 `1a86:8010`。
```bash
cmake --build build -j
tools/flash.sh                         # 默认烧 build/AiPi-MagicV1-Power.elf，program/verify/reset
OPENOCD_SPEED=500 tools/flash.sh       # 信号差降速（默认 2000 kHz）
cmake --build build --target flash
tools/gdbserver.sh &                   # :3333 reset halt
tools/monitor.sh                       # SWD 实时读 g_axk_telemetry/OVF（见脚本）
```
排错：`WCH-Link failed to connect with riscvchip` 查供电/接线/共地；`lsusb` 不见 Link 查 usbipd attach；
连接/校验失败可降速、短接线、检查 NRST/读保护；日志乱码先按启动横幅确认 SYSCLK 与应用实际时钟；
PA9 单向日志需接 WCH-Link RX；若读到的只是噪声先查 RX 接线（可 TX-RX 短接做 loopback）。
`AXK_LOW_POWER=1` 的 WFI 节电收益未实测；用 `AXK_LOW_POWER=0` 对照表测 VIN 电流。

## 6. 当前硬件边界（详见 firmware.md 与评审报告）

- INA180 数据手册最大容性负载 1 nF；本板网表把 C48 等 100 nF 直接接在 U23 OUT 节点（R25 的放大器侧），
  存在振荡/不稳风险，需改板确认；固件只能过采样不能修复。
- PB5/PB6 5V 电平域/纯电池时 FLG 需实测；六路 PH2.0 输出与5V_CHn+网络需按 gpio-allocation 待确认项收口。
