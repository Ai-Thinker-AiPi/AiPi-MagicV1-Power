#!/usr/bin/env bash
#
# 启动 OpenOCD GDB server（WCH-LinkE，监听 :3333），供 riscv-none-elf-gdb 连接
#
# 用法：
#   tools/gdbserver.sh &           后台起服务
#   tools/toolchain/bin/riscv-none-elf-gdb build/AiPi-MagicV1-Power.elf \
#       -ex "target remote :3333" -ex "load" -ex "b main" -ex "c"
#
# 环境变量：OPENOCD_SPEED（默认 2000 kHz）
#
set -Eeuo pipefail

REPO_ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
SPEED="${OPENOCD_SPEED:-2000}"

if ! command -v openocd >/dev/null 2>&1; then
    echo "找不到 openocd（需要带 wlinke 适配器的 WCH 定制版）" >&2
    exit 1
fi

echo "OpenOCD GDB server: ${REPO_ROOT}（adapter speed ${SPEED} kHz，端口 3333）"

exec openocd \
    -f target/wch-riscv.cfg \
    -c "adapter speed ${SPEED}" \
    -c "init" \
    -c "reset halt"
