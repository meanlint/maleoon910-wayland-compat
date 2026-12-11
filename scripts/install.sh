#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "请使用 root 或 sudo 运行: sudo $0 [--target /] [--libdir <dir>] [--rebuild]" >&2
    exit 1
fi

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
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

if [ -z "$LIBDIR" ]; then
    if [ -d "${TARGET}/usr/lib/aarch64-linux-gnu/gbm" ] || [ -e "${TARGET}/usr/lib/aarch64-linux-gnu/libgbm.so.1" ]; then
        LIBDIR="/usr/lib/aarch64-linux-gnu"
    elif [ -d "${TARGET}/usr/lib64" ]; then
        LIBDIR="/usr/lib64"
    else
        LIBDIR="/usr/lib"
    fi
fi
LIBDIR="${LIBDIR%/}"

if [ ! -f "$BLOBS_DIR/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ] && \
   [ ! -f "${TARGET}${LIBDIR}/maleoon910/libGFX_hisi.so.0.8.0" ]; then
    echo "错误: 未找到华为闭源驱动文件。" >&2
    echo "请先运行: ./scripts/extract-blobs.sh --from <原厂麒麟或UOS根目录>" >&2
    exit 1
fi

# Pre-flight check: ensure all required repository config/script files exist before modifying target root
for req in \
    config/glvnd/egl_vendor.d/10_maleoon910.json \
    config/environment.d/90-kwin-hisi-drm.conf \
    config/ld.so.conf.d/99-maleoon910.conf \
    config/profile.d/kwin-hisi-drm.sh \
    config/systemd/user/plasma-kwin_wayland.service.d/10-maleoon910.conf \
    config/systemd/user/plasma-login-kwin_wayland.service.d/10-maleoon910.conf \
    config/systemd/user/plasma-login.service.d/10-maleoon910.conf \
    config/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf \
    config/systemd-system/maleoon910-flatpak-gl.service \
    config/udev/rules.d/99-hvgr-maleoon.rules \
    config/vulkan/icd.d/maleoon_vulkan.json \
    config/xdg/plasma-workspace/env/90-maleoon910.sh \
    config/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh \
    scripts/verify.sh \
    scripts/sync-flatpak-gl.sh \
    scripts/plasma-keyboard-wrapper.sh \
    scripts/kwin-safety-margin-generator.py; do
    if [ ! -f "$REPO_DIR/$req" ]; then
        echo "错误: 仓库文件缺失: $REPO_DIR/$req（未对目标系统做任何修改，请重新拉取完整仓库）" >&2
        exit 1
    fi
done

echo "目标根目录: ${TARGET:-/}  库目录 (LIBDIR): ${LIBDIR}"

if [ "$REBUILD" -eq 1 ] || [ ! -f "$REPO_DIR/build/libEGL_maleoon910.so.0" ] || [ ! -f "$REPO_DIR/build/hisi-dpu_gbm.so" ] || \
   [ ! -f "$REPO_DIR/build/libmaleoon_kwin_drm_shim.so" ] || \
   ! strings "$REPO_DIR/build/libEGL_maleoon910.so.0" 2>/dev/null | grep -qF "${LIBDIR}/maleoon910/libGFX_hisi.so.0.8.0"; then
    echo "[1/5] 编译 GLVND EGL ICD、Mesa GBM 后端插件与零拷贝 Wayland 桥接层 (LIBDIR=${LIBDIR})..."
    make -C "$REPO_DIR" LIBDIR="$LIBDIR" clean all
else
    echo "[1/5] 使用已编译的 ./build/*.so*"
fi

dpkg_owned_by_other() {
    local path="$1" adm="${TARGET}/var/lib/dpkg" out=""
    if command -v dpkg-query >/dev/null 2>&1 && [ -f "${adm}/status" ]; then
        out="$(dpkg-query --admindir="$adm" -S "$path" 2>/dev/null || true)"
    fi
    [ -n "$out" ] || return 1
    printf '%s\n' "$out" | awk -F: '{print $1}' | tr ',' '\n' | sed 's/^[[:space:]]*//;s/[[:space:]]*$//' \
        | grep -vqE '^(maleoon910-wayland-compat(:arm64)?|)$'
}

echo "[2/5] 安装闭源驱动与固件到隔离目录 ${TARGET}${LIBDIR}/maleoon910/ ..."
if [ -d "$BLOBS_DIR/usr/lib64/maleoon910" ]; then
    mkdir -p "${TARGET}${LIBDIR}/maleoon910"
    cp -a --no-preserve=ownership "$BLOBS_DIR/usr/lib64/maleoon910/." "${TARGET}${LIBDIR}/maleoon910/"
    if dpkg_owned_by_other /vendor/firmware/jmcp_riscv_cf.bin && [ -f "${TARGET}/vendor/firmware/jmcp_riscv_cf.bin" ]; then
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

mkdir -p "${TARGET}${LIBDIR}/maleoon910-gles/src"
# Clean legacy v1.0.x LD_LIBRARY_PATH shadowing shims if upgrading
rm -f "${TARGET}${LIBDIR}/maleoon910-gles/libEGL.so.1" \
      "${TARGET}${LIBDIR}/maleoon910-gles/libGLESv2.so.2" \
      "${TARGET}${LIBDIR}/maleoon910-gles/libgbm.so.1" \
      "${TARGET}${LIBDIR}/maleoon910-gles/libwayland-egl.so.1"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_shim.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_wl_shim.so"
install -Dm755 "$REPO_DIR/build/libmaleoon_wl_bridge.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_wl_bridge.so"
install -Dm755 "$REPO_DIR/build/libmaleoon_kwin_drm_shim.so" "${TARGET}${LIBDIR}/maleoon910-gles/libmaleoon_kwin_drm_shim.so"
cp -a --no-preserve=ownership "$REPO_DIR/src/"*.c "$REPO_DIR/src/"*.h "$REPO_DIR/Makefile" "${TARGET}${LIBDIR}/maleoon910-gles/src/"

echo "[4/5] 安装 Vulkan ICD、udev 规则、Flatpak GL 同步工具与 KDE Plasma Wayland 配置..."
mkdir -p "${TARGET}/etc" "${TARGET}/var/lib/maleoon910-wayland-compat"
for d in environment.d ld.so.conf.d profile.d systemd udev xdg; do
    mkdir -p "${TARGET}/etc/$d"
    cp -a --no-preserve=ownership "$REPO_DIR/config/$d/." "${TARGET}/etc/$d/"
done
if dpkg_owned_by_other /etc/vulkan/icd.d/maleoon_vulkan.json && [ -f "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json" ]; then
    echo "      检测到已由系统包（如 hw-maleoon-910）提供 /etc/vulkan/icd.d/maleoon_vulkan.json，保留原包 Vulkan ICD。"
else
    mkdir -p "${TARGET}/etc/vulkan/icd.d"
    cp -a --no-preserve=ownership "$REPO_DIR/config/vulkan/icd.d/maleoon_vulkan.json" "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json"
    if [ "$LIBDIR" != "/usr/lib64" ]; then
        sed -i "s|/usr/lib64|${LIBDIR}|g" "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json"
    fi
fi
if [ "$LIBDIR" != "/usr/lib64" ]; then
    for cfg in \
        "${TARGET}/etc/ld.so.conf.d/99-maleoon910.conf" \
        "${TARGET}/etc/systemd/user/plasma-login.service.d/10-maleoon910.conf" \
        "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf"; do
        [ -f "$cfg" ] && sed -i "s|/usr/lib64|${LIBDIR}|g" "$cfg"
    done
fi
chmod 755 "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh"

# On KWin <= 6.3 (e.g. Debian 13 Plasma 6.3.6), DrmGpu::DrmGpu() ignores
# KWIN_DRM_USE_MODIFIERS=0 and DrmPlane::init() parses Kirin 9000C's 0-modifier
# IN_FORMATS blob into an empty format map. Preload libmaleoon_kwin_drm_shim.so
# exclusively into kwin_wayland (overriding DRM_CAP_ADDFB2_MODIFIERS -> 0) so
# KWin <= 6.3 runs full Atomic Mode Setting without legacy-KMS cursor flicker.
KWIN_NEEDS_AMS_SHIM=0
for _kwin_lib in \
    "${TARGET}/usr/lib/aarch64-linux-gnu"/libkwin.so.6.* \
    "${TARGET}/usr/lib64"/libkwin.so.6.* \
    "${TARGET}/usr/lib"/libkwin.so.6.*; do
    if [ -f "$_kwin_lib" ] && [ ! -L "$_kwin_lib" ]; then
        _kwin_ver="${_kwin_lib##*libkwin.so.}"
        _kwin_maj="${_kwin_ver%%.*}"
        _kwin_rest="${_kwin_ver#*.}"
        _kwin_min="${_kwin_rest%%.*}"
        if [ "$_kwin_maj" -eq 6 ] 2>/dev/null && [ "$_kwin_min" -le 3 ] 2>/dev/null; then
            KWIN_NEEDS_AMS_SHIM=1
        fi
        break
    fi
done
rm -f "${TARGET}/etc/environment.d/91-kwin-hisi-drm-no-ams.conf" \
      "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-no-ams.conf"
if [ "$KWIN_NEEDS_AMS_SHIM" -eq 1 ]; then
    echo "      检测到 KWin <= 6.3，启用 libmaleoon_kwin_drm_shim.so 以开启完整 Atomic Mode Setting..."
    cat > "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf" <<CONF
[Service]
# Clear UnsetEnvironment=LD_PRELOAD from 10-maleoon910.conf so ONLY the tiny
# kwin_wayland DRM capability shim is preloaded (hisi/kirin DRM fds only,
# self-stripped from LD_PRELOAD inside kwin_wayland so children stay clean).
UnsetEnvironment=
Environment="LD_PRELOAD=${LIBDIR}/maleoon910-gles/libmaleoon_kwin_drm_shim.so"
CONF
else
    rm -f "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf"
fi
install -Dm755 "$REPO_DIR/scripts/verify.sh" "${TARGET}/usr/bin/maleoon910-verify"
install -Dm755 "$REPO_DIR/scripts/sync-flatpak-gl.sh" "${TARGET}/usr/libexec/maleoon910-sync-flatpak-gl"
rm -f "${TARGET}/usr/libexec/maleoon910-plasma-keyboard" \
      "${TARGET}/usr/libexec/maleoon910-kwin-ams/kwin_wayland"
rmdir "${TARGET}/usr/libexec/maleoon910-kwin-ams" 2>/dev/null || true
install -Dm755 "$REPO_DIR/scripts/plasma-keyboard-wrapper.sh" "${TARGET}/usr/libexec/maleoon910-bin/plasma-keyboard"
install -Dm755 "$REPO_DIR/scripts/kwin-safety-margin-generator.py" "${TARGET}/usr/lib/systemd/user-environment-generators/90-maleoon910-kwin-margin"
install -Dm644 "$REPO_DIR/config/systemd-system/maleoon910-flatpak-gl.service" "${TARGET}/usr/lib/systemd/system/maleoon910-flatpak-gl.service"
mkdir -p "${TARGET}/etc/systemd/system/multi-user.target.wants"
ln -sf /usr/lib/systemd/system/maleoon910-flatpak-gl.service \
    "${TARGET}/etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service"
rm -f "${TARGET}/var/lib/maleoon910-wayland-compat/flatpak-gl.stamp"

echo "[5/5] 刷新动态库缓存、udev 规则、处理 kwin_wayland 能力位并同步 Flatpak GL 扩展..."
if [ -z "$TARGET" ]; then
    ldconfig
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules 2>/dev/null || true
        udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
    fi
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        if [ "$KWIN_NEEDS_AMS_SHIM" -eq 1 ]; then
            setcap -r /usr/bin/kwin_wayland 2>/dev/null || true
        elif [ -z "$(getcap /usr/bin/kwin_wayland 2>/dev/null || true)" ]; then
            setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
        fi
    fi
    /usr/libexec/maleoon910-sync-flatpak-gl install --rpm-hook || true
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
    if [ -x "${TARGET}/usr/bin/kwin_wayland" ] && command -v setcap >/dev/null 2>&1; then
        if [ "$KWIN_NEEDS_AMS_SHIM" -eq 1 ]; then
            setcap -r "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
        elif [ -z "$(getcap "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true)" ]; then
            setcap cap_sys_nice+ep "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
        fi
    fi
    echo "提示: 跨分区安装已启用 maleoon910-flatpak-gl.service，首次开机进入目标系统后将自动同步 Flatpak GL 扩展。"
fi

echo ""
echo "安装完成（v1.2.13 原生 GLVND + GBM + Flatpak GL 扩展架构，LIBDIR=${LIBDIR}，全程零 LD_LIBRARY_PATH）！"
echo "重新登录或重启进入 KDE Plasma (Wayland) 即可生效。"
echo "验证命令: maleoon910-verify"
