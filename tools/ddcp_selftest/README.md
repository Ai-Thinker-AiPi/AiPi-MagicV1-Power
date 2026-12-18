# DDCP 应答形状自检（主机侧）

不需要板子：把 `third_party/ddcp` 的报文层与插件实现，按固件同款能力表编译成主机程序，
喂进固件会发的真实报文，逐条校验应答与字节数。

```bash
tools/ddcp_selftest/run.sh
```

当前期望（Power v0.2.12 / DDCP v1.6.3+local-fixes）：**ALL PASS**，`requests=11 errors=3 initialized=1 fails=0`。
覆盖`serverInfo.name=power`/version0.2.12、8条能力的真实显示名`power.ch1..6`/`power.read`/`power.mask`与kind/unit/min/max/desc、`working_current=20mA`真实实测声明、`AXK_DDCP_PLUGIN_PAGE_MAX=3U`下三页分页每页≤512B且收齐8条、握手前not initialized、initialized静默、ping、未知工具-32601、范围错-32002、外部插件静默、缺参/类型错-32602、坏JSON、未知method等。

v0.2.12起caps表由`User/axk_power_ddcp_caps.h`的X-macro元数据与固件共用（主机侧exec为stub）；自检断言仍保留独立黄金值，能发现清单被误改。

修改 `User/axk_power_ddcp.c` 能力表或版本后，同步修改 `selftest.c` 期望再跑。主机自检不替代上板联调与真实DDCP读写；完整工具说明见 `docs/tools.md`。
