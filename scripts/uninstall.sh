#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "请使用 root 或 sudo 运行: sudo $0 [--target /] [--libdir <dir>]" >&2
    exit 1
fi

TARGET="/"
LIBDIR=""
PURGE=0
while [ $# -gt 0 ]; do
    case "$1" in
        --target) TARGET="$2"; shift 2 ;;
        --libdir) LIBDIR="$2"; shift 2 ;;
        --purge) PURGE=1; shift ;;
        -h|--help)
            echo "用法: sudo $0 [--target <root>] [--libdir <dir>] [--purge]"
            echo "  --purge  同时移除 KWIN_DRM_USE_MODIFIERS=0（默认在麒麟 hisi-dpu 平台保留，防止退回开源 Mesa 后 KWin 6 Wayland 黑屏）"
            exit 0
            ;;
        *) echo "未知参数: $1" >&2; exit 1 ;;
    esac
done
TARGET="${TARGET%/}"

LIBDIRS=()
if [ -n "$LIBDIR" ]; then
    LIBDIRS=("${LIBDIR%/}")
else
    LIBDIRS=(/usr/lib64 /usr/lib/aarch64-linux-gnu /usr/lib)
fi

echo "[1/3] 卸载 Flatpak GL 扩展并移除 GLVND / GBM 插件、Plasma Wayland 配置与 udev/Vulkan 规则..."
if [ -z "$TARGET" ] && [ -x /usr/libexec/maleoon910-sync-flatpak-gl ]; then
    /usr/libexec/maleoon910-sync-flatpak-gl uninstall --rpm-hook || true
elif [ -n "$TARGET" ] && [ -x "${TARGET}/usr/libexec/maleoon910-sync-flatpak-gl" ]; then
    chroot "$TARGET" /usr/libexec/maleoon910-sync-flatpak-gl uninstall --rpm-hook 2>/dev/null || true
fi

for d in "${LIBDIRS[@]}"; do
    rm -f "${TARGET}${d}/libEGL_maleoon910.so.0" "${TARGET}${d}/gbm/hisi-dpu_gbm.so"
    rm -rf "${TARGET}${d}/maleoon910-gles" "${TARGET}${d}/maleoon910"
done

dpkg_owned_by_other() {
    local path="$1" adm="${TARGET}/var/lib/dpkg" out=""
    if command -v dpkg-query >/dev/null 2>&1 && [ -f "${adm}/status" ]; then
        out="$(dpkg-query --admindir="$adm" -S "$path" 2>/dev/null || true)"
    fi
    [ -n "$out" ] || return 1
    printf '%s\n' "$out" | awk -F: '{print $1}' | tr ',' '\n' | sed 's/^[[:space:]]*//;s/[[:space:]]*$//' \
        | grep -vqE '^(maleoon910-wayland-compat(:arm64)?|)$'
}

rm -f \
    "${TARGET}/etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service" \
    "${TARGET}/usr/lib/systemd/system/maleoon910-flatpak-gl.service" \
    "${TARGET}/usr/libexec/maleoon910-sync-flatpak-gl" \
    "${TARGET}/usr/libexec/maleoon910-plasma-keyboard" \
    "${TARGET}/usr/libexec/maleoon910-bin/plasma-keyboard" \
    "${TARGET}/usr/libexec/maleoon910-kwin-ams/kwin_wayland" \
    "${TARGET}/usr/lib/systemd/user-environment-generators/90-maleoon910-kwin-margin" \
    "${TARGET}/usr/share/glvnd/egl_vendor.d/10_maleoon910.json" \
    "${TARGET}/etc/xdg/plasma-workspace/env/90-maleoon910.sh" \
    "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-no-ams.conf" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf" \
    "${TARGET}/etc/systemd/user/plasma-login-kwin_wayland.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-login.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/udev/rules.d/99-hvgr-maleoon.rules" \
    "${TARGET}/etc/ld.so.conf.d/99-maleoon910.conf"

if ! dpkg_owned_by_other /etc/vulkan/icd.d/maleoon_vulkan.json; then
    rm -f "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json"
fi

# Restore kwin_wayland cap_sys_nice+ep if stripped for KWin <= 6.3 AMS shim
if [ -x "${TARGET}/usr/bin/kwin_wayland" ] && command -v setcap >/dev/null 2>&1; then
    if [ -z "$(getcap "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true)" ]; then
        setcap cap_sys_nice+ep "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
    fi
fi

if [ "$PURGE" -eq 1 ]; then
    rm -f \
        "${TARGET}/etc/environment.d/90-kwin-hisi-drm.conf" \
        "${TARGET}/etc/environment.d/91-kwin-hisi-drm-no-ams.conf" \
        "${TARGET}/etc/profile.d/kwin-hisi-drm.sh"
else
    # If KWin <= 6.3 is installed, write fallback KWIN_DRM_NO_AMS=1 so stock Mesa Wayland still boots after removing our shim
    for _kwin_lib in \
        "${TARGET}/usr/lib/aarch64-linux-gnu"/libkwin.so.6.* \
        "${TARGET}/usr/lib64"/libkwin.so.6.* \
        "${TARGET}/usr/lib"/libkwin.so.6.*; do
        if [ -f "$_kwin_lib" ] && [ ! -L "$_kwin_lib" ]; then
            _kv="${_kwin_lib##*libkwin.so.}"
            _kmaj="${_kv%%.*}"
            _krest="${_kv#*.}"
            _kmin="${_krest%%.*}"
            if [ "$_kmaj" -eq 6 ] 2>/dev/null && [ "$_kmin" -le 3 ] 2>/dev/null; then
                mkdir -p "${TARGET}/etc/environment.d"
                cat > "${TARGET}/etc/environment.d/91-kwin-hisi-drm-no-ams.conf" <<'CONF'
# Preserved on uninstall for KWin <= 6.3 on Kirin 9000C (hisi-dpu) so stock Mesa
# KDE Wayland still boots without libmaleoon_kwin_drm_shim.so (use --purge to remove).
KWIN_DRM_NO_AMS=1
CONF
            fi
            break
        fi
    done
    echo "提示: 已保留 KWIN_DRM_USE_MODIFIERS=0（及 KWin <= 6.3 下的 KWIN_DRM_NO_AMS=1 回退配置），"
    echo "      避免麒麟 9000C 原厂 hisi-dpu 内核退回开源 Mesa 后 KWin 6 Wayland 黑屏（如需彻底删除请追加 --purge）。"
fi
rmdir \
    "${TARGET}/usr/libexec/maleoon910-bin" \
    "${TARGET}/usr/libexec/maleoon910-kwin-ams" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login.service.d" \
    "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d" 2>/dev/null || true

echo "[2/3] 移除状态目录、工具脚本与 GPU 固件..."
rm -rf "${TARGET}/usr/share/maleoon910-wayland-compat" "${TARGET}/var/lib/maleoon910-wayland-compat"
rm -f "${TARGET}/usr/bin/maleoon910-verify"
if ! dpkg_owned_by_other /vendor/firmware/jmcp_riscv_cf.bin; then
    rm -f "${TARGET}/vendor/firmware/jmcp_riscv_cf.bin"
fi

echo "[3/3] 刷新动态库缓存..."
if [ -z "$TARGET" ]; then
    ldconfig
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
fi

echo "卸载完成！请重新登录或重启。"
