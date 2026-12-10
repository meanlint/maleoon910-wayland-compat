#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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

static uint32_t proxy_id(struct wl_proxy *proxy) {
    if (!proxy) return 0;
    uint32_t (*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_id");
    return fn ? fn(proxy) : 0;
}

static struct wl_display *proxy_display(struct wl_proxy *proxy) {
    if (!proxy) return NULL;
    struct wl_display *(*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_display");
    return fn ? fn(proxy) : NULL;
}

static const char *proxy_class(struct wl_proxy *proxy) {
    if (!proxy) return NULL;
    const char *(*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_class");
    return fn ? fn(proxy) : NULL;
}

static const struct wl_interface *proxy_interface(struct wl_proxy *proxy) {
    if (!proxy) return NULL;
    const struct wl_interface *(*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_interface");
    if (fn) return fn(proxy);
    return *(const struct wl_interface *const *)proxy;
}

static struct wl_event_queue *proxy_default_queue(struct wl_display *dpy) {
    if (!dpy) return NULL;
    struct wl_event_queue *(*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_queue");
    return fn ? fn((struct wl_proxy *)dpy) : NULL;
}

static struct wl_event_queue *normalize_queue(struct wl_display *dpy, struct wl_event_queue *q) {
    if (!q) return NULL;
    struct wl_event_queue *def_q = proxy_default_queue(dpy);
    return (def_q && q == def_q) ? NULL : q;
}

static void xdg_track_purge_display(struct wl_display *dpy);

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
    if (display) xdg_track_purge_display(display);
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
 * background worker thread (~5-10 ms after eglSwapBuffers returns).
 * When a toolkit (notably KDE plasmashell notifications / tray popups) hides,
 * unmaps, or destroys & recreates an xdg_surface on the same wl_surface while
 * a previous frame is still in flight, KWin terminates the client with:
 *   "xdg_surface#N: error 3: attached a buffer before configure event"
 *
 * Key design guarantees (v1.2.5):
 * 1. Keyed by Wayland object identity (wl_display*, wl_proxy_get_id) rather than
 *    raw wl_proxy* pointers, so Qt6 wl_proxy_create_wrapper() proxies are matched.
 * 2. Transitions to configured=1 ONLY on xdg_surface.ack_configure (matching both
 *    KWin 6 configureAcknowledged and wlroots strictness) — never wraps xdg_surface
 *    listeners so wl_proxy_get_listener() remains untouched.
 * 3. Tracks per-wl_surface committed/pending buffer state:
 *    - Committing a NULL buffer unmaps xdg_surface and resets configured=0.
 *    - If a stale async frame was attached/committed before get_xdg_surface(),
 *      automatically injects wl_surface.attach(NULL, 0, 0) before the initial
 *      unconfigured commit so KWin never sees a leftover buffer.
 * 4. Serializes guard checks and wire writes under xdg_lock for surface/xdg
 *    lifecycle requests across all 8 wl_proxy_marshal* entry points.
 * 5. Reclaims dropped wl_buffers safely on their owning wl_event_queue (both
 *    custom queues and the default queue via wl_display_dispatch*).
 * 6. Compact dynamically growing tables (128 -> 65536) with swap-remove and
 *    per-display purge on wl_display_disconnect().
 */
#define TRACK_INIT_CAP 128
#define TRACK_MAX_CAP  65536

enum surf_pending_attach {
    SURF_ATTACH_NONE = 0,
    SURF_ATTACH_NONNULL = 1,
    SURF_ATTACH_NULL = 2,
};

struct xdg_track_entry {
    struct wl_display *dpy;
    uint32_t xdg_id;
    uint32_t wl_surf_id;
    int configured;
};

struct surf_track_entry {
    struct wl_display *dpy;
    uint32_t wl_surf_id;
    int committed_has_buffer;
    int pending_attach;
    struct wl_proxy *pending_buf;
};

struct buf_track_entry {
    struct wl_proxy *buf;
    struct wl_display *dpy;
    struct wl_event_queue *queue; /* NULL == default queue of dpy */
    void (*orig_release)(void *data, struct wl_proxy *buf);
    void *orig_data;
    int pending_release;
};

static struct xdg_track_entry *xdg_table = NULL;
static int xdg_len = 0, xdg_cap = 0;

static struct surf_track_entry *surf_table = NULL;
static int surf_len = 0, surf_cap = 0;

static struct buf_track_entry *buf_table = NULL;
static int buf_len = 0, buf_cap = 0;

static pthread_mutex_t xdg_lock = PTHREAD_MUTEX_INITIALIZER;

static int grow_table(void **ptr, int *cap, size_t elem_size, const char *name) {
    if (*cap >= TRACK_MAX_CAP) {
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] WARNING: %s full (%d entries), dropping new tracking entry\n",
                    name, *cap);
        }
        return 0;
    }
    int new_cap = (*cap == 0) ? TRACK_INIT_CAP : (*cap * 2);
    if (new_cap > TRACK_MAX_CAP) new_cap = TRACK_MAX_CAP;
    void *np = realloc(*ptr, (size_t)new_cap * elem_size);
    if (!np) {
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] WARNING: %s realloc(%d) failed\n", name, new_cap);
        }
        return 0;
    }
    *ptr = np;
    *cap = new_cap;
    return 1;
}

static inline int dpy_match(struct wl_display *a, struct wl_display *b) {
    return (a == b || a == NULL || b == NULL);
}

static int xdg_find_by_surf_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    if (!wl_surf_id) return -1;
    for (int i = 0; i < xdg_len; i++) {
        if (xdg_table[i].wl_surf_id == wl_surf_id && dpy_match(xdg_table[i].dpy, dpy)) {
            return i;
        }
    }
    return -1;
}

static int xdg_find_by_xdg_locked(struct wl_display *dpy, uint32_t xdg_id) {
    if (!xdg_id) return -1;
    for (int i = 0; i < xdg_len; i++) {
        if (xdg_table[i].xdg_id == xdg_id && dpy_match(xdg_table[i].dpy, dpy)) {
            return i;
        }
    }
    return -1;
}

static void xdg_remove_index_locked(int idx) {
    if (idx < 0 || idx >= xdg_len) return;
    xdg_table[idx] = xdg_table[xdg_len - 1];
    xdg_len--;
}

static void xdg_create_locked(struct wl_display *dpy, uint32_t xdg_id, uint32_t wl_surf_id) {
    if (!xdg_id || !wl_surf_id) return;
    for (int i = xdg_len - 1; i >= 0; i--) {
        if (dpy_match(xdg_table[i].dpy, dpy) &&
            (xdg_table[i].xdg_id == xdg_id || xdg_table[i].wl_surf_id == wl_surf_id)) {
            xdg_remove_index_locked(i);
        }
    }
    if (xdg_len == xdg_cap && !grow_table((void **)&xdg_table, &xdg_cap, sizeof(*xdg_table), "xdg_table")) {
        return;
    }
    xdg_table[xdg_len].dpy = dpy;
    xdg_table[xdg_len].xdg_id = xdg_id;
    xdg_table[xdg_len].wl_surf_id = wl_surf_id;
    xdg_table[xdg_len].configured = 0;
    xdg_len++;
    if (debug_enabled()) {
        fprintf(stderr, "[MALEOON-BRIDGE] Tracked xdg_surface#%u -> wl_surface#%u (dpy=%p, active=%d)\n",
                xdg_id, wl_surf_id, dpy, xdg_len);
    }
}

static int xdg_is_unconfigured_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    int idx = xdg_find_by_surf_locked(dpy, wl_surf_id);
    return (idx >= 0 && xdg_table[idx].configured == 0);
}

static void xdg_mark_configured_locked(struct wl_display *dpy, uint32_t xdg_id) {
    int idx = xdg_find_by_xdg_locked(dpy, xdg_id);
    if (idx >= 0) {
        xdg_table[idx].configured = 1;
    }
}

static void xdg_reset_configured_for_surf_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    int idx = xdg_find_by_surf_locked(dpy, wl_surf_id);
    if (idx >= 0) {
        if (debug_enabled() && xdg_table[idx].configured) {
            fprintf(stderr, "[MALEOON-BRIDGE] Reset xdg_surface#%u (wl_surface#%u) configured=0 after NULL commit\n",
                    xdg_table[idx].xdg_id, wl_surf_id);
        }
        xdg_table[idx].configured = 0;
    }
}

static void xdg_remove_by_xdg_locked(struct wl_display *dpy, uint32_t xdg_id) {
    for (int i = xdg_len - 1; i >= 0; i--) {
        if (xdg_table[i].xdg_id == xdg_id && dpy_match(xdg_table[i].dpy, dpy)) {
            xdg_remove_index_locked(i);
        }
    }
}

static void xdg_remove_by_surf_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    for (int i = xdg_len - 1; i >= 0; i--) {
        if (xdg_table[i].wl_surf_id == wl_surf_id && dpy_match(xdg_table[i].dpy, dpy)) {
            xdg_remove_index_locked(i);
        }
    }
}

static int surf_find_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    if (!wl_surf_id) return -1;
    for (int i = 0; i < surf_len; i++) {
        if (surf_table[i].wl_surf_id == wl_surf_id && dpy_match(surf_table[i].dpy, dpy)) {
            return i;
        }
    }
    return -1;
}

static struct surf_track_entry *surf_get_or_create_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    if (!wl_surf_id) return NULL;
    int idx = surf_find_locked(dpy, wl_surf_id);
    if (idx >= 0) return &surf_table[idx];
    if (surf_len == surf_cap && !grow_table((void **)&surf_table, &surf_cap, sizeof(*surf_table), "surf_table")) {
        return NULL;
    }
    struct surf_track_entry *e = &surf_table[surf_len++];
    e->dpy = dpy;
    e->wl_surf_id = wl_surf_id;
    e->committed_has_buffer = 0;
    e->pending_attach = SURF_ATTACH_NONE;
    e->pending_buf = NULL;
    return e;
}

static void surf_remove_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    if (!wl_surf_id) return;
    for (int i = surf_len - 1; i >= 0; i--) {
        if (surf_table[i].wl_surf_id == wl_surf_id && dpy_match(surf_table[i].dpy, dpy)) {
            surf_table[i] = surf_table[surf_len - 1];
            surf_len--;
        }
    }
}

static void buf_remove_locked(struct wl_proxy *buf) {
    if (!buf) return;
    for (int i = buf_len - 1; i >= 0; i--) {
        if (buf_table[i].buf == buf) {
            buf_table[i] = buf_table[buf_len - 1];
            buf_len--;
        }
    }
    for (int i = 0; i < surf_len; i++) {
        if (surf_table[i].pending_buf == buf) {
            surf_table[i].pending_buf = NULL;
        }
    }
}

static void buf_mark_pending_release_locked(struct wl_proxy *buf) {
    if (!buf) return;
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf && buf_table[i].orig_release) {
            buf_table[i].pending_release = 1;
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Scheduled synthetic wl_buffer.release(buf=%p dpy=%p queue=%p)\n",
                        buf, buf_table[i].dpy, buf_table[i].queue);
            }
            break;
        }
    }
}

static void buf_track_create(struct wl_proxy *buf) {
    if (!buf) return;
    struct wl_display *dpy = proxy_display(buf);
    struct wl_event_queue *(*real_get_q)(struct wl_proxy *) = wl_real("wl_proxy_get_queue");
    struct wl_event_queue *raw_q = real_get_q ? real_get_q(buf) : NULL;
    struct wl_event_queue *norm_q = normalize_queue(dpy, raw_q);

    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].dpy = dpy;
            buf_table[i].queue = norm_q;
            buf_table[i].orig_release = NULL;
            buf_table[i].orig_data = NULL;
            buf_table[i].pending_release = 0;
            pthread_mutex_unlock(&xdg_lock);
            return;
        }
    }
    if (buf_len == buf_cap && !grow_table((void **)&buf_table, &buf_cap, sizeof(*buf_table), "buf_table")) {
        pthread_mutex_unlock(&xdg_lock);
        return;
    }
    struct buf_track_entry *e = &buf_table[buf_len++];
    e->buf = buf;
    e->dpy = dpy;
    e->queue = norm_q;
    e->orig_release = NULL;
    e->orig_data = NULL;
    e->pending_release = 0;
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_track_set_queue(struct wl_proxy *buf, struct wl_event_queue *queue) {
    if (!buf) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].queue = normalize_queue(buf_table[i].dpy, queue);
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void buf_track_listener(struct wl_proxy *buf, void (**implementation)(void), void *data) {
    if (!buf || !implementation || !implementation[0]) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].orig_release = (void (*)(void *, struct wl_proxy *))implementation[0];
            buf_table[i].orig_data = data;
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static void xdg_track_destroy_proxy_locked(struct wl_proxy *proxy, const char *cls) {
    if (!proxy) return;
    buf_remove_locked(proxy);
    if (!cls) return;
    if (strcmp(cls, "xdg_surface") == 0) {
        xdg_remove_by_xdg_locked(proxy_display(proxy), proxy_id(proxy));
    } else if (strcmp(cls, "wl_surface") == 0) {
        struct wl_display *dpy = proxy_display(proxy);
        uint32_t sid = proxy_id(proxy);
        xdg_remove_by_surf_locked(dpy, sid);
        surf_remove_locked(dpy, sid);
    }
}

static void xdg_track_purge_display(struct wl_display *dpy) {
    if (!dpy) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = xdg_len - 1; i >= 0; i--) {
        if (xdg_table[i].dpy == dpy) xdg_remove_index_locked(i);
    }
    for (int i = surf_len - 1; i >= 0; i--) {
        if (surf_table[i].dpy == dpy) {
            surf_table[i] = surf_table[surf_len - 1];
            surf_len--;
        }
    }
    for (int i = buf_len - 1; i >= 0; i--) {
        if (buf_table[i].dpy == dpy) {
            buf_table[i] = buf_table[buf_len - 1];
            buf_len--;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

static int buf_flush_pending_releases(struct wl_display *display, struct wl_event_queue *queue) {
    struct wl_event_queue *norm_q = normalize_queue(display, queue);
    int total = 0;

    for (;;) {
        struct wl_proxy *cbs_buf[16];
        void (*cbs_fn[16])(void *, struct wl_proxy *);
        void *cbs_data[16];
        int count = 0;

        pthread_mutex_lock(&xdg_lock);
        for (int i = 0; i < buf_len && count < 16; i++) {
            if (buf_table[i].pending_release && buf_table[i].orig_release &&
                buf_table[i].queue == norm_q && dpy_match(buf_table[i].dpy, display)) {
                buf_table[i].pending_release = 0;
                cbs_buf[count] = buf_table[i].buf;
                cbs_fn[count] = buf_table[i].orig_release;
                cbs_data[count] = buf_table[i].orig_data;
                count++;
            }
        }
        pthread_mutex_unlock(&xdg_lock);

        if (count == 0) break;
        for (int i = 0; i < count; i++) {
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Delivering synthetic wl_buffer.release(buf=%p queue=%p)\n",
                        cbs_buf[i], norm_q);
            }
            cbs_fn[i](cbs_data[i], cbs_buf[i]);
        }
        total += count;
    }
    return total;
}

int wl_display_dispatch_queue_pending(struct wl_display *display, struct wl_event_queue *queue) {
    int (*real_fn)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue_pending");
    int r = real_fn ? real_fn(display, queue) : -1;
    int f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

int wl_display_dispatch_pending(struct wl_display *display) {
    int (*real_fn)(struct wl_display *) = wl_real("wl_display_dispatch_pending");
    int r = real_fn ? real_fn(display) : -1;
    int f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
}

int wl_display_dispatch_queue(struct wl_display *display, struct wl_event_queue *queue) {
    int f = buf_flush_pending_releases(display, queue);
    if (f > 0) {
        int (*real_pend)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue_pending");
        int r = real_pend ? real_pend(display, queue) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int (*real_fn)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue");
    int r = real_fn ? real_fn(display, queue) : -1;
    f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

int wl_display_dispatch(struct wl_display *display) {
    int f = buf_flush_pending_releases(display, NULL);
    if (f > 0) {
        int (*real_pend)(struct wl_display *) = wl_real("wl_display_dispatch_pending");
        int r = real_pend ? real_pend(display) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int (*real_fn)(struct wl_display *) = wl_real("wl_display_dispatch");
    int r = real_fn ? real_fn(display) : -1;
    f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
}

int wl_display_dispatch_queue_timeout(struct wl_display *display, struct wl_event_queue *queue,
                                      const struct timespec *timeout) {
    int f = buf_flush_pending_releases(display, queue);
    if (f > 0) {
        int (*real_pend)(struct wl_display *, struct wl_event_queue *) = wl_real("wl_display_dispatch_queue_pending");
        int r = real_pend ? real_pend(display, queue) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int (*real_fn)(struct wl_display *, struct wl_event_queue *, const struct timespec *) =
        wl_real("wl_display_dispatch_queue_timeout");
    int r = real_fn ? real_fn(display, queue, timeout) : -1;
    f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

int wl_display_dispatch_timeout(struct wl_display *display, const struct timespec *timeout) {
    int f = buf_flush_pending_releases(display, NULL);
    if (f > 0) {
        int (*real_pend)(struct wl_display *) = wl_real("wl_display_dispatch_pending");
        int r = real_pend ? real_pend(display) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int (*real_fn)(struct wl_display *, const struct timespec *) = wl_real("wl_display_dispatch_timeout");
    int r = real_fn ? real_fn(display, timeout) : -1;
    f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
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
    const char *cls = proxy_class(proxy);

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
    const char *cls = proxy_class(proxy);
    pthread_mutex_lock(&xdg_lock);
    xdg_track_destroy_proxy_locked(proxy, cls);
    pthread_mutex_unlock(&xdg_lock);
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
    const struct wl_interface *piface = proxy_interface(proxy);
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

static uint32_t proxy_version(struct wl_proxy *proxy) {
    if (!proxy) return 0;
    uint32_t (*fn)(struct wl_proxy *) = wl_real("wl_proxy_get_version");
    return fn ? fn(proxy) : 0;
}

/* ==================== Part 3: Unified guarded Wayland marshal core ==================== */
enum marshal_kind {
    MARSHAL_ARRAY_NOFLAGS = 0,
    MARSHAL_ARRAY_FLAGS = 1,
    MARSHAL_ARRAY_CONSTRUCTOR = 2,
    MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED = 3,
};

static __thread int g_in_bridge_marshal = 0;

static struct wl_proxy *invoke_real_marshal(enum marshal_kind kind,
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

    struct wl_proxy *(*real_maf)(struct wl_proxy *, uint32_t, const struct wl_interface *,
                                 uint32_t, uint32_t, union wl_argument *) =
        wl_real("wl_proxy_marshal_array_flags");
    if (real_maf) {
        uint32_t ver = (kind == MARSHAL_ARRAY_FLAGS || kind == MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED)
                           ? version
                           : proxy_version(proxy);
        uint32_t fl = (kind == MARSHAL_ARRAY_FLAGS) ? flags : 0U;
        const struct wl_interface *iface = (kind == MARSHAL_ARRAY_NOFLAGS) ? NULL : interface;
        ret = real_maf(proxy, opcode, iface, ver, fl, args);
        g_in_bridge_marshal--;
        return ret;
    }

    switch (kind) {
        case MARSHAL_ARRAY_NOFLAGS: {
            void (*fn)(struct wl_proxy *, uint32_t, union wl_argument *) = wl_real("wl_proxy_marshal_array");
            if (fn) fn(proxy, opcode, args);
            break;
        }
        case MARSHAL_ARRAY_FLAGS:
            break;
        case MARSHAL_ARRAY_CONSTRUCTOR: {
            struct wl_proxy *(*fn)(struct wl_proxy *, uint32_t, union wl_argument *,
                                   const struct wl_interface *) =
                wl_real("wl_proxy_marshal_array_constructor");
            if (fn) ret = fn(proxy, opcode, args, interface);
            break;
        }
        case MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED: {
            struct wl_proxy *(*fn)(struct wl_proxy *, uint32_t, union wl_argument *,
                                   const struct wl_interface *, uint32_t) =
                wl_real("wl_proxy_marshal_array_constructor_versioned");
            if (fn) ret = fn(proxy, opcode, args, interface, version);
            break;
        }
    }
    g_in_bridge_marshal--;
    return ret;
}

static struct wl_proxy *bridge_marshal_core(enum marshal_kind kind,
                                            struct wl_proxy *proxy, uint32_t opcode,
                                            const struct wl_interface *interface,
                                            uint32_t version, uint32_t flags,
                                            union wl_argument *args) {
    if (!proxy || is_proxy_destroyed(proxy)) return NULL;

    /* Guard against any internal libwayland-client PLT re-entry on the same thread */
    if (g_in_bridge_marshal > 0) {
        return invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
    }

    if (is_fake_proxy(proxy)) {
        if (opcode == 0 && args && (kind == MARSHAL_ARRAY_CONSTRUCTOR ||
                                    kind == MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED ||
                                    kind == MARSHAL_ARRAY_FLAGS)) {
            return translate_create_buffer((struct fake_maleoon_proxy *)proxy,
                                           args[1].i, args[2].i, args[3].u, args[4].u,
                                           args[5].u, args[6].u, args[7].h);
        }
        if (debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] Swallowed maleoon_buffer_sharing opcode=%u\n", opcode);
        }
        return NULL;
    }

    const char *cls = proxy_class(proxy);

    /* Handle wl_registry.bind for synthetic maleoon_buffer_sharing global */
    if (cls && strcmp(cls, "wl_registry") == 0 && opcode == 0) {
        if ((interface && interface->name && strcmp(interface->name, "maleoon_buffer_sharing") == 0) ||
            (args && (args[0].u == FAKE_MALEOON_GLOBAL_NAME ||
                      (args[1].s && strcmp(args[1].s, "maleoon_buffer_sharing") == 0)))) {
            return create_fake_maleoon_proxy(proxy);
        }
    }

    int orig_destroy = (kind == MARSHAL_ARRAY_FLAGS && (flags & WL_MARSHAL_FLAG_DESTROY));
    if (orig_destroy) {
        remove_reg_wrap(proxy);
        if (proxy_defer_destroy_if_referenced(proxy)) {
            flags &= ~WL_MARSHAL_FLAG_DESTROY;
        }
    }

    int is_wl_surf = (cls && strcmp(cls, "wl_surface") == 0);
    int is_xdg_surf = (cls && strcmp(cls, "xdg_surface") == 0);
    int is_wl_buf = (cls && strcmp(cls, "wl_buffer") == 0);
    int is_xdg_create = ((cls && strcmp(cls, "xdg_wm_base") == 0 && opcode == 2) ||
                         (interface && interface->name &&
                          strcmp(interface->name, "xdg_surface") == 0 && opcode == 2));

    /* 1. wl_surface.attach(buffer, x, y) */
    if (is_wl_surf && opcode == 1) {
        struct wl_display *dpy = proxy_display(proxy);
        uint32_t sid = proxy_id(proxy);
        struct wl_proxy *buf = args ? (struct wl_proxy *)args[0].o : NULL;

        pthread_mutex_lock(&xdg_lock);
        if (buf != NULL && xdg_is_unconfigured_locked(dpy, sid)) {
            if (debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Guarded premature wl_surface#%u.attach(buf=%p) before xdg_surface.ack_configure\n",
                        sid, buf);
            }
            buf_mark_pending_release_locked(buf);
            pthread_mutex_unlock(&xdg_lock);
            return NULL;
        }
        struct surf_track_entry *se = surf_get_or_create_locked(dpy, sid);
        if (se) {
            se->pending_attach = buf ? SURF_ATTACH_NONNULL : SURF_ATTACH_NULL;
            se->pending_buf = buf;
        }
        struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        pthread_mutex_unlock(&xdg_lock);
        return ret;
    }

    /* 2. wl_surface.commit() */
    if (is_wl_surf && opcode == 6) {
        struct wl_display *dpy = proxy_display(proxy);
        uint32_t sid = proxy_id(proxy);

        pthread_mutex_lock(&xdg_lock);
        int unconf = xdg_is_unconfigured_locked(dpy, sid);
        int sidx = surf_find_locked(dpy, sid);
        if (unconf) {
            if (sidx >= 0 && (surf_table[sidx].committed_has_buffer ||
                              surf_table[sidx].pending_attach == SURF_ATTACH_NONNULL)) {
                if (surf_table[sidx].pending_attach == SURF_ATTACH_NONNULL && surf_table[sidx].pending_buf) {
                    buf_mark_pending_release_locked(surf_table[sidx].pending_buf);
                }
                union wl_argument null_attach[3];
                null_attach[0].o = NULL;
                null_attach[1].i = 0;
                null_attach[2].i = 0;
                (void)invoke_real_marshal(MARSHAL_ARRAY_NOFLAGS, proxy, 1 /* wl_surface.attach */,
                                          NULL, 0, 0, null_attach);
                if (debug_enabled()) {
                    fprintf(stderr, "[MALEOON-BRIDGE] Cleared stale buffer on unconfigured wl_surface#%u before commit\n", sid);
                }
                surf_table[sidx].committed_has_buffer = 0;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
            } else if (sidx >= 0 && surf_table[sidx].pending_attach == SURF_ATTACH_NULL) {
                surf_table[sidx].committed_has_buffer = 0;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
            }
            struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
            pthread_mutex_unlock(&xdg_lock);
            return ret;
        }

        struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        if (sidx >= 0) {
            if (surf_table[sidx].pending_attach == SURF_ATTACH_NONNULL) {
                surf_table[sidx].committed_has_buffer = 1;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
            } else if (surf_table[sidx].pending_attach == SURF_ATTACH_NULL) {
                surf_table[sidx].committed_has_buffer = 0;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
                /* Unmapping via NULL buffer resets KWin/wlroots xdg_surface configured state */
                xdg_reset_configured_for_surf_locked(dpy, sid);
            }
        }
        pthread_mutex_unlock(&xdg_lock);
        return ret;
    }

    /* 3. xdg_surface.ack_configure(serial) */
    if (is_xdg_surf && opcode == 4) {
        struct wl_display *dpy = proxy_display(proxy);
        uint32_t xid = proxy_id(proxy);
        pthread_mutex_lock(&xdg_lock);
        struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        xdg_mark_configured_locked(dpy, xid);
        pthread_mutex_unlock(&xdg_lock);
        return ret;
    }

    /* 4. xdg_wm_base.get_xdg_surface(id, wl_surface) */
    if (is_xdg_create) {
        pthread_mutex_lock(&xdg_lock);
        struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        if (ret && args && args[1].o != NULL) {
            struct wl_proxy *wl_surf = (struct wl_proxy *)args[1].o;
            struct wl_display *dpy = proxy_display(ret);
            if (!dpy) dpy = proxy_display(wl_surf);
            xdg_create_locked(dpy, proxy_id(ret), proxy_id(wl_surf));
        }
        pthread_mutex_unlock(&xdg_lock);
        return ret;
    }

    /* 5. Destructors for tracked objects */
    if ((is_xdg_surf && opcode == 0) || (is_wl_surf && opcode == 0) || (is_wl_buf && opcode == 0) ||
        orig_destroy) {
        pthread_mutex_lock(&xdg_lock);
        xdg_track_destroy_proxy_locked(proxy, cls);
        struct wl_proxy *ret = invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        pthread_mutex_unlock(&xdg_lock);
        return ret;
    }

    return invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
}

struct wl_proxy *wl_proxy_marshal_array_flags(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface,
                                              uint32_t version, uint32_t flags,
                                              union wl_argument *args) {
    return bridge_marshal_core(MARSHAL_ARRAY_FLAGS, proxy, opcode, interface, version, flags, args);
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
    return bridge_marshal_core(MARSHAL_ARRAY_FLAGS, proxy, opcode, interface, version, flags, args);
}

struct wl_proxy *wl_proxy_marshal_array_constructor_versioned(struct wl_proxy *proxy, uint32_t opcode,
                                                              union wl_argument *args,
                                                              const struct wl_interface *interface,
                                                              uint32_t version) {
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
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
    const char *cls = proxy_class(proxy);
    if (cls && strcmp(cls, "wl_registry") == 0 && opcode == 0) {
        union wl_argument args[4];
        args[0].u = va_arg(ap, uint32_t);
        args[1].s = va_arg(ap, const char *);
        args[2].u = va_arg(ap, uint32_t);
        args[3].o = va_arg(ap, void *);
        va_end(ap);
        return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
    }
    union wl_argument args[20];
    memset(args, 0, sizeof(args));
    unpack_wl_args(proxy, opcode, ap, args);
    va_end(ap);
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR_VERSIONED, proxy, opcode, interface, version, 0, args);
}

struct wl_proxy *wl_proxy_marshal_array_constructor(struct wl_proxy *proxy, uint32_t opcode,
                                                    union wl_argument *args,
                                                    const struct wl_interface *interface) {
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR, proxy, opcode, interface, 0, 0, args);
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
    return bridge_marshal_core(MARSHAL_ARRAY_CONSTRUCTOR, proxy, opcode, interface, 0, 0, args);
}

void wl_proxy_marshal_array(struct wl_proxy *proxy, uint32_t opcode, union wl_argument *args) {
    (void)bridge_marshal_core(MARSHAL_ARRAY_NOFLAGS, proxy, opcode, NULL, 0, 0, args);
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
    (void)bridge_marshal_core(MARSHAL_ARRAY_NOFLAGS, proxy, opcode, NULL, 0, 0, args);
}
