# DDCP 应答形状自检（主机侧）

不需要板子：把 `third_party/ddcp` 的报文层与插件实现，按固件同款能力表编译成主机程序，
喂进主板会发的真实报文，逐条打印应答与字节数。

```bash
tools/ddcp_selftest/run.sh
```

**用途**

- 升级 DDCP 子模块后，先确认 `tools/list` 条数（上限 `AXK_DDCP_TOOLS_MAX = 8`）、
  单行长度（上限 512 B）、错误码（`-32601` / `-32002` / 静默规则）没变；
- 改能力表（`User/axk_power_ddcp.c`）后，同步改本目录 `selftest.c` 里的别名，再跑一遍。

**当前期望输出（DDCP v1.4.0）**

| 报文 | 期望 |
|---|---|
| `initialize` | `result{protocolVersion, capabilities{tools{}}, serverInfo}`，147 B |
| `notifications/initialized` | 无应答 |
| `tools/list` | 8 条 / 327 B |
| `tools/call 1.1 value=1` | `{"result":{"value":…}}`，45 B |
| `ping` | `{"result":{}}`，36 B |
| 未知工具 `1.99` | `-32601` |
| `mask=64` | `-32002`（服务端错误区间） |
| 其他插件号 `2.1` | **静默**（v1.4.0 多插件规则） |
| 未知方法 | `-32601` |
| 坏 JSON | 不应答，`errors=1` |

> 本自检只验证"应答形状"，不替代上板联调；能力语义仍需 `tools/ddcp_client.py` + 真机。
