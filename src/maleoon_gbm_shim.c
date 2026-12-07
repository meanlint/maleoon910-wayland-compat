#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <fcntl.h>

#define DRM_FORMAT_MOD_INVALID 0x00ffffffffffffffULL
#define GBM_BO_FORMAT_XRGB8888 0
#define GBM_BO_FORMAT_ARGB8888 1
#define GBM_BO_USE_LINEAR      (1U << 4)
#define DRM_CLOEXEC            O_CLOEXEC
#define DRM_RDWR               O_RDWR

struct gbm_device;
struct gbm_bo;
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

char *gbm_format_get_name(uint32_t gbm_format, struct gbm_format_name_desc *desc) {
    if (!desc) return NULL;
    if (gbm_format == GBM_BO_FORMAT_XRGB8888) gbm_format = 0x34325258;
    else if (gbm_format == GBM_BO_FORMAT_ARGB8888) gbm_format = 0x34325241;
    desc->name[0] = (char)(gbm_format & 0xff);
    desc->name[1] = (char)((gbm_format >> 8) & 0xff);
    desc->name[2] = (char)((gbm_format >> 16) & 0xff);
    desc->name[3] = (char)((gbm_format >> 24) & 0xff);
    desc->name[4] = '\0';
    return desc->name;
}
