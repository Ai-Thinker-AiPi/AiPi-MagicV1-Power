#!/usr/bin/env bash
#
# 用 WCH-LinkE + WCH 定制版 OpenOCD 烧录固件（校验 + 复位运行）
#
# 用法：
#   tools/flash.sh [elf 路径]        默认 build/AiPi-MagicV1-Power.elf
#   OPENOCD_SPEED=500 tools/flash.sh 信号不好时降速（默认 2000 kHz）
#
set -Eeuo pipefail

REPO_ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
ELF="${1:-${REPO_ROOT}/build/AiPi-MagicV1-Power.elf}"
SPEED="${OPENOCD_SPEED:-2000}"

if [[ ! -f "${ELF}" ]]; then
    echo "找不到固件：${ELF}" >&2
    echo "先构建：cmake --build build -j" >&2
    exit 1
fi

if ! command -v openocd >/dev/null 2>&1; then
    echo "找不到 openocd（需要带 wlinke 适配器的 WCH 定制版）" >&2
    exit 1
fi

echo "烧录 ${ELF}（adapter speed ${SPEED} kHz）"

exec openocd \
    -f target/wch-riscv.cfg \
    -c "adapter speed ${SPEED}" \
    -c "program ${ELF} verify reset exit"
