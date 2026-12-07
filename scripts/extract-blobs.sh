#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SRC_ROOT="/"
OUT_DIR="$REPO_DIR/blobs"
DO_PACK=0
FROM_TARBALL=""

usage() {
    cat << USAGE
用法: $0 [选项]

从本机原厂麒麟 (Kylin V10) / UOS 系统中自动提取华为 Maleoon 910 闭源驱动与固件到 ./blobs/。
本仓库不包含任何闭源二进制，所有专有文件均由用户从自己合法拥有的设备本地提取。

选项:
  --from <rootfs>          指定原厂系统根目录（默认: /；在 Fedora 中可挂载原厂分区后指定如 /mnt/kylin）
  --from-tarball <file>    从先前用 --pack 导出的本地私有闭源包恢复到 ./blobs/
  --out <dir>              指定输出目录（默认: ./blobs）
  --pack                   提取后额外导出 ./dist/maleoon910-blobs-local.tar.gz（仅限个人跨分区迁移，勿公开分发）
  -h, --help               显示此帮助信息

示例:
  # 在原厂麒麟系统里提取并打包，供重启到 Fedora 后安装:
  $0 --from / --pack

  # 在 Fedora 里直接挂载原厂麒麟分区并提取:
  sudo mount -o ro /dev/nvme0n1p2 /mnt/kylin
  $0 --from /mnt/kylin
USAGE
}

while [ $# -gt 0 ]; do
    case "$1" in
        --from) SRC_ROOT="$2"; shift 2 ;;
        --from-tarball) FROM_TARBALL="$2"; shift 2 ;;
        --out) OUT_DIR="$2"; shift 2 ;;
        --pack) DO_PACK=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "未知参数: $1" >&2; usage >&2; exit 1 ;;
    esac
done

if [ -n "$FROM_TARBALL" ]; then
    [ -f "$FROM_TARBALL" ] || { echo "错误: 找不到压缩包 $FROM_TARBALL" >&2; exit 1; }
    rm -rf "$OUT_DIR" && mkdir -p "$OUT_DIR"
    tar -xzf "$FROM_TARBALL" -C "$OUT_DIR"
    echo "已从 $FROM_TARBALL 解压闭源驱动至 $OUT_DIR"
    exit 0
fi

SRC_ROOT="${SRC_ROOT%/}"
[ -z "$SRC_ROOT" ] && SRC_ROOT=""

find_file() {
    local filename="$1"
    shift
    for rel in "$@"; do
        local candidate="${SRC_ROOT}${rel}/${filename}"
        if [ -f "$candidate" ]; then
            echo "$candidate"
            return 0
        fi
    done
    return 1
}

LIB_SEARCH_PATHS=(
    "/usr/lib/aarch64-linux-gnu"
    "/usr/lib64/maleoon910"
    "/usr/lib64"
    "/usr/lib"
    "/lib/aarch64-linux-gnu"
    "/lib64"
)
FW_SEARCH_PATHS=(
    "/vendor/firmware"
    "/lib/firmware"
    "/usr/lib/firmware"
)

REQUIRED_LIBS=(
    "libGFX_hisi.so.0.8.0"
    "libhvgr.so"
    "libbishenggpucompiler_v200.so.15"
    "libc_secshared.so"
)

rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR/usr/lib64/maleoon910" "$OUT_DIR/vendor/firmware"

echo "正在从 ${SRC_ROOT:-/} 搜索华为 Maleoon 910 驱动与固件..."
MISSING=0

for lib in "${REQUIRED_LIBS[@]}"; do
    if found="$(find_file "$lib" "${LIB_SEARCH_PATHS[@]}")"; then
        cp -L "$found" "$OUT_DIR/usr/lib64/maleoon910/$lib"
        chmod 755 "$OUT_DIR/usr/lib64/maleoon910/$lib"
        echo "  [OK] $lib <- $found"
    else
        echo "  [缺失] $lib" >&2
        MISSING=1
    fi
done

if found_fw="$(find_file "jmcp_riscv_cf.bin" "${FW_SEARCH_PATHS[@]}")"; then
    cp -L "$found_fw" "$OUT_DIR/vendor/firmware/jmcp_riscv_cf.bin"
    chmod 644 "$OUT_DIR/vendor/firmware/jmcp_riscv_cf.bin"
    echo "  [OK] jmcp_riscv_cf.bin <- $found_fw"
else
    echo "  [缺失] jmcp_riscv_cf.bin" >&2
    MISSING=1
fi

if [ "$MISSING" -ne 0 ]; then
    echo "" >&2
    echo "错误: 部分必需的闭源驱动文件未找到。请确认 --from 指向麒麟 9000C 原厂系统根目录。" >&2
    rm -rf "$OUT_DIR"
    exit 1
fi

ln -sf libGFX_hisi.so.0.8.0 "$OUT_DIR/usr/lib64/maleoon910/libGFX_hisi.so.0"
ln -sf libGFX_hisi.so.0 "$OUT_DIR/usr/lib64/maleoon910/libGFX_hisi.so"

echo ""
echo "提取完成！文件已保存至: $OUT_DIR"
ls -lh "$OUT_DIR/usr/lib64/maleoon910/" "$OUT_DIR/vendor/firmware/"

if [ "$DO_PACK" -eq 1 ]; then
    mkdir -p "$REPO_DIR/dist"
    TAR_OUT="$REPO_DIR/dist/maleoon910-blobs-local.tar.gz"
    tar -C "$OUT_DIR" -czf "$TAR_OUT" usr vendor
    echo ""
    echo "已导出个人私有闭源包: $TAR_OUT"
    echo "注意: 该文件包含专有二进制，仅供本机个人迁移使用，请勿上传至公开仓库。"
fi
