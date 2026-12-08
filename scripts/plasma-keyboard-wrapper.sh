#!/bin/sh
# Wrapper for Plasma Login Manager's virtual keyboard (plasma-keyboard).
# kwin_wayland runs with cap_sys_nice=ep (AT_SECURE=1), so glibc strips
# LD_PRELOAD before kwin_wayland spawns --inputmethod. Re-injecting the
# Wayland DMA-BUF bridge here prevents EGL_NOT_INITIALIZED (0x3001) crashes.
if [ ! -x /usr/bin/plasma-keyboard ]; then
    exit 0
fi
if [ -e /dev/hvgr0 ] && [ -f /usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so ]; then
    export LD_PRELOAD="/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so${LD_PRELOAD:+:$LD_PRELOAD}"
    export QSG_RHI_BACKEND=opengl
fi
exec /usr/bin/plasma-keyboard "$@"
