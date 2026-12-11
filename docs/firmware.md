# 固件功能与台架调试

> 适用：AiPi-MagicV1 Power 板（CH32V203G6U6）｜ 2026-12-11
> 日志口：USART1 / PA9 / 115200（单向输出）；插件总线：USART2 / PA2-PA3 / 115200

## 1. 已实现（板级）

| 模块 | 文件 | 职责 |
|---|---|---|
| 板级定义 | `User/axk_board.h` | 引脚映射、通道/模拟量数量、返回码、换算常量 |
| 负载开关 | `User/axk_power_ch.c` | 六路 EN 推挽输出，`set/get/set_mask` 全部幂等；U13 `FLG` 故障回读 |
| 模拟量采样 | `User/axk_power_adc.c` | ADC1 单次软件触发，6 路电流 + 1 路外部 ADC（门控 + 建立时间 + 自动关断） |
| 总线分帧 | `User/axk_ddcp_line.c` | USART2 接收中断组行，`\n` 成行，512 B 上限，约 6 ms 半行超时，双缓冲指针交换 |
| 台架命令台 | `User/axk_console.c` | 挂在分帧层上的 ASCII 命令，带外验证通道与采样（`AXK_CONSOLE_ENABLE`） |
| 主程序 | `User/main.c` | 初始化顺序、两个 FreeRTOS 任务、启动横幅 |

换算约定：

- 六路电流：分流 10 mΩ × INA180A3 增益 100 = **1 V/A**，故 `1 mV 采样电压 = 1 mA 负载电流`，固件直接用 mV 当 mA；
- 外部 ADC：R40/R41 各 10 kΩ 1:1 分压，**实际输入 = 采样值 × 2**。

## 2. 任务与周期

| 任务 | 优先级 | 栈（字） | 周期 | 行为 |
|---|---|---|---|---|
| `pwr_bus` | 4 | 192 | 2 ms | 轮询分帧层，交付整行给已注册处理器 |
| `pwr_status` | 3 | 256 | 1 s | 采样 8 路模拟量并打印状态行到日志口 |
| idle / timer | — | 各 256 | — | FreeRTOS 内核任务 |

分帧层的 5 ms 半行超时用 3 次轮询（≈6 ms）实现，与 DDCP 规范「字节间隔超过 5 ms 丢弃半行」等价但略保守。

## 3. 台架命令（USART2，115200，一行一条）

| 命令 | 说明 | 应答 |
|---|---|---|
| `help` | 命令清单 | `OK help: ...` |
| `stat` | 通道掩码 + 故障标志 + 丢行计数 | `OK stat mask=0xNN flg=0 drop=0` |
| `ch <1-6> <0\|1>` | 设置单路通道 | `OK ch1=1 mask=0x01` |
| `mask <0-63>` | 批量设置（bit0=CH1） | `OK mask=0x03` |
| `adc` | 采样一次全部模拟量 | `OK adc ch1..ch6(mV)=...,exp=...mV x2=...mV` |

示例（USB 转串口接 U36 的 3/5 脚，115200 8N1）：

```
ch 1 1
OK ch1=1 mask=0x01
adc
OK adc ch1..ch6(mV)=102,0,0,0,0,0 exp=3mV x2=6mV
```

> ⚠️ 命令台输出是 **ASCII**，与 DDCP「插件总线只许出现 JSON」的强制约束冲突。
> 它只用于台架验证：DDCP 协议层接入时必须把 `AXK_CONSOLE_ENABLE` 置 0（`User/axk_console.h`）。

## 4. 日志口状态行（USART1，1 s 一次）

```
[PWR] mask=0x01 flg=0 drop=0 | CH1= 102mA CH2=   0mA CH3=   0mA CH4=   0mA CH5=   0mA CH6=   0mA | EXP=   3mV x2=    6mV
```

字段：`mask` 通道掩码、`flg` U13 故障（低有效已反相）、`drop` 分帧层丢行计数、`CHn` 各路电流（mV 即 mA）、`EXP` 外部 ADC 电压。

## 5. DDCP 接缝

分帧层已经按 DDCP 物理层要求实现，协议语义留给 `third_party/ddcp` 子模块：

```c
/* 协议层到位后，用自己的整行处理器替换命令台 */
axk_ddcp_line_set_handler(axk_ddcp_协议的入口);
```

协议层需要满足（详见 AiPi-OS `docs/ddcp-plugin-guide.md`）：

- 角色：本板是 **MCP server（插件端）**，设备是 client；
- 必须实现 `initialize` / `notifications/initialized` / `tools/list` / `tools/call` / `ping`；
- 工具名 `"<plugin_id>.<cap_id>"`，`description` ≤ 23 字节，**不要**发 `inputSchema`；
- 应答紧凑形态 `{"result":{"value":N}}`，`id` 原样回显，100 ms 内应答，超时会被重发一次 → **动作必须幂等**（本板 `axk_power_ch_set` 已满足）；
- 总线上不得出现日志/二进制，日志一律走 USART1。

## 6. 已知限制

| # | 项 | 说明 |
|---|---|---|
| ① | 调试口单向 | `PA10` 在本板是 CH4 使能，同时是 USART1_RX，冲突；日志口只能输出，不能接收命令。台架命令因此走 USART2 |
| ② | 采样无滤波 | 每秒一次瞬时值，未做滑动平均/校准；过流判定若需要快速响应，应改为定时采样 + 阈值中断 |
| ③ | 无过流保护动作 | `FLG` 只做回读上报，硬件 AP22814 自带限流；六路 SY6280 是否需要在固件侧做超流关断待定 |
| ④ | SWD 未引出 | 原理图只有网络标号（见 [gpio-allocation.md §六-④](gpio-allocation.md)），首版烧录需接触测试盘 |
| ⑤ | `PB5` 未驱动 | `BAT_VCC_EN` 由 VBUS 分压自使能，固件保持浮空输入；要软件关断需改成推挽输出并注意 4.5 V 电平域 |

## 7. 待办

1. 接入 DDCP 协议层（子模块 `third_party/ddcp`），按通道/采样定义工具表；
2. 工具编号与 AiPi-OS 能力表对齐（`plugin_id.cap_id`）；
3. 采样策略升级（定时采样 + 事件上报 `notifications/event`，≤10 Hz）；
4. 台架命令台在协议层接入后关闭。
