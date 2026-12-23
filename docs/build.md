# 构建与烧录（WSL2 + CMake + 工具链子模块）

> **发布编号**：首次公开发布统一使用 **v0.1.0**；下文历史条目中的 v0.2.x 为首次发布前的开发迭代内部编号。

> 目标器：CH32V203G6U6（RV32IMAC，32 KB Flash / 10 KB SRAM）
> 构建机：WSL2 Ubuntu 20.04 x86_64（Linux x64 工具链，不在 Windows 原生 shell 跑）
> 更新：2026-12-23（固件 v0.1.0：插拔判定改“电流变化量+短窗确认”；DDCP v1.6.3+local-fixes + LTO）

## 1. 子模块

| 子模块 | 路径 | 仓库 | 用途 |
|---|---|---|---|
| 工具链 | `tools/toolchain` | Ai-Thinker-WCH-Toolchain | xPack GNU RISC-V Embedded GCC 12.5.0（prefix `riscv-none-elf-`） |
| 协议 | `third_party/ddcp` | AiPi-Magic-DDCP | DDCP **v1.6.3 + 本地修复**，分支 `fix/plugin-tools-stack-scratch` 提交 `72a6081`（含 b7f95db 分页scratch上限 + manifest编译开关），已接入8条能力+元数据+分页；**Power Flash预算关闭manifest应答** |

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

# 仅打开 USART1 的最近一收一发 trace（v0.2.5起单缓冲32 B×4，省 RAM）
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON
cmake --build build-trace -j

# 无主机独立校准台：上电零点校准完成后自动导通六路(bitmask 0x3F)
# 仅用于已确认接好负载/电源的测试台！正式默认 AXK_POWER_BOOT_ON_MASK=0 保持全关
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63 -DAXK_POWER_BENCH_CALIBRATION=ON
cmake --build build-booton -j
```
默认与单独选项的构建均验证通过；v0.1.0下同时开两个调试选项仍可链接但只余 4 B RAM，不建议长稳用。

### 2.1 GitHub Actions 自动编译（debug + release hex）

`.github/workflows/build-firmware.yml` 在 push `master`/tag `v*`、pull request 或手动 `workflow_dispatch` 时，用仓库固定的工具链与 DDCP 子模块构建两个配置并上传 `.hex`：

| 配置 | CMake 选项（其余同正式） | 用途 |
|---|---|---|
| `release` | `AXK_POWER_BENCH_CONSOLE=OFF`、`AXK_POWER_DEBUG_TRACE=OFF` | 正式发布，console/trace关闭、上电全关、无单板校准系数 |
| `debug` | `AXK_POWER_BENCH_CONSOLE=ON`、`AXK_POWER_DEBUG_TRACE=ON` | 仅调试：台架ASCII命令台（USART2）+ USART1最近一收一发trace；同开仅余约4B RAM，DDCP的USART2会混入非JSON，禁止正常发布/长稳 |

- 工作流产物：Actions Artifact `AiPi-MagicV1-Power_v<固件版本>_hex`，含 `AiPi-MagicV1-Power_v<版本>_release.hex`、`..._debug.hex`、`SHA256SUMS.txt`。
- 手动分发已有 Release：`workflow_dispatch` 的 `release_tag` 填已有 tag（如 `v0.1.0`）；push `v*` tag 时自动创建/更新对应 Release并 `--clobber` 上传两份 hex 与校验文件（需workflow `contents: write` 权限，已声明）。
- 两个配置均强制 `AXK_POWER_BENCH_CALIBRATION=OFF`、`AXK_POWER_BOOT_ON_MASK=0`；工具链/DDCP由 `.gitmodules` 固定提交，CI日志会打印 `riscv-none-elf-gcc --version` 与 `git submodule status --recursive`。

可覆盖工具链/ISA（仅用于调试）：
```bash
cmake -B build -G "Unix Makefiles" -DTOOLCHAIN_DIR=/opt/xxx -DTOOLCHAIN_PREFIX=riscv-none-elf-
cmake -B build -G "Unix Makefiles" -DMARCH=rv32imac_zicsr_zifencei
```
v0.2.9起默认给C编译与链接加 **`-flto`**：DDCP v1.6起结构体/协议元数据增大，v0.2.8关LTO实测超Flash 928 B；LTO后v0.1.0默认bin 30792 B（余1976 B）。

CMake 自动用 `tools/toolchain/bin` 下的工具链。与上游模板的差异：`-march=rv32imac_zicsr_zifencei`（xPack 不支持 WCH xw 扩展）、链接脚本 32K Flash/10K RAM、heap 4608 B、CMake 替代 MounRiver。

## 3. 资源占用（2026-12-23 v0.1.0默认 ELF，实测自 size）

| 项 | 值 |
|---|---:|
| Flash `.bin` | **30792 B / 32768 B = 94.0%**，余 1976 B |
| `.data` | 156 B |
| `.bss`（readelf，不含 `.stack`） | 8236 B |
| `.stack` | 1536 B（链接脚本 `__stack_size=1536`，与 ISR 共用） |
| **RAM 已用** | **156+8236+1536=9928 /10240 B = 97.0%，余 312 B** |
| FreeRTOS heap（`ucHeap`） | 4608 B（heap_4） |
| 默认 RAM 大对象 | 2×513 B RX 双缓冲、768 B TX 环、568 B `s_axk_ddcp_plugin`(v1.6.3结构568B)、312 B newlib `__sf`、92 B 遥测、约172 B 12点×6路滑动平均状态等 |

- 三任务：idle 128 字（`configMINIMAL_STACK_SIZE`）、`pwr_status` 320 字、`pwr_bus` 512 字；
  `configUSE_TIMERS=0`、tick 200 Hz、`AXK_LOW_POWER=1` 空闲 WFI。
- **动态堆**：静态核算约剩 360 B（ucHeap 对齐损失8 B、heap_4块头12 B；3 TCB×112 B=336 B；三栈块1296+2064+528=3888 B；合计4224 → 4584-4224=360 B）。**2026-12-14 21:29（v0.2.1）上板实测 `heap=368 min=368 bytes`**（与静态推算同量级），没有余量再加新任务/大缓冲。
- `[STK] status=%u bus=%u heap=%u min=%u bytes`（每10 s）：**status/bus 单位是字（高水位余量），heap/min 是字节**。
  v0.2.1（普通256+12点平均）实测空闲水位：`status=106 bus=256 heap=368 min=368 bytes`，即 status 剩106/320字、bus剩256/512字。
  这是空闲负载水位，仍需补最坏路径（tools/list、512 B 最大请求、错误应答、全部 read）压力后复核且留≥25%余量再缩栈；
  旧文档的“空闲608 B/状态384字/总线256字”等是旧构建数据，已废弃。
- v0.1.0模型：正常读取每250ms周期64轮×6路×（1丢弃+8有效）≈116ms；加上外部ADC约14ms+打印。日志`I=`为512样快速均值，`A=`为12快照≈3s均值。本板µA校准系数在`s_axk_cur_cal[]`，仅`AXK_POWER_BENCH_CALIBRATION=ON`编入。
- v0.2.9栈优化：CMake传`AXK_DDCP_PLUGIN_PAGE_MAX=3U`，DDCP `axk_ddcp_plugin_reply_tools()`的栈scratch从`tool_t tools[8]`(784B)变`tools[3]`(294B)，按行宽自适应减页，线格式仍496/496/345B三页。实测LTO `axk_ddcp_plugin_handle`帧 1008→512B；上板 `[STK] status=94 bus=224 heap=368 min=368`（bus余224/512字=43.8%，此前100字/19.5%）。heap不变，静态RAM不变。
- v0.2.10插拔识别：`AXK_PLUG_QUIET`8→2，低电流连续2快照≈0.5s清位（原≈2s）；插入仍>7mA即上报，总线任务每5ms服务事件。主控UI侧1s刷新/遥测轮询延迟不属Power固件，由主控仓处理。
- v0.2.11：同步DDCP v1.6.3（工具结构/NC语义/manifest/get新API）；由于v1.6.3默认manifest构造代码+8字段1200B数据超出32KB Flash（实测默认链接溢出136B），DDCP插件增加编译开关`AXK_DDCP_PLUGIN_ENABLE_MANIFEST`，Power置0：不编译manifest应答，manifest/get回未知方法-32601，主机按规范退回generic。tools/list元数据/分页/working_current/NC解析仍保留。默认bin30312B；RAM+4B（plugin_t manifest指针）余332B。上游v1.6.3默认manifest=1，其完整ctest须2/2通过。
- v0.2.11 DDCP v1.6.3：`serverInfo.name="power"`,显示名`power.ch1..6`/`power.read`/`power.mask`；全部8条能力声明实测`working_current=20`mA；全字段`tools/list`自动分3页（496/496/345 B），每页带nextCursor；旧v1.5主控需升级到支持游标的v1.6+客户端。
- v0.2.12：`AXK_PLUG_QUIET=2`保持；主机通过tools/call写1.1~1.6或1.8时静默处理插拔通知。r1发现该初版还会清/静默置read8，导致主控UI把上电误判device inserted并重握手。
- v0.2.13（撤回，未烧录）：曾冻结read8/无限suppress；团队评审发现read8非当前真实状态、初始化窗内真实插拔永久漏报、P=1重开延迟假拔出，已否决。
- v0.2.14初版（未烧录）：四态/宿主测试首版；复审发现INIT高低计数混用、旧pending事件跨host控电未失效、poll误用实时mask等问题，未签收。
- v0.2.15：修复INIT高/低方向分别清零计数并补交替测试（宿主51 checks）；命令变化清changed位pending；cur新增commanded_mask与ma同源，poll实时mask不一致整帧丢弃；console成功写也走统一note。采用四态OFF/INIT/ABSENT/PRESENT：控电OFF静默清read8不报拔出，ON进INIT静默建基线不报插入；boot-on同规则；BASE后>7/<5各连续2拍才报边沿；5~7mA保持/未知；read8为当前已确认在位level，不是锁存。（该条为v0.2.15文档时状态；2026-12-23只读复核主控已提交`69daf0f`，通知为插拔权威、read8只作level，本机HEAD`94b07c1`有本地未提交改动；本次未做主控回归/端到端实测。）
- v0.2.15实测 size：默认 `30608/156/9764`（bin30764）；console `31836/156/9912`（RAM余172B，bin31992）；trace `30988/156/9924`（RAM余160B，bin31144）；两者同开 `32216/156/10072`（仅余12B，bin32372）；台架标定 `31144/156/9764`（bin31300）。默认发布必须两者OFF且BENCH_CALIBRATION OFF。
- v0.1.0：插拔判定从绝对门限（>7mA/<5mA）改为**电流变化量 + 短窗确认**。每路Q4定点参考基线只增7B（状态整体26B，旧19B）；无候选时1/8 EMA缓跟漂移，候选等待期间冻结，确认时跳到新电平。ABSENT 相对基线 ΔI≥+3mA 连续2拍→PRESENT/value1；PRESENT 相对基线 ΔI≤-3mA且当前≤2mA空载带连续2拍→ABSENT/value0。绝对电流仅用于ON初始化静默分档（基线≥3mA算有载），OFF/INIT/控电静默规则不变。2拍=250ms×2≈0.5s；按节拍估算跨采样边界/扫描稀释最坏约0.6~0.8s仍<1s（未实机测时，非承诺）。单次尖峰/交替毛刺清候选；类呼吸灯6~17mA自身起伏不再当拔出（拔出须落回≤2mA空载带）。门限/空载带是可标定宏`AXK_PLUG_DELTA_MA`/`AXK_PLUG_IDLE_MA`，低于DELTA的变化与噪声不可区分；3mA为待实测标定初值。宿主`plug_state_test` **80 checks**。**2026-12-23实板TR-POWER-002 PASS（限定范围）**：烧录启动v0.1.0后，CH2均值6.3mA/3~11mA动态负载在位约38分半、9399个ON快照假事件0；同一前82s实采电流离线回放旧v0.2.15真实C状态机误报30次。主机`pwr off 2`/`pwr on 2`通知0、read8 mask 0x02→0x00→0x02、cmd 0x03→0x01→0x03。物理拔出4→0→0mA、插回0→5→5mA，各恰1条value0/value1；首变化快照→主控日志：拔出253ms、插回466ms（计入采样相位上界约0.50s/0.72s，均<1s）。插回前两拍5mA<旧7mA门限仍确认插入。仅单负载单次，不覆盖3mA边界/恒流扫描/多通道/重复循环/长稳。
- v0.1.0实测 size：默认 `30636/156/9772`（bin30792，RAM余312B）；console `31864/156/9920`（RAM余164B，bin32020）；trace `31020/156/9932`（RAM余152B，bin31176）；两者同开 `32244/156/10080`（仅余4B，bin32400）；台架标定 `31056/156/9772`（bin31212）。默认发布必须两者OFF且BENCH_CALIBRATION OFF。
- 编译器：CMake 仅 `-Wunused`（未默认 -Wall/-Wextra）；严格手测 `-Wall -Wextra -Wshadow -Wundef` 对 User+DDCP 源码无警告。
  `Get_CalibrationValue` 等库函数会带入 newlib `_close/_fstat/...` 5 条“not implemented”链接警告，是 nano.specs 固有，不是本次代码警告。
- 命名宏 `AXK_POWER_DDCP_IDLE_MS` 已与第三方 `AXK_DDCP_IDLE_MS` 隔离，不再重定义警告。

## 4. 主机侧回归（不需要板子）

```bash
bash tools/host_tests/run.sh     # 纯整数 V→I/过采样/tick 断言；gcc -std=c99 -Wall -Wextra -Werror
bash tools/ddcp_selftest/run.sh  # DDCP v1.6 元数据/分页/错误码断言；别名与固件一致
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
