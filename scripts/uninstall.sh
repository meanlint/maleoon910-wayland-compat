#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "请使用 root 或 sudo 运行: sudo $0 [--target /]" >&2
    exit 1
fi

TARGET="/"
while [ $# -gt 0 ]; do
    case "$1" in
        --target) TARGET="$2"; shift 2 ;;
        -h|--help) echo "用法: sudo $0 [--target <root>]"; exit 0 ;;
        *) echo "未知参数: $1" >&2; exit 1 ;;
    esac
done
TARGET="${TARGET%/}"

echo "[1/3] 移除 Plasma Wayland 集成配置与 udev/Vulkan 规则..."
rm -f \
    "${TARGET}/etc/xdg/plasma-workspace/env/90-maleoon910.sh" \
    "${TARGET}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh" \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-login-kwin_wayland.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-login.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf" \
    "${TARGET}/etc/environment.d/90-kwin-hisi-drm.conf" \
    "${TARGET}/etc/profile.d/kwin-hisi-drm.sh" \
    "${TARGET}/etc/udev/rules.d/99-hvgr-maleoon.rules" \
    "${TARGET}/etc/vulkan/icd.d/maleoon_vulkan.json" \
    "${TARGET}/etc/ld.so.conf.d/99-maleoon910.conf"
rmdir \
    "${TARGET}/etc/systemd/user/plasma-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login-kwin_wayland.service.d" \
    "${TARGET}/etc/systemd/user/plasma-login.service.d" \
    "${TARGET}/etc/systemd/user/plasma-wallpaper.service.d" 2>/dev/null || true

echo "[2/3] 移除隔离目录、工具脚本与 GPU 固件..."
rm -rf "${TARGET}/usr/lib64/maleoon910-gles" "${TARGET}/usr/lib64/maleoon910" "${TARGET}/usr/share/maleoon910-wayland-compat"
rm -f "${TARGET}/usr/bin/maleoon910-verify" "${TARGET}/vendor/firmware/jmcp_riscv_cf.bin"

echo "[3/3] 刷新动态库缓存并恢复 kwin_wayland 能力位..."
if [ -z "$TARGET" ]; then
    ldconfig
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
    fi
else
    chroot "$TARGET" /sbin/ldconfig 2>/dev/null || true
    if [ -x "${TARGET}/usr/bin/kwin_wayland" ] && command -v setcap >/dev/null 2>&1; then
        setcap cap_sys_nice+ep "${TARGET}/usr/bin/kwin_wayland" 2>/dev/null || true
    fi
fi

echo "卸载完成！请重新登录或重启。"
