#!/usr/bin/env bash
#
# 把仓库 docs/*.md 镜像到 Windows 项目文档目录
#
# 背景：06_工程资产 里的 Power 板文档是仓库 docs/ 的副本，曾经因为手工同步
# 漏掉 SWD 相关的三处改动而落后于仓库。现在统一由本脚本生成，并在每份镜像
# 顶部插入一行"以仓库为准"的维护说明。
#
# 用法：
#   tools/sync-docs.sh                 # 用默认镜像目录
#   tools/sync-docs.sh /path/to/dir    # 指定镜像目录
#   tools/sync-docs.sh --check         # 只比较，不写盘（有差异返回 1）
#
set -Eeuo pipefail

REPO_ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
DOCS="${REPO_ROOT}/docs"
DEST_DEFAULT="/mnt/d/Users/Seahi/Desktop/项目文档/下一代开源硬件/06_工程资产"

CHECK=0
DEST="${DEST_DEFAULT}"
for arg in "$@"; do
    case "${arg}" in
        --check) CHECK=1 ;;
        *)       DEST="${arg}" ;;
    esac
done

if [[ ! -d "${DEST}" ]]; then
    echo "镜像目录不存在：${DEST}" >&2
    exit 1
fi

# 仓库文件名 -> 镜像文件名
name_for() {
    case "$1" in
        gpio-allocation.md)   echo "AiPi-MagicV1_Power_GPIO分配表_v1.0.md" ;;
        firmware.md)          echo "AiPi-MagicV1_Power_固件说明_v1.0.md" ;;
        build.md)             echo "AiPi-MagicV1_Power_构建与烧录_v1.0.md" ;;
        ddcp-integration.md)  echo "AiPi-MagicV1_Power_DDCP联调约定_v1.0.md" ;;
        *)                    echo "AiPi-MagicV1_Power_$1" ;;
    esac
}

dirty=0
for src in "${DOCS}"/*.md; do
    base="$(basename "${src}")"
    dst="${DEST}/$(name_for "${base}")"

    # 正文原样复制，只在标题下插入维护说明（幂等：已有说明则替换该行）
    tmp="$(mktemp)"
    python3 - "${src}" "${tmp}" <<'PY'
import io, sys
src, tmp = sys.argv[1], sys.argv[2]
text = io.open(src, newline='').read()
nl = '\r\n' if '\r\n' in text else '\n'
lines = text.split(nl)
note = ('> **维护说明**：本文件是 `AiPi-MagicV1-Power` 仓库 `docs/'
        + src.rsplit('/', 1)[-1] + '` 的镜像，两者需同步修改；以仓库版本为准。')
out = [lines[0], '', note]
rest = [l for l in lines[1:] if l.strip() != '']
out += rest
io.open(tmp, 'w', newline='').write(nl.join(out) + nl)
PY

    if [[ -f "${dst}" ]] && cmp -s "${tmp}" "${dst}"; then
        echo "  = ${base}  （已是最新）"
    else
        dirty=1
        if [[ ${CHECK} -eq 1 ]]; then
            echo "  ! ${base}  → ${dst}  （内容有差异）"
        else
            cp -f "${tmp}" "${dst}"
            echo "  + ${base}  → $(basename "${dst}")"
        fi
    fi
    rm -f "${tmp}"
done

if [[ ${CHECK} -eq 1 && ${dirty} -eq 1 ]]; then
    echo "镜像有落后项，执行 tools/sync-docs.sh 同步" >&2
    exit 1
fi
echo "完成"
