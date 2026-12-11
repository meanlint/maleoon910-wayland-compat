/*
 * MIT License — maleoon910-wayland-compat
 *
 * Core entrypoints for libmaleoon_wl_bridge.so:
 *  - pthread_once()-cached libwayland-client & libdrm symbol tables (zero hot-path dlsym)
 *  - DRM render-node redirect (drmOpen / drmGetMagic) for libGFX_hisi
 *  - Teardown guard against libGFX_hisi post-disconnect UAF
 *  - Deferred-destroy wl_proxy_ref / unref / get_refcount (backward-shift hash table)
 *  - Unified guarded Wayland proxy lifecycle & marshal interposition
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "maleoon_drm.h"
#include "maleoon_ref_table.h"
#include "wl_bridge_internal.h"

/* ==================== Cached real symbol tables ==================== */
static struct wl_real_api g_wl_api;
static pthread_once_t g_wl_api_once = PTHREAD_ONCE_INIT;

static void *resolve_wl_sym(void *wl_lib, const char *name) {
    void *sym = dlsym(RTLD_NEXT, name);
    if (sym) return sym;
    return wl_lib ? dlsym(wl_lib, name) : NULL;
}

static void init_wl_api_once(void) {
    void *wl_lib = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_NOLOAD);
    if (!wl_lib) wl_lib = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);

#define LOAD_WL(field, sym) *(void **)(&g_wl_api.field) = resolve_wl_sym(wl_lib, #sym)
    LOAD_WL(proxy_get_id, wl_proxy_get_id);
    LOAD_WL(proxy_get_display, wl_proxy_get_display);
    LOAD_WL(proxy_get_class, wl_proxy_get_class);
    LOAD_WL(proxy_get_interface, wl_proxy_get_interface);
    LOAD_WL(proxy_get_queue, wl_proxy_get_queue);
    LOAD_WL(proxy_get_version, wl_proxy_get_version);
    LOAD_WL(proxy_set_queue, wl_proxy_set_queue);
    LOAD_WL(proxy_set_user_data, wl_proxy_set_user_data);
    LOAD_WL(proxy_set_tag, wl_proxy_set_tag);
    LOAD_WL(proxy_add_listener, wl_proxy_add_listener);
    LOAD_WL(proxy_destroy, wl_proxy_destroy);
    LOAD_WL(proxy_marshal, wl_proxy_marshal);
    LOAD_WL(proxy_marshal_constructor, wl_proxy_marshal_constructor);
    LOAD_WL(proxy_marshal_constructor_versioned, wl_proxy_marshal_constructor_versioned);
    LOAD_WL(proxy_marshal_array, wl_proxy_marshal_array);
    LOAD_WL(proxy_marshal_array_flags, wl_proxy_marshal_array_flags);
    LOAD_WL(proxy_marshal_array_constructor, wl_proxy_marshal_array_constructor);
    LOAD_WL(proxy_marshal_array_constructor_versioned, wl_proxy_marshal_array_constructor_versioned);
    LOAD_WL(display_connect, wl_display_connect);
    LOAD_WL(display_connect_to_fd, wl_display_connect_to_fd);
    LOAD_WL(display_disconnect, wl_display_disconnect);
    LOAD_WL(display_dispatch, wl_display_dispatch);
    LOAD_WL(display_dispatch_pending, wl_display_dispatch_pending);
    LOAD_WL(display_dispatch_timeout, wl_display_dispatch_timeout);
    LOAD_WL(display_dispatch_queue, wl_display_dispatch_queue);
    LOAD_WL(display_dispatch_queue_pending, wl_display_dispatch_queue_pending);
    LOAD_WL(display_dispatch_queue_timeout, wl_display_dispatch_queue_timeout);
#undef LOAD_WL

    const struct wl_interface *bi = (const struct wl_interface *)dlsym(RTLD_DEFAULT, "wl_buffer_interface");
    if (!bi) bi = (const struct wl_interface *)resolve_wl_sym(wl_lib, "wl_buffer_interface");
    g_wl_api.wl_buffer_interface = bi;
}

const struct wl_real_api *wl_bridge_api(void) {
    pthread_once(&g_wl_api_once, init_wl_api_once);
    return &g_wl_api;
}

struct drm_real_api {
    int (*drmOpen)(const char *, const char *);
    int (*drmGetMagic)(int, uint32_t *);
};

static struct drm_real_api g_drm_api;
static pthread_once_t g_drm_api_once = PTHREAD_ONCE_INIT;

static void init_drm_api_once(void) {
    void *dh = dlopen("libdrm.so.2", RTLD_LAZY | RTLD_NOLOAD);
    if (!dh) dh = dlopen("libdrm.so.2", RTLD_LAZY | RTLD_LOCAL);

    void *sym_open = dlsym(RTLD_NEXT, "drmOpen");
    if (!sym_open && dh) sym_open = dlsym(dh, "drmOpen");
    *(void **)(&g_drm_api.drmOpen) = sym_open;

    void *sym_magic = dlsym(RTLD_NEXT, "drmGetMagic");
    if (!sym_magic && dh) sym_magic = dlsym(dh, "drmGetMagic");
    *(void **)(&g_drm_api.drmGetMagic) = sym_magic;
}

static const struct drm_real_api *drm_bridge_api(void) {
    pthread_once(&g_drm_api_once, init_drm_api_once);
    return &g_drm_api;
}

/* ==================== Part 0: Render-node redirect for DRM auth ==================== */
__attribute__((visibility("default")))
int drmOpen(const char *name, const char *busid) {
    if (maleoon_has_hvgr() &&
        (!name || strcmp(name, "hisi-dpu-drm") == 0 || strcmp(name, "dpu_drm") == 0) &&
        busid && strcmp(busid, "dpu_drm") == 0) {
        const char *rnode = maleoon_hisi_render_node();
        int fd = open(rnode, O_RDWR | O_CLOEXEC);
        if (maleoon_debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] drmOpen(NULL, \"dpu_drm\") -> %s fd=%d\n", rnode, fd);
        }
        if (fd >= 0) return fd;
    }
    const struct drm_real_api *dapi = drm_bridge_api();
    return dapi->drmOpen ? dapi->drmOpen(name, busid) : -1;
}

__attribute__((visibility("default")))
int drmGetMagic(int fd, uint32_t *magic) {
    const struct drm_real_api *dapi = drm_bridge_api();
    int r = dapi->drmGetMagic ? dapi->drmGetMagic(fd, magic) : -1;
    if (r != 0 && magic && maleoon_has_hvgr() && maleoon_is_hisi_drm_fd(fd, NULL, 0)) {
        *magic = 1;
        if (maleoon_debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] drmGetMagic(fd=%d) faked -> 0 (render node)\n", fd);
        }
        return 0;
    }
    return r;
}

/* ==================== Part 0b: Flatpak --device=dri /dev/hvgr* fallback ====================
 * Standard Flatpak --device=dri bind-mounts /dev/dri (but not /dev/hvgr0).
 * Our udev rule hardlinks /dev/hvgr* into /dev/dri/hvgr* on devtmpfs, so
 * Flatpak apps can drop --device=all completely while libhvgr / libGFX_hisi
 * transparently fall back to /dev/dri/hvgr* when /dev/hvgr* returns ENOENT.
 */
static inline const char *hvgr_dri_fallback_path(const char *path, char *buf, size_t bufsz) {
    if (!path || path[0] != '/' || strncmp(path, "/dev/hvgr", 9) != 0) return NULL;
    const char *base = path + 5; /* "hvgr..." */
    if (strchr(base, '/') != NULL) return NULL;
    int n = snprintf(buf, bufsz, "/dev/dri/%s", base);
    return (n > 0 && (size_t)n < bufsz) ? buf : NULL;
}

static inline int call_real_openat(int dirfd, const char *path, int flags, mode_t mode) {
    static int (*real_fn)(int, const char *, int, ...) = NULL;
    int (*fn)(int, const char *, int, ...) = __atomic_load_n(&real_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (int (*)(int, const char *, int, ...))dlsym(RTLD_NEXT, "openat");
        if (fn) __atomic_store_n(&real_fn, fn, __ATOMIC_RELEASE);
    }
    if (fn) return fn(dirfd, path, flags, mode);
    return (int)syscall(SYS_openat, dirfd, path, flags, mode);
}

static inline int call_real_faccessat(int dirfd, const char *path, int mode, int flags) {
    static int (*real_fn)(int, const char *, int, int) = NULL;
    int (*fn)(int, const char *, int, int) = __atomic_load_n(&real_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (int (*)(int, const char *, int, int))dlsym(RTLD_NEXT, "faccessat");
        if (fn) __atomic_store_n(&real_fn, fn, __ATOMIC_RELEASE);
    }
    if (fn) return fn(dirfd, path, mode, flags);
    return (int)syscall(SYS_faccessat, dirfd, path, mode, flags);
}

static int hvgr_openat_impl(int dirfd, const char *path, int flags, mode_t mode) {
    int fd = call_real_openat(dirfd, path, flags, mode);
    if (fd < 0 && errno == ENOENT) {
        char alt[64];
        const char *fb = hvgr_dri_fallback_path(path, alt, sizeof(alt));
        if (fb) {
            int alt_fd = call_real_openat(dirfd, fb, flags, mode);
            if (alt_fd >= 0) {
                if (maleoon_debug_enabled()) {
                    fprintf(stderr, "[MALEOON-BRIDGE] open(%s) ENOENT -> %s fd=%d\n", path, fb, alt_fd);
                }
                return alt_fd;
            }
            errno = ENOENT;
        }
    }
    return fd;
}

static inline int open_flags_need_mode(int flags) {
#ifdef O_TMPFILE
    return (flags & O_CREAT) != 0 || (flags & O_TMPFILE) == O_TMPFILE;
#else
    return (flags & O_CREAT) != 0;
#endif
}

__attribute__((visibility("default")))
int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (open_flags_need_mode(flags)) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    return hvgr_openat_impl(AT_FDCWD, path, flags, mode);
}

__attribute__((visibility("default")))
int open64(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (open_flags_need_mode(flags)) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    return hvgr_openat_impl(AT_FDCWD, path, flags, mode);
}

__attribute__((visibility("default")))
int openat(int dirfd, const char *path, int flags, ...) {
    mode_t mode = 0;
    if (open_flags_need_mode(flags)) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    return hvgr_openat_impl(dirfd, path, flags, mode);
}

__attribute__((visibility("default")))
int openat64(int dirfd, const char *path, int flags, ...) {
    mode_t mode = 0;
    if (open_flags_need_mode(flags)) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    return hvgr_openat_impl(dirfd, path, flags, mode);
}

__attribute__((visibility("default")))
int access(const char *path, int mode) {
    int r = call_real_faccessat(AT_FDCWD, path, mode, 0);
    if (r < 0 && errno == ENOENT) {
        char alt[64];
        const char *fb = hvgr_dri_fallback_path(path, alt, sizeof(alt));
        if (fb) {
            if (call_real_faccessat(AT_FDCWD, fb, mode, 0) == 0) return 0;
            errno = ENOENT;
        }
    }
    return r;
}

__attribute__((visibility("default")))
int faccessat(int dirfd, const char *path, int mode, int flags) {
    int r = call_real_faccessat(dirfd, path, mode, flags);
    if (r < 0 && errno == ENOENT) {
        char alt[64];
        const char *fb = hvgr_dri_fallback_path(path, alt, sizeof(alt));
        if (fb) {
            if (call_real_faccessat(dirfd, fb, mode, flags) == 0) return 0;
            errno = ENOENT;
        }
    }
    return r;
}

__attribute__((visibility("default")))
char *realpath(const char *path, char *resolved_path) {
    static char *(*real_fn)(const char *, char *) = NULL;
    char *(*fn)(const char *, char *) = __atomic_load_n(&real_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (char *(*)(const char *, char *))dlsym(RTLD_NEXT, "realpath");
        if (fn) __atomic_store_n(&real_fn, fn, __ATOMIC_RELEASE);
    }
    if (!fn) {
        errno = ENOSYS;
        return NULL;
    }
    char *r = fn(path, resolved_path);
    if (!r && errno == ENOENT) {
        char alt[64];
        const char *fb = hvgr_dri_fallback_path(path, alt, sizeof(alt));
        if (fb) {
            r = fn(fb, resolved_path);
            if (r) {
                if (maleoon_debug_enabled()) {
                    fprintf(stderr, "[MALEOON-BRIDGE] realpath(%s) ENOENT -> %s\n", path, r);
                }
                return r;
            }
            errno = ENOENT;
        }
    }
    return r;
}

/* ==================== Part 1: Teardown guard against post-disconnect UAF ==================== */
static int g_process_exiting = 0;
static int g_active_wl_displays = 0;
static int g_disconnected_any_display = 0;
static pthread_mutex_t g_dpy_lock = PTHREAD_MUTEX_INITIALIZER;

__attribute__((visibility("default")))
void maleoon_bridge_mark_exiting(void) {
    __atomic_store_n(&g_process_exiting, 1, __ATOMIC_RELEASE);
}

__attribute__((visibility("default")))
struct wl_display *wl_display_connect(const char *name) {
    const struct wl_real_api *api = wl_bridge_api();
    struct wl_display *d = api->display_connect ? api->display_connect(name) : NULL;
    if (d) {
        pthread_mutex_lock(&g_dpy_lock);
        g_active_wl_displays++;
        pthread_mutex_unlock(&g_dpy_lock);
    }
    return d;
}

__attribute__((visibility("default")))
struct wl_display *wl_display_connect_to_fd(int fd) {
    const struct wl_real_api *api = wl_bridge_api();
    struct wl_display *d = api->display_connect_to_fd ? api->display_connect_to_fd(fd) : NULL;
    if (d) {
        pthread_mutex_lock(&g_dpy_lock);
        g_active_wl_displays++;
        pthread_mutex_unlock(&g_dpy_lock);
    }
    return d;
}

__attribute__((visibility("default")))
void wl_display_disconnect(struct wl_display *display) {
    if (display) wl_bridge_xdg_purge_display(display);
    const struct wl_real_api *api = wl_bridge_api();
    if (api->display_disconnect && display) api->display_disconnect(display);
    pthread_mutex_lock(&g_dpy_lock);
    g_disconnected_any_display = 1;
    if (g_active_wl_displays > 0) g_active_wl_displays--;
    pthread_mutex_unlock(&g_dpy_lock);
}

int wl_bridge_no_live_displays(void) {
    if (__atomic_load_n(&g_process_exiting, __ATOMIC_ACQUIRE)) return 1;
    pthread_mutex_lock(&g_dpy_lock);
    int dead = (g_disconnected_any_display && g_active_wl_displays <= 0);
    pthread_mutex_unlock(&g_dpy_lock);
    return dead;
}

/* ==================== Part 2: Deferred-destroy wl_proxy_ref / unref ==================== */
#define BRIDGE_REF_TABLE_SIZE 8192U
static struct maleoon_ref_entry g_ref_entries[BRIDGE_REF_TABLE_SIZE];
static struct maleoon_ref_table g_ref_table =
    MALEOON_REF_TABLE_INIT(g_ref_entries, BRIDGE_REF_TABLE_SIZE);

__attribute__((visibility("default")))
void wl_proxy_ref(void *proxy) {
    maleoon_ref_add(&g_ref_table, proxy);
}

__attribute__((visibility("default")))
void wl_proxy_unref(void *proxy) {
    if (maleoon_ref_sub(&g_ref_table, proxy) && !wl_bridge_no_live_displays()) {
        const struct wl_real_api *api = wl_bridge_api();
        if (api->proxy_destroy) api->proxy_destroy((struct wl_proxy *)proxy);
    }
}

__attribute__((visibility("default")))
int wl_proxy_get_refcount(void *proxy) {
    return maleoon_ref_get(&g_ref_table, proxy);
}

static int proxy_defer_destroy_if_referenced(void *proxy) {
    if (!maleoon_ref_defer_destroy(&g_ref_table, proxy)) return 0;
    /* Clear user_data and tag immediately so in-flight compositor events
     * (e.g. wl_pointer.leave referencing this wl_surface) never dereference
     * a freed QWaylandWindow / GTK surface pointer while we wait for
     * libGFX_hisi's background thread to call wl_proxy_unref(). */
    const struct wl_real_api *api = wl_bridge_api();
    if (api->proxy_set_user_data) api->proxy_set_user_data((struct wl_proxy *)proxy, NULL);
    if (api->proxy_set_tag) api->proxy_set_tag((struct wl_proxy *)proxy, NULL);
    return 1;
}

static inline int is_proxy_destroyed(void *proxy) {
    return maleoon_ref_is_destroyed(&g_ref_table, proxy);
}

/* ==================== Part 3: Proxy lifecycle hooks ==================== */
__attribute__((visibility("default")))
int wl_proxy_add_listener(struct wl_proxy *proxy, void (**implementation)(void), void *data) {
    if (!proxy) return -1;
    const struct wl_real_api *api = wl_bridge_api();
    if (!maleoon_has_hvgr()) {
        return api->proxy_add_listener ? api->proxy_add_listener(proxy, implementation, data) : -1;
    }
    if (wl_bridge_is_fake_proxy(proxy)) {
        return wl_bridge_fake_add_listener(proxy, implementation, data);
    }
    if (!api->proxy_add_listener) return -1;

    const char *cls = wl_bridge_proxy_class(proxy);
    if (cls && implementation) {
        if (strcmp(cls, "wl_buffer") == 0) {
            wl_bridge_buf_track_listener(proxy, implementation, data);
        } else if (strcmp(cls, "wl_registry") == 0) {
            return wl_bridge_wrap_registry_listener(proxy, implementation, data);
        }
    }
    return api->proxy_add_listener(proxy, implementation, data);
}

__attribute__((visibility("default")))
void wl_proxy_set_queue(struct wl_proxy *proxy, struct wl_event_queue *queue) {
    if (!proxy) return;
    const struct wl_real_api *api = wl_bridge_api();
    if (!maleoon_has_hvgr()) {
        if (api->proxy_set_queue) api->proxy_set_queue(proxy, queue);
        return;
    }
    if (wl_bridge_is_fake_proxy(proxy)) {
        wl_bridge_fake_set_queue(proxy, queue);
        return;
    }
    wl_bridge_buf_track_set_queue(proxy, queue);
    if (api->proxy_set_queue) api->proxy_set_queue(proxy, queue);
}

__attribute__((visibility("default")))
void wl_proxy_destroy(struct wl_proxy *proxy) {
    if (!proxy) return;
    const struct wl_real_api *api = wl_bridge_api();
    if (!maleoon_has_hvgr()) {
        if (api->proxy_destroy) api->proxy_destroy(proxy);
        return;
    }
    if (wl_bridge_is_fake_proxy(proxy)) {
        wl_bridge_fake_destroy(proxy);
        return;
    }
    const char *cls = wl_bridge_proxy_class(proxy);
    wl_bridge_xdg_on_proxy_destroy(proxy, cls);
    wl_bridge_remove_reg_wrap(proxy);

    if (proxy_defer_destroy_if_referenced(proxy)) return;
    if (wl_bridge_no_live_displays()) return;

    if (api->proxy_destroy) api->proxy_destroy(proxy);
}

/* ==================== Part 4: Unified guarded Wayland marshal core ==================== */
static __thread int g_in_bridge_marshal = 0;

struct wl_proxy *wl_bridge_invoke_real_marshal(enum marshal_kind kind,
                                               struct wl_proxy *proxy, uint32_t opcode,
                                               const struct wl_interface *interface,
                                               uint32_t version, uint32_t flags,
                                               union wl_argument *args) {
    /* Modern libwayland-client implements wl_proxy_marshal_array* as PLT wrappers
     * around wl_proxy_marshal_array_flags(). Calling real wl_proxy_marshal_array_flags
     * directly plus incrementing g_in_bridge_marshal prevents any PLT re-entry
     * back into our interposed hooks while holding xdg_lock. */
    g_in_bridge_marshal++;
    struct wl_proxy *ret = NULL;
    const struct wl_real_api *api = wl_bridge_api();

    if (api->proxy_marshal_array_flags) {
        uint32_t ver = (kind == MARSHAL_ARRAY_FLAGS || kind == MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED)
                           ? version
                           : wl_bridge_proxy_version(proxy);
        uint32_t fl = (kind == MARSHAL_ARRAY_FLAGS) ? flags : 0U;
        const struct wl_interface *iface = (kind == MARSHAL_ARRAY_NOFLAGS) ? NULL : interface;
        ret = api->proxy_marshal_array_flags(proxy, opcode, iface, ver, fl, args);
        g_in_bridge_marshal--;
        return ret;
    }

    switch (kind) {
        case MARSHAL_ARRAY_NOFLAGS:
            if (api->proxy_marshal_array) api->proxy_marshal_array(proxy, opcode, args);
            break;
        case MARSHAL_ARRAY_FLAGS:
            break;
        case MARSHAL_ARRAY_CONSTRUCTOR:
            if (api->proxy_marshal_array_constructor) {
                ret = api->proxy_marshal_array_constructor(proxy, opcode, args, interface);
            }
            break;
        case MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED:
            if (api->proxy_marshal_array_constructor_versioned) {
                ret = api->proxy_marshal_array_constructor_versioned(proxy, opcode, args, interface, version);
            }
            break;
    }
    g_in_bridge_marshal--;
    return ret;
}

static void unpack_wl_args(struct wl_proxy *proxy, uint32_t opcode, va_list ap, union wl_argument *args) {
    if (!proxy) return;
    const struct wl_interface *piface = wl_bridge_proxy_interface(proxy);
    int idx = 0;
    if (piface && piface->methods && opcode < (uint32_t)piface->method_count) {
        const char *sig = piface->methods[opcode].signature;
        if (!sig) return;
        for (const char *p = sig; *p && idx < 20; p++) {
            if (*p >= '0' && *p <= '9') continue;
            if (*p == '?') continue;
            switch (*p) {
                case 'i': case 'f': case 'h': args[idx++].i = va_arg(ap, int32_t); break;
                case 'u': case 'n': args[idx++].u = va_arg(ap, uint32_t); break;
                case 's': args[idx++].s = va_arg(ap, const char *); break;
                case 'o': case 'a': args[idx++].o = va_arg(ap, void *); break;
            }
        }
    }
}

static struct wl_proxy *bridge_marshal_core_checked(enum marshal_kind kind,
                                                    struct wl_proxy *proxy, uint32_t opcode,
                                                    const struct wl_interface *interface,
                                                    uint32_t version, uint32_t flags,
                                                    union wl_argument *args) {
    if (g_in_bridge_marshal > 0 || !maleoon_has_hvgr()) {
        return wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
    }

    if (wl_bridge_is_fake_proxy(proxy)) {
        if (opcode == 0 && args && (kind == MARSHAL_ARRAY_CONSTRUCTOR ||
                                    kind == MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED ||
                                    kind == MARSHAL_ARRAY_FLAGS)) {
            return wl_bridge_translate_create_buffer(proxy,
                                                     args[1].i, args[2].i, args[3].u, args[4].u,
                                                     args[5].u, args[6].u, args[7].h);
        }
        if (maleoon_debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] Swallowed maleoon_buffer_sharing opcode=%u\n", opcode);
        }
        return NULL;
    }

    const char *cls = wl_bridge_proxy_class(proxy);

    /* Handle wl_registry.bind for synthetic maleoon_buffer_sharing global */
    if (cls && strcmp(cls, "wl_registry") == 0 && opcode == 0 &&
        wl_bridge_is_maleoon_bind(interface, args)) {
        return wl_bridge_create_fake_maleoon_proxy(proxy);
    }

    int orig_destroy = (kind == MARSHAL_ARRAY_FLAGS && (flags & WL_MARSHAL_FLAG_DESTROY));
    if (orig_destroy) {
        wl_bridge_remove_reg_wrap(proxy);
        if (proxy_defer_destroy_if_referenced(proxy)) {
            flags &= ~WL_MARSHAL_FLAG_DESTROY;
        }
    }

    struct wl_proxy *ret = NULL;
    if (wl_bridge_xdg_handle_marshal(kind, proxy, opcode, interface, version, flags, args,
                                     cls, orig_destroy, &ret)) {
        return ret;
    }

    return wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
}

static inline struct wl_proxy *bridge_marshal_core(enum marshal_kind kind,
                                                   struct wl_proxy *proxy, uint32_t opcode,
                                                   const struct wl_interface *interface,
                                                   uint32_t version, uint32_t flags,
                                                   union wl_argument *args) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    return bridge_marshal_core_checked(kind, proxy, opcode, interface, version, flags, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_array_flags(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface,
                                              uint32_t version, uint32_t flags,
                                              union wl_argument *args) {
    return bridge_marshal_core(MARSHAL_ARRAY_FLAGS, proxy, opcode, interface, version, flags, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_flags(struct wl_proxy *proxy, uint32_t opcode,
                                        const struct wl_interface *interface,
                                        uint32_t version, uint32_t flags, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    va_list ap;
    va_start(ap, flags);
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    return bridge_marshal_core_checked(MARSHAL_ARRAY_FLAGS, proxy, opcode, interface, version, flags, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_array_constructor_versioned(struct wl_proxy *proxy, uint32_t opcode,
                                                              union wl_argument *args,
                                                              const struct wl_interface *interface,
                                                              uint32_t version) {
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_constructor_versioned(struct wl_proxy *proxy, uint32_t opcode,
                                                        const struct wl_interface *interface,
                                                        uint32_t version, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    va_list ap;
    va_start(ap, version);
    if (opcode == 0 && interface && interface->name && strcmp(interface->name, "maleoon_buffer_sharing") == 0) {
        va_end(ap);
        return wl_bridge_create_fake_maleoon_proxy(proxy);
    }
    const char *cls = wl_bridge_proxy_class(proxy);
    if (cls && strcmp(cls, "wl_registry") == 0 && opcode == 0) {
        union wl_argument args[4];
        args[0].u = va_arg(ap, uint32_t);
        args[1].s = va_arg(ap, const char *);
        args[2].u = va_arg(ap, uint32_t);
        args[3].o = va_arg(ap, void *);
        va_end(ap);
        return bridge_marshal_core_checked(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
    }
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    return bridge_marshal_core_checked(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_array_constructor(struct wl_proxy *proxy, uint32_t opcode,
                                                    union wl_argument *args,
                                                    const struct wl_interface *interface) {
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR, proxy, opcode, interface, 0, 0, args);
}

__attribute__((visibility("default")))
struct wl_proxy *wl_proxy_marshal_constructor(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    va_list ap;
    va_start(ap, interface);
    if (wl_bridge_is_fake_proxy(proxy) && opcode == 0) {
        (void)va_arg(ap, void *);
        int32_t w = va_arg(ap, int32_t);
        int32_t h = va_arg(ap, int32_t);
        uint32_t stride = va_arg(ap, uint32_t);
        uint32_t format = va_arg(ap, uint32_t);
        uint32_t mod_hi = va_arg(ap, uint32_t);
        uint32_t mod_lo = va_arg(ap, uint32_t);
        int32_t fd = va_arg(ap, int32_t);
        va_end(ap);
        return wl_bridge_translate_create_buffer(proxy, w, h, stride, format, mod_hi, mod_lo, fd);
    }
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    return bridge_marshal_core_checked(MARSHAL_ARRAY_CONSTRUCTOR, proxy, opcode, interface, 0, 0, args);
}

__attribute__((visibility("default")))
void wl_proxy_marshal_array(struct wl_proxy *proxy, uint32_t opcode, union wl_argument *args) {
    (void)bridge_marshal_core(MARSHAL_ARRAY_NOFLAGS, proxy, opcode, NULL, 0, 0, args);
}

__attribute__((visibility("default")))
void wl_proxy_marshal(struct wl_proxy *proxy, uint32_t opcode, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return;
    if (wl_bridge_is_fake_proxy(proxy)) {
        if (maleoon_debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] Swallowed maleoon_buffer_sharing opcode=%u (auth)\n", opcode);
        }
        return;
    }
    va_list ap;
    va_start(ap, opcode);
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    (void)bridge_marshal_core_checked(MARSHAL_ARRAY_NOFLAGS, proxy, opcode, NULL, 0, 0, args);
}
