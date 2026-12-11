/*
 * MIT License — maleoon910-wayland-compat
 *
 * xdg_surface configure state guard & synthetic wl_buffer.release reclamation.
 *
 * libGFX_hisi dispatches wl_surface.attach + commit asynchronously from a
 * background worker thread (~5-10 ms after eglSwapBuffers returns).
 * When a toolkit (notably KDE plasmashell notifications / tray popups) hides,
 * unmaps, or destroys & recreates an xdg_surface on the same wl_surface while
 * a previous frame is still in flight, KWin terminates the client with:
 *   "xdg_surface#N: error 3: attached a buffer before configure event"
 *
 * Key guarantees:
 * 1. Keyed by Wayland object identity (wl_display*, wl_proxy_get_id) rather than
 *    raw wl_proxy* pointers, so Qt6 wl_proxy_create_wrapper() proxies are matched.
 * 2. Transitions to configured=1 ONLY on xdg_surface.ack_configure (matching both
 *    KWin 6 configureAcknowledged and wlroots strictness) without wrapping listeners.
 * 3. Tracks per-wl_surface committed/pending buffer state: NULL-buffer commits
 *    reset configured=0, and stale async buffers are cleared before unconfigured
 *    commits.
 * 4. Serializes guard checks and wire writes under xdg_lock.
 * 5. Reclaims dropped wl_buffers safely on their owning wl_event_queue (with a
 *    lock-free atomic fast path when no synthetic releases are pending).
 */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#include "wl_bridge_internal.h"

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

static int g_buf_count = 0;
static int g_pending_release_count = 0;

static pthread_mutex_t xdg_lock = PTHREAD_MUTEX_INITIALIZER;

static struct wl_event_queue *normalize_queue(struct wl_display *dpy, struct wl_event_queue *q) {
    if (!q || !dpy) return q;
    const struct wl_real_api *api = wl_bridge_api();
    struct wl_event_queue *def_q = api->proxy_get_queue ? api->proxy_get_queue((struct wl_proxy *)dpy) : NULL;
    return (def_q && q == def_q) ? NULL : q;
}

static int grow_table(void **ptr, int *cap, size_t elem_size, const char *name) {
    if (*cap >= TRACK_MAX_CAP) {
        if (maleoon_debug_enabled()) {
            fprintf(stderr, "[MALEOON-BRIDGE] WARNING: %s full (%d entries), dropping new tracking entry\n",
                    name, *cap);
        }
        return 0;
    }
    int new_cap = (*cap == 0) ? TRACK_INIT_CAP : (*cap * 2);
    if (new_cap > TRACK_MAX_CAP) new_cap = TRACK_MAX_CAP;
    void *np = realloc(*ptr, (size_t)new_cap * elem_size);
    if (!np) {
        if (maleoon_debug_enabled()) {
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
    if (maleoon_debug_enabled()) {
        fprintf(stderr, "[MALEOON-BRIDGE] Tracked xdg_surface#%u -> wl_surface#%u (dpy=%p, active=%d)\n",
                xdg_id, wl_surf_id, (void *)dpy, xdg_len);
    }
}

static int xdg_is_unconfigured_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    int idx = xdg_find_by_surf_locked(dpy, wl_surf_id);
    return (idx >= 0 && xdg_table[idx].configured == 0);
}

static void xdg_mark_configured_locked(struct wl_display *dpy, uint32_t xdg_id) {
    int idx = xdg_find_by_xdg_locked(dpy, xdg_id);
    if (idx >= 0) xdg_table[idx].configured = 1;
}

static void xdg_reset_configured_for_surf_locked(struct wl_display *dpy, uint32_t wl_surf_id) {
    int idx = xdg_find_by_surf_locked(dpy, wl_surf_id);
    if (idx >= 0) {
        if (maleoon_debug_enabled() && xdg_table[idx].configured) {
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

static void buf_remove_index_locked(int idx) {
    if (idx < 0 || idx >= buf_len) return;
    if (buf_table[idx].pending_release && g_pending_release_count > 0) {
        __atomic_store_n(&g_pending_release_count, g_pending_release_count - 1, __ATOMIC_RELEASE);
    }
    buf_table[idx] = buf_table[buf_len - 1];
    buf_len--;
    __atomic_store_n(&g_buf_count, buf_len, __ATOMIC_RELEASE);
}

static void buf_remove_locked(struct wl_proxy *buf) {
    if (!buf) return;
    for (int i = buf_len - 1; i >= 0; i--) {
        if (buf_table[i].buf == buf) {
            buf_remove_index_locked(i);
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
            if (!buf_table[i].pending_release) {
                buf_table[i].pending_release = 1;
                __atomic_store_n(&g_pending_release_count, g_pending_release_count + 1, __ATOMIC_RELEASE);
            }
            if (maleoon_debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Scheduled synthetic wl_buffer.release(buf=%p dpy=%p queue=%p)\n",
                        (void *)buf, (void *)buf_table[i].dpy, (void *)buf_table[i].queue);
            }
            break;
        }
    }
}

void wl_bridge_buf_track_create(struct wl_proxy *buf) {
    if (!buf) return;
    struct wl_display *dpy = wl_bridge_proxy_display(buf);
    const struct wl_real_api *api = wl_bridge_api();
    struct wl_event_queue *raw_q = api->proxy_get_queue ? api->proxy_get_queue(buf) : NULL;
    struct wl_event_queue *norm_q = normalize_queue(dpy, raw_q);

    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf) {
            if (buf_table[i].pending_release && g_pending_release_count > 0) {
                __atomic_store_n(&g_pending_release_count, g_pending_release_count - 1, __ATOMIC_RELEASE);
            }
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
    __atomic_store_n(&g_buf_count, buf_len, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&xdg_lock);
}

void wl_bridge_buf_track_set_queue(struct wl_proxy *buf, struct wl_event_queue *queue) {
    if (!buf || __atomic_load_n(&g_buf_count, __ATOMIC_ACQUIRE) == 0) return;
    pthread_mutex_lock(&xdg_lock);
    for (int i = 0; i < buf_len; i++) {
        if (buf_table[i].buf == buf) {
            buf_table[i].queue = normalize_queue(buf_table[i].dpy, queue);
            break;
        }
    }
    pthread_mutex_unlock(&xdg_lock);
}

void wl_bridge_buf_track_listener(struct wl_proxy *buf, void (**implementation)(void), void *data) {
    if (!buf || !implementation || !implementation[0]) return;
    if (__atomic_load_n(&g_buf_count, __ATOMIC_ACQUIRE) == 0) return;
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
        xdg_remove_by_xdg_locked(wl_bridge_proxy_display(proxy), wl_bridge_proxy_id(proxy));
    } else if (strcmp(cls, "wl_surface") == 0) {
        struct wl_display *dpy = wl_bridge_proxy_display(proxy);
        uint32_t sid = wl_bridge_proxy_id(proxy);
        xdg_remove_by_surf_locked(dpy, sid);
        surf_remove_locked(dpy, sid);
    }
}

void wl_bridge_xdg_on_proxy_destroy(struct wl_proxy *proxy, const char *cls) {
    if (!proxy) return;
    pthread_mutex_lock(&xdg_lock);
    xdg_track_destroy_proxy_locked(proxy, cls);
    pthread_mutex_unlock(&xdg_lock);
}

void wl_bridge_xdg_purge_display(struct wl_display *dpy) {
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
        if (buf_table[i].dpy == dpy) buf_remove_index_locked(i);
    }
    pthread_mutex_unlock(&xdg_lock);
}

int wl_bridge_xdg_handle_marshal(enum marshal_kind kind,
                                 struct wl_proxy *proxy, uint32_t opcode,
                                 const struct wl_interface *interface,
                                 uint32_t version, uint32_t flags,
                                 union wl_argument *args,
                                 const char *cls, int orig_destroy,
                                 struct wl_proxy **ret_out) {
    int is_wl_surf = (cls && strcmp(cls, "wl_surface") == 0);
    int is_xdg_surf = (cls && strcmp(cls, "xdg_surface") == 0);
    int is_wl_buf = (cls && strcmp(cls, "wl_buffer") == 0);
    int is_xdg_create = ((cls && strcmp(cls, "xdg_wm_base") == 0 && opcode == 2) ||
                         (interface && interface->name &&
                          strcmp(interface->name, "xdg_surface") == 0 && opcode == 2));

    /* 1. wl_surface.attach(buffer, x, y) */
    if (is_wl_surf && opcode == 1) {
        struct wl_display *dpy = wl_bridge_proxy_display(proxy);
        uint32_t sid = wl_bridge_proxy_id(proxy);
        struct wl_proxy *buf = args ? (struct wl_proxy *)args[0].o : NULL;

        pthread_mutex_lock(&xdg_lock);
        if (buf != NULL && xdg_is_unconfigured_locked(dpy, sid)) {
            if (maleoon_debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Guarded premature wl_surface#%u.attach(buf=%p) before xdg_surface.ack_configure\n",
                        sid, (void *)buf);
            }
            buf_mark_pending_release_locked(buf);
            pthread_mutex_unlock(&xdg_lock);
            *ret_out = NULL;
            return 1;
        }
        struct surf_track_entry *se = surf_get_or_create_locked(dpy, sid);
        if (se) {
            se->pending_attach = buf ? SURF_ATTACH_NONNULL : SURF_ATTACH_NULL;
            se->pending_buf = buf;
        }
        *ret_out = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        pthread_mutex_unlock(&xdg_lock);
        return 1;
    }

    /* 2. wl_surface.commit() */
    if (is_wl_surf && opcode == 6) {
        struct wl_display *dpy = wl_bridge_proxy_display(proxy);
        uint32_t sid = wl_bridge_proxy_id(proxy);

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
                (void)wl_bridge_invoke_real_marshal(MARSHAL_ARRAY_NOFLAGS, proxy, 1 /* wl_surface.attach */,
                                                    NULL, 0, 0, null_attach);
                if (maleoon_debug_enabled()) {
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
            *ret_out = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
            pthread_mutex_unlock(&xdg_lock);
            return 1;
        }

        *ret_out = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        if (sidx >= 0) {
            if (surf_table[sidx].pending_attach == SURF_ATTACH_NONNULL) {
                surf_table[sidx].committed_has_buffer = 1;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
            } else if (surf_table[sidx].pending_attach == SURF_ATTACH_NULL) {
                surf_table[sidx].committed_has_buffer = 0;
                surf_table[sidx].pending_attach = SURF_ATTACH_NONE;
                surf_table[sidx].pending_buf = NULL;
                xdg_reset_configured_for_surf_locked(dpy, sid);
            }
        }
        pthread_mutex_unlock(&xdg_lock);
        return 1;
    }

    /* 3. xdg_surface.ack_configure(serial) */
    if (is_xdg_surf && opcode == 4) {
        struct wl_display *dpy = wl_bridge_proxy_display(proxy);
        uint32_t xid = wl_bridge_proxy_id(proxy);
        pthread_mutex_lock(&xdg_lock);
        *ret_out = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        xdg_mark_configured_locked(dpy, xid);
        pthread_mutex_unlock(&xdg_lock);
        return 1;
    }

    /* 4. xdg_wm_base.get_xdg_surface(id, wl_surface) */
    if (is_xdg_create) {
        pthread_mutex_lock(&xdg_lock);
        struct wl_proxy *ret = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        if (ret && args && args[1].o != NULL) {
            struct wl_proxy *wl_surf = (struct wl_proxy *)args[1].o;
            struct wl_display *dpy = wl_bridge_proxy_display(ret);
            if (!dpy) dpy = wl_bridge_proxy_display(wl_surf);
            xdg_create_locked(dpy, wl_bridge_proxy_id(ret), wl_bridge_proxy_id(wl_surf));
        }
        pthread_mutex_unlock(&xdg_lock);
        *ret_out = ret;
        return 1;
    }

    /* 5. Destructors for tracked objects */
    if ((is_xdg_surf && opcode == 0) || (is_wl_surf && opcode == 0) || (is_wl_buf && opcode == 0) ||
        orig_destroy) {
        pthread_mutex_lock(&xdg_lock);
        xdg_track_destroy_proxy_locked(proxy, cls);
        *ret_out = wl_bridge_invoke_real_marshal(kind, proxy, opcode, interface, version, flags, args);
        pthread_mutex_unlock(&xdg_lock);
        return 1;
    }

    return 0;
}

static int buf_flush_pending_releases(struct wl_display *display, struct wl_event_queue *queue) {
    /* Lock-free O(1) fast path: almost all dispatches have zero synthetic releases pending. */
    if (__atomic_load_n(&g_pending_release_count, __ATOMIC_ACQUIRE) == 0) return 0;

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
                if (g_pending_release_count > 0) {
                    __atomic_store_n(&g_pending_release_count, g_pending_release_count - 1, __ATOMIC_RELEASE);
                }
                cbs_buf[count] = buf_table[i].buf;
                cbs_fn[count] = buf_table[i].orig_release;
                cbs_data[count] = buf_table[i].orig_data;
                count++;
            }
        }
        pthread_mutex_unlock(&xdg_lock);

        if (count == 0) break;
        for (int i = 0; i < count; i++) {
            if (maleoon_debug_enabled()) {
                fprintf(stderr, "[MALEOON-BRIDGE] Delivering synthetic wl_buffer.release(buf=%p queue=%p)\n",
                        (void *)cbs_buf[i], (void *)norm_q);
            }
            cbs_fn[i](cbs_data[i], cbs_buf[i]);
        }
        total += count;
    }
    return total;
}

/* ==================== Interposed wl_display_dispatch* family ==================== */
__attribute__((visibility("default")))
int wl_display_dispatch_queue_pending(struct wl_display *display, struct wl_event_queue *queue) {
    const struct wl_real_api *api = wl_bridge_api();
    int r = api->display_dispatch_queue_pending ? api->display_dispatch_queue_pending(display, queue) : -1;
    int f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

__attribute__((visibility("default")))
int wl_display_dispatch_pending(struct wl_display *display) {
    const struct wl_real_api *api = wl_bridge_api();
    int r = api->display_dispatch_pending ? api->display_dispatch_pending(display) : -1;
    int f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
}

__attribute__((visibility("default")))
int wl_display_dispatch_queue(struct wl_display *display, struct wl_event_queue *queue) {
    const struct wl_real_api *api = wl_bridge_api();
    int f = buf_flush_pending_releases(display, queue);
    if (f > 0) {
        int r = api->display_dispatch_queue_pending ? api->display_dispatch_queue_pending(display, queue) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int r = api->display_dispatch_queue ? api->display_dispatch_queue(display, queue) : -1;
    f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

__attribute__((visibility("default")))
int wl_display_dispatch(struct wl_display *display) {
    const struct wl_real_api *api = wl_bridge_api();
    int f = buf_flush_pending_releases(display, NULL);
    if (f > 0) {
        int r = api->display_dispatch_pending ? api->display_dispatch_pending(display) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int r = api->display_dispatch ? api->display_dispatch(display) : -1;
    f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
}

__attribute__((visibility("default")))
int wl_display_dispatch_queue_timeout(struct wl_display *display, struct wl_event_queue *queue,
                                      const struct timespec *timeout) {
    const struct wl_real_api *api = wl_bridge_api();
    int f = buf_flush_pending_releases(display, queue);
    if (f > 0) {
        int r = api->display_dispatch_queue_pending ? api->display_dispatch_queue_pending(display, queue) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int r = api->display_dispatch_queue_timeout ? api->display_dispatch_queue_timeout(display, queue, timeout) : -1;
    f = buf_flush_pending_releases(display, queue);
    return (r >= 0) ? (r + f) : r;
}

__attribute__((visibility("default")))
int wl_display_dispatch_timeout(struct wl_display *display, const struct timespec *timeout) {
    const struct wl_real_api *api = wl_bridge_api();
    int f = buf_flush_pending_releases(display, NULL);
    if (f > 0) {
        int r = api->display_dispatch_pending ? api->display_dispatch_pending(display) : 0;
        return (r >= 0) ? (r + f) : f;
    }
    int r = api->display_dispatch_timeout ? api->display_dispatch_timeout(display, timeout) : -1;
    f = buf_flush_pending_releases(display, NULL);
    return (r >= 0) ? (r + f) : r;
}
