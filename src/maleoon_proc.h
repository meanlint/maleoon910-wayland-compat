/*
 * MIT License — maleoon910-wayland-compat
 *
 * Process-role detection shared by hisi-dpu_gbm.so and libEGL_maleoon910.so.0.
 *
 * Upstream Xorg / Xwayland glamor lacks Huawei's proprietary Maleoon / HEBC
 * patches and aborts during ScreenInit() with:
 *   "(EE) modeset(0): Failed to create pixmap"
 *   "Fatal server error: failed to create screen resources"
 * if Maleoon 910 claims its GBM/EGL device (breaking SDDM/LightDM/GDM on X11
 * and Xwayland across distros). Returning NULL / EGL_NO_DISPLAY for X server
 * processes defers them to Mesa (llvmpipe), where libglamoregl cleanly logs
 * "Refusing to try glamor on llvmpipe" and modesetting falls back to 2D
 * ShadowFB KMS, while Wayland compositors and Wayland/GBM apps keep full
 * Maleoon 910 hardware acceleration.
 */
#ifndef MALEOON_PROC_H
#define MALEOON_PROC_H

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int maleoon_match_xserver_name(const char *name) {
    if (!name || !name[0]) return 0;
    const char *base = strrchr(name, '/');
    if (base) name = base + 1;
    return strcmp(name, "X") == 0 ||
           strcmp(name, "Xorg") == 0 ||
           strcmp(name, "Xorg.bin") == 0 ||
           strcmp(name, "Xwayland") == 0 ||
           strcmp(name, "Xephyr") == 0 ||
           strcmp(name, "Xvfb") == 0 ||
           strcmp(name, "Xnest") == 0;
}

static int maleoon_is_xserver_process(void) {
    static int cached = -1;
    if (cached >= 0) return cached;

    const char *allow = getenv("MALEOON_ALLOW_XSERVER");
    if (allow && strcmp(allow, "1") == 0) {
        cached = 0;
        return 0;
    }

    if (maleoon_match_xserver_name(program_invocation_short_name)) {
        cached = 1;
        return 1;
    }

    char exe[256];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
        if (maleoon_match_xserver_name(exe)) {
            cached = 1;
            return 1;
        }
    }

    cached = 0;
    return 0;
}

#endif
