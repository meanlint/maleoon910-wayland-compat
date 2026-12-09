#!/bin/sh
# Wrapper for KDE Plasma's virtual keyboard (plasma-keyboard), placed in
# /usr/libexec/maleoon910-bin/plasma-keyboard and prepended to PATH for both
# plasma-login-kwin_wayland.service and plasma-kwin_wayland.service.
#
# kwin_wayland carries cap_sys_nice=ep (AT_SECURE=1), so glibc strips
# LD_PRELOAD before KWin spawns --inputmethod. Re-injecting the Wayland
# DMA-BUF bridge here avoids EGL_NOT_INITIALIZED (0x3001) crashes in both
# the login greeter and the user session without overriding ExecStart=.
if [ ! -x /usr/bin/plasma-keyboard ]; then
    exit 0
fi
if [ -e /dev/hvgr0 ]; then
    for _d in /usr/lib64 /usr/lib/aarch64-linux-gnu /usr/lib; do
        if [ -f "${_d}/maleoon910-gles/libmaleoon_wl_bridge.so" ]; then
            export LD_PRELOAD="${_d}/maleoon910-gles/libmaleoon_wl_bridge.so${LD_PRELOAD:+:$LD_PRELOAD}"
            export QSG_RHI_BACKEND=opengl
            break
        fi
    done
fi
exec /usr/bin/plasma-keyboard "$@"
