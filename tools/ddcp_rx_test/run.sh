#!/usr/bin/env bash
#
# 接收分帧的单元测试（主机侧，不需要板子）
#
#   tools/ddcp_rx_test/run.sh          # 跑全部用例
#
# 覆盖：正常行、CRLF、空行、多条连发、恰好 512 字节、513 字节超长、
#       超长后紧跟正常行、半行超时，以及"环形缓冲 + 随机分片"的 500 条压力用例。
set -Eeuo pipefail

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$(mktemp -d /tmp/ddcp-rx-test.XXXXXX)"
trap 'rm -rf "${OUT}"' EXIT

CFLAGS=(-std=gnu99 -O1 -Wall -Wextra -I "${ROOT}/User")

echo "== 编译并运行 test_frame"
cc "${CFLAGS[@]}" "${ROOT}/tools/ddcp_rx_test/test_frame.c" "${ROOT}/User/axk_ddcp_frame.c" -o "${OUT}/test_frame"
"${OUT}/test_frame"

echo
echo "== 编译并运行 test_ring"
cc "${CFLAGS[@]}" "${ROOT}/tools/ddcp_rx_test/test_ring.c" "${ROOT}/User/axk_ddcp_frame.c" -o "${OUT}/test_ring"
"${OUT}/test_ring"
