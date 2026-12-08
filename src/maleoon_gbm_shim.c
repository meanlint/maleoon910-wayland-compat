#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <fcntl.h>

#define DRM_FORMAT_MOD_LINEAR  0ULL
#define DRM_FORMAT_MOD_INVALID 0x00ffffffffffffffULL
#define MALEOON_MOD_HEBC       0x0900000000000002ULL
#define GBM_BO_FORMAT_XRGB8888 0
#define GBM_BO_FORMAT_ARGB8888 1
#define GBM_BO_USE_LINEAR      (1U << 4)
#define DRM_CLOEXEC            O_CLOEXEC
#define DRM_RDWR               O_RDWR

#define FOURCC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

struct gbm_device;
struct gbm_bo;
struct gbm_surface;
union gbm_bo_handle {
    void *ptr;
    int32_t s32;
    uint32_t u32;
    int64_t s64;
    uint64_t u64;
};
struct gbm_format_name_desc {
    char name[5];
};

static void *hisi(void) {
    static void *h = NULL;
    if (!h) h = dlopen("/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0", RTLD_LAZY | RTLD_GLOBAL);
    return h;
}

static struct gbm_bo *call_gbm_bo_create(struct gbm_device *gbm, uint32_t w, uint32_t h, uint32_t fmt, uint32_t flags) {
    struct gbm_bo *(*fn)(struct gbm_device *, uint32_t, uint32_t, uint32_t, uint32_t) = dlsym(hisi(), "gbm_bo_create");
    struct gbm_bo *bo = fn(gbm, w, h, fmt, flags);
    if (!bo && (flags & GBM_BO_USE_LINEAR)) {
        bo = fn(gbm, w, h, fmt, flags & ~GBM_BO_USE_LINEAR);
    }
    if (!bo && flags != (1U | 4U)) {
        bo = fn(gbm, w, h, fmt, 1U | 4U);
    }
    return bo;
}

struct gbm_bo *gbm_bo_create(struct gbm_device *gbm, uint32_t width, uint32_t height, uint32_t format, uint32_t flags) {
    return call_gbm_bo_create(gbm, width, height, format, flags);
}

struct gbm_bo *gbm_bo_create_with_modifiers2(struct gbm_device *gbm,
                                             uint32_t width, uint32_t height,
                                             uint32_t format,
                                             const uint64_t *modifiers,
                                             const unsigned int count,
                                             uint32_t flags) {
    if (!modifiers || count == 0 || (count == 1 && modifiers[0] == DRM_FORMAT_MOD_INVALID)) {
        return call_gbm_bo_create(gbm, width, height, format, flags);
    }
    struct gbm_bo *(*fn_mod)(struct gbm_device *, uint32_t, uint32_t, uint32_t, const uint64_t *, const unsigned int) =
        dlsym(hisi(), "gbm_bo_create_with_modifiers");
    struct gbm_bo *bo = fn_mod ? fn_mod(gbm, width, height, format, modifiers, count) : NULL;
    if (!bo) {
        bo = call_gbm_bo_create(gbm, width, height, format, flags);
    }
    return bo;
}

int gbm_bo_get_fd_for_plane(struct gbm_bo *bo, int plane) {
    if (!bo || plane < 0) return -1;
    int (*fn_fd)(struct gbm_bo *) = dlsym(hisi(), "gbm_bo_get_fd");
    if (plane == 0 && fn_fd) {
        int fd = fn_fd(bo);
        if (fd >= 0) return fd;
    }
    struct gbm_device *(*fn_dev)(struct gbm_bo *) = dlsym(hisi(), "gbm_bo_get_device");
    int (*fn_dev_fd)(struct gbm_device *) = dlsym(hisi(), "gbm_device_get_fd");
    union gbm_bo_handle (*fn_hp)(struct gbm_bo *, int) = dlsym(hisi(), "gbm_bo_get_handle_for_plane");
    int (*fn_prime)(int, uint32_t, uint32_t, int *) = dlsym(RTLD_DEFAULT, "drmPrimeHandleToFD");
    if (fn_dev && fn_dev_fd && fn_hp && fn_prime) {
        struct gbm_device *dev = fn_dev(bo);
        int drm_fd = dev ? fn_dev_fd(dev) : -1;
        uint32_t handle = fn_hp(bo, plane).u32;
        int prime_fd = -1;
        if (drm_fd >= 0 && handle != 0 && fn_prime(drm_fd, handle, DRM_CLOEXEC | DRM_RDWR, &prime_fd) == 0) {
            return prime_fd;
        }
    }
    return -1;
}

static uint32_t normalize_gbm_format(uint32_t fmt) {
    if (fmt == GBM_BO_FORMAT_XRGB8888) return FOURCC('X', 'R', '2', '4');
    if (fmt == GBM_BO_FORMAT_ARGB8888) return FOURCC('A', 'R', '2', '4');
    return fmt;
}

uint32_t gbm_bo_get_bpp(struct gbm_bo *bo) {
    if (!bo) return 0;
    uint32_t (*fn_fmt)(struct gbm_bo *) = dlsym(hisi(), "gbm_bo_get_format");
    if (!fn_fmt) return 0;
    switch (normalize_gbm_format(fn_fmt(bo))) {
        case FOURCC('C', '8', ' ', ' '):
        case FOURCC('R', '8', ' ', ' '):
            return 8;
        case FOURCC('R', 'G', '1', '6'):
        case FOURCC('B', 'G', '1', '6'):
        case FOURCC('X', 'R', '1', '5'):
        case FOURCC('A', 'R', '1', '5'):
        case FOURCC('X', 'R', '1', '2'):
        case FOURCC('A', 'R', '1', '2'):
        case FOURCC('G', 'R', '8', '8'):
        case FOURCC('R', 'G', '8', '8'):
        case FOURCC('R', '1', '6', ' '):
            return 16;
        case FOURCC('R', 'G', '2', '4'):
        case FOURCC('B', 'G', '2', '4'):
            return 24;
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
        case FOURCC('G', 'R', '3', '2'):
        case FOURCC('R', 'G', '3', '2'):
            return 32;
        case FOURCC('X', 'B', '4', 'H'):
        case FOURCC('A', 'B', '4', 'H'):
        case FOURCC('X', 'R', '4', 'H'):
        case FOURCC('A', 'R', '4', 'H'):
        case FOURCC('X', 'B', '4', '8'):
        case FOURCC('A', 'B', '4', '8'):
            return 64;
        default:
            return 0;
    }
}

int gbm_device_get_format_modifier_plane_count(struct gbm_device *gbm,
                                               uint32_t format,
                                               uint64_t modifier) {
    if (!gbm) return -1;
    uint32_t fmt = normalize_gbm_format(format);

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

struct gbm_surface *gbm_surface_create_with_modifiers2(struct gbm_device *gbm,
                                                       uint32_t width,
                                                       uint32_t height,
                                                       uint32_t format,
                                                       const uint64_t *modifiers,
                                                       const unsigned int count,
                                                       uint32_t flags) {
    struct gbm_surface *(*fn_plain)(struct gbm_device *, uint32_t, uint32_t, uint32_t, uint32_t) =
        dlsym(hisi(), "gbm_surface_create");
    if (!modifiers || count == 0 || (count == 1 && modifiers[0] == DRM_FORMAT_MOD_INVALID)) {
        if (!fn_plain) return NULL;
        struct gbm_surface *s = fn_plain(gbm, width, height, format, flags);
        if (!s && (flags & GBM_BO_USE_LINEAR)) {
            s = fn_plain(gbm, width, height, format, flags & ~GBM_BO_USE_LINEAR);
        }
        return s;
    }
    struct gbm_surface *(*fn_mod)(struct gbm_device *, uint32_t, uint32_t, uint32_t, const uint64_t *, const unsigned int) =
        dlsym(hisi(), "gbm_surface_create_with_modifiers");
    struct gbm_surface *s = fn_mod ? fn_mod(gbm, width, height, format, modifiers, count) : NULL;
    if (!s && fn_plain) {
        s = fn_plain(gbm, width, height, format, flags);
        if (!s && (flags & GBM_BO_USE_LINEAR)) {
            s = fn_plain(gbm, width, height, format, flags & ~GBM_BO_USE_LINEAR);
        }
    }
    return s;
}

char *gbm_format_get_name(uint32_t gbm_format, struct gbm_format_name_desc *desc) {
    if (!desc) return NULL;
    gbm_format = normalize_gbm_format(gbm_format);
    desc->name[0] = (char)(gbm_format & 0xff);
    desc->name[1] = (char)((gbm_format >> 8) & 0xff);
    desc->name[2] = (char)((gbm_format >> 16) & 0xff);
    desc->name[3] = (char)((gbm_format >> 24) & 0xff);
    desc->name[4] = '\0';
    return desc->name;
}
