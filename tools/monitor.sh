#!/usr/bin/env bash
#
# 通过 SWD（WCH-LinkE）观察固件：通道掩码、故障、六路电流、外部 ADC
#
# 用法：
#   tools/monitor.sh              # 每秒一行，Ctrl-C 退出
#   INTERVAL=0.5 tools/monitor.sh # 改刷新间隔（秒，整数）
#
# 原理：保持一个 gdb 会话，按周期 resume → 计时 → halt → 读变量，读完再 resume，
#       因此固件在两次采样之间是正常运行的（每次只停约 100 ms）。
#
# 依赖：openocd（WCH 定制版）、tools/toolchain/bin/riscv-none-elf-gdb、已烧录固件
#
set -Eeuo pipefail

REPO_ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
ELF="${1:-${REPO_ROOT}/build/AiPi-MagicV1-Power.elf}"
INTERVAL="${INTERVAL:-1}"
GDB="${REPO_ROOT}/tools/toolchain/bin/riscv-none-elf-gdb"
SPEED="${OPENOCD_SPEED:-2000}"
GDB_SCRIPT="$(mktemp /tmp/power-monitor.XXXXXX.gdb)"

if [[ ! -x "${GDB}" ]]; then
    echo "找不到 gdb：${GDB}（先跑 git submodule update --init）" >&2
    exit 1
fi
if [[ ! -f "${ELF}" ]]; then
    echo "找不到固件：${ELF}" >&2
    exit 1
fi

cat > "${GDB_SCRIPT}" <<GDBEOF
set pagination off
set confirm off
target remote :3333
while 1
  monitor resume
  shell sleep ${INTERVAL}
  monitor halt
  printf "MASK=0x%x FLG_RAW=%d CNT=%u MA=%d,%d,%d,%d,%d,%d EXPIN=%u OVF=0x%02x\n", \\
    (unsigned)s_axk_ch_mask, \\
    ((*(unsigned int *)0x40010C08 >> 6) & 1u) ? 0 : 1, \\
    (unsigned)g_axk_telemetry_cnt, \\
    g_axk_telemetry.ma[0], g_axk_telemetry.ma[1], g_axk_telemetry.ma[2], \\
    g_axk_telemetry.ma[3], g_axk_telemetry.ma[4], g_axk_telemetry.ma[5], \\
    (unsigned)g_axk_telemetry.exp_input_mv, \\
    (unsigned)g_axk_telemetry.overrange_mask
end
GDBEOF

# 已有人在监听 3333 就复用，否则自己起一个
STARTED_OCD=0
if ! (exec 3<>/dev/tcp/127.0.0.1/3333) 2>/dev/null; then
    openocd -f target/wch-riscv.cfg -c "adapter speed ${SPEED}" -c "init" > /tmp/power-monitor-ocd.log 2>&1 &
    STARTED_OCD=$!
    sleep 3
fi

cleanup() {
    if [[ ${STARTED_OCD} -ne 0 ]]; then
        kill "${STARTED_OCD}" 2>/dev/null || true
    fi
    rm -f "${GDB_SCRIPT}"
}
trap cleanup EXIT

echo "监视中（SWD / :3333），Ctrl-C 退出"
"${GDB}" -q -batch "${ELF}" -x "${GDB_SCRIPT}" 2>/dev/null \
    | while IFS= read -r line; do
        case "${line}" in
            MASK=*) printf '[%s] %s\n' "$(date +%H:%M:%S)" "${line}" ;;
        esac
      done
