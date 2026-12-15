# 工具使用手册（Power 仓库）

> 适用对象：AiPi-MagicV1 Power 固件开发/测试。命令均在 WSL（Ubuntu 20.04）的 Power 仓库根目录执行：
> `cd ~/workspace/AiPi-MagicV1-Power`。
>
> **职责边界**：本仓库是 Power 板（CH32V203G6U6）固件。这里的 `tools/flash.sh`、`tools/gdbserver.sh`、`tools/monitor.sh`
> 只操作 Power 板（WCH-LinkE）。**不要用本仓库工具烧录、调试或修改主控 BL618 板；主控固件/OTA 由主控仓负责人操作。**
> `tools/ddcp_client.py` 只是 DDCP 设备侧/PC台架客户端，也不会烧录主控。

## 1. 构建

### 1.1 默认发布配置

```bash
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

产物：`build/AiPi-MagicV1-Power.elf`、`build/AiPi-MagicV1-Power.bin`。
默认 console/trace 关闭，上电输出全部关闭（`AXK_POWER_BOOT_ON_MASK=0`），六路校准系数为当前测试板的台架标定值（见 `User/axk_power_current.c` 的 `s_axk_cur_cal[]`）。

### 1.2 可选编译开关

```bash
# 台架ASCII命令台（正式固件禁止：DDCP USART2 会混入非JSON）
cmake -B build-bench -G "Unix Makefiles" -DAXK_POWER_BENCH_CONSOLE=ON
cmake --build build-bench -j

# 仅USART1增加最近一收一发trace（调试）
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON
cmake --build build-trace -j

# 无主控独立校准台：ADC/零漂校准完成后自动导通六路（mask=0x3F）
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63
cmake --build build-booton -j
```

- `AXK_POWER_BOOT_ON_MASK`：bit0~bit5 = CH1~CH6；默认 **0（正式上电全关）**。`63` 只用于已接好电源/负载的校准台。
- 对比实验才用：`-DAXK_ADC_SAMPLES=...`、`-DAXK_ADC_TRIM_DROP=0/2`（默认头文件为256、0；正式禁止去极值，实测会低估脉冲负载）。
- v0.2.4 正常读取固定为80轮×6路交错扫描（每路640有效样、约145ms窗口），不能用 `AXK_ADC_SAMPLES` 改变正常读取；该变量只影响启动零漂/外部ADC等 `read_trimmed` 路径。
- 默认RAM余量很小（约336B），开console/trace一起会接近/超出可用RAM，不建议叠加。

## 2. Power板烧录与SWD调试

### 2.1 `tools/flash.sh` — WCH-LinkE烧录（仅Power板）

前提：WCH-LinkE已接到WSL（`lsusb`可见 `1a86:8010`，并有 `/dev/ttyACM0` 等）；`openocd` 为WCH定制版且在PATH。

```bash
tools/flash.sh                                  # 烧默认 build/AiPi-MagicV1-Power.elf
tools/flash.sh build-booton/AiPi-MagicV1-Power.elf  # 烧指定固件（如自动导通校准台）
OPENOCD_SPEED=500 tools/flash.sh               # 信号差时降速
```

成功判据：输出 `flash size = 32kbytes`、`Programming Finished`、`Verified OK`、`Resetting Target`。脚本会校验后复位运行。**这不是 ISP/OTA 工具，不会也不能烧主控。**

### 2.2 `tools/gdbserver.sh` — OpenOCD GDB server

```bash
tools/gdbserver.sh &                          # 监听:3333，init + reset halt
tools/toolchain/bin/riscv-none-elf-gdb build/AiPi-MagicV1-Power.elf \
  -ex "target remote :3333" -ex "load" -ex "b main" -ex "c"
```

`OPENOCD_SPEED` 可调。注意SWD attach/reset会扰动目标运行状态，调试完重新上电或复位；不要与 `tools/monitor.sh` 同时开两个OpenOCD抢WCH-Link，除非monitor复用已有3333。

### 2.3 `tools/monitor.sh` — SWD周期观察遥测

```bash
tools/monitor.sh                              # 默认1s一行，Ctrl-C退出
INTERVAL=0.5 tools/monitor.sh                 # 刷新间隔（秒）
tools/monitor.sh build-booton/AiPi-MagicV1-Power.elf
```

需要WCH-LinkE、OpenOCD和随仓gdb。它每秒 `resume→halt→读` 一次，每次约停100ms，会扰动实时采样节拍，仅用于开发诊断，不能当计量/实时的在线监测。输出字段：

```text
MASK=0x.. FLG_RAW=.. CNT=.. MA=ch1,..,ch6 EXPIN=.. OVF=0x..
```

- `MA`：固件 `g_axk_telemetry.ma[]`（已应用每通道线性校准后的mA，动态瞬时）
- `EXPIN`：外部ADC还原输入mV；`OVF`：满轨位图
- 该脚本目前不打印 `ma_avg/ma_max/ma_min`（可通过GDB直接读 `g_axk_telemetry` 新字段）。

## 3. DDCP PC台架客户端 `tools/ddcp_client.py`

用途：直接对Power板USART2跑一遍完整DDCP会话，或作为主控驱动参考实现。

接线：Power USART2 `U36-5 EXT_TXD→USB-TTL RX`、`U36-3 EXT_RXD←USB-TTL TX`、GND共地；115200 8N1。**不要**把 `tools/flash.sh` 或用WCH-Link的日志口当DDCP口；`--port` 要填USB-TTL在WSL的节点。

```bash
python3 tools/ddcp_client.py --port /dev/ttyUSB0 --baud 115200
python3 tools/ddcp_client.py --port /dev/ttyUSB0 --timeout 1.0 --enable-ch
```

脚本固定执行：`initialize → tools/list → ping → 全部能力（1.1~1.6、1.7读、1.8 mask）→ 所有1.7 read索引 → 负例1.99`，逐条打印OK/ERR/FAIL并汇总。

**重要安全行为**：即使不加 `--enable-ch`，脚本也会对1.8写 `mask=0`（关闭六路全部输出）。所以在自动导通校准台（`m=3F`）上跑它会把输出关掉；`--enable-ch` 会逐路开/关后再将所有mask写0。需要保持输出时不要直接运行整套脚本，应改用单独报文或先确认负载安全。

`1.7 read` 索引（v0.2.4）：

| 索引 | 含义 |
|---:|---|
| 0~5 | CH1~CH6 每250ms周期快速扫描均值（动态瞬时，int16 mA） |
| 6 | U13 FLG（0正常或VBUS不在位，1故障）；只覆盖USB输入开关U13 |
| 7 | 外部ADC还原输入mV |
| 8 | 负载在位位图bit0..5（电流>7mA推断，非物理插入；当前状态） |
| 9 | 软件命令态掩码（`pwr mask`读这个；写掩码用1.8） |
| 10 | ADC正满轨位图 bit0..5电流、bit6外部ADC |
| 11 | 健康位图（时钟/ VBUS/校准/遥测/ADC/U13） |
| 12~17 | CH1~CH6 **最近12快照/约3s平均电流**（同一组快照的均值） |
| 18~23 | CH1~CH6 **同一3s窗口最大电流**（取12个快照瞬时均值中的最大值） |
| 24~29 | CH1~CH6 **同一3s窗口最小电流**（取12个快照瞬时均值中的最小值） |

所有只读电流项在快照未就绪/陈旧>750ms/该路ADC满轨时返回 `-32005`；索引越界（>29）返回 `-32002`。启动/重新校准后窗口未满时按已有样本计算（最小/最大也仅统计已有有效样本）。

## 4. 主机侧测试（不需要板卡）

### 4.1 `tools/host_tests/run.sh` — 纯算法断言

```bash
tools/host_tests/run.sh
```

用WSL gcc编译 `User/axk_power_math.c` + `tools/host_tests/power_math_test.c`（`-std=c99 -O2 -Wall -Wextra -Werror`），覆盖Q16平均、码→µV、µA换算、零漂、负值、tick向上取整、µA域每通道线性校准等。当前：**23项全部通过**。修改数学/校准公式后先跑它。

### 4.2 `tools/ddcp_selftest/run.sh` — DDCP应答形状断言

```bash
tools/ddcp_selftest/run.sh
```

主机gcc编译 `tools/ddcp_selftest/selftest.c` + `third_party/ddcp` 插件源码（无板卡），检查 `initialize`版本0.2.4、能力数8、`tools/list`别名`read 0-29`、握手前不ready、`ping`、未知工具-32601、范围错-32002、静默规则、坏JSON等。当前：**ALL PASS**（requests=9, errors=3, initialized=1, fails=0）。它只验证应答形状，不代表板卡实测；修改能力/版本号后要同步本文件期望。

### 4.3 自检/算法结果解读

- 主机算法通过 ≠ 实物精度通过：还受接线、分流/基准、INA共模失调、温度等影响。
- DDCP selftest通过 ≠ 主控驱动已修：主控侧属于主控仓职责；本仓库不负责、不操作主控烧录。

## 5. 文档镜像 `tools/sync-docs.sh`

```bash
tools/sync-docs.sh                       # 将 docs/*.md 镜像到默认Windows项目文档目录
tools/sync-docs.sh --check               # 只比较，不一致返回1
tools/sync-docs.sh /path/to/mirror        # 自定义镜像目录
```

带“以仓库为准”顶栏镜像到 `06_工程资产`。修改 `docs/*.md` 后运行 `tools/sync-docs.sh --check` 应全“已是最新”。本文件也会被同步为 `AiPi-MagicV1_Power_tools.md`。

## 6. 推荐日常顺序

```bash
# 1) 改代码后主机侧快速回归（不用板子）
tools/host_tests/run.sh
tools/ddcp_selftest/run.sh

# 2) 重建默认配置
cmake -B build -G "Unix Makefiles"; cmake --build build -j

# 3) 仅Power板烧录（WCH-LinkE）
tools/flash.sh

# 4) 仅在需要独立校准台时构建/烧录自动导通版本
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63
cmake --build build-booton -j
tools/flash.sh build-booton/AiPi-MagicV1-Power.elf

# 5) 文档镜像检查
tools/sync-docs.sh --check
```

## 7. 安全与已知边界

- **不要烧录/调试主控**：这不是本仓库工具或开发者的职责；OTA/主控固件由主控仓负责人处理。
- `AXK_POWER_BOOT_ON_MASK=63` 会在上电校准后自动给六路输出上电；只可在电源、负载、接线已确认的独立校准台使用。
- 正式发布默认上电全关、console/trace关闭、`AXK_ADC_TRIM_DROP_CNT=0`；不要把台架开关带入发布。
- `ddcp_client.py` 默认会把1.8 mask写成0而关断六路（见§3警告）。
- 当前 `s_axk_cur_cal[]` 为2026-12-15测试板恒流14/40/200/1500mA四点台架标定，有效范围约14~1500mA；换板/跨温区需重新标定，不做通用精度承诺。呼吸灯动态精度尚未在同一设置下与标准表最终确认。
- 旧 `tools/ddcp_selftest/README.md` 中更早的版本/字节数示例可能历史陈旧；以脚本实际输出和本手册§3/§4.2为准。
