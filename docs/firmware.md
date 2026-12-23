# 固件说明（v0.2.16，2026-12-23）

> 适用：AiPi-MagicV1 Power 板（CH32V203G6U6，32 KB Flash / 10 KB SRAM）
> 日志口 USART1 / PA9 / 115200（只发不收）；插件总线 USART2 / PA2-PA3 / 115200 8N1
> v0.2.0 修复评审问题；v0.2.1 加12点/3s滑动平均并否决去极值；**v0.2.2 正常读取改80轮×6路交错扫描（每路640样覆盖约145ms）**；**v0.2.3 加每通道恒流四点系统级线性校准**（`s_axk_cur_cal[]`）；**v0.2.4 DDCP新增同一3s窗口最大/最小电流（read18~29）**；**v0.2.5扫描降为64轮/512样、加命令态中途切换作废、默认不启用单板台架系数、低端连续映射、trace缩短到32B恢复可链接**；**v0.2.9升级DDCP v1.6.1元数据/分页+分页栈优化、working_current实测20mA，serverInfo.name=power、显示名power.chN/power.read/power.mask，启用LTO适配Flash**；**v0.2.10插拔识别加速：拔出连续低电流由8快照≈2s改为2快照≈0.5s**；**v0.2.11同步DDCP v1.6.3（工具/NC/manifest新API；Power因32KB Flash预算关闭manifest应答）**；**v0.2.15主机tools/call控电不产生插拔事件**；**v0.2.16插拔判定改“相对基线的电流变化量+2拍确认”（Δ≥3mA，拔出须落回≤2mA空载带，不再用7/5mA绝对门限）**。硬件待确认项见末尾。

## 1. 驱动分层

```
应用（main / DDCP 映射 axk_power_ddcp / 可选台架 console）
  ├── axk_power_ch       六路开关的命令态、校准互斥锁、VBUS 感知、U13 FLG
  ├── axk_power_current  零漂校准、交错高速扫描→Q16换算、每通道线性校准、12点/3s滑动平均、原子遥测快照
  ├── axk_power_math     纯整数 V→I 换算与 tick 向上取整（宿主可单测）
  ├── axk_power_adc      ADC1 硬件配置、WCH 硬件校准补偿、换道丢弃、批量平均（可选去极值实验）
  └── axk_ddcp_line      USART2 行分帧：RXNE 双缓冲 + TXE 中断环形队列
```

### 1.1 通道（`axk_power_ch`）

- EN 推挽输出先写 ODR=0 再配置输出（与 10 kΩ 下拉一致，默认全关）。
- `get_commanded_mask()/get_commanded()` 是**软件下发的命令态缓存**，不是引脚回读、更不是输出真实得电/过流状态。
- `axk_power_ch_set/set_mask` 与零漂校准锁在同一关中断临界区内判定；校准时写操作返回 `AXK_ERR_BUSY`，
  DDCP 映射为 `-32003`。
- PB5 配成高阻输入用于读 VBUS 分压（固件不驱动该脚）；`axk_power_ch_usb_present()` 返回其电平。
- PB6 FLG：`get_fault()` 仅在 VBUS 在位时把低电平判为 U13 故障；VBUS 不在位返回 0（避免 R3 无上拉源时误报）。
  该标志**只表示 U13**；六路 SY6280 无故障回读。

### 1.2 电流测量链与精度设置（`axk_power_adc` / `axk_power_current` / `axk_power_math`）

所有通道共用如下硬件与电源参数（BOM/网表）：`Rshunt = 10 mΩ ±1%`（RE1206F1R010）、
`INA180A3IDBVR` 增益 `G = 100 V/V`、INA180 的 V+ 接 **+5V**、ADC 参考 VDDA 标称 3300 mV。

1. **ADC 配置取精度优先**：PCLK2=60 MHz → `RCC_PCLK2_Div8` → ADCCLK=7.5 MHz；采样时间用最长档
   `ADC_SampleTime_239Cycles5`。12 位转换约 (239.5+12.5)/7.5 MHz≈33.6 µs，其中采样窗口31.9 µs，
   对 1 kΩ + 外部网络的源阻抗留足采样电容建立时间。每路切换通道后的首个转换丢弃，消除上一路采样电容残留。
2. **芯片硬件校准**：按 WCH 官方 ADC 例程：ADC 使能后先 `ADC_BufferCmd(DISABLE)`，复位校准、启动校准，
   调 `Get_CalibrationValue(ADC1)` 得到芯片偏移补偿，再 `ADC_BufferCmd(ENABLE)` 打开内部缓冲。
   之后每次转换的校准后码 = `clamp(raw + cal)`（raw=0 归0；达到满轨置饱和；官方示例的钳位口径）。
3. **每路 512 个有效样、交错高速扫描（v0.2.5+，正常读取）**：`AXK_CURRENT_SCAN_ROUNDS=64`、`AXK_CURRENT_SCAN_GROUP=8`；64轮×6路，每路每次访问先在换道后丢弃1次，再连续取8个有效样；每路512样分布在约116ms（每轮6路约1.8ms），不再每250ms只突发8.6ms。启动零点校准和外部ADC仍用256次批量；`axk_power_adc_read_trimmed()` 的可选去极值实验默认0（正式绝不去极值，实测会低估脉冲负载）。
4. **Q16 定点保留小数**：`mean_q16 = round(sum×65536/count)`，count=保留样本数（默认256），不先取整成 mV/ADC码。
   `Vout_uV = round(code_q16 × VREF_mV × 1000 / (4096 × 65536))`
   `I_uA = round(Vout_uV × 1000 / (Rshunt_mΩ × Gain))`
   对 `R=10 mΩ、Gain=100`：`I_uA = Vout_uV`；再对负值归零、四舍五入为整数 mA 输出。
   **例**：扣除零漂后的输出增加 1.000 V → `1.000 V/(0.010 Ω×100)=1.000 A`。
5. **零漂校准**：启动时（调度前）和运行期 `cal` 请求时，要求六路全关并由 `axk_power_ch_lock_for_calibration()`
   原子加锁；每路256次普通平均得 Q16 零电流码，写临时数组，全部成功才提交；中途超时/越限保持旧偏移并返回错误。
   `AXK_CURRENT_CAL_MAX_MV=50 mV`（INA 输出）只作带载/异常粗筛，不用于换算。零点只在全关、共模约0 V下测。
6. **饱和/不新鲜**：正满轨（校正码4095）置 `overrange_mask` bit0~5（外部ADC为bit6）；DDCP读饱和电流/外部ADC
   返回 `-32005`，不把3.3 V钳位值当真实电流。遥测快照有 `age`；超过 `AXK_CURRENT_SNAPSHOT_STALE_MS=750 ms`
   也返回 `-32005`。
7. **每通道线性校准（v0.2.3，v0.2.5改为仅台架编译开关）**：只有CMake `-DAXK_POWER_BENCH_CALIBRATION=ON` 才编入本板系数，默认OFF为恒等；µA换算后、mA四舍五入前，仅对扫描期间快照为ON且`ua>0`的通道校准；默认OFF不应用本板校准。台架ON时0~14mA按(0,0)到(raw_knee,cal_knee)连续线性、14mA以上用拟合直线（`ua += round(ua*gain_ppm/1e6)+offset_uA`），不是2mA以下归零；最终只把非正µA归零并四舍五入到整数mA（极小正值可取整为0mA）。系数见`User/axk_power_current.c`的`s_axk_cur_cal[]`（仅BENCH_CALIBRATION=ON）：CH1 `(-3110,-4)`、CH2 `(-2235,+776)`、CH3 `(-4024,+3305)`、CH4 `(-2227,-1478)`、CH5 `(-231,+378)`、CH6 `(+686,-1321)`（单位ppm/µA）。来源：2026-12-15本板恒流14/40/200/1500mA四点最小二乘；仅代表当前板卡，14~1500mA为标定精度声明区间；范围外为外推，不作精度承诺。
8. **3 s滑动平均（v0.2.1）**：每路保留最近12个有效快照mA的环形FIFO（`AXK_CURRENT_AVG_WINDOW=12`，uint16历史），
   `ma_avg[ch]=窗口内算术平均（四舍五入）`；12≈250ms×12≈3s，对齐标准功耗仪的平均窗口。启动/重新校准后按已有样本平均，
   12个快照后窗口充满；饱和样本不计入、保留上一有效均值。DDCP `read 12~17` 返回 CH1~CH6 的 ma_avg；**v0.2.4 同一窗口另计算 `ma_max/ma_min`：read18~23=CH1~CH6窗口最大mA，read24~29=CH1~CH6窗口最小mA**（扫描历史仅12点，统计用O(12)遍历，不缓存额外原始样）；
   瞬时动态读数仍由 `read 0~5` 和日志`I=`给出。总历史状态约172 B。v0.2.9新增DDCP元数据单一来源`User/axk_power_ddcp_caps.h`（X-macro），working_current=20mA为实测工作电流数据（用户提供真实测试值）。
9. **原子快照**：`read_all()` 只写局部变量，成功后 `axk_power_current_publish()` 在临界区复制整个 `axk_power_current_t`（v0.2.1为68 B）、
   递增 `g_axk_telemetry_cnt` 并记 tick；DDCP/console 只经 `axk_power_current_get_snapshot()` 读副本，
   不会再读到 memcpy 半途的混合数据。

**INA180A3 手册（ZHCSG97H，2022-07）用于误差预算的边界值**：A3 增益100；增益误差 ±0.1% typ / ±1% max
（指定 Vout 0.5 V~Vs−0.5 V、−40~125°C）；失调 RTI ±25/±150 µV 与 ±100/±500 µV 两档（对应手册条件），
温漂 0.2 typ/1 µV/°C max；CMRR 84 dB min；PSRR ±8 typ/±40 µV/V max；非线性 ±0.01%；输出摆幅 VSP
最多到 VS−0.03 V、VSN 最多到 GND+5 mV；最大无持续振荡容性负载 **1 nF**。V+=5V 时输出可到~4.97 V，
但 MCU ADC 上限3.3 V，所以固件靠饱和标志拦截，硬件不能拿满幅做比较。

**精度限制（必须实测，不要误称±1%）**：上述算法消除了整数mV截断/均分舍入、硬件ADC偏移并提升噪声平均；
但分流电阻±1%、INA增益±1%、LDO/VDDA标称3300 mV的绝对误差+温漂、INA共模引起的零点偏移（校准在关断/0V共模，
带载约+5V共模）、ADC INL/DNL等仍然存在。无外部基准时绝对精度靠标定：可编译覆盖 `AXK_BOARD_ADC_VREF_MV`、
`AXK_BOARD_SHUNT_MOHM`、`AXK_BOARD_INA_GAIN`；逐板增益两点校准/长期保存尚未实现（无EEPROM/未动Flash校准区）。
按数据手册算例，未标定时电流误差主要由读数误差+增益误差+零点决定；低电流端固定误差占比更大。

### 1.3 负载“在位”事件（v0.2.16 电流变化推断）

采用纯整数四态状态机 `User/axk_power_plug.c/.h`（宿主 `plug_state_test` **80 checks**）。
v0.2.16 起**边沿判定改用相对参考基线的电流变化量**，不再以 `>7mA/<5mA` 绝对电流判插入/拔出：

| 状态 | 含义 |
|---|---|
| OFF | 命令OFF，电流无观测意义；read8对应位=0（OFF/清0都不报拔出） |
| INIT | 命令ON后的静默初始化；前两拍差<DELTA则提交Q4平均基线（不产生通知）；差≥DELTA则把第二拍重开为首拍 |
| ABSENT | 已确认无载(read8=0)；此后相对基线 **ΔI≥+3mA 连续2拍** → PRESENT并发value=1 |
| PRESENT | 已确认在位(read8=1)；此后 **ΔI≤−3mA、当前≤2mA空载带且连续2拍** → ABSENT并发value=0 |

- **变化量判据**：每路维护一个 Q4 定点参考基线（1/16mA/LSB，结构体增7B至26B）。无候选等待时以 1/8 EMA 缓慢跟随缓漂；候选等待期间冻结基线（两拍必须对同一参考）；确认瞬间基线跳到新电流电平。单次尖峰/交替毛刺清候选。
- **初始化分档仍看绝对量，但不产生边沿**：ON 后两拍一致才提交基线；稳定基线 `≥3mA` → 初始 PRESENT(read8=1，例如ON时已带4mA低电流负载，静默认在位)，否则初始 ABSENT(read8=0)。OFF/INIT期间不产生事件。
- **时间窗与延迟**：候选取连续完整快照，`AXK_PLUG_CONFIRM_CNT=2` 拍同向确认；250ms/拍 → **2拍≈0.5s**。按节拍估算，跨采样边界或物理插拔落在扫描窗口内被稀释的最坏情况约0.6~0.8s，仍<1s；**没有采用1s以上窗口**。总线任务每5ms服务挂起事件。实际端到端显示时延另受主控UI/轮询影响，必须上板测。
- **低电流插件**：插入只需相对基线上升≥3mA，不要求绝对电流超过7mA；例如空载→3mA、1mA底噪→4mA、ON时已带4mA均可静默/确认在位。拔出需同时满足“相对基线降≥3mA”且“当前回落到≤2mA空载带”并确认2拍，这样类呼吸灯6~17mA的负载自身起伏不会被当成拔出；只降到仍明显带载(>2mA)不报拔出。OFF期间无法检测物理拔插。
- **阈值是可标定初值**：`AXK_PLUG_DELTA_MA=3`、`AXK_PLUG_IDLE_MA=2`（mA）定义在 `axk_power_plug.h`。**低于3mA的变化与当前噪声不可区分，2mA以下的插件/微小变化不保证检出**；旧实测有静态点噪声异常（见§5）。3mA未经真实低电流插件+本板噪声标定，不得当作保证指标；若标定发现噪声更高，应调大或增加采样平均/硬件检测。纯电流推断也不能区分“拔掉”与“插件自身关断/休眠到≤2mA”。
- 主机成功通过 `tools/call 1.1~1.6/1.8` 改命令：变OFF位进入OFF并静默清read8/基线/候选、丢弃该通道旧待发事件；变ON位进入INIT、read8清0并静默建基线，不报插入；自动boot-on同样INIT；同值重写不改状态。
- read8是“当前供电周期已确认在位”level，不是事件历史锁存：ON初始化稳定后如有载可静默变1；OFF/INIT为0。初始化完成后的确认边沿才会发 `notifications/event`；每通道挂起事件只保留最新值；状态更新与命令变化均在临界区，poll只接受与快照同一命令掩码的 `cur.ma`。
- 主控消费端须按需求评审：不得把自身控电导致的read8 level变化当 `device inserted` 或触发重握手；只有基线后的通知作为新插拔事件提示。Power侧文档不替代主控集成验收。

## 2. 任务、内存、调度

| 任务 | 优先级 | 栈（字） | 周期/行为 |
|---|---:|---:|---|
| `pwr_bus` | 4 | 512 | 5 ms 轮询分帧 + 服务事件；处理整行/组包/入TX队列，不让出等UART |
| `pwr_status` | 3 | 320 | `vTaskDelayUntil` 250 ms 起点周期；只此任务用 ADC1/校准/发布/print/tick水位 |
| idle | 0 | 128 | `AXK_LOW_POWER=1` 时空闲执行 WFI，SysTick/USART RXNE/TXE 可唤醒 |

- tick **200 Hz**；heap **4608 B**（heap_4；静态核算约360 B，v0.2.1实测 `heap=368 min=368 bytes`）；
  `.stack` 链接脚本固定 **1536 B**（与 ISR 共用）。FreeRTOS IDLE_HOOK=1、TIMERS=0。
- **RAM 当前构建（v0.2.16默认）**：`.data 156 + .bss 8236 + .stack 1536 = 9928 /10240 = 97.0%`（余312 B）。
  **Flash `.bin 30788 /32768=94.0%`**（余1980 B，LTO）。console余164B RAM、trace余152B、两者同开余4B（仅短时调试）。默认关闭 console/trace。插拔状态机26B（v0.2.15为19B；Q4基线用uint16+int8 pending合字段控制增量）。
- 看门狗 IWDG：LSI 标称40 kHz /64 × reload1250 →标称2 s；两任务存活位在临界区更新，均到齐才由状态任务喂；
  连续8次采样失败不再喂狗。LSI/温度容差实际超时需实测，当前日志 printf 路径<数百ms，仍应留余量。
- 启动：时钟(HSE失败安全回落HSI) →日志 →早期使能IWDG(防WCH校准/启动路径卡死) →通道全关 →ADC硬件校准→零漂校准（带锁）→分帧/DDCP→任务→调度。
  ch/adc/current/DDCP任一步失败：打印原因并 `NVIC_SystemReset()`，不进入半初始化控制态。
- `[STK]` 的 status/bus 是**字**，heap/min 是**字节**；按最坏路径上板记录水位，不宜凭静态帧直接缩栈。

## 3. DDCP 与总线

- USART2 RX：RXNE 中断逐字节组行、双缓冲交换；`AXK_POWER_DDCP_IDLE_MS=20 ms` 半行超时后丢到下一个换行。
- USART2 TX：**768 B 环形队列 + TXE 中断**，`axk_ddcp_line_write_frame()` 对正文+换行一次性预留入队；
  回调不再阻塞等 TC。`tools/list` 当前分页应答最长496 B+换行入队后立即返回继续收下一帧；队列满返回 `AXK_ERR_BUSY`（丢该应答，
  插件计 errors，host 超时重试）；不拆半帧/不挤掉换行。严格一问一答最稳；洪泛流水线超过队列仍会丢响应。
- 正式构建 `AXK_CONSOLE_ENABLE=0`，非 `{` 行静默丢弃；台架构建 `-DAXK_POWER_BENCH_CONSOLE=ON` 才启用 ASCII
  `help/stat/ch/mask/adc/cal` 并会回 ASCII（**不可用于正式交付**）。`-DAXK_POWER_DEBUG_TRACE=ON` 只在USART1
  打最近一收一发（32B截断）；默认不编译这些RAM缓存。
- 8 条能力、只读索引 0~29（0~5瞬时、6~11状态、12~17均值、18~23最大、24~29最小）、健康位、事件、错误码和报文大小见 **[ddcp-integration.md](ddcp-integration.md)**。

## 4. 日志与台架命令

USART1 每循环约250 ms 一行（`vTaskDelayUntil`；v0.2.5起快速扫描约116ms + 外部ADC/打印，余下时间睡）：
`[PWR] m=命令态掩码 f=U13故障 I=CH1..6 每周期快速扫描均值mA A=CH1..6 12快照/3s滑动平均mA e=外部ADC/还原 mV o=ADC满轨位图 d=DDCP请求/错误/握手 r=收字节 [x=丢弃]`
- `o` 非0表示对应位 ADC 正满轨：读电流/外部ADC经DDCP返回 -32005；日志中的 I 值仅供参考，不是真实电流。
- 初始 banner 带 `ADC: 7.5MHz,239.5cycles,batch=256,drop_each=0,keep=256,hwcal=..`、零漂mV、时钟源（HSI 回落会标 FALLBACK）。
- 可选台架 console（默认关闭）命令与响应：`stat` 打印 `mask`(命令态)+`flg`(被VBUS门控)+drop；
  `adc` 打印瞬时快照 `mA/exp/input/ovf/age`（3s平均走DDCP read12~17 / 主控 `pwr avg <ch>`）；`cal` 只挂请求并回 `OK cal pending`，状态任务实际执行后打
  `[CAL] zero OK` 或 `[CAL] failed rc=.. (old offsets kept)`；`ch/mask` 在校准锁期间回 `ERR busy` 并可在DDCP返回-32003。

## 5. 测试与验证

```bash
bash tools/host_tests/run.sh       # power_math 26 checks + plug_state 80 checks，gcc -Werror
bash tools/ddcp_selftest/run.sh    # DDCP v1.6 元数据/分页/错误码断言(主机侧)
```
它们验证算法/协议；不替代上板实测。

**v0.2.0 首次上板（2026-12-14 21:11，默认构建，WCH-LinkE烧录校验OK）**：启动日志确认 `v0.2.0 / SYSCLK 120MHz HSE / ADC 7.5MHz 239.5cycles oversample256 hwcal=-6LSB / Offsets 全5mV`；主控复位后重握手 `d=3/0/1 r=382`。CH1（m=01）带呼吸灯负载连续140.249s的561个有效读数：**平均11.35mA、中位11、标准差1.87、范围6~16mA**（约2s呼吸周期，覆盖约70周期）；期间 `o=00`、errors=0。该结果**不是14mA左右**；上板空闲 `[STK]` 为 `status=120 bus=256 heap=352 min=352 bytes`。

**v0.2.1 对比实测（2026-12-14 21:20–21:32，同一CH1呼吸灯负载；标准功耗测试仪3s平均值=14mA @5V）**：
- 32次去2高2低平均：267样本稳态均值 **5.47mA**（sd2.87，范围1~17）；**错得更多**，说明负载电流含窄脉冲/纹波，简单去极值把真实高值砍掉了。
- 32次普通平均：180样本均值 **11.11mA**（sd3.67，范围3~21）；256次普通平均：129样本均值 **11.36mA**（sd1.99，范围8~16）与v0.2.0一致；512次普通平均：203样本均值 **11.22mA**（sd1.95）。→ 降采样窗口不是主因，256已足够降噪声。
- 最终 v0.2.1（普通256 + 12点/3s滑动平均）：主控重启后243样本瞬时均值 **11.25mA**（sd2.12），排除首样/前3s填充后231样本 **11.28mA**（sd1.99，范围6~17）；`A`字段3s平均稳定在 **11~12mA**。停机期间主控保持复位、Power自行置CH1并连续3s不换通道采样：**84992个样本，平均校准码×1000=19910，折算仍≈11.2mA**。→ 不换通道、不睡眠的3s连续采样也读11.2mA，不是256平均或250ms取样漏脉冲造成的。
- 带5V共模的零电流检查（临时诊断：主控复位、Power单独开空载CH2）：CH2 `raw=6, mv=5mV, ma=0`，与全关零漂5mV一致；不是总体零漂偏移。**与标准表14mA仍有约−2.7mA(−19%)缺口**，来源必须在硬件/校准侧继续定位：实际VDDA/基准、分流阻值/走线、INA180A3共模+温度零偏、100nF输出容性负载、或测试仪回路是否还包含Power自身静态电流。没有逐板两点增益校准前不得用软件系数硬凑14。


**必须上板实测的精度/稳定性项**：
1. ADC 外部输入 0→满量程阶跃（验证 PB0 开后真等1 tick=5ms 与换道首样丢弃有效）；各电流通道0.2/0.5/1.0/1.5 A
   四点与0负载，测每路误差/噪声σ/零漂及温漂；同时测实际VREF（VDD3.3）与Rshunt值供覆盖常量。
2. 短路/过载与饱和：各通道带载限流（SY6280 RSET3.9k）是否约1.744A、ADC在约3.3V饱和是否返回 -32005、
   撤载恢复；U13 FLG在USB-only/电池-only/切换的PB5/PB6实读是否与固件门控一致（纯电池不能误报故障）。
3. PB5/PB6 5V 耐压/钳位电流与 VDDA 灌入：查原厂脚表按FT规范实测，硬件未确认前不能声称安全。
4. INA180输出端 100 nF（C48等）直挂：按数据手册最大1 nF；示波器看各通道是否振荡/振铃，必要时改板(RC移到R1k之后
   或降容)才能达到标称精度。
5. 1h+(建议24h)连续混合DDCP、入站背靠背/最大512 B、队列满重试、断线半行、两任务阻塞/饿狗复位、
   冷启动HSE不可用降级HSI、-40/25/85°C(产品温区)UART误码、掉电/棕色复位、WFI功耗A/B与LSI看门狗超时边界。
   记录 `[STK]` 最坏水位与 `xPortGetFreeHeapSize/xMinimumEverFreeHeapSize`。
6. 负载在位事件标定（v0.2.16）：用各通道真实空载噪声/最小目标插件测变化量门限3mA与空载带2mA是否可靠（旧数据有静态40mA点sd约8mA的噪声异常，3mA为暂定值）；实测2拍≈0.5s、跨扫描边界最坏<1s的端到端时延；检查慢上电/慢掉电、纯电容/浪涌、呼吸灯起伏、插件自身休眠到≤2mA等边界。文档/主机按“电流变化推断的负载在位”解释，不是物理连接检测。

## 6. 已知限制

1. **硬件前置未闭合**：PB5/PB6 5V域；六路5V输出负载侧连接器悬疑（gpio-allocation §六）；INA180直接带100nF电容。
2. 无固件快速过流切断/锁存（250ms不够短路保护，硬件SY6280限流承担）；仅ADC满轨/不新鲜上报。不要把它当安全认证级过流保护。
3. 零漂仅在全关一次/台架请求时测；无温度补偿、无逐板增益标定存储、无产线工装/OTA/配置持久化。
4. 事件是电流变化推断的负载在位，非物理插拔；低于3mA变化（含约2mA以下插件）、纯电容/浪涌、缓慢上电/掉电、插件自身休眠到空载带等边界不保证，需实测/必要时加硬件检测。
5. 低功耗收益未实测（预期≠实测）；STOP/STANDBY/降频未做。
