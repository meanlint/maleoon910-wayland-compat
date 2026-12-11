#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "请使用 root 或 sudo 运行: sudo $0 [--target /] [--libdir <dir>] [--rebuild]" >&2
    exit 1
fi

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=scripts/lib-common.sh
source "$REPO_DIR/scripts/lib-common.sh"

TARGET="/"
LIBDIR=""
REBUILD=0

while [ $# -gt 0 ]; do
    case "$1" in
        --target) TARGET="$2"; shift 2 ;;
        --libdir) LIBDIR="$2"; shift 2 ;;
        --rebuild) REBUILD=1; shift ;;
        -h|--help)
            echo "用法: sudo $0 [--target <root>] [--libdir <dir>] [--rebuild]"
            echo "  --target <root>  目标系统根目录（默认: /；跨分区安装时可指定如 /mnt）"
            echo "  --libdir <dir>   目标库目录（默认按目标系统自动探测 /usr/lib64 或 /usr/lib/aarch64-linux-gnu）"
            echo "  --rebuild        强制重新编译全部插件与桥接库"
            exit 0
            ;;
        *) echo "未知参数: $1" >&2; exit 1 ;;
    esac
done

TARGET="${TARGET%/}"
BLOBS_DIR="$REPO_DIR/blobs"
LIBDIR="$(maleoon_detect_target_libdir "$TARGET" "$LIBDIR")"

if [ ! -f "$BLOBS_DIR/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ] && \
   [ ! -f "${TARGET}${LIBDIR}/maleoon910/libGFX_hisi.so.0.8.0" ]; then
    echo "错误: 未找到华为闭源驱动文件。" >&2
    echo "请先运行: ./scripts/extract-blobs.sh --from <原厂麒麟或UOS根目录>" >&2
    exit 1
fi

maleoon_check_repo_files "$REPO_DIR"

echo "目标根目录: ${TARGET:-/}  库目录 (LIBDIR): ${LIBDIR}"

if [ "$REBUILD" -eq 1 ] || [ ! -f "$REPO_DIR/build/libEGL_maleoon910.so.0" ] || [ ! -f "$REPO_DIR/build/hisi-dpu_gbm.so" ] || \
   [ ! -f "$REPO_DIR/build/libmaleoon_kwin_drm_shim.so" ] || [ ! -f "$REPO_DIR/build/libmaleoon_wl_bridge.so" ] || \
   [ ! -x "$REPO_DIR/build/maleoon910-kwin-margin" ] || \
   ! strings "$REPO_DIR/build/libEGL_maleoon910.so.0" 2>/dev/null | grep -qF "${LIBDIR}/maleoon910/libGFX_hisi.so.0.8.0"; then
    echo "[1/5] 编译 GLVND EGL ICD、Mesa GBM 后端插件与零拷贝 Wayland 桥接层 (LIBDIR=${LIBDIR})..."
    make -C "$REPO_DIR" LIBDIR="$LIBDIR" clean all
else
    echo "[1/5] 使用已编译的 ./build/*.so*"
fi

echo "[2/5] 安装闭源驱动与固件到隔离目录 ${TARGET}${LIBDIR}/maleoon910/ ..."
if [ -d "$BLOBS_DIR/usr/lib64/maleoon910" ]; then
    mkdir -p "${TARGET}${LIBDIR}/maleoon910"
    cp -a --no-preserve=ownership "$BLOBS_DIR/usr/lib64/maleoon910/." "${TARGET}${LIBDIR}/maleoon910/"
    if maleoon_dpkg_owned_by_other /vendor/firmware/jmcp_riscv_cf.bin "$TARGET" && [ -f "${TARGET}/vendor/firmware/jmcp_riscv_cf.bin" ]; then
        echo "      检测到已由系统包（如 hw-maleoon-910）提供 /vendor/firmware/jmcp_riscv_cf.bin，保留原包固件。"
    else
        mkdir -p "${TARGET}/vendor/firmware"
        cp -a --no-preserve=ownership "$BLOBS_DIR/vendor/firmware/jmcp_riscv_cf.bin" "${TARGET}/vendor/firmware/"
    fi
fi

echo "[3/5] 安装原生 GLVND Vendor ICD、Mesa GBM 后端插件与 Wayland 桥接库..."
install -Dm755 "$REPO_DIR/build/libEGL_maleoon910.so.0" "${TARGET}${LIBDIR}/libEGL_maleoon910.so.0"
install -Dm755 "$REPO_DIR/build/hisi-dpu_gbm.so" "${TARGET}${LIBDIR}/gbm/hisi-dpu_gbm.so"
install -Dm644 "$REPO_DIR/config/glvnd/egl_vendor.d/10_maleoon910.json" "${TARGET}/usr/share/glvnd/egl_vendor.d/10_maleoon910.json"

maleoon_cleanup_legacy_paths "$TARGET" "$LIBDIR"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_shim.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_wl_shim.so"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_bridge.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_wl_bridge.so"
install -Dm755 "$REPO_DIR/build/libmaleoon_kwin_drm_shim.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_kwin_drm_shim.so"

echo "[4/5] 安装 Vulkan ICD、udev 规则、Flatpak GL 同步工具与 KDE Plasma Wayland 配置..."
mkdir -p "${TARGET}/etc" "${TARGET}/var/lib/maleoon910-wayland-compat"
for d in environment.d ld.so.conf.d profile.d systemd udev xdg; do
    mkdir -p "${TARGET}/etc/$d"
    cp -a --no-preserve=ownership "$REPO_DIR/config/$d/." "${TARGET}/etc/$d/"
done
if maleoon_dpkg_owned_by_other /etc/vulkan/icd.d/maleoon_vulkan.json "$TARGET" && [ -f "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json" ]; then
    echo "      检测到已由系统包（如 hw-maleoon-910）提供 /etc/vulkan/icd.d/maleoon_vulkan.json，保留原包 Vulkan ICD。"
else
    mkdir -p "${TARGET}/etc/vulkan/icd.d"
    cp -a --no-preserve=ownership "$REPO_DIR/config/vulkan/icd.d/maleoon_vulkan.json" "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json"
    if [ "$LIBDIR" != "/usr/lib64" ]; then
        sed -i "s|/usr/lib64|${LIBDIR}|g" "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json"
    fi
fi
maleoon_rewrite_libdir_configs "$TARGET" "$LIBDIR"
chmod 755 "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh"

install -Dm644 "$REPO_DIR/scripts/lib-common.sh" "${TARGET}/usr/libexec/maleoon910-lib.sh"
install -Dm755 "$REPO_DIR/scripts/maleoon910-run.sh" "${TARGET}/usr/bin/maleoon910-run"
install -Dm755 "$REPO_DIR/scripts/verify.sh" "${TARGET}/usr/bin/maleoon910-verify"
install -Dm755 "$REPO_DIR/scripts/sync-flatpak-gl.sh" "${TARGET}/usr/libexec/maleoon910-sync-flatpak-gl"
install -Dm755 "$REPO_DIR/scripts/plasma-keyboard-wrapper.sh" "${TARGET}/usr/libexec/maleoon910-bin/plasma-keyboard"
install -Dm755 "$REPO_DIR/build/maleoon910-kwin-margin" "${TARGET}/usr/lib/systemd/user-environment-generators/90-maleoon910-kwin-margin"
install -Dm644 "$REPO_DIR/config/systemd-system/maleoon910-flatpak-gl.service" "${TARGET}/usr/lib/systemd/system/maleoon910-flatpak-gl.service"
mkdir -p "${TARGET}/etc/systemd/system/multi-user.target.wants"
ln -sf /usr/lib/systemd/system/maleoon910-flatpak-gl.service \
    "${TARGET}/etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service"
rm -f "${TARGET}/var/lib/maleoon910-wayland-compat/flatpak-gl.stamp"

if maleoon_configure_kwin_ams "$TARGET" "$LIBDIR"; then
    echo "      检测到 KWin <= 6.3，已启用 libmaleoon_kwin_drm_shim.so 以开启完整 Atomic Mode Setting。"
fi

echo "[5/5] 刷新动态库缓存、udev 规则并同步 Flatpak GL 扩展..."
if [ -z "$TARGET" ]; then
    ldconfig
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules 2>/dev/null || true
        udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
    fi
    /usr/libexec/maleoon910-sync-flatpak-gl install --rpm-hook || true
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
    echo "提示: 跨分区安装已启用 maleoon910-flatpak-gl.service，首次开机进入目标系统后将自动同步 Flatpak GL 扩展。"
fi

echo ""
echo "安装完成（v${MALEOON_VERSION} 原生 GLVND + GBM + Flatpak GL 扩展架构，LIBDIR=${LIBDIR}，全程零 LD_LIBRARY_PATH）！"
echo "重新登录或重启进入 KDE Plasma (Wayland) 即可生效。"
echo "验证命令: maleoon910-verify"
