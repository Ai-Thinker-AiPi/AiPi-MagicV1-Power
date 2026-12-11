# 构建说明（WSL2 + 工具链子模块）

> 目标器：CH32V203G6U6（RV32IMAC，32 KB Flash / 10 KB SRAM）
> 构建机：WSL2 Ubuntu 20.04 x86_64（工具链为 Linux x64 预编译二进制，不能在 Windows 原生 shell 里跑）

## 1. 工具链

工具链以 git 子模块形式挂在本仓库下：

| 项 | 值 |
|---|---|
| 子模块路径 | `tools/toolchain` |
| 仓库 | <https://github.com/Ai-Thinker-AIoT/Ai-Thinker-WCH-Toolchain.git> |
| 版本 | xPack GNU RISC-V Embedded GCC 12.5.0（binutils 2.45） |
| 可执行前缀 | `riscv-none-elf-` |

首次检出：

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
bash tools/toolchain/setup.sh        # 只校验存在性/版本，不改 shell 配置
```

已有克隆（或缺工具链时）：

```bash
git submodule update --init --recursive
```

> 工具链完整目录必须保留，`libexec/gcc/.../cc1`、`riscv-none-elf/bin/{as,ld}` 都在里面；
> 只拷 `bin/` 是不行的。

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

源码从 CH32V203 FreeRTOS 模板工程导入（见 `README.md` §4），为在本工具链 + 本板芯片上跑通，做了 4 处必要改动：

| # | 项 | 上游 | 现在 | 原因 |
|---|---|---|---|---|
| 1 | ISA 字符串 | `-march=rv32imacxw` | `-march=rv32imac_zicsr_zifencei` | xPack 是**上游 GCC**，没有实现 WCH 的 `xw` 厂商扩展，也不支持旧式把 `zicsr` 隐在 `i` 里的写法；`csrr/csrw`、`fence.i` 分别要求 `zicsr`、`zifencei`。本固件不使用 `xw` 的硬件压栈/中断尾链特性 |
| 2 | 链接脚本 | `Ld/Link.ld` 选 64K Flash / 20K RAM 档（K8/C8/G8/F8） | 32K Flash / **10K RAM** 档（F6/G6/C6） | 板上是 **G6U6**（32K/10K）；按 20K 链接会用到不存在的 RAM |
| 3 | FreeRTOS 堆 | `configTOTAL_HEAP_SIZE = 12 KB` | **6 KB** | 12 KB 在 10 KB SRAM 的片子上不可能成立 |
| 4 | 构建方式 | MounRiver Studio / Windows CMake | CMake + 工具链子模块（Linux/WSL） | 团队统一在 WSL 开发，`tools/toolchain` 免安装 |

`printf` 仍是模板自带的实现：`DEBUG_UART1`（PA9 = USART1_TX，115200），与板上 `LOG_TXD` 一致。

## 4. RAM/Flash 预算（当前模板）

```
FLASH 14436 B / 32768 B  (44%)
RAM:  .data 148 + .bss 7112 + .stack 2048 = 9308 B / 10240 B (91%)
```

- 栈 2 KB 由链接脚本固定在 RAM 顶部（`__stack_size = 2048`），FreeRTOS 中断栈复用同一段；
- 堆 6 KB 在 `.bss` 里（`ucHeap`），idle/timer/两个 demo 任务各 256 words 从堆里分配，实际用掉约 4.3 KB；
- 留给业务代码的静态 RAM 余量约 0.9 KB，加功能时优先减任务栈或堆。

## 5. 烧录与调试（待定）

板子用 SWD（PA13/PA14）烧录，需要 WCH-Link/WCH-LinkE 一类的调试器。

⚠️ 原理图当前 `SWDIO`/`SWCLK` 只有网络标号，没有排针或测试点（见
[gpio-allocation.md §六-④](gpio-allocation.md)）；首版烧录前要先确认板上有 SWD 测试盘，或用
WCH-Link 的 SWD 探针接触 QFN 焊盘。烧录命令待调试器方案确定后补。
