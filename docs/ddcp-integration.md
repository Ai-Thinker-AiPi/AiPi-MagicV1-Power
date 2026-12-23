# DDCP 联调约定（Power 板 ↔ BL618DG 主控）

> 2026-12-23｜固件 `0.2.16`｜协议子模块 `third_party/ddcp` **v1.6.3+local-fixes**（分支`fix/plugin-tools-stack-scratch`，`72a6081`；基于v1.6.3，含b7f95db分页scratch栈优化与72a6081 manifest编译开关）
> 角色：**Power 板 = MCP server（插件端）**；BL618DG = MCP client（设备端）。

## 1. 物理层与会话

| 项 | 值 |
|---|---|
| 接口 | USART2：PA2=TX/PA3=RX → U36-5 EXT_TXD / U36-3 EXT_RXD；115200 8N1，无流控 |
| 分帧 | 一行一条 JSON，`
` 结束；≤512 B（不含换行）；`
` 忽略；纯行首 `{` 才进 DDCP |
| 总线约束 | **总线上只许 JSON**。正式构建默认关闭台架 ASCII console；非`{`行静默丢弃 |
| 应答时限 | 100 ms 预算；主控超时同 id 同参数重发一次；ch/mask/read 均幂等或只读 |

时序：`initialize(id=1)` → result（**serverInfo.name="power", version="0.2.16"**）→ `notifications/initialized`（无 id，不回复）→ `tools/list(id=2, params:{})` → 第一页3条+`nextCursor` → 原样回传游标直到无nextCursor（共3页496/496/345 B，收齐8条）→ `tools/call(id=3, name="1.1", arguments:{value:1})` → `ping(id=4)`。主机永远带 `arguments.value`（int16），缺参/类型错回 `-32602` 且不执行。

### 1.1 v1.6.x工具元数据（Power v0.2.16）

`initialize.result.serverInfo.name` = **power**、version = **0.2.16**（≤24 B）。**wire工具名仍是协议键 `1.1`..`1.8`**，不能改成显示名；v1.6在`tools/list`中增加可选元数据，解析后 `description` 成为设备别名(name)供显示：

```json
{"name":"1.7","description":"power.read","kind":"sensor","desc":"读遥测索引0-29：电流mA/电压mV/位图"}
```

| cap | 显示名(description→name) | kind | unit | min..max | desc |
|---|---|---|---|---|---|
|1.1–1.6|power.ch1…power.ch6|actuator|空串（已知无量纲）|0..1|对应 CH1..CH6 5V输出：0=关，1=开|
|1.7|power.read|sensor|未知（混合量纲）|未知|读遥测索引0-29：电流mA/电压mV/位图|
|1.8|power.mask|control|空串|0..63|设置六路开关掩码：bit0-5对应CH1-CH6|

元数据使8条工具超过一行512 B，v1.6+插件自动按行宽分页（3条/3条/2条，496/496/345 B）。新主控必须按`nextCursor`翻完3页；**当前现场日志为`ready=1 caps=8`（主控已升级支持游标）**。旧v1.5.2主控不会翻页、只注册第一页3条的`ready:3 caps`是历史兼容现象，不再是当前状态；若再现请先核对主控DDCP版本/游标消费端。本仓不改主控。

**异步 TX 队列**：固件应答在 `pwr_bus` 里解析、组装后原子入 768 B TX 环形队列，由 TXE 中断发送后立即返回继续收。
因此入站无需等 33 ms 应答发完；但 TX 队列满（如主机洪泛大应答）该应答会被丢弃并计 errors，不会返回错误码；
**主控应严格一问一答**，超时重试，不要把大量 `tools/list` 无间隔压入。`r=`收字节可看入站，`d=req/err/ready` 看统计。

## 2. 能力表（plugin_id=1，8 条）

| cap | alias | 入参 value | 出参 value | 说明 |
|---|---|---|---|---|
| 1.1–1.6 | `power.ch1`…`power.ch6` | 1=开 0=关，其它→-32002 | **软件命令态**6位掩码 | CH1..6 EN：PB7/PB4/PB3/PA10/PA15/PA12 |
| 1.7 | `power.read` | 0–29，>29→-32002 | 对应读数 | 只读；不触发ADC，不改变输出 |
| 1.8 | `power.mask` | 目标6位掩码 0–63，>63→-32002 | 应用后命令态掩码 | 一次设六路；**这是写能力，不能当读用** |

（表内为v1.6.x元数据的显示名；协议`name`/事件`params.name`仍是`1.x`主键。）

v1.6.2的`working_current`可为整数mA或字符串`"NC"`（不检测）；Power当前全部声明实测整数20mA，未使用NC。v1.6.3新增插件级`manifest/get`（header/fields两阶段分页，供主控按HA词汇展示）；但Power 32KB Flash余量仅约2.4KB，默认manifest构造代码即溢出136B，加8字段静态manifest约+1.2KB更放不下，故Power编译`AXK_DDCP_PLUGIN_ENABLE_MANIFEST=0`：不提供manifest（回-32601，主控按generic），其余tools元数据/分页不变。

v1.6.1新增可选 `working_current`：Power全部8条能力统一声明 **20 mA**（`has_working_current=1, working_current=20`）。该20mA来自用户提供的真实正常工作电流实测数据，是已确认的声明值，不是占位或推测。DDCP只透传该声明、不测量/判定故障；具体测试工况/容差以测试记录为准。未知应省略字段(`has=0`)，确知为0才可写`has=1,working_current=0`。

### 2.1 只读复用索引（1.7 read）

| value | 返回 | 单位/范围/错误 |
|---|---|---|
| 0–5 | CH1–CH6 负载电流（已校准零漂并物理换算） | int16 mA 四舍五入；快照陈旧/未采样/该路ADC满轨→**-32005**（不当有效电流） |
| 6 | U13 AP22814 FLG，低有效已反相 | 0=正常或VBUS不在位；1=VBUS在位且U13过流/过温；**只覆盖U13，不覆盖六路** |
| 7 | 外部ADC输入电压（R40/R41 1:1还原） | int16 mV；未采样/陈旧/外部ADC正满轨→-32005 |
| 8 | 负载在位位图（相对基线的电流变化量推断，当前已确认在位level） | bit0..5=CH1..6；需遥测快照有效，否则-32005 |
| 9 | **软件命令态掩码（只读）** | bit0..5；这是 `pwr mask` 应调用的索引（不是写能力1.8！） |
| 10 | ADC 正满轨位图 | bit0..5=六路电流，bit6=外部ADC；需快照有效，否则-32005 |
| 11 | 健康位图 | 见§2.2；无需遥测快照（用于诊断） |
| 12–17 | CH1–CH6 最近12个快照的3 s滑动平均电流 | int16 mA；快照陈旧/该路满轨→**-32005**；启动/校准后按已有样本平均，约3 s填满 |
| 18–23 | CH1–CH6 同一12快照/约3s窗口内的最大瞬时均值 | int16 mA；与平均同一窗口、同一快照；残缺/满轨→-32005 |
| 24–29 | CH1–CH6 同一窗口内的最小瞬时均值 | 同上；无样本时为0 |
| 其它 | — | -32002（范围错），不改状态 |

#### 2.2 健康位（read index 11）

| 位 | 名称 | 含义 |
|---|---|---|
| bit0 | CLOCK_HSI | 1=HSE 不可用，已回落内部 HSI（精度/温漂变差，UART可能仍正常，应告警） |
| bit1 | USB_PRESENT | 1=PB5分压节点高（USB VBUS 在位）；FLG只在此时解释 |
| bit2 | CAL_OK | 1=零漂校准有效 |
| bit3 | TELEMETRY_OK | 1=遥测快照存在且未陈旧（<750 ms） |
| bit4 | ADC_OK | 1=ADC1 初始化/硬件校准完成 |
| bit5 | U13_FAULT | 1=VBUS在位且U13 FLG低（故障） |

### 2.3 负载在位事件（电流变化推断，不是物理插拔检测）

完成后（`notifications/initialized`）才主动发送；握手前发生的边沿也会入队，握手后补发：
```
{"jsonrpc":"2.0","method":"notifications/event","params":{"name":"1.N","value":1}}  // N=CH1..6 负载在位
{"jsonrpc":"2.0","method":"notifications/event","params":{"name":"1.N","value":0}}  // 负载不在位
```
**v0.2.16起不再用 `>7mA`/`<5mA` 绝对门限判边沿**，改用每路参考基线的带符号电流变化量ΔI（参考基线Q4定点、1/8 EMA只在无候选等待时缓跟，候选期间冻结，确认时跳到新电平）：
- **ABSENT→PRESENT（value=1）**：`ΔI≥+3mA` 连续2个完整快照。
- **PRESENT→ABSENT（value=0）**：`ΔI≤−3mA`、当前读数回落≤2mA空载带、连续2个完整快照。这样负载自身电流起伏（如呼吸灯6~17mA）不会因下探被当拔出；但插件自身休眠/关断到≤2mA与物理拔出无法区分。
- **时延**：2拍=250ms×2≈0.5s；按节拍估算跨采样边界/扫描稀释最坏约0.6~0.8s，仍<1s，没有1s以上的确认窗。快照250ms/次、扫描约116ms；总线每5ms服务一条事件。实际端到端时延含主控UI/轮询，需实机测。
- **初始化/控电静默**：ON后连续2拍一致（差<3mA）才提交平均基线；基线≥3mA→初始PRESENT(read8=1)，否则ABSENT(read8=0)，均不产生事件。ON时已带4mA低电流负载也静默认PRESENT。主机成功写1.1~1.6/1.8：OFF位进OFF、静默清read8/基线/候选并丢弃旧待发事件；ON位进INIT、read8清0静默建基线不报插入；同值重写不改；自动boot-on同INIT；OFF/INIT期间变化不承诺事件，OFF期间无法检测物理拔插。v0.2.15确立的“主机控电不产生虚假插拔事件”语义保留。
- **确认/噪声**：需连续同向2拍；单次尖峰/交替毛刺清候选不报事件。阈值 `AXK_PLUG_DELTA_MA=3`、`AXK_PLUG_IDLE_MA=2`（mA）定义在`User/axk_power_plug.h`，是**待真实低电流插件+本板噪声标定的初值**；低于3mA变化与噪声不可区分，约2mA以下插件/微小变化不保证检出。插拔事件是电流变化推断的负载在位，不是物理连接传感器。事件一帧82 B；每通道挂起覆盖最新值；host控电旧pending在mask变化时失效。
- **主控消费端**：必须不把自身控电的read8 level变化当device inserted/重握手；只有基线后的notifications/event作为插拔提示。2026-12-23只读复核：主控已提交`69daf0f`按此口径把通知作为插拔权威（read8只作level），本机HEAD`94b07c1`；该仓库有未提交本地改动且本次未做主控回归/端到端实机验证。

## 3. 错误约定（v1.3.0起业务错误区间）

| 情况 | error.code | 设备侧建议 |
|---|---|---|
| 未知工具名（本插件号内） | -32601 | 不重试 |
| 入参越界(ch值=2、mask=64、read>29) | **-32002** | 修正参数 |
| 校准锁定期间 ch/mask 写入 | **-32003** | 稍后重试/保持安全态（最长校准约52ms） |
| 驱动未初始化、采样陈旧/未就绪、ADC饱和/写失败 | **-32005** | 报警/查健康(read11)和满轨(read10) |
| 非法 JSON/参数类型/缺value | -32700/-32602（能取id则回显） | 修报文不重发 |
| 未知 method | -32601 | 不重试 |
| 工具名不是本插件号(如2.1) | 静默 | 勿当故障，由目标插件应答 |

## 4. 测量精度与饱和规则（固件0.2.0）

- V+=5 V 时 INA180A3 输出摆幅可到约4.97 V，但 MCU ADC 最大3.3 V；因此 **ADC码到4095即饱和**。固件把该路
  `overrange_mask` 置位并使1.7 read对应项回 -32005，不把3.3 V当有效电流（最大有效读数约3.29 A<饱和）。
- 换算：`I = (Vout−Vzero)/(Rshunt×G)`，`Rshunt=10 mΩ`、`G=100 V/V`、`VREF=3300 mV`、`ADC满量程4096码`；
  v0.2.5起每路64轮×8有效=512样交错扫描（约116ms窗口、普通算术平均，绝不去极值；32次去极值实测把均值压到5.5mA，已否决）后Q16换算；v0.2.3再加µA域每通道线性校准（14/40/200/1500mA四点）。另维护12个快照(约3s)滑动平均，`read12~17`返回该均值。详见 [firmware.md](firmware.md)。
- **实测边界**：同负载标准功耗仪3s均值14mA@5V，旧v0.2.1普通256读数约11.3mA、连续3s原始采样约11.2mA；v0.2.2起交错扫描及新标定后动态呼吸灯尚未在同一设置复验。默认发布不做逐板标定（BENCH_CALIBRATION=OFF）；台架标定系数只对当前板有效，绝对误差不要当计量级。
- 采样节拍：`pwr_status` 每250ms起点一次（`vTaskDelayUntil`），v0.2.5起6路交错快速扫描约116ms + 外部ADC/打印；因此 `read` 是
  **最近一次250ms周期快照**，不是即时触发；快照年龄>750ms返回-32005。低于250ms的瞬态/短路不由软件捕获。
- 看门狗：双任务存活+IWDG约2s；连续8次采样失败或在复位前不喂狗，硬件复位后所有通道默认关断。

## 5. 联调观测

USART1 250ms日志（115200只发；带宽远低于10%，长trace会额外占）：
```
[PWR] m=00 f=0 I=0,0,0,0,0,0 e=7/14 o=00 d=0/0/0 r=0
  m=命令态掩码 f=U13故障 I=计算电流mA e=外部ADC/还原mV o=ADC满轨位图 d=DDCP req/err/ready r=RX字节 x=丢弃(若有)
```
- `d=0/0/0`且`r`不增：无报文进来，查接线/波特率/RX。
- `d`增长、ready=1：会话正常；`errors`增长查JSON/队列满/失败。
- `r`增长但req不增：分帧丢行，`x`及`read11`健康状态检查；半行超时20ms或超512B会丢整行。

PC客户端（主机，不改固件）：`python3 tools/ddcp_client.py --port <串口> [--enable-ch]`，已支持v1.6分页并打印真实显示名/kind/unit/min/max/desc。
默认写0会关断六路；`--enable-ch`会逐路拉高再关。BL618侧旧参考台账仍称v1.5，以主控仓实际DDCP版本为准。
旧的 `firmware/power/power_plugin.c`（4条旧 `power.*`）已废弃，见主控仓 README 注记，不再作为协议依据。
