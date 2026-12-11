/*
 * MIT License — maleoon910-wayland-compat
 *
 * Minimal DRM capability shim for KWin <= 6.3 on Huawei Kirin 9000C (hisi-dpu).
 *
 * hisi-dpu advertises DRM_CAP_ADDFB2_MODIFIERS=1 while exposing plane
 * IN_FORMATS blobs with count_modifiers=0. Unlike KWin >= 6.4, KWin <= 6.3
 * (e.g. Debian 13 Plasma 6.3.6) ignores KWIN_DRM_USE_MODIFIERS=0 inside
 * DrmGpu::DrmGpu() and lets DrmPlane::init() parse the 0-modifier IN_FORMATS
 * blob into an empty format map, breaking Atomic Mode Setting (AMS).
 *
 * Returning 0 for DRM_CAP_ADDFB2_MODIFIERS exclusively for kwin_wayland lets
 * KWin <= 6.3 take its standard non-modifier DrmPlane fallback and run full
 * Atomic Mode Setting (avoiding legacy KMS cursor flickering/clipping).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRM_CAP_ADDFB2_MODIFIERS 0x10ULL

static int is_kwin_wayland(void) {
    static int cached = -1;
    if (cached >= 0) return cached;
    const char *name = program_invocation_short_name;
    if (name) {
        const char *slash = strrchr(name, '/');
        if (slash) name = slash + 1;
        if (strcmp(name, "kwin_wayland") == 0) {
            cached = 1;
            return 1;
        }
    }
    cached = 0;
    return 0;
}

__attribute__((visibility("default")))
int drmGetCap(int fd, uint64_t capability, uint64_t *value) {
    if (capability == DRM_CAP_ADDFB2_MODIFIERS && is_kwin_wayland()) {
        if (value) *value = 0;
        if (getenv("MALEOON_WL_DEBUG")) {
            fprintf(stderr, "[KWIN-DRM-SHIM] Overriding DRM_CAP_ADDFB2_MODIFIERS -> 0 for kwin_wayland\n");
        }
        return 0;
    }
    static int (*real_drmGetCap)(int, uint64_t, uint64_t *) = NULL;
    if (!real_drmGetCap) {
        real_drmGetCap = (int (*)(int, uint64_t, uint64_t *))dlsym(RTLD_NEXT, "drmGetCap");
    }
    return real_drmGetCap ? real_drmGetCap(fd, capability, value) : -1;
}
