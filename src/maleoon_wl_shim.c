/*
 * MIT License — maleoon910-wayland-compat
 *
 * Minimal wl_proxy_ref / wl_proxy_unref / wl_proxy_get_refcount provider for
 * processes that load libGFX_hisi.so.0.8.0 without libmaleoon_wl_bridge.so
 * preloaded (e.g. kwin_wayland and pure-GBM tools).
 */
#include "maleoon_ref_table.h"

#define WL_SHIM_TABLE_SIZE 4096U

static struct maleoon_ref_entry g_shim_entries[WL_SHIM_TABLE_SIZE];
static struct maleoon_ref_table g_shim_table =
    MALEOON_REF_TABLE_INIT(g_shim_entries, WL_SHIM_TABLE_SIZE);

__attribute__((visibility("default")))
void wl_proxy_ref(void *proxy) {
    maleoon_ref_add(&g_shim_table, proxy);
}

__attribute__((visibility("default")))
void wl_proxy_unref(void *proxy) {
    (void)maleoon_ref_sub(&g_shim_table, proxy);
}

__attribute__((visibility("default")))
int wl_proxy_get_refcount(void *proxy) {
    return maleoon_ref_get(&g_shim_table, proxy);
}
