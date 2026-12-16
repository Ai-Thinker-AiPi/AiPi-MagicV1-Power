#!/usr/bin/env bash
#
# DDCP 应答形状自检（主机侧，不需要板子）
#
# 把子模块里的 DDCP 插件与固件同款能力表编译成可执行文件，喂进主板会发的
# 真实报文，逐条打印应答与字节数。改协议版本、改能力表、改错误码后先跑这个。
#
# 用法：tools/ddcp_selftest/run.sh
#
set -Eeuo pipefail

REPO_ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
DDCP="${REPO_ROOT}/third_party/ddcp"
OUT="$(mktemp -d /tmp/ddcp-selftest.XXXXXX)"
BIN="${OUT}/selftest"

cleanup() { rm -f "${BIN}" "${OUT}/selftest.o"; rmdir "${OUT}" 2>/dev/null || true; }
trap cleanup EXIT

if [[ ! -f "${DDCP}/src/axk_ddcp_plugin.c" ]]; then
    echo "子模块未初始化：git submodule update --init third_party/ddcp" >&2
    exit 1
fi

echo "== 编译（DDCP $(cat "${DDCP}/VERSION" 2>/dev/null || echo '?')）"
cc -std=gnu99 -O1 -Wall -Wextra \
    -DAXK_DDCP_PLUGIN_PAGE_MAX=3U \
    -I "${DDCP}/include" -I "${DDCP}/config" -I "${REPO_ROOT}/User" \
    "${REPO_ROOT}/tools/ddcp_selftest/selftest.c" \
    "${DDCP}/src/axk_ddcp.c" \
    "${DDCP}/src/axk_ddcp_plugin.c" \
    -o "${BIN}"

echo "== 跑报文"
"${BIN}"
