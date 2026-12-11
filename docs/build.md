# 构建说明（WSL2 + 工具链子模块）

> 目标器：CH32V203G6U6（RV32IMAC，32 KB Flash / 10 KB SRAM）
> 构建机：WSL2 Ubuntu 20.04 x86_64（工具链为 Linux x64 预编译二进制，不能在 Windows 原生 shell 里跑）

## 1. 子模块

| 子模块 | 路径 | 仓库 | 用途 |
|---|---|---|---|
| 工具链 | `tools/toolchain` | <https://github.com/Ai-Thinker-AIoT/Ai-Thinker-WCH-Toolchain.git> | xPack GNU RISC-V Embedded GCC 12.5.0（binutils 2.45），前缀 `riscv-none-elf-` |
| 协议 | `third_party/ddcp` | <https://github.com/Ai-Thinker-AiPi/AiPi-Magic-DDCP.git> | DDCP 设备-插件协议（仓库当前只有 LICENSE，协议层待接入） |

首次检出：

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
bash tools/toolchain/setup.sh        # 只校验存在性/版本，不改 shell 配置
```

已有克隆（或缺子模块时）：

```bash
git submodule update --init --recursive
```

> 工具链完整目录必须保留，`libexec/gcc/.../cc1`、`riscv-none-elf/bin/{as,ld}` 都在里面；
> 只拷 `bin/` 是不行的。协议子模块当前为空，未初始化也不影响编译。

## 2. 构建

```bash
cd ~/workspace/AiPi-MagicV1-Power
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

CMake 会自动使用 `tools/toolchain/bin` 下的工具链；也可以覆盖：

```bash
# 用别处的工具链（例如 MRS 自带的 riscv-wch-elf-）
cmake -B build -DTOOLCHAIN_DIR=/opt/xxx -DTOOLCHAIN_PREFIX=riscv-none-elf-
# 临时改 ISA
cmake -B build -DMARCH=rv32imac_zicsr_zifencei
```

产物（`build/`）：

| 文件 | 用途 |
|---|---|
| `AiPi-MagicV1-Power.elf` | 带调试信息，给 SWD/GDB 用 |
| `AiPi-MagicV1-Power.hex` | Intel HEX，烧录用 |
| `AiPi-MagicV1-Power.bin` | 裸二进制 |
| `AiPi-MagicV1-Power.map` / `.lst` | 链接映射 / 反汇编，查内存与指令用 |
| `compile_commands.json` | clangd / IDE 索引 |

## 3. 与上游 MounRiver 模板的差异

源码从 CH32V203 FreeRTOS 模板工程导入，为在本工具链 + 本板芯片上跑通，做了 4 处必要改动：

| # | 项 | 上游 | 现在 | 原因 |
|---|---|---|---|---|
| 1 | ISA 字符串 | `-march=rv32imacxw` | `-march=rv32imac_zicsr_zifencei` | xPack 是**上游 GCC**，没有实现 WCH 的 `xw` 厂商扩展，也不支持旧式把 `zicsr` 隐在 `i` 里的写法；`csrr/csrw`、`fence.i` 分别要求 `zicsr`、`zifencei`。本固件不使用 `xw` 的硬件压栈/中断尾链特性 |
| 2 | 链接脚本 | `Ld/Link.ld` 选 64K Flash / 20K RAM 档（K8/C8/G8/F8） | 32K Flash / **10K RAM** 档（F6/G6/C6） | 板上是 **G6U6**（32K/10K）；按 20K 链接会用到不存在的 RAM |
| 3 | FreeRTOS 堆 | `configTOTAL_HEAP_SIZE = 12 KB` | **5 KB** | 12 KB 在 10 KB SRAM 的片子上不可能成立；功能代码进来后又从 6 KB 压到 5 KB |
| 4 | 构建方式 | MounRiver Studio / Windows CMake | CMake + 工具链子模块（Linux/WSL） | 团队统一在 WSL 开发，`tools/toolchain` 免安装 |

`printf` 仍是模板自带的实现：`DEBUG_UART1`（PA9 = USART1_TX，115200），与板上 `LOG_TXD` 一致。

## 4. RAM/Flash 预算（含板级功能代码）

```
FLASH 25588 B / 32768 B  (78%)       .text 25432 + .data 156   （含 DDCP 报文层 + 插件实现 ≈6.9 KB）
RAM:  .data 156 + .bss 7304 + .stack 1536 = 8996 B / 10240 B (88%)
```

- 栈 2 KB 由链接脚本固定在 RAM 顶部（`__stack_size = 2048`），FreeRTOS 中断栈复用同一段；
- 堆 **5120 B** 在 `.bss` 里（`ucHeap`）：idle（256 字）+ `pwr_status`（384 字）+ `pwr_bus`（256 字）
  + TCB，实测空闲 608 B（DDCP 插件占 564 B，已从堆回收 512 B）；`configUSE_TIMERS=0`（省 1 KB 堆与 timer 任务）；
- 已开 `configCHECK_FOR_STACK_OVERFLOW=2` + `vApplicationStackOverflowHook`（打印任务名后复位）、
  `configUSE_MALLOC_FAILED_HOOK`、`INCLUDE_uxTaskGetStackHighWaterMark`；状态任务每 30 s 打一行
  `[STK] status=<空闲字> bus=<空闲字> heap=<字节>`（每 10 s 一行），实测 status 余 194/384 字、bus 余 214/256 字；
- **IWDG 2 s 兜底**（LSI 40 kHz / 64 × 1250），状态任务每 250 ms 喂狗：任务饿死或外设挂死会自动复位；
- 分帧层双缓冲 2 × 513 B 常驻 `.bss`，是静态 RAM 的第二大块；
- **链接器会做区间重叠检查**：`.bss` 长到顶到 `.stack` 会直接报
  `section .stack VMA [...] overlaps section .bss VMA [...]`，不会静默越界（实测踩过一次）。

余量约 0.7 KB，加功能时优先考虑：减堆、缩短任务栈、或把 512 B 行缓冲改成按需分配。

## 5. 烧录与调试（WCH-LinkE + OpenOCD）

**硬件**：SWD 已引出到板上焊盘（SWDIO/PA13、SWCLK/PA14、GND，必要时 NRST）。
WCH-LinkE 已映射进 WSL：`lsusb` 可见 `1a86:8010 QinHeng Electronics WCH-Link`。
WSL 里装的是 **WCH 定制版 OpenOCD**（带 `wlinke` 适配器、`sdi` 传输和 `wch_riscv` flash 驱动），
目标脚本用 `target/wch-riscv.cfg`。

**烧录**：

```bash
cmake --build build -j                       # 先出 elf
tools/flash.sh                               # 默认烧 build/AiPi-MagicV1-Power.elf
tools/flash.sh path/to/other.elf             # 指定固件
OPENOCD_SPEED=500 tools/flash.sh             # 信号不好时降速（默认 2000 kHz）
cmake --build build --target flash           # 与上面等价
```

脚本做的事：`program <elf> verify reset exit` —— 烧写、逐段校验、复位运行。

**调试**：

```bash
tools/gdbserver.sh &                         # OpenOCD 监听 :3333（reset halt）
tools/toolchain/bin/riscv-none-elf-gdb build/AiPi-MagicV1-Power.elf \
    -ex "target remote :3333" -ex "load" -ex "b main" -ex "c"
```

**排错**（实测过一次）：

| 现象 | 原因 | 处置 |
|---|---|---|
| `WCH-Link failed to connect with riscvchip` | 目标未上电 / SWD 没接 / SWDIO-SWCLK 反 / NRST 被拉死 | 先给板子上电并量 3V3；核对 SWDIO↔SWDIO、SWCLK↔SWCLK、GND 共地；必要时接 NRST |
| `lsusb` 里看不到 `1a86:8010` | WCH-LinkE 没映射进 WSL | Windows 侧 `usbipd list` → `usbipd attach --wsl` |
| 能识别适配器但连不上、降速仍失败 | 芯片在低功耗/复位被外部保持，或线太长 | `OPENOCD_SPEED=500`；缩短 SWD 线；检查 R21/C15 复位电路 |
| 烧录/校验失败、读不出 Flash | 芯片开启了读保护（代码保护） | 先解除读保护（WCH-LinkUtility 或 ISP 工具，**会全片擦除**），再烧录 |
| 串口日志全是乱码（但字节数看着对） | `SystemCoreClock` 与实际时钟不一致 → 实际波特率不是 115200 | 用 `tools/monitor.sh` 或读 `RCC_CFGR0` 核对时钟；本板 HSE 未起振，实际 120 MHz |

**日志口（可选，USART1 / PA9 / 115200 8N1）**

接法：板子 PA9（LOG_TXD）→ WCH-Link 的 **RX** 针，Link GND ↔ 板 GND。
若读到「字节数随设定波特率线性增长、内容无结构」，基本可判定 **RX 悬空**（Link 在按自身波特率对噪声分帧），先查是否接到了 Link 的 TX 针或飞线没通。Link 本体可回环自检：

```bash
# 短接 Link 的 TX 与 RX 两根针后执行，应回显 LOOPBACK
stty -F /dev/ttyACM0 115200 raw -echo
(printf 'LOOPBACK' > /dev/ttyACM0 & timeout 1 cat /dev/ttyACM0)
```
