#!/usr/bin/env bash
# 主机侧纯算法/状态机测试，不需要板子/交叉工具链
set -Eeuo pipefail
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$(mktemp -d /tmp/power-host-test.XXXXXX)"
trap 'rm -rf "$OUT"' EXIT
cc -std=c99 -O2 -Wall -Wextra -Werror -I "$ROOT/User" \
    "$ROOT/tools/host_tests/power_math_test.c" "$ROOT/User/axk_power_math.c" -o "$OUT/power_math_test"
cc -std=c99 -O2 -Wall -Wextra -Werror -I "$ROOT/User" \
    "$ROOT/tools/host_tests/plug_state_test.c" "$ROOT/User/axk_power_plug.c" -o "$OUT/plug_state_test"
"$OUT/power_math_test"
"$OUT/plug_state_test"
