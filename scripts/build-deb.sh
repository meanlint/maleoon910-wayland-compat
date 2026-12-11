#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(awk '/^Version:/ {print $2; exit}' "$REPO_DIR/packaging/maleoon910-wayland-compat.spec")"
PKG_VER="${VERSION}-1"
ARCH="arm64"
LIBDIR="/usr/lib/aarch64-linux-gnu"

for cmd in dpkg-deb gcc make; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "错误: 未安装 $cmd，请先执行: sudo apt update && sudo apt install build-essential dpkg" >&2
        exit 1
    fi
done

if [ ! -f "$REPO_DIR/blobs/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ]; then
    echo "错误: 尚未提取闭源驱动到 ./blobs/，请先执行:" >&2
    echo "  ./scripts/extract-blobs.sh --from <原厂麒麟或UOS根目录>" >&2
    exit 1
fi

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
    scripts/plasma-keyboard-wrapper.sh; do
    if [ ! -f "$REPO_DIR/$req" ]; then
        echo "错误: 仓库文件缺失: $REPO_DIR/$req（请重新拉取完整仓库）" >&2
        exit 1
    fi
done

WORK="$(mktemp -d /tmp/maleoon910-debbuild.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

SRC_STAGE="$WORK/src"
PKG_ROOT="$WORK/pkg"
mkdir -p "$SRC_STAGE" "$PKG_ROOT/DEBIAN"

cp -a --no-preserve=ownership "$REPO_DIR"/{LICENSE,README.md,Makefile,src,config,scripts,blobs} "$SRC_STAGE/"

echo "[1/3] 编译 GLVND EGL ICD、Mesa GBM 后端插件与 Wayland 桥接库 (LIBDIR=${LIBDIR})..."
make -C "$SRC_STAGE" LIBDIR="$LIBDIR" clean all

echo "[2/3] 组装 Debian/Ubuntu (${ARCH}) 软件包目录结构..."
mkdir -p \
    "${PKG_ROOT}${LIBDIR}/maleoon910" \
    "${PKG_ROOT}${LIBDIR}/maleoon910-gles/src" \
    "${PKG_ROOT}${LIBDIR}/gbm" \
    "${PKG_ROOT}/usr/share/glvnd/egl_vendor.d" \
    "${PKG_ROOT}/vendor/firmware" \
    "${PKG_ROOT}/etc" \
    "${PKG_ROOT}/var/lib/maleoon910-wayland-compat"

cp -a --no-preserve=ownership "$SRC_STAGE/blobs/usr/lib64/maleoon910/." "${PKG_ROOT}${LIBDIR}/maleoon910/"
chmod 755 "${PKG_ROOT}${LIBDIR}/maleoon910"
cp -a --no-preserve=ownership "$SRC_STAGE/blobs/vendor/firmware/jmcp_riscv_cf.bin" "${PKG_ROOT}/vendor/firmware/"

install -Dm755 "$SRC_STAGE/build/libEGL_maleoon910.so.0" "${PKG_ROOT}${LIBDIR}/libEGL_maleoon910.so.0"
install -Dm755 "$SRC_STAGE/build/hisi-dpu_gbm.so" "${PKG_ROOT}${LIBDIR}/gbm/hisi-dpu_gbm.so"
install -Dm644 "$SRC_STAGE/config/glvnd/egl_vendor.d/10_maleoon910.json" "${PKG_ROOT}/usr/share/glvnd/egl_vendor.d/10_maleoon910.json"

install -Dm755 "$SRC_STAGE/build/libmaleoon_wl_shim.so" "${PKG_ROOT}${LIBDIR}/maleoon910-gles/libmaleoon_wl_shim.so"
install -Dm755 "$SRC_STAGE/build/libmaleoon_wl_bridge.so" "${PKG_ROOT}${LIBDIR}/maleoon910-gles/libmaleoon_wl_bridge.so"
install -Dm755 "$SRC_STAGE/build/libmaleoon_kwin_drm_shim.so" "${PKG_ROOT}${LIBDIR}/maleoon910-gles/libmaleoon_kwin_drm_shim.so"
cp -a --no-preserve=ownership "$SRC_STAGE/src/"*.c "$SRC_STAGE/src/"*.h "$SRC_STAGE/Makefile" "${PKG_ROOT}${LIBDIR}/maleoon910-gles/src/"

for d in environment.d ld.so.conf.d profile.d systemd udev vulkan xdg; do
    mkdir -p "${PKG_ROOT}/etc/$d"
    cp -a --no-preserve=ownership "$SRC_STAGE/config/$d/." "${PKG_ROOT}/etc/$d/"
done

for cfg in \
    "${PKG_ROOT}/etc/ld.so.conf.d/99-maleoon910.conf" \
    "${PKG_ROOT}/etc/vulkan/icd.d/maleoon_vulkan.json" \
    "${PKG_ROOT}/etc/systemd/user/plasma-login.service.d/10-maleoon910.conf" \
    "${PKG_ROOT}/etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf"; do
    [ -f "$cfg" ] && sed -i "s|/usr/lib64|${LIBDIR}|g" "$cfg"
done
chmod 755 "${PKG_ROOT}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh"

install -Dm755 "$SRC_STAGE/scripts/verify.sh" "${PKG_ROOT}/usr/bin/maleoon910-verify"
install -Dm755 "$SRC_STAGE/scripts/sync-flatpak-gl.sh" "${PKG_ROOT}/usr/libexec/maleoon910-sync-flatpak-gl"
install -Dm755 "$SRC_STAGE/scripts/plasma-keyboard-wrapper.sh" "${PKG_ROOT}/usr/libexec/maleoon910-bin/plasma-keyboard"
install -Dm755 "$SRC_STAGE/build/maleoon910-kwin-ams-launcher" "${PKG_ROOT}/usr/libexec/maleoon910-kwin-ams/kwin_wayland"
install -Dm644 "$SRC_STAGE/config/systemd-system/maleoon910-flatpak-gl.service" "${PKG_ROOT}/usr/lib/systemd/system/maleoon910-flatpak-gl.service"
install -Dm644 "$SRC_STAGE/README.md" "${PKG_ROOT}/usr/share/doc/maleoon910-wayland-compat/README.md"
install -Dm644 "$SRC_STAGE/LICENSE" "${PKG_ROOT}/usr/share/doc/maleoon910-wayland-compat/copyright"

INSTALLED_KB="$(du -sk "$PKG_ROOT" | awk '{print $1}')"

cat > "$PKG_ROOT/DEBIAN/control" <<EOF
Package: maleoon910-wayland-compat
Version: ${PKG_VER}
Section: non-free/libs
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_KB}
Depends: libegl1, libgles2, libgbm1, libwayland-client0, libwayland-egl1, libdrm2
Recommends: mesa-utils, vulkan-tools
Maintainer: maleoon910-wayland-compat contributors <noreply@github.com>
Homepage: https://github.com/meanlint/maleoon910-wayland-compat
Description: Kirin 9000C Maleoon 910 GPU native GLVND, Mesa GBM & Flatpak GL compat layer
 Locally built package combining user-extracted Huawei Maleoon 910 GPU userspace
 libraries and firmware with a native GLVND EGL Vendor ICD, native Mesa GBM
 backend plugin (hisi-dpu_gbm.so), zero-copy Wayland protocol bridge, and
 standard Flatpak GL extension (org.freedesktop.Platform.GL.host//1.4).
EOF

cat > "$PKG_ROOT/DEBIAN/conffiles" <<'EOF'
/etc/ld.so.conf.d/99-maleoon910.conf
/etc/vulkan/icd.d/maleoon_vulkan.json
/etc/udev/rules.d/99-hvgr-maleoon.rules
/etc/systemd/user/plasma-kwin_wayland.service.d/10-maleoon910.conf
/etc/systemd/user/plasma-login-kwin_wayland.service.d/10-maleoon910.conf
/etc/systemd/user/plasma-login.service.d/10-maleoon910.conf
/etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf
/etc/xdg/plasma-workspace/env/90-maleoon910.sh
/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh
/etc/environment.d/90-kwin-hisi-drm.conf
/etc/profile.d/kwin-hisi-drm.sh
EOF

cat > "$PKG_ROOT/DEBIAN/triggers" <<'EOF'
interest-noawait /usr/bin/flatpak
interest-noawait /usr/bin/kwin_wayland
EOF

cat > "$PKG_ROOT/DEBIAN/postinst" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

configure_kwin_ams() {
    local kwin_needs_ams_shim=0 lib ver maj rest min
    for lib in /usr/lib/aarch64-linux-gnu/libkwin.so.6.* /usr/lib64/libkwin.so.6.* /usr/lib/libkwin.so.6.*; do
        if [ -f "$lib" ] && [ ! -L "$lib" ]; then
            ver="${lib##*libkwin.so.}"
            maj="${ver%%.*}"
            rest="${ver#*.}"
            min="${rest%%.*}"
            if [ "$maj" -eq 6 ] 2>/dev/null && [ "$min" -le 3 ] 2>/dev/null; then
                kwin_needs_ams_shim=1
            fi
            break
        fi
    done

    rm -f /etc/environment.d/91-kwin-hisi-drm-no-ams.conf \
          /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-no-ams.conf

    if [ "$kwin_needs_ams_shim" -eq 1 ]; then
        mkdir -p /etc/systemd/user/plasma-kwin_wayland.service.d
        cat > /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf <<'CONF'
[Service]
# KWin <= 6.3 (e.g. Debian 13 Plasma 6.3.6):
# Prepend /usr/libexec/maleoon910-kwin-ams so kwin_wayland_wrapper invokes our
# cap_sys_nice+ep RT launcher, which sets SCHED_RR|SCHED_RESET_ON_FORK (prio 1),
# preloads libmaleoon_kwin_drm_shim.so (hisi/kirin DRM fds only, self-stripped
# from LD_PRELOAD on load), and execv()s /usr/bin/kwin_wayland with AT_SECURE=0.
Environment="PATH=/usr/libexec/maleoon910-kwin-ams:/usr/libexec/maleoon910-bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin"
CONF
        if command -v setcap >/dev/null 2>&1; then
            [ -x /usr/libexec/maleoon910-kwin-ams/kwin_wayland ] && setcap cap_sys_nice+ep /usr/libexec/maleoon910-kwin-ams/kwin_wayland 2>/dev/null || true
            [ -x /usr/bin/kwin_wayland ] && setcap -r /usr/bin/kwin_wayland 2>/dev/null || true
        fi
    else
        rm -f /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf
        if command -v setcap >/dev/null 2>&1; then
            [ -x /usr/libexec/maleoon910-kwin-ams/kwin_wayland ] && setcap -r /usr/libexec/maleoon910-kwin-ams/kwin_wayland 2>/dev/null || true
            if [ -x /usr/bin/kwin_wayland ] && [ -z "$(getcap /usr/bin/kwin_wayland 2>/dev/null || true)" ]; then
                setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
            fi
        fi
    fi
}

if [ "${1:-}" = "triggered" ]; then
    configure_kwin_ams
    if [ -x /usr/libexec/maleoon910-sync-flatpak-gl ]; then
        /usr/libexec/maleoon910-sync-flatpak-gl install --rpm-hook || true
    fi
    exit 0
fi

if [ "${1:-}" != "configure" ]; then
    exit 0
fi

/sbin/ldconfig

if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules 2>/dev/null || true
    udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
fi

configure_kwin_ams

if command -v systemctl >/dev/null 2>&1; then
    systemctl enable maleoon910-flatpak-gl.service >/dev/null 2>&1 || true
else
    mkdir -p /etc/systemd/system/multi-user.target.wants
    ln -sf /usr/lib/systemd/system/maleoon910-flatpak-gl.service \
        /etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service
fi

if [ -x /usr/libexec/maleoon910-sync-flatpak-gl ]; then
    /usr/libexec/maleoon910-sync-flatpak-gl install --rpm-hook || true
fi
EOF

cat > "$PKG_ROOT/DEBIAN/prerm" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

if [ "${1:-}" = "remove" ]; then
    if command -v systemctl >/dev/null 2>&1; then
        systemctl disable maleoon910-flatpak-gl.service >/dev/null 2>&1 || true
    fi
    rm -f /etc/systemd/system/multi-user.target.wants/maleoon910-flatpak-gl.service
    rm -f /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-no-ams.conf \
          /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        if [ -z "$(getcap /usr/bin/kwin_wayland 2>/dev/null || true)" ]; then
            setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
        fi
    fi
    if [ -x /usr/libexec/maleoon910-sync-flatpak-gl ]; then
        /usr/libexec/maleoon910-sync-flatpak-gl uninstall --rpm-hook || true
    fi
fi
EOF

cat > "$PKG_ROOT/DEBIAN/postrm" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

/sbin/ldconfig

if [ "${1:-}" = "purge" ]; then
    rm -f /etc/environment.d/91-kwin-hisi-drm-no-ams.conf \
          /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-no-ams.conf \
          /etc/systemd/user/plasma-kwin_wayland.service.d/11-maleoon910-ams.conf
    rm -rf /var/lib/maleoon910-wayland-compat
elif [ "${1:-}" = "remove" ]; then
    for lib in /usr/lib/aarch64-linux-gnu/libkwin.so.6.* /usr/lib64/libkwin.so.6.* /usr/lib/libkwin.so.6.*; do
        if [ -f "$lib" ] && [ ! -L "$lib" ]; then
            ver="${lib##*libkwin.so.}"
            maj="${ver%%.*}"
            rest="${ver#*.}"
            min="${rest%%.*}"
            if [ "$maj" -eq 6 ] 2>/dev/null && [ "$min" -le 3 ] 2>/dev/null; then
                mkdir -p /etc/environment.d
                cat > /etc/environment.d/91-kwin-hisi-drm-no-ams.conf <<'CONF'
# Preserved on remove for KWin <= 6.3 on Kirin 9000C (hisi-dpu) so stock Mesa
# KDE Wayland still boots without libmaleoon_kwin_drm_shim.so (apt purge removes it).
KWIN_DRM_NO_AMS=1
CONF
                echo "提示: 已写入 /etc/environment.d/91-kwin-hisi-drm-no-ams.conf，避免 KWin <= 6.3 退回开源 Mesa 后黑屏（apt purge 可彻底清除）。"
            fi
            break
        fi
    done
fi
EOF

chmod 755 "$PKG_ROOT/DEBIAN/postinst" "$PKG_ROOT/DEBIAN/prerm" "$PKG_ROOT/DEBIAN/postrm"

mkdir -p "$REPO_DIR/dist"
OUT_DEB="$REPO_DIR/dist/maleoon910-wayland-compat_${PKG_VER}_${ARCH}.deb"
echo "[3/3] 打包 ${OUT_DEB} ..."
dpkg-deb --build --root-owner-group "$PKG_ROOT" "$OUT_DEB"

echo ""
echo "本地个人 DEB 构建完成："
ls -lh "$OUT_DEB"
echo "安装命令: sudo apt install $OUT_DEB"
echo "注意: 该 DEB 包含你本机提取的专有驱动，请仅用于个人设备，勿公开分发。"
