#!/usr/bin/env python3
"""DDCP 设备侧客户端（PC 台架用）：对 Power 板跑一遍 MCP 会话。

用途
----
- BL618DG 侧驱动还没就绪时，先用 PC 验证 Power 板的 DDCP 插件；
- 作为 BL618 侧驱动的**参考实现**：本脚本发出的每一条报文都是驱动该发的。

接线
----
板子 USART2：U36-5 = EXT_TXD（板 → PC RX）、U36-3 = EXT_RXD（PC TX → 板），GND 共地。
115200 8N1。

用法
----
    python3 tools/ddcp_client.py --port /dev/ttyACM0
    python3 tools/ddcp_client.py --port COM7 --baud 115200
    python3 tools/ddcp_client.py --port /dev/ttyACM0 --enable-ch   # 允许把通道打开

安全：默认所有 ch/mask 调用只写 0（关断），不会给负载上电；要验证导通必须显式加
`--enable-ch`，且逐个通道、写 1 后再写 0 复原。
"""

from __future__ import annotations

import argparse
import json
import sys
import time

try:
    import serial
except ImportError:  # pragma: no cover
    sys.exit("需要 pyserial：pip install pyserial")

PROTOCOL_VERSION = "2025-06-18"
PLUGIN_ID = 1

# cap_id -> (方法名, 测试入参)
# 协议层能力上限 AXK_DDCP_TOOLS_MAX = 8，所以是"六路开关 + 一个复用读 + 掩码"
CAPS = {
    1: ("power.ch1", 0),
    2: ("power.ch2", 0),
    3: ("power.ch3", 0),
    4: ("power.ch4", 0),
    5: ("power.ch5", 0),
    6: ("power.ch6", 0),
    7: ("power.read", 0),
    8: ("power.mask", 0),
}

# read 的复用索引：0~5 通道电流、6 U13故障、7 外部 ADC、8 负载在位、
# 9 软件命令态掩码(只读，写掩码是 1.8)、10 ADC 满轨位图、11 健康位图
READ_MUX = {
    0: "cur1", 1: "cur2", 2: "cur3", 3: "cur4", 4: "cur5", 5: "cur6",
    6: "flg", 7: "exp", 8: "plugged", 9: "cmd_mask", 10: "overrange", 11: "health",
    12: "avg1", 13: "avg2", 14: "avg3", 15: "avg4", 16: "avg5", 17: "avg6",
    18: "max1", 19: "max2", 20: "max3", 21: "max4", 22: "max5", 23: "max6",
    24: "min1", 25: "min2", 26: "min3", 27: "min4", 28: "min5", 29: "min6",
}


class Client:
    """极简 DDCP 客户端：一行一条 JSON，按 id 匹配应答。"""

    def __init__(self, port: str, baud: int, timeout: float) -> None:
        self.ser = serial.Serial(port, baud, timeout=0.05)
        self.timeout = timeout
        self.next_id = 1
        self.failures: list[str] = []
        time.sleep(0.2)
        self.ser.reset_input_buffer()

    def close(self) -> None:
        self.ser.close()

    def send_raw(self, payload: dict | str) -> None:
        line = payload if isinstance(payload, str) else json.dumps(payload, separators=(",", ":"))
        self.ser.write(line.encode("utf-8") + b"\n")
        self.ser.flush()

    def read_line(self, deadline: float) -> str | None:
        buf = b""
        while time.time() < deadline:
            chunk = self.ser.read(1)
            if not chunk:
                continue
            if chunk == b"\n":
                return buf.decode("utf-8", "replace").strip("\r")
            buf += chunk
            if len(buf) > 1024:
                buf = b""
        return None

    def request(self, method: str, params: dict | None, expect_id: int | None = None) -> dict | None:
        req_id = self.next_id if expect_id is None else expect_id
        self.next_id = req_id + 1
        msg = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            msg["params"] = params
        self.send_raw(msg)

        deadline = time.time() + self.timeout
        while True:
            line = self.read_line(deadline)
            if line is None:
                self.failures.append(f"{method}: 无应答（id={req_id}）")
                print(f"  [FAIL] {method} id={req_id}: 超时无应答")
                return None
            if not line.startswith("{"):
                print(f"  [skip] 非 JSON 行: {line!r}")
                continue
            try:
                resp = json.loads(line)
            except json.JSONDecodeError:
                print(f"  [skip] 解析失败: {line!r}")
                continue
            if resp.get("id") != req_id:
                print(f"  [skip] id 不匹配（期望 {req_id}，收到 {resp.get('id')}）")
                continue
            return resp

    def notify(self, method: str, params: dict | None = None) -> None:
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        self.send_raw(msg)


TOOL_KINDS = ("sensor", "actuator", "interaction", "control", "compute")


def _is_int(v: object) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def _text_ok(v: object, max_bytes: int) -> bool:
    if not isinstance(v, str):
        return False
    b = v.encode("utf-8")
    return len(b) <= max_bytes and all(c >= 0x20 and c != 0x7F for c in b)


def metadata_text(tool: dict, failures: list[str]) -> str:
    """按DDCP v1.6.3显示可选元数据；缺键=未知(has=0)，NC=不检测，字段非法单独报异常但不丢工具。"""
    wire = str(tool.get("name", "?"))
    parts = [f"name={tool.get('description', '(missing)')!r}"]
    kind = tool.get("kind", None)
    if kind is None:
        parts.append("kind=unknown")
    elif kind in TOOL_KINDS:
        parts.append(f"kind={kind}")
    else:
        parts.append(f"kind=INVALID({kind!r})")
        failures.append(f"tool {wire}: invalid kind {kind!r}")
    unit = tool.get("unit", None)
    if unit is None:
        parts.append("unit=unknown")
    elif _text_ok(unit, 8):
        parts.append(f"unit={unit!r}")
    else:
        parts.append(f"unit=INVALID({unit!r})")
        failures.append(f"tool {wire}: invalid unit {unit!r}")
    spans = {}
    for key in ("min", "max"):
        val = tool.get(key, None)
        if val is None:
            parts.append(f"{key}=unknown")
        elif _is_int(val) and -32768 <= val <= 32767:
            spans[key] = val
            parts.append(f"{key}={val}")
        else:
            parts.append(f"{key}=INVALID({val!r})")
            failures.append(f"tool {wire}: invalid {key} {val!r}")
    if "min" in spans and "max" in spans and spans["min"] > spans["max"]:
        failures.append(f"tool {wire}: min>max ({spans['min']}>{spans['max']}); range must be unknown")
    desc = tool.get("desc", None)
    if desc is None:
        parts.append("desc=unknown")
    elif _text_ok(desc, 48):
        parts.append(f"desc={desc!r}")
    else:
        parts.append(f"desc=INVALID({desc!r})")
        failures.append(f"tool {wire}: invalid desc")
    wc = tool.get("working_current", None)
    if wc is None:
        parts.append("working_current=unknown")
    elif wc == "NC":
        parts.append("working_current=NC(not checked)")
    elif _is_int(wc) and 0 <= wc <= 65535:
        parts.append(f"working_current={wc}mA")
    else:
        parts.append(f"working_current=INVALID({wc!r})")
        failures.append(f"tool {wire}: invalid working_current {wc!r}")
    return " ".join(parts)


def probe_manifest(cli: "Client") -> None:
    """v1.6.3可选manifest/get：header页→带cursor的fields页；-32601表示插件未提供，属正常generic回退。"""
    print("[2b] manifest/get (optional)")
    resp = cli.request("manifest/get", {})
    if resp is None:
        return
    if "error" in resp:
        code = resp["error"].get("code")
        if code == -32601:
            print("  manifest unavailable (-32601) -> generic display")
        else:
            print(f"  manifest/get error {code}; host falls back to generic")
        return
    result = resp.get("result", {})
    if not isinstance(result, dict):
        print("  manifest result invalid -> generic")
        return
    print(f"  card={result.get('card', '?')} title={result.get('title', '?')}")
    cursor = result.get("nextCursor")
    fields = 0
    pages = 1
    while cursor not in (None, ""):
        if (not isinstance(cursor, str)) or len(cursor.encode("utf-8")) > 8 or pages > 9:
            cli.failures.append(f"manifest/get nextCursor 非法或页数超限: {cursor!r}")
            break
        resp = cli.request("manifest/get", {"cursor": cursor})
        if resp is None:
            break
        if "error" in resp:
            print(f"  manifest/get error {resp['error'].get('code')}; generic fallback")
            return
        result = resp.get("result", {})
        for f in result.get("fields", []):
            fields += 1
            print(f"  field {f.get('key')}: name={f.get('name')!r} platform={f.get('platform')!r} "
                  f"cap={f.get('cap')} arg={f.get('arg')} unit={f.get('unit_of_measurement')!r} "
                  f"class={f.get('device_class')!r} scale={f.get('scale', 1)} summary={f.get('summary', True)}")
        cursor = result.get("nextCursor")
        pages += 1
    print(f"  manifest fields={fields} pages={pages}")


def call_cap(cli: Client, cap_id: int, name: str, value: int) -> None:
    resp = cli.request("tools/call", {"name": f"{PLUGIN_ID}.{cap_id}", "arguments": {"value": value}})
    if resp is None:
        return
    if "error" in resp:
        code = resp["error"].get("code")
        print(f"  [ERR ] 1.{cap_id} {name:5s} value={value:<3d} → error {code}")
        return
    result = resp.get("result", {})
    if "value" in result:
        print(f"  [ OK ] 1.{cap_id} {name:5s} value={value:<3d} → {result['value']}")
    elif result.get("isError"):
        print(f"  [ERR ] 1.{cap_id} {name:5s} value={value:<3d} → result.isError")
    else:
        print(f"  [ ?? ] 1.{cap_id} {name:5s} → {json.dumps(result, ensure_ascii=False)}")


def main() -> int:
    ap = argparse.ArgumentParser(description="DDCP 设备侧客户端（Power 板台架验证）")
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--timeout", type=float, default=1.0, help="单次请求等待上限（秒）")
    ap.add_argument("--enable-ch", action="store_true", help="允许把通道打开（默认只写 0）")
    args = ap.parse_args()

    cli = Client(args.port, args.baud, args.timeout)
    ok = True
    try:
        # 1) 握手
        print("[1] initialize")
        resp = cli.request("initialize", {
            "protocolVersion": PROTOCOL_VERSION,
            "capabilities": {},
            "clientInfo": {"name": "power-ddcp-client", "version": "0.1.0"},
        })
        if not resp or "result" not in resp:
            print("  [FAIL] 没有拿到 initialize 结果")
            return 2
        info = resp["result"]
        print(f"  protocolVersion = {info.get('protocolVersion')}")
        print(f"  serverInfo      = {info.get('serverInfo')}")
        print(f"  capabilities    = {info.get('capabilities')}")

        # 2) 握手完成通知（无应答）
        cli.notify("notifications/initialized")

        # 3) 能力枚举（v1.6 元数据会把8条分多页：按nextCursor收齐，最多8页）
        print("[2] tools/list (paginated)")
        tools = []
        cursor = None
        pages = 0
        while True:
            params = {} if cursor is None else {"cursor": cursor}
            resp = cli.request("tools/list", params)
            result = (resp or {}).get("result", {})
            page_tools = result.get("tools", [])
            if not isinstance(page_tools, list):
                cli.failures.append("tools/list tools 非数组")
                break
            tools.extend(page_tools)
            pages += 1
            cursor = result.get("nextCursor")
            if cursor is None or cursor == "":
                break
            if (not isinstance(cursor, str)) or len(cursor.encode("utf-8")) > 8 or pages >= 8:
                cli.failures.append(f"tools/list nextCursor 非法或页数超限: {cursor!r}")
                break
        print(f"  工具数 = {len(tools)}（{pages} 页）")
        for tool in tools:
            print(f"    wire={tool.get('name', '?')!s:>3}  {metadata_text(tool, cli.failures)}")
        if len(tools) != len(CAPS):
            cli.failures.append(f"tools/list 条目数 {len(tools)} != {len(CAPS)}")

        probe_manifest(cli)

        # 4) 心跳
        print("[3] ping")
        resp = cli.request("ping", None)
        print(f"  → {json.dumps((resp or {}).get('result'), ensure_ascii=False)}")

        # 5) 逐条能力
        print("[4] tools/call（默认只写 0；加 --enable-ch 才会拉高通道）")
        for cap_id, (name, value) in CAPS.items():
            if (cap_id <= 6) and args.enable_ch:
                call_cap(cli, cap_id, name, 1)
                time.sleep(0.2)
                call_cap(cli, cap_id, name, 0)
            else:
                call_cap(cli, cap_id, name, value)

        # 5b) read 复用索引逐个走一遍
        print("[4b] tools/call 1.7 read 复用索引")
        for index, label in READ_MUX.items():
            call_cap(cli, 7, f"read({label})", index)

        # 6) 负例：不存在的工具 → -32601
        print("[5] 负例 tools/call name=1.99")
        resp = cli.request("tools/call", {"name": f"{PLUGIN_ID}.99", "arguments": {"value": 0}})
        code = (resp or {}).get("error", {}).get("code")
        print(f"  → error code {code}（期望 -32601）")
        if code != -32601:
            cli.failures.append(f"未知工具未返回 -32601（实际 {code}）")
    finally:
        cli.close()

    print()
    if cli.failures:
        print(f"结果：{len(cli.failures)} 项异常")
        for item in cli.failures:
            print(f"  - {item}")
        return 1

    print("结果：全部通过")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
