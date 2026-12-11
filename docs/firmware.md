# 固件驱动与台架调试

> 适用：AiPi-MagicV1 Power 板（CH32V203G6U6）｜ 2026-12-11
> 日志口 USART1 / PA9 / 115200（**只输出，不接收**）；插件总线 USART2 / PA2-PA3 / 115200

## 1. 驱动分层

```
应用（main / 后续 DDCP 协议层）
        │
        ├── axk_power_ch      电源开关控制：六路 EN、状态掩码、故障回读
        ├── axk_power_current 电流读取：零漂校准、平均、mV→mA、外部 ADC 还原
        │           │
        │           └── axk_power_adc   ADC 硬件层：通道选择、单次/平均转换、mV 折算
        │
        └── axk_ddcp_line     插件总线分帧（协议语义留给 third_party/ddcp）
```

- `axk_power_adc`：只关心"把引脚电压变成数字"，不认业务含义；
- `axk_power_current`：把数字变成物理量（mA / mV），负责零漂与平均；
- `axk_power_ch`：执行机构，只做开/关与状态，幂等。

## 2. 电源开关驱动（`axk_power_ch`）

| 接口 | 说明 |
|---|---|
| `axk_power_ch_init()` | 六路 EN 配推挽输出、先置低再切输出（防上电毛刺），FLG 配浮空输入 |
| `axk_power_ch_set(idx, on)` | 单路设置，下标 0~5 = CH1~CH6，**幂等** |
| `axk_power_ch_set_mask(mask)` | 批量设置，bit0~bit5 对应 CH1~CH6 |
| `axk_power_ch_all_off()` | 全部关断（校准前调用） |
| `axk_power_ch_get(idx)` / `get_mask()` | 读状态（读缓存，不读引脚） |
| `axk_power_ch_get_fault()` | U13 AP22814 `FLG` 回读，低有效已反相：1 = 过流/过温 |

引脚：CH1 PB7、CH2 PB4、CH3 PB3、CH4 PA10、CH5 PA15、CH6 PA12（高有效，板上有 10 kΩ 下拉）。
`PB5`（`BAT_VCC_EN`）由 VBUS 分压自使能，固件保持浮空、不驱动。

## 3. 电流读取驱动（`axk_power_current`）

| 接口 | 说明 |
|---|---|
| `axk_power_current_init()` | 校准零漂（要求六路全关）；`main` 里在 `ch_init` 之后、开通道之前调用 |
| `axk_power_current_calibrate()` | 重新校准；有通道导通时返回 `AXK_ERR_STATE` |
| `axk_power_current_read_all(&cur)` | 一次读全 6 路电流 + 外部 ADC（约 4 ms） |
| `axk_power_current_read_ch(ch, &ma)` | 单路电流 |
| `axk_power_current_get_offset(ch, &mv)` | 读该路零漂 |

换算与精度：

- 分流 10 mΩ × INA180A3 增益 100 = **1 V/A** → `1 mV 采样电压 = 1 mA 负载电流`；
- 零漂在通道全关时用 8 次算术平均逐路测出（典型几 mV），读取时扣除，负数归零；
- 常规读取每路 4 次算术平均（4 × ~21 µs ≈ 84 µs/路）；
- 外部 ADC：R40/R41 1:1 分压，采样后 ×2 还原，结果饱和到 65535 mV。

## 4. 任务与周期

| 任务 | 优先级 | 栈（字） | 周期 | 行为 |
|---|---|---|---|---|
| `pwr_bus` | 4 | 512 | 2 ms | 轮询分帧层，交付整行给已注册处理器 |
| `pwr_status` | 3 | 320 | **250 ms** | `axk_power_current_read_all()` 后打印状态行、更新遥测快照、喂狗、打 DDCP 收发轨迹 |
| idle | — | 256 | — | FreeRTOS 内核任务（`configUSE_TIMERS=0`，无 timer 任务） |

堆 5 KB；关掉 timer 任务是为了给 `pwr_status` 的 `printf` 留栈空间——早期 256 字栈 + timer 任务
曾把固件跑挂（见 §8 ⑥）。

## 5. 时钟口径（很重要）

| 项 | 实测 | 依据 |
|---|---|---|
| SYSCLK | **120 MHz**（HSE 8 MHz × PLL 15） | 启动横幅 `SYSCLK : 120000000 Hz (HSE 8MHz x15)` |
| 分频 | AHB 120 / **APB2 60** / APB1 60 | APB2 取 /2 是为让 ADC = 60/8 = **7.5 MHz**（器件上限 14 MHz） |
| 时钟源 | 外置晶振优先，失败回落 HSI（同为 120 MHz） | `axk_clock_init()`：拉 `HSEON` → 最长等 200 ms（起振即退）→ 成功用 HSE、否则 HSI |
| 厂商配置 | **停用**：`system_ch32v20x.c` 里所有 `SYSCLK_*` 已注释 | 厂商 HSE 分支实测不生效（见下） |

> **为什么绕开厂商代码**：模板的 `SetSysClockTo120_HSE()` 在本板实测不生效（运行时 `HSEON=0`），
> 把 `HSE_STARTUP_TIMEOUT` 从 `0x1000` 加到 `0xFFFF` 也没用；现在的 `axk_clock_init()` 自己做
> 「使能 → 等起振 → 配 PLL → 切时钟」，并在启动横幅里打印实际时钟源，是否用上晶振一眼可见。
>
> **144 MHz 试过但不可用**：按 HSE×18（PLLMUL=0xF）配置时，实测 tick 只有 0.85×、USART 波特率偏高 16.7%、日志全乱 ——
> 说明该片 PLL 在 ×18 时实际输出仍是 ~120 MHz（或 HSE 非 8 MHz），而软件按 144 算分频必然错。
> 现在统一按 ×15 = 120 MHz 配置，`SystemCoreClock`、BRR、tick 三者自洽，实测 **1.00 Hz / 115200 干净**。
>
> ⚠️ **调试副作用**：SWD 连接（gdb attach）会扰动时钟——表现为 `CFGR` 回到 `0x0034040A`、
> 日志突然变乱码、tick 变 ~420 Hz。判断时钟请以**复位后的启动横幅**为准；调试完复位一次即可恢复。

> ⚠️ 踩过的坑：模板默认 `SYSCLK_FREQ_96MHz_HSE`，HSE 起不来时该档**静默跳过**时钟配置，
> 芯片实际跑 120 MHz，而 `SystemCoreClock` 仍写 96 MHz → USART 实际 144 kbaud
> （上位机按 115200 收全是乱码）、tick 变 629 Hz。
> **日志乱码先查「SystemCoreClock 与实际时钟是否一致」，再看波特率**。

## 6. 台架命令（USART2，115200，一行一条）

| 命令 | 说明 | 应答 |
|---|---|---|
| `help` | 命令清单 | `OK help: stat \| ch \| mask \| adc \| cal` |
| `stat` | 通道掩码 + 故障 + 丢行计数 | `OK stat mask=0xNN flg=0 drop=0` |
| `ch <1-6> <0\|1>` | 设置单路通道 | `OK ch1=1 mask=0x01` |
| `mask <0-63>` | 批量设置（bit0=CH1） | `OK mask=0x03` |
| `adc` | 读六路电流 + 外部 ADC | `OK adc mA=120,0,0,0,0,0 exp=3mV in=6mV` |
| `cal` | 重新校准零漂（需 `mask 0`） | `OK cal 4 3 5 4 3 4`（六路 mV） |

示例：

```
mask 0
OK mask=0x00
cal
OK cal 4 3 5 4 3 4
ch 1 1
OK ch1=1 mask=0x01
adc
OK adc mA=118,0,0,0,0,0 exp=3mV in=6mV
```

> ⚠️ 命令台输出是 **ASCII**，与 DDCP「插件总线只许出现 JSON」的强制约束冲突。
> 仅台架用：协议层接入时把 `AXK_CONSOLE_ENABLE` 置 0（`User/axk_console.h`）。

## 6. 日志口输出（USART1，250 ms 一次 ≈ 4 Hz；联调期用，单行约 130 B ≈ 5% 带宽）

```
=== AiPi-MagicV1 Power ===
SYSCLK : 120000000 Hz
CHIPID : 20320518
Kernel : FreeRTOS V10.4.6
Bus    : USART2 115200 (DDCP framing), Log: USART1 115200 (TX only)
Channel: CH1..CH6 = PB7/PB4/PB3/PA10/PA15/PA12 (1=pull-in)
Offset : CH1=6mV CH2=6mV CH3=6mV CH4=6mV CH5=7mV CH6=6mV
[PWR] m=00 f=0 I=0,0,0,0,0,0 e=7/14 d=0/0/0 r=0        ← 约 47 B
      m=mask  f=flg  I=CH1..6 mA  e=exp/input mV  d=ddcp req/err/init  r=rx bytes
      （横幅里有一行 `Log : …` 图例；丢弃计数非 0 时行尾追加 ` x=<行数>`）
```

实测 1.00 Hz（10 s 正好 10 行），可作为「时钟/波特率是否对准」的验收判据。

## 7. DDCP 接缝（纯待办，暂不排期）

> **2026-12-11 同步**：`third_party/ddcp` 已更新到 v1.4.0（多插件共总线；错误码区间 -32001..-32099）。
> 可直接复用的接口：`axk_ddcp_plugin_init/feed/send_event`（零分配、不依赖 RTOS），
> 能力表 `{plugin_id, cap_id, alias(≤23B), exec(in,out)}` 上限 16 条。
> 移植只需两个回调：喂字节（我们的 USART2 接收）+ 发送整行（`axk_ddcp_line_write`）。
> RAM 口径：插件 framer 占 513 B（`AXK_DDCP_LINE_MAX`），若接管分帧可省掉本工程 2×513 B 双缓冲。
>
> **2026-12-11 接入**：`User/axk_power_ddcp.c` 已把 8 条能力挂进 `axk_ddcp_plugin`，
> 总线分发规则：**以 `{` 开头的行走 DDCP，其余走台架命令台**（过渡期并存，量产前关命令台）。
>
> | cap | alias | 入参 | 出参 |
> |---|---|---|---|
> | 1.1–1.6 | ch1…ch6 | 1=开 / 0=关 | 当前掩码 |
> | 1.7 | read | 0–5 电流 / 6 故障 / 7 外部 ADC | 对应读数 |
> | 1.8 | mask | 0–63 | 当前掩码 |
> | read 索引 8 | — | 六路插拔位图（bit0..5 = CH1..CH6） |
>
> 注：协议层 `AXK_DDCP_TOOLS_MAX = 8`，`tools/list` 超 8 条会被静默截断，故读出量用 `read` 复用索引。（台架命令台挂在上面），协议语义等 `third_party/ddcp` 子模块有内容后再接。

分帧层按 DDCP 物理层实现，协议语义留给 `third_party/ddcp` 子模块：

```c
axk_ddcp_line_set_handler(协议层入口);   /* 并把 AXK_CONSOLE_ENABLE 置 0 */
```

本板是 **MCP server（插件端）**，需实现 `initialize` / `notifications/initialized` /
`tools/list` / `tools/call` / `ping`；工具名 `"<plugin_id>.<cap_id>"`、`description` ≤ 23 字节、
不发 `inputSchema`、紧凑 result、100 ms 内应答、超时会重发一次 → 动作必须幂等（`axk_power_ch_set`
与 `axk_power_current_*` 都是只读或幂等）。

## 8. 已知限制

| # | 项 | 说明 |
|---|---|---|
| ① | 调试口单向 | `PA10` 是 CH4 使能，同时是 USART1_RX；日志口只发不收，台架命令走 USART2 |
| ② | 采样无滤波 | 4 次算术平均，无中值/滑动窗口；电流阶跃时单次读数会有跳变 |
| ③ | 无过流保护动作 | `FLG` 只上报，六路由 SY6280 自身限流（≈2 A）与过温保护承担短路保护；固件侧超流关断待定（1 s 采样也来不及） |
| ④ | 零漂随温度漂移 | 上电校准一次；温漂大时应定期 `cal`（需停负载） |
| ⑤ | SWD 已可烧录 | 板上焊盘引出，WCH-LinkE + OpenOCD 可用（[build.md §5](build.md)）；原理图网表仍只有网络标号，无排针符号 |
| ⑥ | `PB5` 未驱动 | 由 VBUS 分压自使能，软件关断需改推挽输出并注意 4.5 V 电平域 |
| ⑦ | 时钟：HSE 优先（120 MHz），失败回落 HSI | 晶振硬件正常，但厂商启动代码的 HSE 等待太短，冷启动判超时后静默跳过，芯片停在 ROM 默认的 HSI 120 MHz；精度依赖内部 RC（±1%），115200 通信与 1 Hz 节拍实测正常。要做「晶振优先 + 失败回落」需自己写时钟初始化 |
| ⑧ | 内存余量小 | RAM 已用 93%，堆 5 KB、状态任务 384 字；再加任务/缓冲需先减堆或降缓冲 |

## 9. 待办

1. （纯待办，不排期）接入 DDCP 协议层，按通道/电流/外部 ADC 定义工具表与 `plugin_id.cap_id`；
2. 若需要过流保护：改成 10~50 ms 周期采样 + 阈值去抖，触发后关通道并上报事件（≤10 Hz）；
3. 采样与 `FLG` 做滑动平均/去抖；
4. 台架命令台在正式交付前关闭（`AXK_CONSOLE_ENABLE=0`），只保留 DDCP；
5. **DDCP 联调待接线**：USART2（U36-3/5）未接，目前只验证到"插件初始化成功、15 条能力已注册"。

## 10. 低功耗（当前实现：浅睡档）

| 项 | 值 | 说明 |
|---|---|---|
| tick | **200 Hz** | 原 500 Hz；唤醒次数降 60%，`pwr_status` 250 ms 仍是 50 tick |
| 总线轮询 | **5 ms** | 原 2 ms；DDCP 100 ms 应答预算下余量充足 |
| 空闲 | **`__WFI()`**（`vApplicationIdleHook`） | 两个任务都阻塞时 CPU 进睡眠，SysTick/USART2 空闲中断唤醒 |
| 开关 | `AXK_LOW_POWER`（`User/main.c`，默认 1） | 置 0 可回到常开跑，用于对比测量 |
| 未做 | 降频、STOP/STANDBY | 受 100 ms 应答预算与 IWDG 2 s 限制，需要协议层配合才能再往下压 |

> 说明：本板由 5 V 母线供电，主要功耗在负载侧；MCU 侧这一档改动预期把自身平均电流降 30~50%（未实测，需要万用表量 VIN 电流对比 `AXK_LOW_POWER=0/1`）。
