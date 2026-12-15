# DDCP 应答形状自检（主机侧）

不需要板子：把 `third_party/ddcp` 的报文层与插件实现，按固件同款能力表编译成主机程序，
喂进固件会发的真实报文，逐条校验应答与字节数。

```bash
tools/ddcp_selftest/run.sh
```

当前期望（Power v0.2.5 / DDCP v1.5.2）：**ALL PASS**，`requests=9 errors=3 initialized=1 fails=0`。
覆盖版本0.2.5、8条能力、`tools/list`别名`read 0-29`/`mask 0-63`、握手前不ready、initialized静默、ping、未知工具-32601、范围错-32002、外部插件静默、缺参/类型错-32602、坏JSON、未知method等。

修改 `User/axk_power_ddcp.c` 能力表或版本后，同步修改 `selftest.c` 期望再跑。主机自检不替代上板联调与真实DDCP读写；完整工具说明见 `docs/tools.md`。
