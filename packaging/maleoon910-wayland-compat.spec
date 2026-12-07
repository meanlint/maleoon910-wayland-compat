%global debug_package %{nil}
%global __strip /bin/true
%global __brp_strip /bin/true
%global __brp_strip_comment_note /bin/true
%global __brp_strip_static_archive /bin/true
%global __brp_check_rpaths %{nil}
%global __brp_mangle_shebangs %{nil}
%global _build_id_links none

Name:           maleoon910-wayland-compat
Version:        1.0.1
Release:        1%{?dist}
Summary:        Kirin 9000C Maleoon 910 GPU zero-copy Wayland & KDE Plasma compatibility layer
License:        MIT and Proprietary
ExclusiveArch:  aarch64
Source0:        maleoon910-wayland-compat-%{version}-local.tar.gz

AutoReqProv:    no
Requires:       libwayland-client
Requires:       libdrm
Requires:       libcap

%description
Locally built package combining user-extracted Huawei Maleoon 910 GPU userspace
libraries and firmware with open-source EGL 1.5, GBM, GLES2, and zero-copy Wayland
protocol bridge shims (maleoon_buffer_sharing v5 <-> zwp_linux_dmabuf_v1 with
HEBC 2-plane layout). Enables hardware acceleration for KDE Plasma Wayland
(kwin_wayland, Plasma Login Manager, plasmashell, Qt6, GTK4) and Vulkan 1.2
without overwriting system Mesa/GLVND packages, while configuring Xwayland to
use wl_shm so 24-bit X11 applications render cleanly without HEBC/Glamor corruption.

%prep
%setup -q -n maleoon910-wayland-compat-%{version}

%build
make clean all BLOBS_LIB_DIR=blobs/usr/lib64/maleoon910

%install
rm -rf %{buildroot}
mkdir -p %{buildroot}/usr/lib64/maleoon910 \
         %{buildroot}/usr/lib64/maleoon910-gles/src \
         %{buildroot}/vendor/firmware \
         %{buildroot}/etc
cp -a blobs/usr/lib64/maleoon910/. %{buildroot}/usr/lib64/maleoon910/
cp -a blobs/vendor/firmware/jmcp_riscv_cf.bin %{buildroot}/vendor/firmware/
cp -a build/*.so* %{buildroot}/usr/lib64/maleoon910-gles/
cp -a src/*.c Makefile %{buildroot}/usr/lib64/maleoon910-gles/src/
cp -a config/. %{buildroot}/etc/
chmod 755 %{buildroot}/etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh
install -Dm644 README.md %{buildroot}/usr/share/doc/%{name}/README.md
install -Dm644 LICENSE %{buildroot}/usr/share/licenses/%{name}/LICENSE

%post
/sbin/ldconfig
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules 2>/dev/null || true
    udevadm trigger --subsystem-match=misc --subsystem-match=drm 2>/dev/null || true
fi
if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
    setcap -r /usr/bin/kwin_wayland 2>/dev/null || true
fi

%transfiletriggerin -- /usr/bin/kwin_wayland
if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
    setcap -r /usr/bin/kwin_wayland 2>/dev/null || true
fi

%postun
/sbin/ldconfig
if [ "$1" -eq 0 ]; then
    if [ -x /usr/bin/kwin_wayland ] && command -v setcap >/dev/null 2>&1; then
        setcap cap_sys_nice+ep /usr/bin/kwin_wayland 2>/dev/null || true
    fi
fi

%files
%license /usr/share/licenses/%{name}/LICENSE
%doc /usr/share/doc/%{name}/README.md
/vendor/firmware/jmcp_riscv_cf.bin
/usr/lib64/maleoon910/
/usr/lib64/maleoon910-gles/
%config(noreplace) /etc/ld.so.conf.d/99-maleoon910.conf
%config(noreplace) /etc/vulkan/icd.d/maleoon_vulkan.json
%config(noreplace) /etc/udev/rules.d/99-hvgr-maleoon.rules
%config(noreplace) /etc/systemd/user/plasma-kwin_wayland.service.d/10-maleoon910.conf
%config(noreplace) /etc/systemd/user/plasma-login-kwin_wayland.service.d/10-maleoon910.conf
%config(noreplace) /etc/systemd/user/plasma-login.service.d/10-maleoon910.conf
%config(noreplace) /etc/systemd/user/plasma-wallpaper.service.d/10-maleoon910.conf
%config(noreplace) /etc/xdg/plasma-workspace/env/90-maleoon910.sh
%config(noreplace) /etc/xdg/plasma-workspace/shutdown/90-maleoon910-cleanup.sh
%config(noreplace) /etc/environment.d/90-kwin-hisi-drm.conf
%config(noreplace) /etc/profile.d/kwin-hisi-drm.sh

%changelog
* Mon Dec 07 2026 maleoon910-wayland-compat contributors - 1.0.1-1
- Reject EGL_CONTEXT_OPENGL_PROFILE_MASK (0x30FD) in eglCreateContext fallback so Desktop GL probes are never silently given a GLES context.
- Set XWAYLAND_NO_GLAMOR=1 in KWin Wayland drop-ins to prevent 24-bit XR24 HEBC tile/color corruption and buffer errors in X11/Xwayland apps.
- Add Plasma Login Manager (plasmalogin) hardware acceleration drop-ins and renderD* udev permissions.

* Mon Dec 07 2026 maleoon910-wayland-compat contributors - 1.0.0-1
- Initial release with local blob extraction, full C shim sources, and kwin_wayland upgrade trigger.
