#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "请使用 root 或 sudo 运行: sudo $0 [--target /] [--rebuild]" >&2
    exit 1
fi

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
TARGET="/"
REBUILD=0

while [ $# -gt 0 ]; do
    case "$1" in
        --target) TARGET="$2"; shift 2 ;;
        --rebuild) REBUILD=1; shift ;;
        -h|--help)
            echo "用法: sudo $0 [--target <root>] [--rebuild]"
            echo "  --target <root>  目标系统根目录（默认: /；跨分区安装时可指定如 /mnt）"
            echo "  --rebuild        强制重新编译全部 6 个兼容垫片 .so"
            exit 0
            ;;
        *) echo "未知参数: $1" >&2; exit 1 ;;
    esac
done

TARGET="${TARGET%/}"
BLOBS_DIR="$REPO_DIR/blobs"

if [ ! -f "$BLOBS_DIR/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ] && \
   [ ! -f "${TARGET}/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ]; then
    echo "错误: 未找到华为闭源驱动文件。" >&2
    echo "请先运行: ./scripts/extract-blobs.sh --from <原厂麒麟或UOS根目录>" >&2
    exit 1
fi

if [ "$REBUILD" -eq 1 ] || [ ! -f "$REPO_DIR/build/libmaleoon_wl_bridge.so" ]; then
    echo "[1/5] 编译全部 6 个 Maleoon 910 兼容垫片与零拷贝 Wayland 桥接层..."
    if [ -f "$BLOBS_DIR/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ]; then
        make -C "$REPO_DIR" clean all BLOBS_LIB_DIR="$BLOBS_DIR/usr/lib64/maleoon910"
    else
        make -C "$REPO_DIR" clean all BLOBS_LIB_DIR="${TARGET}/usr/lib64/maleoon910"
    fi
else
    echo "[1/5] 使用已编译的 ./build/*.so*"
fi

echo "[2/5] 安装闭源驱动与固件到隔离目录 ${TARGET}/usr/lib64/maleoon910/ ..."
if [ -d "$BLOBS_DIR/usr/lib64/maleoon910" ]; then
    mkdir -p "${TARGET}/usr/lib64/maleoon910" "${TARGET}/vendor/firmware"
    cp -a "$BLOBS_DIR/usr/lib64/maleoon910/." "${TARGET}/usr/lib64/maleoon910/"
    cp -a "$BLOBS_DIR/vendor/firmware/jmcp_riscv_cf.bin" "${TARGET}/vendor/firmware/"
fi

echo "[3/5] 安装兼容垫片与源码到 ${TARGET}/usr/lib64/maleoon910-gles/ ..."
mkdir -p "${TARGET}/usr/lib64/maleoon910-gles/src"
cp -a "$REPO_DIR/build/"*.so* "${TARGET}/usr/lib64/maleoon910-gles/"
cp -a "$REPO_DIR/src/"*.c "$REPO_DIR/Makefile" "${TARGET}/usr/lib64/maleoon910-gles/src/"

echo "[4/5] 安装 Vulkan ICD、udev 规则与 KDE Plasma Wayland 配置..."
mkdir -p \
    "${TARGET}/etc/ld.so.conf.d" \
    "${TARGET}/etc/vulkan/icd.d" \
    "${TARGET}/etc/udev/rules.d" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login.service.d" \
    "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d" \
    "${TARGET}/etc/xdg/plasma-workspace/env" \
    "${TARGET}/etc/xdg/plasma-workspace/shutdown" \
    "${TARGET}/etc/environment.d" \
    "${TARGET}/etc/profile.d"
cp -a "$REPO_DIR/config/." "${TARGET}/etc/"
chmod 755 "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh"
install -Dm755 "$REPO_DIR/scripts/verify.sh" "${TARGET}/usr/bin/maleoon910-verify"
install -Dm755 "$REPO_DIR/scripts/audit-symbols.sh" "${TARGET}/usr/share/maleoon910-wayland-compat/audit-symbols.sh"

echo "[5/5] 刷新动态库缓存、udev 规则与 kwin_wayland 能力位..."
if [ -z "$TARGET" ]; then
    ldconfig
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules 2>/dev/null || true
        udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
    fi
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        setcap -r /usr/bin/kwin_wayland 2>/dev/null || true
    fi
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
    if [ -x "${TARGET}/usr/bin/kwin_wayland" ] && command -v setcap >/dev/null 2>&1; then
        setcap -r "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
    fi
fi

echo ""
echo "安装完成！重新登录或重启进入 KDE Plasma (Wayland) 即可生效。"
echo "验证命令: eglinfo -p wayland | grep -E \"vendor|renderer|version\""
