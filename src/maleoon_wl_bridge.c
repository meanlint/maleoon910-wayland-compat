#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct wl_proxy;
struct wl_display;
struct wl_registry;
struct wl_buffer;
struct wl_event_queue;

struct wl_message {
    const char *name;
    const char *signature;
    const struct wl_interface **types;
};

struct wl_interface {
    const char *name;
    int version;
    int method_count;
    const struct wl_message *methods;
    int event_count;
    const struct wl_message *events;
};

union wl_argument {
    int32_t i;
    uint32_t u;
    int32_t f;
    const char *s;
    void *o;
    uint32_t n;
    void *a;
    int32_t h;
};

#define WL_MARSHAL_FLAG_DESTROY (1U << 0)

static const struct wl_interface *dmabuf_types_null[] = {
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const struct wl_interface zwp_linux_buffer_params_v1_interface;
static const struct wl_interface *dmabuf_create_params_types[] = {
    &zwp_linux_buffer_params_v1_interface
};
static const struct wl_interface *params_create_immed_types[] = {
    NULL, NULL, NULL, NULL, NULL,
};
static const struct wl_interface *params_created_types[] = {
    NULL
};

static const struct wl_message zwp_linux_buffer_params_v1_requests[] = {
    { "destroy", "", dmabuf_types_null },
    { "add", "huuuuu", dmabuf_types_null },
    { "create", "iiuu", dmabuf_types_null },
    { "create_immed", "2niiuu", params_create_immed_types },
};
static const struct wl_message zwp_linux_buffer_params_v1_events[] = {
    { "created", "n", params_created_types },
    { "failed", "", dmabuf_types_null },
};
static const struct wl_interface zwp_linux_buffer_params_v1_interface = {
    "zwp_linux_buffer_params_v1", 3,
    4, zwp_linux_buffer_params_v1_requests,
    2, zwp_linux_buffer_params_v1_events,
};

static const struct wl_message zwp_linux_dmabuf_v1_requests[] = {
    { "destroy", "", dmabuf_types_null },
    { "create_params", "n", dmabuf_create_params_types },
};
static const struct wl_message zwp_linux_dmabuf_v1_events[] = {
    { "format", "u", dmabuf_types_null },
    { "modifier", "3uuu", dmabuf_types_null },
};
static const struct wl_interface zwp_linux_dmabuf_v1_interface = {
    "zwp_linux_dmabuf_v1", 3,
    2, zwp_linux_dmabuf_v1_requests,
    2, zwp_linux_dmabuf_v1_events,
};

/* ==================== Safe symbol lookup (works even when plugins use RTLD_LOCAL) ==================== */
static void *get_wl_lib(void) {
    static void *h = NULL;
    if (!h) {
        h = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_NOLOAD);
        if (!h) h = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);
    }
    return h;
}

static void *wl_real(const char *name) {
    void *sym = dlsym(RTLD_NEXT, name);
    if (sym) return sym;
    void *h = get_wl_lib();
    return h ? dlsym(h, name) : NULL;
}

static void *drm_real(const char *name) {
    void *sym = dlsym(RTLD_NEXT, name);
    if (sym) return sym;
    static void *dh = NULL;
    if (!dh) {
        dh = dlopen("libdrm.so.2", RTLD_LAZY | RTLD_NOLOAD);
        if (!dh) dh = dlopen("libdrm.so.2", RTLD_LAZY | RTLD_LOCAL);
    }
    return dh ? dlsym(dh, name) : NULL;
}

static const struct wl_interface *get_wl_buffer_iface(void) {
    static const struct wl_interface *bi = NULL;
    if (!bi) {
        bi = (const struct wl_interface *)dlsym(RTLD_DEFAULT, "wl_buffer_interface");
        if (!bi) bi = (const struct wl_interface *)wl_real("wl_buffer_interface");
        if (bi) {
            params_create_immed_types[0] = bi;
            params_created_types[0] = bi;
        }
    }
    return bi;
}

static int debug_enabled(void) {
    static int dbg = -1;
    if (dbg < 0) dbg = (getenv("MALEOON_WL_DEBUG") != NULL) ? 1 : 0;
    return dbg;
}

/* ==================== Part 0: Render-node redirect for DRM auth ==================== */
int drmOpen(const char *name, const char *busid) {
    if ((!name || strcmp(name, "hisi-dpu-drm") == 0 || strcmp(name, "dpu_drm") == 0) &&
        busid && strcmp(busid, "dpu_drm") == 0) {
        int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] drmOpen(NULL, \"dpu_drm\") -> /dev/dri/renderD128 fd=%d\n", fd);
        }
        if (fd >= 0) return fd;
    }
    int (*real_drmOpen)(const char *, const char *) = drm_real("drmOpen");
    return real_drmOpen ? real_drmOpen(name, busid) : -1;
}

int drmGetMagic(int fd, uint32_t *magic) {
    int (*real_fn)(int, uint32_t *) = drm_real("drmGetMagic");
    int r = real_fn ? real_fn(fd, magic) : -1;
    if (r != 0 && magic) {
        *magic = 1;
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] drmGetMagic(fd=%d) faked -> 0 (render node)\n", fd);
        }
        return 0;
    }
    return r;
}

/* ==================== Part 0.5: Teardown guard against libGFX_hisi post-disconnect UAF ==================== */
static volatile int g_process_exiting = 0;
static int g_active_wl_displays = 0;
static int g_disconnected_any_display = 0;
static pthread_mutex_t g_dpy_lock = PTHREAD_MUTEX_INITIALIZER;

__attribute__((visibility("default")))
void maleoon_bridge_mark_exiting(void) {
    g_process_exiting = 1;
}

struct wl_display *wl_display_connect(const char *name) {
    struct wl_display *(*real_fn)(const char *) = wl_real("wl_display_connect");
    struct wl_display *d = real_fn ? real_fn(name) : NULL;
    if (d) {
        pthread_mutex_lock(&g_dpy_lock);
        g_active_wl_displays++;
        pthread_mutex_unlock(&g_dpy_lock);
    }
    return d;
}

struct wl_display *wl_display_connect_to_fd(int fd) {
    struct wl_display *(*real_fn)(int) = wl_real("wl_display_connect_to_fd");
    struct wl_display *d = real_fn ? real_fn(fd) : NULL;
    if (d) {
        pthread_mutex_lock(&g_dpy_lock);
        g_active_wl_displays++;
        pthread_mutex_unlock(&g_dpy_lock);
    }
    return d;
}

void wl_display_disconnect(struct wl_display *display) {
    void (*real_fn)(struct wl_display *) = wl_real("wl_display_disconnect");
    if (real_fn && display) real_fn(display);
    pthread_mutex_lock(&g_dpy_lock);
    g_disconnected_any_display = 1;
    if (g_active_wl_displays > 0) g_active_wl_displays--;
    pthread_mutex_unlock(&g_dpy_lock);
}

static int no_live_wl_displays(void) {
    if (g_process_exiting) return 1;
    pthread_mutex_lock(&g_dpy_lock);
    int dead = (g_disconnected_any_display && g_active_wl_displays <= 0);
    pthread_mutex_unlock(&g_dpy_lock);
    return dead;
}

/* ==================== Part 1: Deferred-destroy wl_proxy_ref / unref / get_refcount ==================== */
#define REF_TABLE_SIZE 8192
#define REF_TOMBSTONE  ((void *)1)
struct ref_entry {
    void *ptr;
    int refcount;
    int destroyed;
};
static struct ref_entry ref_table[REF_TABLE_SIZE];
static pthread_mutex_t ref_lock = PTHREAD_MUTEX_INITIALIZER;

static inline unsigned int hash_ptr(void *p) {
    uintptr_t v = (uintptr_t)p;
    v ^= v >> 16; v *= 0x45d9f3b; v ^= v >> 16;
    return (unsigned int)(v & (REF_TABLE_SIZE - 1));
}

void wl_proxy_ref(void *proxy) {
    if (!proxy || proxy == REF_TOMBSTONE) return;
    pthread_mutex_lock(&ref_lock);
    unsigned int idx = hash_ptr(proxy);
    int first_tomb = -1;
    for (int i = 0; i < REF_TABLE_SIZE; i++) {
        unsigned int s = (idx + i) & (REF_TABLE_SIZE - 1);
        if (ref_table[s].ptr == proxy) {
            ref_table[s].refcount++;
            pthread_mutex_unlock(&ref_lock);
            return;
        }
        if (ref_table[s].ptr == REF_TOMBSTONE) {
            if (first_tomb < 0) first_tomb = (int)s;
            continue;
        }
        if (ref_table[s].ptr == NULL) {
            unsigned int slot = (first_tomb >= 0) ? (unsigned int)first_tomb : s;
            ref_table[slot].ptr = proxy;
            ref_table[slot].refcount = 2; /* 1 owner ref + 1 new ref */
            ref_table[slot].destroyed = 0;
            pthread_mutex_unlock(&ref_lock);
            return;
        }
    }
    if (first_tomb >= 0) {
        ref_table[first_tomb].ptr = proxy;
        ref_table[first_tomb].refcount = 2;
        ref_table[first_tomb].destroyed = 0;
    }
    pthread_mutex_unlock(&ref_lock);
}

void wl_proxy_unref(void *proxy) {
    if (!proxy || proxy == REF_TOMBSTONE) return;
    int need_real_destroy = 0;
    pthread_mutex_lock(&ref_lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < REF_TABLE_SIZE; i++) {
        unsigned int s = (idx + i) & (REF_TABLE_SIZE - 1);
        if (ref_table[s].ptr == proxy) {
            ref_table[s].refcount--;
            if (ref_table[s].destroyed) {
                if (ref_table[s].refcount <= 0) {
                    ref_table[s].ptr = REF_TOMBSTONE;
                    ref_table[s].refcount = 0;
                    ref_table[s].destroyed = 0;
                    need_real_destroy = 1;
                }
            } else if (ref_table[s].refcount <= 1) {
                /* Back to owner's sole implicit ref */
                ref_table[s].ptr = REF_TOMBSTONE;
                ref_table[s].refcount = 0;
                ref_table[s].destroyed = 0;
            }
            break;
        }
        if (ref_table[s].ptr == NULL) break;
    }
    pthread_mutex_unlock(&ref_lock);

    if (need_real_destroy && !no_live_wl_displays()) {
        void (*real_destroy)(struct wl_proxy *) = wl_real("wl_proxy_destroy");
        if (real_destroy) real_destroy((struct wl_proxy *)proxy);
    }
}

int wl_proxy_get_refcount(void *proxy) {
    if (!proxy || proxy == REF_TOMBSTONE) return 0;
    int rc = 1;
    pthread_mutex_lock(&ref_lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < REF_TABLE_SIZE; i++) {
        unsigned int s = (idx + i) & (REF_TABLE_SIZE - 1);
        if (ref_table[s].ptr == proxy) {
            rc = ref_table[s].refcount > 0 ? ref_table[s].refcount : 1;
            break;
        }
        if (ref_table[s].ptr == NULL) break;
    }
    pthread_mutex_unlock(&ref_lock);
    return rc;
}

static int proxy_defer_destroy_if_referenced(void *proxy) {
    if (!proxy || proxy == REF_TOMBSTONE) return 0;
    int defer = 0;
    pthread_mutex_lock(&ref_lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < REF_TABLE_SIZE; i++) {
        unsigned int s = (idx + i) & (REF_TABLE_SIZE - 1);
        if (ref_table[s].ptr == proxy) {
            if (!ref_table[s].destroyed && ref_table[s].refcount > 1) {
                ref_table[s].destroyed = 1;
                ref_table[s].refcount--; /* release owner's ref */
                defer = 1;
            }
            break;
        }
        if (ref_table[s].ptr == NULL) break;
    }
    pthread_mutex_unlock(&ref_lock);
    if (defer) {
        /* Clear user_data and tag immediately so in-flight compositor events
         * (e.g. wl_pointer.leave referencing this wl_surface) never dereference
         * a freed QWaylandWindow / GTK surface pointer while we wait for
         * libGFX_hisi's background thread to call wl_proxy_unref(). */
        void (*real_set_ud)(struct wl_proxy *, void *) = wl_real("wl_proxy_set_user_data");
        if (real_set_ud) real_set_ud((struct wl_proxy *)proxy, NULL);
        void (*real_set_tag)(struct wl_proxy *, const char * const *) = wl_real("wl_proxy_set_tag");
        if (real_set_tag) real_set_tag((struct wl_proxy *)proxy, NULL);
    }
    return defer;
}

static int is_proxy_destroyed(void *proxy) {
    if (!proxy || proxy == REF_TOMBSTONE) return 0;
    int d = 0;
    pthread_mutex_lock(&ref_lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < REF_TABLE_SIZE; i++) {
        unsigned int s = (idx + i) & (REF_TABLE_SIZE - 1);
        if (ref_table[s].ptr == proxy) {
            d = ref_table[s].destroyed;
            break;
        }
        if (ref_table[s].ptr == NULL) break;
    }
    pthread_mutex_unlock(&ref_lock);
    return d;
}

/* ==================== Part 1.5: xdg_surface configure guard ====================
 * libGFX_hisi dispatches wl_surface.attach + commit asynchronously from a
 * background worker thread (~5-10 ms after eglSwapBuffers returns). When a
 * toolkit (notably KDE plasmashell popups/tooltips) destroys and recreates an
 * xdg_surface on the same wl_surface while a previous frame is still in flight,
 * that stale wl_surface.attach arrives on an unconfigured xdg_surface and KWin
 * terminates the client with "xdg_surface: error 3: attached a buffer before
 * configure event". Guard against premature non-null attaches here and reclaim
 * dropped wl_buffers safely during wl_display_dispatch_queue*.
 */
#define MAX_XDG_TRACK 512
#define MAX_BUF_TRACK 512

struct xdg_track_entry {
    struct wl_proxy *xdg_surf;
    struct wl_proxy *wl_surf;
    int configured;
    void (*orig_configure)(void *data, struct wl_proxy *xdg_surf, uint32_t serial);
};

struct buf_track_entry {
    struct wl_proxy *buf;
    struct wl_event_queue *queue;
    void (*orig_release)(void *data, struct wl_proxy *buf);
    void *orig_data;
    int pending_release;
};

static struct xdg_track_entry xdg_table[MAX_XDG_TRACK];
static struct buf_track_entry buf_table[MAX_BUF_TRACK];
static pthread_mutex_t xdg_lock = PTHREAD_MUTEX_INITIALIZER;

static void xdg_track_create(struct wl_proxy *xdg_surf, struct wl_proxy *wl_surf) {
    if (!xdg_surf || !wl_surf) return;
    pthread_mutex_lock(&xdg_lock);
    int free_slot = -1;
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].xdg_surf == xdg_surf || xdg_table[i].wl_surf == wl_surf) {
            xdg_table[i].xdg_surf = NULL;
            xdg_table[i].wl_surf = NULL;
            xdg_table[i].configured = 0;
            xdg_table[i].orig_configure = NULL;
        }
        if (free_slot < 0 && xdg_table[i].xdg_surf == NULL) free_slot = i;
    }
    if (free_slot >= 0) {
        xdg_table[free_slot].xdg_surf = xdg_surf;
        xdg_table[free_slot].wl_surf = wl_surf;
        xdg_table[free_slot].configured = 0;
        xdg_table[free_slot].orig_configure = NULL;
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void xdg_track_destroy_proxy(struct wl_proxy *proxy) {
    if (!proxy) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].xdg_surf == proxy || xdg_table[i].wl_surf == proxy) {
            xdg_table[i].xdg_surf = NULL;
            xdg_table[i].wl_surf = NULL;
            xdg_table[i].configured = 0;
            xdg_table[i].orig_configure = NULL;
        }
    }
    for (int i = 0; i < MAX_BUF_TRACK; i++) {
        if (buf_table[i].buf == proxy) {
            buf_table[i].buf = NULL;
            buf_table[i].queue = NULL;
            buf_table[i].orig_release = NULL;
            buf_table[i].orig_data = NULL;
            buf_table[i].pending_release = 0;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void xdg_track_mark_configured(struct wl_proxy *xdg_surf) {
    if (!xdg_surf) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].xdg_surf == xdg_surf) {
            xdg_table[i].configured = 1;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static int xdg_surface_is_unconfigured(struct wl_proxy *wl_surf) {
    if (!wl_surf) return 0;
    int unconf = 0;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].wl_surf == wl_surf && xdg_table[i].xdg_surf != NULL) {
            unconf = (xdg_table[i].configured == 0);
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
    return unconf;
}

static void wrapped_xdg_surface_configure(void *data, struct wl_proxy *xdg_surf, uint32_t serial) {
    void (*orig_fn)(void *, struct wl_proxy *, uint32_t) = NULL;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].xdg_surf == xdg_surf) {
            xdg_table[i].configured = 1;
            orig_fn = xdg_table[i].orig_configure;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
    if (orig_fn) orig_fn(data, xdg_surf, serial);
}

static void (*wrapped_xdg_surface_listener[1])(void) = {
    (void (*)(void))wrapped_xdg_surface_configure,
};

static int xdg_try_wrap_listener(struct wl_proxy *xdg_surf, void (**implementation)(void)) {
    if (!xdg_surf || !implementation || !implementation[0]) return 0;
    int wrapped = 0;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_XDG_TRACK; i++) {
        if (xdg_table[i].xdg_surf == xdg_surf) {
            xdg_table[i].orig_configure = (void (*)(void *, struct wl_proxy *, uint32_t))implementation[0];
            wrapped = 1;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
    return wrapped;
}

static void buf_track_create(struct wl_proxy *buf) {
    if (!buf) return;
    pthread_mutex_lock(&xdg_lock);
    int free_slot = -1;
    for (int i = 0; i < MAX_BUF_TRACK; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].queue = NULL;
            buf_table[i].orig_release = NULL;
            buf_table[i].orig_data = NULL;
            buf_table[i].pending_release = 0;
            pthread_mutex_unlock(&xdg_lock);
            return;
        }
        if (free_slot < 0 && buf_table[i].buf == NULL) free_slot = i;
    }
    if (free_slot >= 0) {
        buf_table[free_slot].buf = buf;
        buf_table[free_slot].queue = NULL;
        buf_table[free_slot].orig_release = NULL;
        buf_table[free_slot].orig_data = NULL;
        buf_table[free_slot].pending_release = 0;
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_track_set_queue(struct wl_proxy *buf, struct wl_event_queue *queue) {
    if (!buf) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_BUF_TRACK; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].queue = queue;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_track_listener(struct wl_proxy *buf, void (**implementation)(void), void *data) {
    if (!buf || !implementation || !implementation[0]) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_BUF_TRACK; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].orig_release = (void (*)(void *, struct wl_proxy *))implementation[0];
            buf_table[i].orig_data = data;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_mark_pending_release(struct wl_proxy *buf) {
    if (!buf) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_BUF_TRACK; i++) {
        if (buf_table[i].buf == buf && buf_table[i].orig_release) {
            buf_table[i].pending_release = 1;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_flush_pending_releases(struct wl_event_queue *queue) {
    struct wl_proxy *cbs_buf[16];
    void (*cbs_fn[16])(void *, struct wl_proxy *);
    void *cbs_data[16];
    int count = 0;

    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < MAX_BUF_TRACK && count < 16; i++) {
        if (buf_table[i].buf && buf_table[i].pending_release && buf_table[i].orig_release &&
            buf_table[i].queue == queue) {
            buf_table[i].pending_release = 0;
            cbs_buf[count] = buf_table[i].buf;
            cbs_fn[count] = buf_table[i].orig_release;
            cbs_data[count] = buf_table[i].orig_data;
            count++;
        }
    }
    pthread_mutex_unlock(&xdg_lock);

    for (int i = 0; i < count; i++) {
        cbs_fn[i](cbs_data[i], cbs_buf[i]);
    }
}

int wl_display_dispatch_queue_pending(struct wl_display *display, struct wl_event_queue *queue) {
    int (*real_fn)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue_pending");
    int r = real_fn ? real_fn(display, queue) : -1;
    buf_flush_pending_releases(queue);
    return r;
}

int wl_display_dispatch_queue(struct wl_display *display, struct wl_event_queue *queue) {
    int (*real_fn)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue");
    buf_flush_pending_releases(queue);
    int r = real_fn ? real_fn(display, queue) : -1;
    buf_flush_pending_releases(queue);
    return r;
}

/* ==================== Part 2: maleoon_buffer_sharing <-> zwp_linux_dmabuf_v1 ==================== */
#define FAKE_MALEOON_GLOBAL_NAME 0x7f009100U
#define FAKE_MALEOON_VERSION     5U
#define FAKE_PROXY_MAGIC         0x4D414C454F4F4E35ULL
#define HUAWEI_HEBC_MODIFIER     0x0900000000000002ULL

struct reg_wrap {
    struct wl_proxy *reg;
    void (*orig_global)(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver);
    void (*orig_global_remove)(void *data, struct wl_registry *reg, uint32_t name);
    void *orig_data;
    uint32_t dmabuf_name;
    uint32_t dmabuf_ver;
    int announced_maleoon;
};

struct fake_maleoon_proxy {
    uint64_t magic;
    struct wl_proxy *reg;
    struct wl_proxy *dmabuf;
    struct wl_event_queue *queue;
    void (*alloc_device_cb)(void *data, void *obj, const char *name);
    void *cb_data;
    int alloc_fired;
};

#define MAX_REGS 256
static struct reg_wrap *reg_wraps[MAX_REGS];
#define MAX_FAKES 128
static struct fake_maleoon_proxy *fake_proxies[MAX_FAKES];
static pthread_mutex_t bridge_lock = PTHREAD_MUTEX_INITIALIZER;

static int is_fake_proxy(void *p) {
    if (!p) return 0;
    pthread_mutex_lock(&bridge_lock);
    for (int i = 0; i < MAX_FAKES; i++) {
        if (fake_proxies[i] == p) {
            pthread_mutex_unlock(&bridge_lock);
            return 1;
        }
    }
    pthread_mutex_unlock(&bridge_lock);
    return 0;
}

static struct reg_wrap *find_reg_wrap(struct wl_proxy *reg) {
    struct reg_wrap *found = NULL;
    pthread_mutex_lock(&bridge_lock);
    for (int i = 0; i < MAX_REGS; i++) {
        if (reg_wraps[i] && reg_wraps[i]->reg == reg) {
            found = reg_wraps[i];
            break;
        }
    }
    pthread_mutex_unlock(&bridge_lock);
    return found;
}

static void remove_reg_wrap(struct wl_proxy *reg) {
    pthread_mutex_lock(&bridge_lock);
    for (int i = 0; i < MAX_REGS; i++) {
        if (reg_wraps[i] && reg_wraps[i]->reg == reg) {
            free(reg_wraps[i]);
            reg_wraps[i] = NULL;
            break;
        }
    }
    pthread_mutex_unlock(&bridge_lock);
}

static void wrapped_registry_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver) {
    struct reg_wrap *w = (struct reg_wrap *)data;
    if (w->orig_global) {
        w->orig_global(w->orig_data, reg, name, iface, ver);
    }
    if (iface && strcmp(iface, "zwp_linux_dmabuf_v1") == 0) {
        w->dmabuf_name = name;
        w->dmabuf_ver = ver >= 3 ? 3 : ver;
        if (!w->announced_maleoon && w->orig_global) {
            w->announced_maleoon = 1;
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Saw zwp_linux_dmabuf_v1 (name=%u ver=%u), announcing maleoon_buffer_sharing v%u\n",
                        name, ver, FAKE_MALEOON_VERSION);
            }
            w->orig_global(w->orig_data, reg, FAKE_MALEOON_GLOBAL_NAME, "maleoon_buffer_sharing", FAKE_MALEOON_VERSION);
        }
    }
}

static void wrapped_registry_global_remove(void *data, struct wl_registry *reg, uint32_t name) {
    struct reg_wrap *w = (struct reg_wrap *)data;
    if (w->orig_global_remove) {
        w->orig_global_remove(w->orig_data, reg, name);
    }
}

static void (*wrapped_registry_listener[2])(void) = {
    (void (*)(void))wrapped_registry_global,
    (void (*)(void))wrapped_registry_global_remove,
};

int wl_proxy_add_listener(struct wl_proxy *proxy, void (**implementation)(void), void *data) {
    if (!proxy) return -1;
    if (is_fake_proxy(proxy)) {
        struct fake_maleoon_proxy *fp = (struct fake_maleoon_proxy *)proxy;
        if (implementation && implementation[0]) {
            fp->alloc_device_cb = (void (*)(void *, void *, const char *))implementation[0];
            fp->cb_data = data;
            if (!fp->alloc_fired) {
                fp->alloc_fired = 1;
                if (debug_enabled()) {
                    fprintf(stderr, "[MALEOON-BRIDGE] Firing alloc_device(\"dpu_drm\") to client listener\n");
                }
                fp->alloc_device_cb(fp->cb_data, fp, "dpu_drm");
            }
        }
        return 0;
    }

    int (*real_add)(struct wl_proxy *, void (**)(void), void *) = wl_real("wl_proxy_add_listener");
    if (!real_add) return -1;
    const char *(*real_get_class)(struct wl_proxy *) = wl_real("wl_proxy_get_class");
    const char *cls = real_get_class ? real_get_class(proxy) : NULL;

    if (cls && strcmp(cls, "xdg_surface") == 0 && implementation) {
        if (xdg_try_wrap_listener(proxy, implementation)) {
            return real_add(proxy, wrapped_xdg_surface_listener, data);
        }
    }
    if (cls && strcmp(cls, "wl_buffer") == 0 && implementation) {
        buf_track_listener(proxy, implementation, data);
    }

    if (cls && strcmp(cls, "wl_registry") == 0 && implementation) {
        struct reg_wrap *w = calloc(1, sizeof(*w));
        if (w) {
            w->reg = proxy;
            w->orig_global = (void (*)(void *, struct wl_registry *, uint32_t, const char *, uint32_t))implementation[0];
            w->orig_global_remove = (void (*)(void *, struct wl_registry *, uint32_t))implementation[1];
            w->orig_data = data;
            pthread_mutex_lock(&bridge_lock);
            for (int i = 0; i < MAX_REGS; i++) {
                if (!reg_wraps[i]) { reg_wraps[i] = w; break; }
            }
            pthread_mutex_unlock(&bridge_lock);
            return real_add(proxy, wrapped_registry_listener, w);
        }
    }
    return real_add(proxy, implementation, data);
}

void wl_proxy_set_queue(struct wl_proxy *proxy, struct wl_event_queue *queue) {
    if (!proxy) return;
    if (is_fake_proxy(proxy)) {
        struct fake_maleoon_proxy *fp = (struct fake_maleoon_proxy *)proxy;
        fp->queue = queue;
        if (fp->dmabuf) {
            void (*real_sq)(struct wl_proxy *, struct wl_event_queue *) = wl_real("wl_proxy_set_queue");
            if (real_sq) real_sq(fp->dmabuf, queue);
        }
        return;
    }
    buf_track_set_queue(proxy, queue);
    void (*real_sq)(struct wl_proxy *, struct wl_event_queue *) = wl_real("wl_proxy_set_queue");
    if (real_sq) real_sq(proxy, queue);
}

void wl_proxy_destroy(struct wl_proxy *proxy) {
    if (!proxy) return;
    if (is_fake_proxy(proxy)) {
        struct fake_maleoon_proxy *fp = (struct fake_maleoon_proxy *)proxy;
        void (*real_destroy)(struct wl_proxy *) = wl_real("wl_proxy_destroy");
        if (fp->dmabuf && real_destroy && !no_live_wl_displays()) {
            void (*real_marshal)(struct wl_proxy *, uint32_t, ...) = wl_real("wl_proxy_marshal");
            if (real_marshal) real_marshal(fp->dmabuf, 0);
            real_destroy(fp->dmabuf);
        }
        pthread_mutex_lock(&bridge_lock);
        for (int i = 0; i < MAX_FAKES; i++) {
            if (fake_proxies[i] == fp) { fake_proxies[i] = NULL; break; }
        }
        pthread_mutex_unlock(&bridge_lock);
        free(fp);
        return;
    }
    xdg_track_destroy_proxy(proxy);
    remove_reg_wrap(proxy);

    if (proxy_defer_destroy_if_referenced(proxy)) {
        return;
    }

    if (no_live_wl_displays()) return;

    void (*real_destroy)(struct wl_proxy *) = wl_real("wl_proxy_destroy");
    if (real_destroy) real_destroy(proxy);
}

static struct wl_proxy *create_fake_maleoon_proxy(struct wl_proxy *reg) {
    struct reg_wrap *w = find_reg_wrap(reg);
    if (!w || w->dmabuf_name == 0) {
        fprintf(stderr, "[MALEOON-BRIDGE] ERROR: Cannot bind maleoon_buffer_sharing without zwp_linux_dmabuf_v1\n");
        return NULL;
    }
    struct wl_proxy *(*real_mcv)(struct wl_proxy *, uint32_t, const struct wl_interface *, uint32_t, ...) =
        wl_real("wl_proxy_marshal_constructor_versioned");
    if (!real_mcv) return NULL;
    struct wl_proxy *dmabuf = real_mcv(reg, 0,
                                       &zwp_linux_dmabuf_v1_interface, w->dmabuf_ver,
                                       w->dmabuf_name, zwp_linux_dmabuf_v1_interface.name, w->dmabuf_ver, NULL);
    if (!dmabuf) {
        fprintf(stderr, "[MALEOON-BRIDGE] ERROR: Failed to bind zwp_linux_dmabuf_v1\n");
        return NULL;
    }
    void (*real_sq)(struct wl_proxy *, struct wl_event_queue *) = wl_real("wl_proxy_set_queue");
    if (real_sq) real_sq(dmabuf, NULL);
    struct fake_maleoon_proxy *fp = calloc(1, sizeof(*fp));
    fp->magic = FAKE_PROXY_MAGIC;
    fp->reg = reg;
    fp->dmabuf = dmabuf;
    pthread_mutex_lock(&bridge_lock);
    for (int i = 0; i < MAX_FAKES; i++) {
        if (!fake_proxies[i]) { fake_proxies[i] = fp; break; }
    }
    pthread_mutex_unlock(&bridge_lock);
    if (debug_enabled()) {
        fprintf(stderr, "[MALEOON-BRIDGE] Bound fake maleoon_buffer_sharing=%p backed by dmabuf=%p\n", fp, dmabuf);
    }
    return (struct wl_proxy *)fp;
}

static struct wl_proxy *translate_create_buffer(struct fake_maleoon_proxy *fp,
                                                int32_t width, int32_t height,
                                                uint32_t stride, uint32_t format,
                                                uint32_t mod_hi, uint32_t mod_lo,
                                                int32_t dmabuf_fd) {
    const struct wl_interface *buf_iface = get_wl_buffer_iface();
    if (!buf_iface) return NULL;
    struct wl_proxy *(*real_mc)(struct wl_proxy *, uint32_t, const struct wl_interface *, ...) =
        wl_real("wl_proxy_marshal_constructor");
    void (*real_m)(struct wl_proxy *, uint32_t, ...) = wl_real("wl_proxy_marshal");
    void (*real_destroy)(struct wl_proxy *) = wl_real("wl_proxy_destroy");
    if (!real_mc || !real_m || !real_destroy) return NULL;

    uint64_t modifier = ((uint64_t)mod_hi << 32) | (uint64_t)mod_lo;

    struct wl_proxy *params = real_mc(fp->dmabuf, 1, &zwp_linux_buffer_params_v1_interface, NULL);
    if (!params) return NULL;

    if (modifier == HUAWEI_HEBC_MODIFIER && width > 0 && height > 0) {
        uint32_t p0_stride = (((uint32_t)width + 255U) / 256U) * 32U;
        uint32_t p1_offset = (p0_stride * (((uint32_t)height + 3U) / 4U) + 4095U) & ~4095U;
        uint32_t p1_stride = (((uint32_t)width + 31U) & ~31U) * 16U;

        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] create_buffer HEBC 2-plane(%dx%d fmt=0x%08x fd=%d) p0=(0,0x%x) p1=(0x%x,0x%x)\n",
                    width, height, format, dmabuf_fd, p0_stride, p1_offset, p1_stride);
        }
        real_m(params, 1, dmabuf_fd, (uint32_t)0, (uint32_t)0, p0_stride, mod_hi, mod_lo);
        real_m(params, 1, dmabuf_fd, (uint32_t)1, p1_offset, p1_stride, mod_hi, mod_lo);
    } else {
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] create_buffer 1-plane(%dx%d stride=%u fmt=0x%08x mod=0x%08x%08x fd=%d)\n",
                    width, height, stride, format, mod_hi, mod_lo, dmabuf_fd);
        }
        real_m(params, 1, dmabuf_fd, (uint32_t)0, (uint32_t)0, stride, mod_hi, mod_lo);
    }

    struct wl_proxy *buf = real_mc(params, 3, buf_iface, NULL,
                                   width, height, format, (uint32_t)0);

    real_m(params, 0);
    real_destroy(params);

    if (buf) buf_track_create(buf);
    if (debug_enabled()) {
        fprintf(stderr, "[MALEOON-BRIDGE] -> zwp_linux_dmabuf_v1 wl_buffer=%p\n", buf);
    }
    return buf;
}

static void unpack_wl_args(struct wl_proxy *proxy, uint32_t opcode, va_list ap, union wl_argument *args) {
    if (!proxy) return;
    const struct wl_interface *piface = *(const struct wl_interface *const *)proxy;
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

struct wl_proxy *wl_proxy_marshal_array_flags(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface,
                                              uint32_t version, uint32_t flags,
                                              union wl_argument *args) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;

    const char *(*real_get_class)(struct wl_proxy *) = wl_real("wl_proxy_get_class");
    const char *cls = real_get_class ? real_get_class(proxy) : NULL;

    if (cls && strcmp(cls, "wl_surface") == 0 && opcode == 1 /* attach */ && args && args[0].o != NULL) {
        if (xdg_surface_is_unconfigured(proxy)) {
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Guarded premature wl_surface.attach(surf=%p, buf=%p) before xdg_surface.configure\n",
                        proxy, args[0].o);
            }
            buf_mark_pending_release((struct wl_proxy *)args[0].o);
            return NULL;
        }
    }
    if (cls && strcmp(cls, "xdg_surface") == 0 && opcode == 4 /* ack_configure */) {
        xdg_track_mark_configured(proxy);
    }

    if ((flags & WL_MARSHAL_FLAG_DESTROY) ||
        (cls && strcmp(cls, "xdg_surface") == 0 && opcode == 0) ||
        (cls && strcmp(cls, "wl_surface") == 0 && opcode == 0)) {
        xdg_track_destroy_proxy(proxy);
    }
    if (flags & WL_MARSHAL_FLAG_DESTROY) {
        remove_reg_wrap(proxy);
        if (proxy_defer_destroy_if_referenced(proxy)) {
            flags &= ~WL_MARSHAL_FLAG_DESTROY;
        }
    }
    struct wl_proxy *(*real_maf)(struct wl_proxy *, uint32_t, const struct wl_interface *,
                                 uint32_t, uint32_t, union wl_argument *) =
        wl_real("wl_proxy_marshal_array_flags");
    struct wl_proxy *ret = real_maf ? real_maf(proxy, opcode, interface, version, flags, args) : NULL;
    if (ret && cls && strcmp(cls, "xdg_wm_base") == 0 && opcode == 2 /* get_xdg_surface */ &&
        args && args[1].o != NULL) {
        xdg_track_create(ret, (struct wl_proxy *)args[1].o);
    }
    return ret;
}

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
    return wl_proxy_marshal_array_flags(proxy, opcode, interface, version, flags, args);
}

struct wl_proxy *wl_proxy_marshal_constructor_versioned(struct wl_proxy *proxy, uint32_t opcode,
                                                        const struct wl_interface *interface,
                                                        uint32_t version, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    va_list ap;
    va_start(ap, version);
    if (opcode == 0 && interface && interface->name && strcmp(interface->name, "maleoon_buffer_sharing") == 0) {
        va_end(ap);
        return create_fake_maleoon_proxy(proxy);
    }
    struct wl_proxy *(*real_macv)(struct wl_proxy *, uint32_t, union wl_argument *,
                                  const struct wl_interface *, uint32_t) =
        wl_real("wl_proxy_marshal_array_constructor_versioned");
    if (!real_macv) {
        va_end(ap);
        return NULL;
    }
    const char *(*real_get_class)(struct wl_proxy *) = wl_real("wl_proxy_get_class");
    const char *cls = real_get_class ? real_get_class(proxy) : NULL;
    if (cls && strcmp(cls, "wl_registry") == 0 && opcode == 0) {
        union wl_argument args[4];
        args[0].u = va_arg(ap, uint32_t);
        args[1].s = va_arg(ap, const char *);
        args[2].u = va_arg(ap, uint32_t);
        args[3].o = va_arg(ap, void *);
        va_end(ap);
        if (args[0].u == FAKE_MALEOON_GLOBAL_NAME || (args[1].s && strcmp(args[1].s, "maleoon_buffer_sharing") == 0)) {
            return create_fake_maleoon_proxy(proxy);
        }
        return real_macv(proxy, opcode, args, interface, version);
    }
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    return real_macv(proxy, opcode, args, interface, version);
}

struct wl_proxy *wl_proxy_marshal_constructor(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;
    va_list ap;
    va_start(ap, interface);
    if (is_fake_proxy(proxy) && opcode == 0) {
        (void)va_arg(ap, void *);
        int32_t w = va_arg(ap, int32_t);
        int32_t h = va_arg(ap, int32_t);
        uint32_t stride = va_arg(ap, uint32_t);
        uint32_t format = va_arg(ap, uint32_t);
        uint32_t mod_hi = va_arg(ap, uint32_t);
        uint32_t mod_lo = va_arg(ap, uint32_t);
        int32_t fd = va_arg(ap, int32_t);
        va_end(ap);
        return translate_create_buffer((struct fake_maleoon_proxy *)proxy, w, h, stride, format, mod_hi, mod_lo, fd);
    }

    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    struct wl_proxy *(*real_mac)(struct wl_proxy *, uint32_t, union wl_argument *, const struct wl_interface *) =
        wl_real("wl_proxy_marshal_array_constructor");
    struct wl_proxy *ret = real_mac ? real_mac(proxy, opcode, args, interface) : NULL;
    if (ret && interface && interface->name && strcmp(interface->name, "xdg_surface") == 0 &&
        opcode == 2 && args[1].o != NULL) {
        xdg_track_create(ret, (struct wl_proxy *)args[1].o);
    }
    return ret;
}

void wl_proxy_marshal(struct wl_proxy *proxy, uint32_t opcode, ...) {
    if (!proxy || is_proxy_destroyed(proxy)) return;
    if (is_fake_proxy(proxy)) {
        if (debug_enabled()) {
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

    const char *(*real_get_class)(struct wl_proxy *) = wl_real("wl_proxy_get_class");
    const char *cls = real_get_class ? real_get_class(proxy) : NULL;
    if (cls && strcmp(cls, "wl_surface") == 0 && opcode == 1 /* attach */ && args[0].o != NULL) {
        if (xdg_surface_is_unconfigured(proxy)) {
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Guarded premature wl_surface.attach(surf=%p, buf=%p) before xdg_surface.configure\n",
                        proxy, args[0].o);
            }
            buf_mark_pending_release((struct wl_proxy *)args[0].o);
            return;
        }
    }
    if (cls && strcmp(cls, "xdg_surface") == 0 && opcode == 4 /* ack_configure */) {
        xdg_track_mark_configured(proxy);
    }
    if (cls && ((strcmp(cls, "xdg_surface") == 0 && opcode == 0) ||
                (strcmp(cls, "wl_surface") == 0 && opcode == 0))) {
        xdg_track_destroy_proxy(proxy);
    }

    void (*real_ma)(struct wl_proxy *, uint32_t, union wl_argument *) = wl_real("wl_proxy_marshal_array");
    if (real_ma) real_ma(proxy, opcode, args);
}
