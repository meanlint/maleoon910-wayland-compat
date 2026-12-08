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
            echo "  --rebuild        强制重新编译全部插件与桥接库"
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

if [ "$REBUILD" -eq 1 ] || [ ! -f "$REPO_DIR/build/libEGL_maleoon910.so.0" ] || [ ! -f "$REPO_DIR/build/hisi-dpu_gbm.so" ]; then
    echo "[1/5] 编译 GLVND EGL ICD、Mesa GBM 后端插件与零拷贝 Wayland 桥接层..."
    make -C "$REPO_DIR" clean all
else
    echo "[1/5] 使用已编译的 ./build/*.so*"
fi

echo "[2/5] 安装闭源驱动与固件到隔离目录 ${TARGET}/usr/lib64/maleoon910/ ..."
if [ -d "$BLOBS_DIR/usr/lib64/maleoon910" ]; then
    mkdir -p "${TARGET}/usr/lib64/maleoon910" "${TARGET}/vendor/firmware"
    cp -a "$BLOBS_DIR/usr/lib64/maleoon910/." "${TARGET}/usr/lib64/maleoon910/"
    cp -a "$BLOBS_DIR/vendor/firmware/jmcp_riscv_cf.bin" "${TARGET}/vendor/firmware/"
fi

echo "[3/5] 安装原生 GLVND Vendor ICD、Mesa GBM 后端插件与 Wayland 桥接库..."
install -Dm755 "$REPO_DIR/build/libEGL_maleoon910.so.0" "${TARGET}/usr/lib64/libEGL_maleoon910.so.0"
install -Dm755 "$REPO_DIR/build/hisi-dpu_gbm.so" "${TARGET}/usr/lib64/gbm/hisi-dpu_gbm.so"
install -Dm644 "$REPO_DIR/config/glvnd/egl_vendor.d/10_maleoon910.json" "${TARGET}/usr/share/glvnd/egl_vendor.d/10_maleoon910.json"

mkdir -p "${TARGET}/usr/lib64/maleoon910-gles/src"
# Clean legacy v1.0.x LD_LIBRARY_PATH shadowing shims if upgrading
rm -f "${TARGET}/usr/lib64/maleoon910-gles/libEGL.so.1" \
      "${TARGET}/usr/lib64/maleoon910-gles/libGLESv2.so.2" \
      "${TARGET}/usr/lib64/maleoon910-gles/libgbm.so.1" \
      "${TARGET}/usr/lib64/maleoon910-gles/libwayland-egl.so.1"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_shim.so" "${TARGET}/usr/lib64/maleoon910-gles/libmaleoon_wl_shim.so"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_bridge.so" "${TARGET}/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so"
cp -a "$REPO_DIR/src/"*.c "$REPO_DIR/src/"*.h "$REPO_DIR/Makefile" "${TARGET}/usr/lib64/maleoon910-gles/src/"

echo "[4/5] 安装 Vulkan ICD、udev 规则、Flatpak GL 同步工具与 KDE Plasma Wayland 配置..."
mkdir -p "${TARGET}/etc" "${TARGET}/var/lib/maleoon910-wayland-compat"
for d in environment.d ld.so.conf.d profile.d systemd udev vulkan xdg; do
    cp -a "$REPO_DIR/config/$d" "${TARGET}/etc/"
done
chmod 755 "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh"
install -Dm755 "$REPO_DIR/scripts/verify.sh" "${TARGET}/usr/bin/maleoon910-verify"
install -Dm755 "$REPO_DIR/scripts/sync-flatpak-gl.sh" "${TARGET}/usr/libexec/maleoon910-sync-flatpak-gl"
install -Dm755 "$REPO_DIR/scripts/plasma-keyboard-wrapper.sh" "${TARGET}/usr/libexec/maleoon910-plasma-keyboard"
install -Dm644 "$REPO_DIR/config/systemd-system/maleoon910-flatpak-gl.service" "${TARGET}/usr/lib/systemd/system/maleoon910-flatpak-gl.service"
mkdir -p "${TARGET}/etc/systemd/system/multi-user.target.wants"
ln -sf /usr/lib/systemd/system/maleoon910-flatpak-gl.service \
    "${TARGET}/etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service"
rm -f "${TARGET}/var/lib/maleoon910-wayland-compat/flatpak-gl.stamp"

echo "[5/5] 刷新动态库缓存、udev 规则、恢复 kwin_wayland 能力位并同步 Flatpak GL 扩展..."
if [ -z "$TARGET" ]; then
    ldconfig
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules 2>/dev/null || true
        udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
    fi
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        if [ -z "$(getcap /usr/bin/kwin_wayland 2>/dev/null || true)" ]; then
            setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
        fi
    fi
    /usr/libexec/maleoon910-sync-flatpak-gl install --rpm-hook || true
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
    if [ -x "${TARGET}/usr/bin/kwin_wayland" ] && command -v setcap >/dev/null 2>&1; then
        if [ -z "$(getcap "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true)" ]; then
            setcap cap_sys_nice+ep "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
        fi
    fi
    echo "提示: 跨分区安装已启用 maleoon910-flatpak-gl.service，首次开机进入目标系统后将自动同步 Flatpak GL 扩展。"
fi

echo ""
echo "安装完成（v1.2.2 原生 GLVND + GBM + Flatpak GL 扩展架构，全程零 LD_LIBRARY_PATH）！"
echo "重新登录或重启进入 KDE Plasma (Wayland) 即可生效。"
echo "验证命令: maleoon910-verify"
