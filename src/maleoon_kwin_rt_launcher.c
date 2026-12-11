/*
 * MIT License — maleoon910-wayland-compat
 *
 * Minimal real-time launcher for KWin <= 6.3 on Kirin 9000C (hisi-dpu).
 *
 * Why this exists:
 *   On Huawei's vendor 5.10 kernel, RLIMIT_RTPRIO is ignored for unprivileged
 *   SCHED_RR requests (only CAP_SYS_NICE succeeds). Meanwhile, Linux AT_SECURE
 *   strips LD_PRELOAD whenever /usr/bin/kwin_wayland carries cap_sys_nice+ep.
 *
 * How this solves both with zero compromise:
 *   1. On KWin <= 6.3, cap_sys_nice+ep is placed on this tiny hardcoded binary
 *      (/usr/libexec/maleoon910-kwin-ams/kwin_wayland) instead of
 *      /usr/bin/kwin_wayland. Because THIS binary runs with AT_SECURE=1, it
 *      cannot be hijacked via caller LD_PRELOAD/LD_LIBRARY_PATH.
 *   2. It sets SCHED_RR | SCHED_RESET_ON_FORK at priority 1 (identical to
 *      KWin::gainRealTime()), injects ONLY libmaleoon_kwin_drm_shim.so into
 *      LD_PRELOAD, and execv()s the hardcoded /usr/bin/kwin_wayland.
 *   3. Across execv() into the non-capability /usr/bin/kwin_wayland:
 *        - CAP_SYS_NICE is dropped completely (CapPrm=0, CapEff=0)
 *        - AT_SECURE becomes 0, so glibc loads libmaleoon_kwin_drm_shim.so
 *        - SCHED_RR | SCHED_RESET_ON_FORK (priority 1) is preserved
 *        - Children forked by kwin_wayland reset to SCHED_OTHER automatically
 *          and see a clean LD_PRELOAD (stripped by the shim constructor).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef MALEOON_SHIM_DIR
#define MALEOON_SHIM_DIR "/usr/lib/aarch64-linux-gnu/maleoon910-gles"
#endif

#define KWIN_REAL_BIN "/usr/bin/kwin_wayland"
#define SHIM_BASENAME "libmaleoon_kwin_drm_shim.so"

static const char *find_shim_path(void) {
    static const char *const candidates[] = {
        MALEOON_SHIM_DIR "/" SHIM_BASENAME,
        "/usr/lib/aarch64-linux-gnu/maleoon910-gles/" SHIM_BASENAME,
        "/usr/lib64/maleoon910-gles/" SHIM_BASENAME,
        "/usr/lib/maleoon910-gles/" SHIM_BASENAME,
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        if (access(candidates[i], R_OK) == 0) {
            return candidates[i];
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    /* Match KWin::gainRealTime(): SCHED_RR | SCHED_RESET_ON_FORK at min RT priority (1). */
    int min_prio = sched_get_priority_min(SCHED_RR);
    if (min_prio >= 0) {
        struct sched_param sp;
        memset(&sp, 0, sizeof(sp));
        sp.sched_priority = min_prio;
        if (sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &sp) != 0 &&
            getenv("MALEOON_WL_DEBUG")) {
            fprintf(stderr, "[KWIN-RT-LAUNCHER] sched_setscheduler(SCHED_RR, %d) failed: %s\n",
                    min_prio, strerror(errno));
        }
    }

    const char *shim = find_shim_path();
    if (shim) {
        const char *existing = getenv("LD_PRELOAD");
        if (existing && *existing && !strstr(existing, SHIM_BASENAME)) {
            size_t need = strlen(shim) + 1 + strlen(existing) + 1;
            char *buf = (char *)malloc(need);
            if (buf) {
                snprintf(buf, need, "%s:%s", shim, existing);
                setenv("LD_PRELOAD", buf, 1);
                free(buf);
            } else {
                setenv("LD_PRELOAD", shim, 1);
            }
        } else {
            setenv("LD_PRELOAD", shim, 1);
        }
    }

    char **new_argv = (char **)calloc((size_t)argc + 1, sizeof(char *));
    if (!new_argv) {
        fprintf(stderr, "[KWIN-RT-LAUNCHER] out of memory\n");
        return 127;
    }
    new_argv[0] = (char *)KWIN_REAL_BIN;
    for (int i = 1; i < argc; i++) {
        new_argv[i] = argv[i];
    }
    new_argv[argc] = NULL;

    execv(KWIN_REAL_BIN, new_argv);
    fprintf(stderr, "[KWIN-RT-LAUNCHER] execv(%s) failed: %s\n", KWIN_REAL_BIN, strerror(errno));
    free(new_argv);
    return 127;
}
