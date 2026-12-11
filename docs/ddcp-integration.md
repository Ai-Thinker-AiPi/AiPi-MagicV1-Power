# DDCP 联调约定（Power 板 ↔ BL618DG 主控）

> 版本 2026-12-11 ｜ 固件侧实现在 `User/axk_power_ddcp.c`，协议实现来自子模块 `third_party/ddcp`
> 角色：**Power 板 = MCP server（插件端）**，BL618DG = MCP client（设备端）

## 1. 物理层

| 项 | 值 |
|---|---|
| 接口 | USART2（Power 板 PA2=TX / PA3=RX）→ U36-5 = `EXT_TXD`、U36-3 = `EXT_RXD` |
| 参数 | **115200 8N1，无流控** |
| 分帧 | 一行一条 JSON，`\n` 结尾；单行 ≤ 512 字节；`\r` 会被忽略 |
| 禁止 | 总线上不得出现非 JSON 内容（日志走 USART1/PA9） |

## 2. 会话时序

```
client → server : initialize (id=1)
server → client : result{protocolVersion, capabilities{tools{}}, serverInfo}
client → server : notifications/initialized          (无 id，不应答)
client → server : tools/list (id=2)                  → result.tools[15]
client → server : tools/call (id=3, name="1.1", arguments{value:1})
server → client : result{value:N}                    （紧凑形态）
client → server : ping (id=4)                        → result{}
```

应答时限 100 ms；超时重发一次，**动作必须幂等**（本板 `ch*`/`mask` 都是"设目标状态"，天然幂等）。

## 3. 能力表（`plugin_id = 1`，共 8 条）

> 协议层能力上限是 `AXK_DDCP_TOOLS_MAX = 8`（设备侧注册表只有 8 项），`tools/list` 超过 8 条会被**静默截断**。
> 所以采用"六路开关 + 一个复用读 + 掩码"的排布，读出量靠入参索引区分。

| cap | alias | 入参 value | 出参 value | 说明 |
|---|---|---|---|---|
| 1.1–1.6 | `ch1 on/off` … `ch6 on/off` | 1 = 开，0 = 关 | 当前 6 位掩码（bit0=CH1） | 对应 U2…U7（EN：PB7/PB4/PB3/PA10/PA15/PA12） |
| 1.7 | `read 0-8` | 0–5 = CH1–CH6 电流；6 = 故障标志；7 = 外部 ADC；**8 = 六路插拔位图** | 电流 mA / 0 或 1 / 电压 mV / 位图 | 电流读 250 ms 遥测快照，不触发采样 |
| 1.8 | `mask 0-63` | 0–63 | 当前掩码 | 一次设定六路（安全息兵用）；>63 返回错误 |

`read` 的索引约定：

| value | 返回 | 单位/范围 |
|---|---|---|
| 0–5 | CH1–CH6 负载电流 | mA（±32767 饱和） |
| 6 | U13 AP22814 故障标志 | 0 正常 / 1 故障（低有效已反相） |
| 7 | 外部 ADC 还原电压 | mV（1:1 分压，实际输入 = 采样 ×2） |
| 8 | 六路插拔位图 | bit0…bit5 = CH1…CH6，1 = 有设备接入 |

### 3.6 主动上报：有设备接入

任何一路电流 **> 7 mA** 时，固件立即主动上报一条事件（不等设备轮询）：

```
{"jsonrpc":"2.0","method":"notifications/event","params":{"name":"1.3","value":1}}   ← 接入
{"jsonrpc":"2.0","method":"notifications/event","params":{"name":"1.3","value":0}}   ← 拔出
```

| 项 | 值 |
|---|---|
| 接入门限 | > **7 mA**（单次采样即触发，不延迟） |
| 拔出门限 | < 5 mA **连续 2 s**（8 次采样）才判拔出，避免负载电流断续造成抖动 |
| 上报位置 | 事件名用该路的工具号 `1.1`…`1.6`，`value` 1=接入 / 0=拔出 |
| 延迟 | 采样到即挂起，总线任务下一轮（≤2 ms）发出，整体 ≤250 ms |
| 频率 | 只在边沿发一次，远低于协议 10 Hz 上限 |

通道与采样一一对应（已按网表核对）：

| 通道 | 使能引脚 | 电流采样脚 |
|---|---|---|
| CH1 | PB7 | PA0（ADC_IN0） |
| CH2 | PB4 | PB1（ADC_IN9） |
| CH3 | PB3 | PA7（ADC_IN7） |
| CH4 | PA10 | PA6（ADC_IN6） |
| CH5 | PA15 | PA5（ADC_IN5） |
| CH6 | PA12 | PA4（ADC_IN4） |

## 3.5 报文形状（实测，v1.4.0 解析器）

`tools/call` 的 `value` 只从 `params.arguments.value` 或 `params.value` 取；下面是逐条实测结果：

| 主机发送形状 | 结果 | 备注 |
|---|---|---|
| `{"params":{"name":"1.1","arguments":{"value":1}}}` | ✅ value=1 | **标准写法，推荐** |
| `{"params":{"name":"1.1","value":1}}` | ✅ value=1 | 也接受（兼容松散写法） |
| `{"params":{"name":"1.1"}}` | ✅ `-32602 missing arguments.value`，**不执行** | v1.5.0 起（此前会当 0 关断） |
| `{"params":{"name":"1.1","arguments":{}}}` | ✅ `-32602`，不执行 | 同上 |
| `{"params":{"name":"1.1","arguments":{"value":0}}}` | ✅ 执行，回 `{"value":0}` | 显式 0 仍正常关断 |
| `{"params":{"name":"1.1","arguments":1}}` | ✅ `-32602 invalid params` | `arguments` 必须是对象 |
| `value` 为 40000（超 int16） | ✅ `-32602 invalid params` | v1.5.0 起（此前静默） |
| `name` 写成 `"1 .1"`（含空格） | ✅ `-32602 invalid params` | v1.5.0 起（此前静默） |
| 语法错（`{"id":12,"method":`） | ✅ `-32700 parse error`，**回显 id** | v1.5.0 起（此前静默） |
| `value` 为 -1 | ✅ 透传 | 本固件按越界回 `-32002` |

**结论（给主板驱动）**

1. 永远带 `"arguments":{"value":N}`，N 必须落在 int16（v1.5.0 起缺参会明确报 `-32602`）；
2. 收到 `-32602` 说明组包有问题，**不要重发**，先修报文；
3. 只有"完全取不到 id"的语法错才会静默；带 id 的错误都会回码，按码处理即可。

## 3.7 报文尺寸实测（512 B 行上限）

本板只暴露 8 条能力，单条应答离 512 B 很远，尺寸不是当前瓶颈：

| 报文 | 实测字节 | 距 512 B 余量 |
|---|---|---|
| `initialize` 应答 | **147 B** | 365 B |
| `tools/list` 应答（8 条，带参数域描述） | **378 B** | 134 B |
| `tools/call` 应答 | **45–46 B** | 466 B |
| `ping` 应答 | **36 B** | 476 B |
| `notifications/event` | **82 B** | 430 B |
| 客户端 `tools/call` 请求（参考） | **94 B** | — |

> 结论：`tools/list` 是唯一接近上限的报文（74%）。若将来要加 `inputSchema`（每条约 +60 B），
> 8 条会到约 860 B，必然超限——那时只能减条数或分页，不能靠调大 `AXK_DDCP_LINE_MAX`（对端写死 512）。

**2026-12-11 实测的一次完整交互**（主控发 `1.1 value=1`，负载 >7 mA 触发插拔事件）：

```
[BUS] rx 94B: {"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"1.1","arguments":{"value":1}}}
[BUS] tx 82B: {"jsonrpc":"2.0","method":"notifications/event","params":{"name":"1.1","value":1}}
[BUS] rx 94B: {"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"1.1","arguments":{"value":1}}}
[BUS] tx 45B: {"jsonrpc":"2.0","id":6,"result":{"value":1}}
```

## 4. 错误约定（本固件当前行为）

DDCP **v1.3.0 起**支持服务端错误区间 `-32001..-32099`，插件 `exec` 返回这些码会**原样透传**；
其它负值统一归一到 `-32603`。本固件已按此约定返回：

| 情况 | 应答 | 设备侧建议动作 |
|---|---|---|
| 未知工具名（本插件号内） | `-32601 unknown tool` | 别再试 |
| 入参越界（`ch 值=2`、`mask=64`、`read 索引=9`） | **`-32002 rejected`**（`AXK_DDCP_E_APP_RANGE`） | 修正参数后再试 |
| 驱动未初始化 / 硬件拒绝 | **`-32005`**（`AXK_DDCP_E_APP_FAULT`） | 稍后重试或报警 |
| 非法 JSON / 缺 `method` | `-32700` / `-32600`，计入 `errors`，通常无应答（无 id 可回） | 检查组包 |
| 未知 method | `-32601 method not found` | 别再试 |
| **工具名不是本插件号**（如 `2.1`） | **静默，不应答**（v1.4.0 多插件共总线规则） | 由被寻址插件应答，勿误判超时 |

## 5. 观测点（不用抓包也能看总线是否通）

USART1 日志每 250 ms 一行（联调期 4 Hz，约占 5% 波特率带宽），末尾带 DDCP 统计：

```
[PWR] m=00 f=0 I=0,0,0,0,0,0 e=7/14 d=<请求数>/<错误数>/<已握手> r=<收字节>
      m=掩码 f=故障 I=CH1..6电流(mA) e=外部ADC/还原(mV) d=DDCP统计 r=RX字节
      丢弃计数非 0 时行尾会追加 ` x=<丢弃行数>`；整行约 47 B
```

- `ddcp=0/0/0`：没有任何报文进来（检查接线/波特率）；
- `ddcp` 请求数增长、`已握手=1`：会话正常；
- 错误数增长：报文被拒（多半是 JSON 格式或能力名不对）。

## 6. 联调步骤

**方式 A：PC 客户端（BL618 驱动未就绪时先用这个）**

```bash
sudo python3 tools/ddcp_client.py --port /dev/ttyACM0          # 只写 0，安全
sudo python3 tools/ddcp_client.py --port /dev/ttyACM0 --enable-ch   # 会真的拉高通道
```
脚本会跑：`initialize → notifications/initialized → tools/list → ping → 8 条 tools/call → 负例`，
逐条打印应答；它同时是 BL618 侧驱动的参考实现。

**方式 B：BL618DG 驱动**

按第 2 节时序实现即可，注意事项：
1. 每次 `tools/call` 只发 `{"value": N}`，不要带 `inputSchema` 之类多余字段；
2. `id` 必须是整数且原样回显匹配；超时（100 ms）用**同 id 同参数**重发；
3. 收到非 `{` 开头的行要丢弃（过渡期总线上可能还有台架命令台的 ASCII 应答）；
4. 握手前发 `tools/call` 也能执行（本实现不强制），但建议按规范先握手。

## 6.5 上游待办（已在 DDCP 仓库提 issue）

| issue | 内容 | 对本板的影响 |
|---|---|---|
| [#1](https://github.com/Ai-Thinker-AiPi/AiPi-Magic-DDCP/issues/1) | 缺 `arguments.value` 被当成 0 | ✅ **v1.5.0 已修**：缺参回 `-32602` 且不调用 `exec`；显式 0 不受影响 |
| [#2](https://github.com/Ai-Thinker-AiPi/AiPi-Magic-DDCP/issues/2) | 结构/参数非法但 `id` 明确时无应答 | ✅ **v1.5.0 已修**：新增 `axk_ddcp_parse_diag()`，回 `-32700`/`-32602` 并回显 id |

两个修复都用 `tools/ddcp_selftest/run.sh` 固化成回归用例（缺参、参数类型错、语法错）。

## 7. 已知限制

| # | 项 | 说明 |
|---|---|---|
| ① | 台架命令台仍在同一总线 | 过渡期并存：`{` 开头走 DDCP，其余走 ASCII 命令；量产前 `AXK_CONSOLE_ENABLE=0` |
| ② | 电流是 250 ms 快照 | `read 0~5` 返回最近一次采样的值（非即时）；要更快需改采样周期 + 事件上报（≤10 Hz） |
| ③ | 超量程无钳位 | >2 A 时读数继续上涨（SY6280 自身限流），固件不置 over 标志 |
| ④ | 事件已实现 | 有设备接入（>7 mA）走 §3.6 主动上报；未握手前不主动发 |
