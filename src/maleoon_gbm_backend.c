/*
 * MIT License — maleoon910-wayland-compat
 *
 * Native Mesa GBM backend plugin (/usr/lib64/gbm/hisi-dpu_gbm.so).
 * Automatically loaded by system libgbm.so.1 whenever any process opens a
 * Kirin 9000C DRM node (/dev/dri/card0 or /dev/dri/renderD128, driver "hisi-dpu").
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "maleoon_gbm_abi.h"
#include "maleoon_proc.h"

#ifndef MALEOON_DIR
#define MALEOON_DIR "/usr/lib64/maleoon910"
#endif
#ifndef MALEOON_SHIM_DIR
#define MALEOON_SHIM_DIR "/usr/lib64/maleoon910-gles"
#endif

#define DRM_FORMAT_MOD_LINEAR  0ULL
#define DRM_FORMAT_MOD_INVALID 0x00ffffffffffffffULL
#define MALEOON_MOD_HEBC       0x0900000000000002ULL
#define GBM_BO_FORMAT_XRGB8888 0
#define GBM_BO_FORMAT_ARGB8888 1
#define GBM_BO_USE_SCANOUT     (1U << 0)
#define GBM_BO_USE_RENDERING   (1U << 2)
#define GBM_BO_USE_LINEAR      (1U << 4)
#define DRM_CLOEXEC            O_CLOEXEC
#define DRM_RDWR               O_RDWR

#define GBM_BO_IMPORT_FD          0x5503
#define GBM_BO_IMPORT_FD_MODIFIER 0x5504

struct maleoon_gbm_import_fd_data {
    int fd;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
};

struct maleoon_gbm_import_fd_modifier_data {
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t num_fds;
    int fds[4];
    int strides[4];
    int offsets[4];
    uint64_t modifier;
};

#define FOURCC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

static const struct gbm_core *g_core = NULL;

static int dbg(void) {
    static int d = -1;
    if (d < 0) d = getenv("MALEOON_WL_DEBUG") ? 1 : 0;
    return d;
}

static void on_gbm_process_exit(void) {
    void (*mark)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "maleoon_bridge_mark_exiting");
    if (mark) mark();
}

static void *hisi(void) {
    static void *h = NULL;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    if (!h) {
        pthread_mutex_lock(&mu);
        if (!h) {
            if (!dlsym(RTLD_DEFAULT, "wl_proxy_ref")) {
                if (!dlopen(MALEOON_SHIM_DIR "/libmaleoon_wl_shim.so",
                            RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE)) {
                    dlopen("libmaleoon_wl_shim.so",
                           RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE);
                }
            }
            h = dlopen(MALEOON_DIR "/libGFX_hisi.so.0.8.0",
                       RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
            if (!h) {
                h = dlopen("libGFX_hisi.so.0.8.0",
                           RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
            }
            if (h) {
                atexit(on_gbm_process_exit);
            } else if (dbg()) {
                fprintf(stderr, "[GBM-MALEOON] dlopen libGFX_hisi failed: %s\n", dlerror());
            }
        }
        pthread_mutex_unlock(&mu);
    }
    return h;
}
#define REAL(name) dlsym(hisi(), #name)

static uint32_t normalize_fmt(uint32_t fmt) {
    if (g_core && g_core->v0.format_canonicalize) return g_core->v0.format_canonicalize(fmt);
    if (fmt == GBM_BO_FORMAT_XRGB8888) return FOURCC('X', 'R', '2', '4');
    if (fmt == GBM_BO_FORMAT_ARGB8888) return FOURCC('A', 'R', '2', '4');
    return fmt;
}

static struct maleoon_gbm_bo *wrap_hisi_bo(struct gbm_device *dev, void *hisi_bo, int owned_by_surface) {
    if (!hisi_bo) return NULL;
    struct maleoon_gbm_bo *w = calloc(1, sizeof(*w));
    if (!w) return NULL;

    uint32_t (*fn_w)(void *) = REAL(gbm_bo_get_width);
    uint32_t (*fn_h)(void *) = REAL(gbm_bo_get_height);
    uint32_t (*fn_s)(void *) = REAL(gbm_bo_get_stride);
    uint32_t (*fn_f)(void *) = REAL(gbm_bo_get_format);
    union gbm_bo_handle (*fn_hdl)(void *) = REAL(gbm_bo_get_handle);

    w->base.gbm = dev;
    w->base.v0.width = fn_w ? fn_w(hisi_bo) : 0;
    w->base.v0.height = fn_h ? fn_h(hisi_bo) : 0;
    w->base.v0.stride = fn_s ? fn_s(hisi_bo) : 0;
    w->base.v0.format = fn_f ? normalize_fmt(fn_f(hisi_bo)) : 0;
    if (fn_hdl) w->base.v0.handle = fn_hdl(hisi_bo);
    w->magic = MALEOON_GBM_BO_MAGIC;
    w->hisi_bo = hisi_bo;
    w->owned_by_surface = owned_by_surface;
    return w;
}

static void *call_hisi_bo_create(void *hisi_dev, uint32_t width, uint32_t height, uint32_t format, uint32_t flags) {
    void *(*fn)(void *, uint32_t, uint32_t, uint32_t, uint32_t) = REAL(gbm_bo_create);
    if (!fn) return NULL;
    void *bo = fn(hisi_dev, width, height, format, flags);
    if (!bo && (flags & GBM_BO_USE_LINEAR)) {
        bo = fn(hisi_dev, width, height, format, flags & ~GBM_BO_USE_LINEAR);
    }
    if (!bo && flags != (GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING)) {
        bo = fn(hisi_dev, width, height, format, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    }
    return bo;
}

/* ==================== gbm_device_v0 callbacks ==================== */
static void m_destroy(struct gbm_device *gbm) {
    struct maleoon_gbm_device *d = (struct maleoon_gbm_device *)gbm;
    if (!d) return;
    void (*fn)(void *) = REAL(gbm_device_destroy);
    if (d->hisi_dev && fn) fn(d->hisi_dev);
    d->magic = 0;
    free(d);
}

static int m_is_format_supported(struct gbm_device *gbm, uint32_t format, uint32_t usage) {
    struct maleoon_gbm_device *d = (struct maleoon_gbm_device *)gbm;
    int (*fn)(void *, uint32_t, uint32_t) = REAL(gbm_device_is_format_supported);
    if (!d || !d->hisi_dev || !fn) return 0;
    return fn(d->hisi_dev, normalize_fmt(format), usage);
}

static int m_get_format_modifier_plane_count(struct gbm_device *gbm, uint32_t format, uint64_t modifier) {
    if (!gbm) return -1;
    uint32_t fmt = normalize_fmt(format);

    if (modifier == MALEOON_MOD_HEBC) {
        switch (fmt) {
            case FOURCC('X', 'R', '2', '4'):
            case FOURCC('X', 'B', '2', '4'):
            case FOURCC('R', 'X', '2', '4'):
            case FOURCC('B', 'X', '2', '4'):
            case FOURCC('A', 'R', '2', '4'):
            case FOURCC('A', 'B', '2', '4'):
            case FOURCC('R', 'A', '2', '4'):
            case FOURCC('B', 'A', '2', '4'):
            case FOURCC('X', 'R', '3', '0'):
            case FOURCC('X', 'B', '3', '0'):
            case FOURCC('A', 'R', '3', '0'):
            case FOURCC('A', 'B', '3', '0'):
            case FOURCC('R', 'G', '2', '4'):
            case FOURCC('B', 'G', '2', '4'):
                return 2;
            default:
                return -1;
        }
    }
    if (modifier == DRM_FORMAT_MOD_LINEAR || modifier == DRM_FORMAT_MOD_INVALID) {
        switch (fmt) {
            case FOURCC('N', 'V', '1', '2'):
            case FOURCC('N', 'V', '2', '1'):
            case FOURCC('N', 'V', '1', '6'):
            case FOURCC('N', 'V', '6', '1'):
            case FOURCC('P', '0', '1', '0'):
                return 2;
            case FOURCC('Y', 'U', '1', '2'):
            case FOURCC('Y', 'V', '1', '2'):
            case FOURCC('Y', 'U', '2', '4'):
            case FOURCC('Y', 'V', '2', '4'):
                return 3;
            default:
                return 1;
        }
    }
    return -1;
}

static struct gbm_bo *m_bo_create(struct gbm_device *gbm, uint32_t width, uint32_t height,
                                  uint32_t format, uint32_t usage,
                                  const uint64_t *modifiers, const unsigned int count) {
    struct maleoon_gbm_device *d = (struct maleoon_gbm_device *)gbm;
    if (!d || !d->hisi_dev) return NULL;
    uint32_t fmt = normalize_fmt(format);
    void *hbo = NULL;

    if (!modifiers || count == 0 || (count == 1 && modifiers[0] == DRM_FORMAT_MOD_INVALID)) {
        hbo = call_hisi_bo_create(d->hisi_dev, width, height, fmt, usage);
    } else {
        void *(*fn_mod)(void *, uint32_t, uint32_t, uint32_t, const uint64_t *, const unsigned int) =
            REAL(gbm_bo_create_with_modifiers);
        if (fn_mod) hbo = fn_mod(d->hisi_dev, width, height, fmt, modifiers, count);
        if (!hbo) hbo = call_hisi_bo_create(d->hisi_dev, width, height, fmt, usage);
    }
    if (!hbo) return NULL;
    struct maleoon_gbm_bo *w = wrap_hisi_bo(gbm, hbo, 0);
    if (!w) {
        void (*fn_d)(void *) = REAL(gbm_bo_destroy);
        if (fn_d) fn_d(hbo);
        return NULL;
    }
    return &w->base;
}

static struct gbm_bo *m_bo_import(struct gbm_device *gbm, uint32_t type, void *buffer, uint32_t usage) {
    struct maleoon_gbm_device *d = (struct maleoon_gbm_device *)gbm;
    void *(*fn)(void *, uint32_t, void *, uint32_t) = REAL(gbm_bo_import);
    if (!d || !d->hisi_dev || !fn || !buffer) return NULL;
    void *hbo = NULL;

    /*
     * libGFX_hisi's gbm_bo_import(GBM_BO_IMPORT_FD_MODIFIER) explicitly rejects
     * modifier == 0 ("modifier is 0" -> NULL), breaking Chromium/Electron Ozone
     * Wayland (e.g. Antigravity / VS Code) when importing linear DMA-BUFs.
     * Its GBM_BO_IMPORT_FD path handles single-plane linear buffers cleanly.
     */
    if (type == GBM_BO_IMPORT_FD_MODIFIER) {
        const struct maleoon_gbm_import_fd_modifier_data *md =
            (const struct maleoon_gbm_import_fd_modifier_data *)buffer;
        if (md->num_fds == 1 && md->offsets[0] == 0 &&
            (md->modifier == DRM_FORMAT_MOD_LINEAR || md->modifier == DRM_FORMAT_MOD_INVALID)) {
            struct maleoon_gbm_import_fd_data fd_data;
            fd_data.fd = md->fds[0];
            fd_data.width = md->width;
            fd_data.height = md->height;
            fd_data.stride = (uint32_t)md->strides[0];
            fd_data.format = normalize_fmt(md->format);
            hbo = fn(d->hisi_dev, GBM_BO_IMPORT_FD, &fd_data, usage);
            if (dbg()) {
                fprintf(stderr, "[GBM-MALEOON] bo_import FD_MODIFIER(mod=0x%llx) -> FD fallback %dx%d fmt=0x%x stride=%u -> %p\n",
                        (unsigned long long)md->modifier, fd_data.width, fd_data.height,
                        fd_data.format, fd_data.stride, hbo);
            }
        }
    } else if (type == GBM_BO_IMPORT_FD) {
        struct maleoon_gbm_import_fd_data fd_data = *(const struct maleoon_gbm_import_fd_data *)buffer;
        fd_data.format = normalize_fmt(fd_data.format);
        hbo = fn(d->hisi_dev, GBM_BO_IMPORT_FD, &fd_data, usage);
    }

    if (!hbo) {
        hbo = fn(d->hisi_dev, type, buffer, usage);
    }
    if (!hbo) return NULL;
    struct maleoon_gbm_bo *w = wrap_hisi_bo(gbm, hbo, 0);
    if (!w) {
        void (*fn_d)(void *) = REAL(gbm_bo_destroy);
        if (fn_d) fn_d(hbo);
        return NULL;
    }
    return &w->base;
}

static void *m_bo_map(struct gbm_bo *bo, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                      uint32_t flags, uint32_t *stride, void **map_data) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    void *(*fn)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *, void **) = REAL(gbm_bo_map);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo, x, y, width, height, flags, stride, map_data) : NULL;
}

static void m_bo_unmap(struct gbm_bo *bo, void *map_data) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    void (*fn)(void *, void *) = REAL(gbm_bo_unmap);
    if (b && b->hisi_bo && fn) fn(b->hisi_bo, map_data);
}

static int m_bo_write(struct gbm_bo *bo, const void *buf, size_t count) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    int (*fn)(void *, const void *, size_t) = REAL(gbm_bo_write);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo, buf, count) : -1;
}

static int m_bo_get_fd(struct gbm_bo *bo) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    int (*fn)(void *) = REAL(gbm_bo_get_fd);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo) : -1;
}

static int m_bo_get_planes(struct gbm_bo *bo) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    int (*fn)(void *) = REAL(gbm_bo_get_plane_count);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo) : 1;
}

static union gbm_bo_handle m_bo_get_handle(struct gbm_bo *bo, int plane) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    union gbm_bo_handle (*fn)(void *, int) = REAL(gbm_bo_get_handle_for_plane);
    if (b && b->hisi_bo && fn) return fn(b->hisi_bo, plane);
    union gbm_bo_handle z;
    z.u64 = 0;
    return z;
}

static int m_bo_get_plane_fd(struct gbm_bo *bo, int plane) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    if (!b || !b->hisi_bo || plane < 0) return -1;
    if (plane == 0) {
        int fd = m_bo_get_fd(bo);
        if (fd >= 0) return fd;
    }
    int (*fn_prime)(int, uint32_t, uint32_t, int *) = dlsym(RTLD_DEFAULT, "drmPrimeHandleToFD");
    if (fn_prime && bo->gbm) {
        int drm_fd = bo->gbm->v0.fd;
        uint32_t handle = m_bo_get_handle(bo, plane).u32;
        int prime_fd = -1;
        if (drm_fd >= 0 && handle != 0 && fn_prime(drm_fd, handle, DRM_CLOEXEC | DRM_RDWR, &prime_fd) == 0) {
            return prime_fd;
        }
    }
    return -1;
}

static uint32_t m_bo_get_stride(struct gbm_bo *bo, int plane) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    uint32_t (*fn)(void *, int) = REAL(gbm_bo_get_stride_for_plane);
    if (b && b->hisi_bo && fn) return fn(b->hisi_bo, plane);
    return (plane == 0 && bo) ? bo->v0.stride : 0;
}

static uint32_t m_bo_get_offset(struct gbm_bo *bo, int plane) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    uint32_t (*fn)(void *, int) = REAL(gbm_bo_get_offset);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo, plane) : 0;
}

static uint64_t m_bo_get_modifier(struct gbm_bo *bo) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    uint64_t (*fn)(void *) = REAL(gbm_bo_get_modifier);
    return (b && b->hisi_bo && fn) ? fn(b->hisi_bo) : DRM_FORMAT_MOD_INVALID;
}

static void m_bo_destroy(struct gbm_bo *bo) {
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    if (!b) return;
    void (*fn)(void *) = REAL(gbm_bo_destroy);
    if (b->hisi_bo && fn && !b->owned_by_surface) fn(b->hisi_bo);
    b->magic = 0;
    free(b);
}

static struct gbm_surface *m_surface_create(struct gbm_device *gbm, uint32_t width, uint32_t height,
                                            uint32_t format, uint32_t flags,
                                            const uint64_t *modifiers, const unsigned count) {
    struct maleoon_gbm_device *d = (struct maleoon_gbm_device *)gbm;
    if (!d || !d->hisi_dev) return NULL;
    uint32_t fmt = normalize_fmt(format);

    void *(*fn_plain)(void *, uint32_t, uint32_t, uint32_t, uint32_t) = REAL(gbm_surface_create);
    void *(*fn_mod)(void *, uint32_t, uint32_t, uint32_t, const uint64_t *, const unsigned int) =
        REAL(gbm_surface_create_with_modifiers);

    void *hs = NULL;
    if (modifiers && count > 0 && !(count == 1 && modifiers[0] == DRM_FORMAT_MOD_INVALID) && fn_mod) {
        hs = fn_mod(d->hisi_dev, width, height, fmt, modifiers, count);
    }
    if (!hs && fn_plain) {
        hs = fn_plain(d->hisi_dev, width, height, fmt, flags);
        if (!hs && (flags & GBM_BO_USE_LINEAR)) {
            hs = fn_plain(d->hisi_dev, width, height, fmt, flags & ~GBM_BO_USE_LINEAR);
        }
    }
    if (!hs) return NULL;

    struct maleoon_gbm_surface *s = calloc(1, sizeof(*s));
    if (!s) {
        void (*fn_sd)(void *) = REAL(gbm_surface_destroy);
        if (fn_sd) fn_sd(hs);
        return NULL;
    }
    s->base.gbm = gbm;
    s->base.v0.width = width;
    s->base.v0.height = height;
    s->base.v0.format = fmt;
    s->base.v0.flags = flags;
    s->magic = MALEOON_GBM_SURF_MAGIC;
    s->hisi_surf = hs;
    return &s->base;
}

static struct gbm_bo *m_surface_lock_front_buffer(struct gbm_surface *surf) {
    struct maleoon_gbm_surface *s = (struct maleoon_gbm_surface *)surf;
    void *(*fn)(void *) = REAL(gbm_surface_lock_front_buffer);
    if (!s || !s->hisi_surf || !fn) return NULL;
    void *hbo = fn(s->hisi_surf);
    if (!hbo) return NULL;

    for (int i = 0; i < MALEOON_GBM_SURF_MAX_BOS; i++) {
        if (s->cached_bos[i] && s->cached_bos[i]->hisi_bo == hbo) {
            return &s->cached_bos[i]->base;
        }
    }
    struct maleoon_gbm_bo *w = wrap_hisi_bo(surf->gbm, hbo, 1);
    if (!w) return NULL;
    for (int i = 0; i < MALEOON_GBM_SURF_MAX_BOS; i++) {
        if (!s->cached_bos[i]) {
            s->cached_bos[i] = w;
            break;
        }
    }
    return &w->base;
}

static void m_surface_release_buffer(struct gbm_surface *surf, struct gbm_bo *bo) {
    struct maleoon_gbm_surface *s = (struct maleoon_gbm_surface *)surf;
    struct maleoon_gbm_bo *b = (struct maleoon_gbm_bo *)bo;
    void (*fn)(void *, void *) = REAL(gbm_surface_release_buffer);
    if (s && s->hisi_surf && b && b->hisi_bo && fn) {
        fn(s->hisi_surf, b->hisi_bo);
    }
}

static int m_surface_has_free_buffers(struct gbm_surface *surf) {
    struct maleoon_gbm_surface *s = (struct maleoon_gbm_surface *)surf;
    int (*fn)(void *) = REAL(gbm_surface_has_free_buffers);
    return (s && s->hisi_surf && fn) ? fn(s->hisi_surf) : 0;
}

static void m_surface_destroy(struct gbm_surface *surf) {
    struct maleoon_gbm_surface *s = (struct maleoon_gbm_surface *)surf;
    if (!s) return;
    for (int i = 0; i < MALEOON_GBM_SURF_MAX_BOS; i++) {
        struct maleoon_gbm_bo *b = s->cached_bos[i];
        if (b) {
            if (b->base.v0.destroy_user_data) {
                b->base.v0.destroy_user_data(&b->base, b->base.v0.user_data);
            }
            b->magic = 0;
            free(b);
            s->cached_bos[i] = NULL;
        }
    }
    void (*fn)(void *) = REAL(gbm_surface_destroy);
    if (s->hisi_surf && fn) fn(s->hisi_surf);
    s->magic = 0;
    free(s);
}

static struct gbm_device *m_create_device(int fd, uint32_t gbm_backend_version) {
    if (maleoon_is_xserver_process()) {
        if (dbg()) {
            fprintf(stderr, "[GBM-MALEOON] Skipping X server process (%s); deferring to Mesa\n",
                    program_invocation_short_name ? program_invocation_short_name : "?");
        }
        return NULL;
    }
    if (access("/dev/hvgr0", R_OK | W_OK) != 0) return NULL;
    if (!hisi()) return NULL;

    void *(*fn)(int) = REAL(gbm_create_device);
    if (!fn) return NULL;
    void *hdev = fn(fd);
    if (!hdev) return NULL;

    struct maleoon_gbm_device *d = calloc(1, sizeof(*d));
    if (!d) {
        void (*fn_d)(void *) = REAL(gbm_device_destroy);
        if (fn_d) fn_d(hdev);
        return NULL;
    }

    d->base.v0.backend_version = gbm_backend_version;
    d->base.v0.fd = fd;
    d->base.v0.name = MALEOON_GBM_BACKEND_NAME;
    d->base.v0.destroy = m_destroy;
    d->base.v0.is_format_supported = m_is_format_supported;
    d->base.v0.get_format_modifier_plane_count = m_get_format_modifier_plane_count;
    d->base.v0.bo_create = m_bo_create;
    d->base.v0.bo_import = m_bo_import;
    d->base.v0.bo_map = m_bo_map;
    d->base.v0.bo_unmap = m_bo_unmap;
    d->base.v0.bo_write = m_bo_write;
    d->base.v0.bo_get_fd = m_bo_get_fd;
    d->base.v0.bo_get_planes = m_bo_get_planes;
    d->base.v0.bo_get_handle = m_bo_get_handle;
    d->base.v0.bo_get_plane_fd = m_bo_get_plane_fd;
    d->base.v0.bo_get_stride = m_bo_get_stride;
    d->base.v0.bo_get_offset = m_bo_get_offset;
    d->base.v0.bo_get_modifier = m_bo_get_modifier;
    d->base.v0.bo_destroy = m_bo_destroy;
    d->base.v0.surface_create = m_surface_create;
    d->base.v0.surface_lock_front_buffer = m_surface_lock_front_buffer;
    d->base.v0.surface_release_buffer = m_surface_release_buffer;
    d->base.v0.surface_has_free_buffers = m_surface_has_free_buffers;
    d->base.v0.surface_destroy = m_surface_destroy;
    d->magic = MALEOON_GBM_DEV_MAGIC;
    d->hisi_dev = hdev;

    if (dbg()) {
        fprintf(stderr, "[GBM-MALEOON] create_device(fd=%d abi=%u) -> %p (hisi=%p)\n",
                fd, gbm_backend_version, (void *)d, hdev);
    }
    return &d->base;
}

static const struct gbm_backend maleoon_gbm_backend = {
    .v0 = {
        .backend_version = MALEOON_GBM_BACKEND_ABI_VERSION,
        .backend_name = MALEOON_GBM_BACKEND_NAME,
        .create_device = m_create_device,
    },
};

__attribute__((visibility("default")))
const struct gbm_backend *gbmint_get_backend(const struct gbm_core *gbm_core) {
    g_core = gbm_core;
    return &maleoon_gbm_backend;
}
