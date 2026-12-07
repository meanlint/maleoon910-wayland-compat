#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLContext;
typedef void *EGLSurface;
typedef void *EGLImage;
typedef void *EGLSync;
typedef unsigned int EGLenum;
typedef unsigned int EGLBoolean;
typedef int32_t EGLint;
typedef intptr_t EGLAttrib;
typedef uint64_t EGLTime;
typedef void (*__eglMustCastToProperFunctionPointerType)(void);

#define EGL_NONE                   0x3038
#define EGL_OPENGL_ES_API          0x30A0
#define EGL_OPENGL_API             0x30A2
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_CONTEXT_MAJOR_VERSION  0x3098
#define EGL_PLATFORM_X11_KHR       0x31D5
#define EGL_PLATFORM_XCB_EXT       0x31DC

static void *hisi(void) {
    static void *h = NULL;
    if (!h) h = dlopen("/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0", RTLD_LAZY | RTLD_GLOBAL);
    return h;
}
#define REAL(name) dlsym(hisi(), #name)

static int dbg(void) {
    static int d = -1;
    if (d < 0) d = getenv("MALEOON_WL_DEBUG") ? 1 : 0;
    return d;
}

static int is_wl_display_ptr(void *p) {
    if (!p) return 0;
    static void *wl_disp_iface = NULL;
    static int checked = 0;
    if (!checked) {
        checked = 1;
        wl_disp_iface = dlsym(RTLD_DEFAULT, "wl_display_interface");
        if (!wl_disp_iface) {
            void *wh = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_NOLOAD);
            if (wh) wl_disp_iface = dlsym(wh, "wl_display_interface");
        }
    }
    if (!wl_disp_iface) return 0;
    return (*(void **)p == wl_disp_iface);
}

static int is_x11_display_ptr(void *p) {
    if (!p) return 0;
    if (is_wl_display_ptr(p)) return 0;
    /* Check if Qt explicitly switched to xcb (e.g., xwaylandvideobridge) */
    const char *qpa = getenv("QT_QPA_PLATFORM");
    if (qpa && strncmp(qpa, "xcb", 3) == 0) {
        return 1;
    }
    /* Check if libX11 is loaded and struct _XDisplay has proto_major_version == 11 */
    void *x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (x11) {
        uint32_t major = *(uint32_t *)((char *)p + 24);
        uint32_t minor = *(uint32_t *)((char *)p + 28);
        if (major == 11 && minor == 0) {
            return 1;
        }
    }
    return 0;
}

extern __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *procname);
extern EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config, void *win, const EGLint *attrib_list);
extern EGLSurface eglCreatePixmapSurface(EGLDisplay dpy, EGLConfig config, void *pixmap, const EGLint *attrib_list);
extern EGLImage eglCreateImageKHR(EGLDisplay dpy, EGLContext ctx, EGLenum target, void *buffer, const EGLint *attrib_list);
extern EGLBoolean eglDestroyImageKHR(EGLDisplay dpy, EGLImage image);
extern EGLSync eglCreateSyncKHR(EGLDisplay dpy, EGLenum type, const EGLint *attrib_list);
extern EGLBoolean eglDestroySyncKHR(EGLDisplay dpy, EGLSync sync);
extern EGLint eglClientWaitSyncKHR(EGLDisplay dpy, EGLSync sync, EGLint flags, EGLTime timeout);
extern EGLBoolean eglWaitSyncKHR(EGLDisplay dpy, EGLSync sync, EGLint flags);
extern EGLBoolean eglGetSyncAttribKHR(EGLDisplay dpy, EGLSync sync, EGLint attribute, EGLint *value);

static EGLint *convert_attribs(const EGLAttrib *in, EGLint *buf, size_t cap) {
    if (!in) return NULL;
    size_t i = 0;
    while (in[i] != EGL_NONE && i + 2 < cap) {
        buf[i] = (EGLint)in[i];
        buf[i + 1] = (EGLint)in[i + 1];
        i += 2;
    }
    buf[i] = EGL_NONE;
    return buf;
}

static int rejected_x11_display = 0;

static int is_xcb_mode(void) {
    const char *qpa = getenv("QT_QPA_PLATFORM");
    return (qpa && strncmp(qpa, "xcb", 3) == 0);
}

EGLDisplay eglGetDisplay(void *display_id) {
    if (display_id && is_x11_display_ptr(display_id)) {
        rejected_x11_display = 1;
        if (dbg()) fprintf(stderr, "[EGL-SHIM] eglGetDisplay(%p): rejected X11/XCB Display -> EGL_NO_DISPLAY\n", display_id);
        return NULL;
    }
    if (!display_id && (rejected_x11_display || is_xcb_mode())) {
        if (dbg()) fprintf(stderr, "[EGL-SHIM] eglGetDisplay(DEFAULT): rejected in X11/XCB mode -> EGL_NO_DISPLAY\n");
        return NULL;
    }
    EGLDisplay (*real_gd)(void *) = REAL(eglGetDisplay);
    return real_gd ? real_gd(display_id) : NULL;
}

EGLBoolean eglChooseConfig(EGLDisplay dpy, const EGLint *attribs, EGLConfig *configs, EGLint config_size, EGLint *num_config) {
    EGLBoolean (*fn)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = REAL(eglChooseConfig);
    EGLBoolean ok = fn(dpy, attribs, configs, config_size, num_config);
    if (ok && num_config && *num_config > 0) return ok;

    if (dbg()) {
        fprintf(stderr, "[EGL-SHIM] eglChooseConfig returned 0, orig attribs: ");
        if (attribs) {
            for (int i = 0; attribs[i] != EGL_NONE && i < 64; i += 2)
                fprintf(stderr, "0x%x=0x%x ", attribs[i], attribs[i+1]);
        }
        fprintf(stderr, "\n");
    }

    if (attribs) {
        EGLint patched[66];
        int j = 0;
        for (int i = 0; attribs[i] != EGL_NONE && i < 64 && j + 2 < 66; i += 2) {
            EGLint k = attribs[i], v = attribs[i+1];
            if (k == 0x3040 /* EGL_RENDERABLE_TYPE */) {
                if (v & 0x0008) v = (v & ~0x0008) | 0x0004;
                if (v == 0) v = 0x0004;
            }
            if (k == 0x3033 /* EGL_SURFACE_TYPE */) {
                v = 0x0004; /* EGL_WINDOW_BIT */
            }
            patched[j++] = k;
            patched[j++] = v;
        }
        patched[j] = EGL_NONE;
        ok = fn(dpy, patched, configs, config_size, num_config);
        if (ok && num_config && *num_config > 0) {
            if (dbg()) fprintf(stderr, "[EGL-SHIM] eglChooseConfig fallback1 succeeded: num=%d\n", *num_config);
            return ok;
        }
    }

    const EGLint minimal[] = {
        0x3033, 0x0004,
        0x3040, 0x0004,
        0x3024, 8,
        0x3023, 8,
        0x3022, 8,
        0x3021, 8,
        EGL_NONE
    };
    ok = fn(dpy, minimal, configs, config_size, num_config);
    if (dbg()) fprintf(stderr, "[EGL-SHIM] eglChooseConfig fallback2 -> ok=%u num=%d\n", ok, num_config ? *num_config : -1);
    return ok;
}

EGLContext eglCreateContext(EGLDisplay dpy, EGLConfig config, EGLContext share_context, const EGLint *attrib_list) {
    EGLContext (*real_create)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = REAL(eglCreateContext);
    EGLenum (*real_query_api)(void) = REAL(eglQueryAPI);
    EGLBoolean (*real_bind_api)(EGLenum) = REAL(eglBindAPI);
    EGLint (*real_get_err)(void) = REAL(eglGetError);

    EGLContext ctx = real_create(dpy, config, share_context, attrib_list);
    if (ctx) return ctx;

    EGLenum api = real_query_api ? real_query_api() : 0;
    if (dbg()) {
        EGLint err = real_get_err ? real_get_err() : 0;
        fprintf(stderr, "[EGL-SHIM] eglCreateContext failed (err=0x%x api=0x%x cfg=%p share=%p) attribs: ",
                err, api, config, share_context);
        if (attrib_list) {
            for (int i = 0; attrib_list[i] != EGL_NONE && i < 32; i += 2)
                fprintf(stderr, "0x%x=0x%x ", attrib_list[i], attrib_list[i+1]);
        }
        fprintf(stderr, "\n");
    }

    if (api != EGL_OPENGL_ES_API) {
        return NULL;
    }

    /* Never substitute a GLES context when caller explicitly requests a Desktop OpenGL profile
     * (e.g. Xwayland xwl_glamor_try_big_gl_api passing EGL_CONTEXT_OPENGL_PROFILE_MASK=0x30FD
     * after eglBindAPI(EGL_OPENGL_API) silently fails and leaves current API at GLES). */
    if (attrib_list) {
        for (int i = 0; attrib_list[i] != EGL_NONE && i < 32; i += 2) {
            if (attrib_list[i] == 0x30FD /* EGL_CONTEXT_OPENGL_PROFILE_MASK */) {
                if (dbg()) {
                    fprintf(stderr, "[EGL-SHIM] eglCreateContext: rejecting Desktop GL profile mask (0x30fd=0x%x)\n",
                            attrib_list[i + 1]);
                }
                return NULL;
            }
        }
    }

    EGLint major = 2;
    if (attrib_list) {
        for (int i = 0; attrib_list[i] != EGL_NONE && i < 32; i += 2) {
            if (attrib_list[i] == EGL_CONTEXT_MAJOR_VERSION) {
                major = attrib_list[i+1];
            }
        }
    }
    if (major > 3) major = 3;
    if (major < 2) major = 2;

    EGLConfig use_cfg = config;
    if (!use_cfg) {
        const EGLint minimal[] = {
            0x3033, 0x0004,
            0x3040, 0x0004,
            0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8,
            EGL_NONE
        };
        EGLint n = 0;
        EGLBoolean (*real_cc)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = REAL(eglChooseConfig);
        if (real_cc && real_cc(dpy, minimal, &use_cfg, 1, &n) && n > 0) {
            if (dbg()) fprintf(stderr, "[EGL-SHIM] eglCreateContext substituted default cfg=%p\n", use_cfg);
        }
    }

    if (real_bind_api) real_bind_api(EGL_OPENGL_ES_API);
    EGLint clean_attribs[] = { EGL_CONTEXT_CLIENT_VERSION, major, EGL_NONE };
    ctx = real_create(dpy, use_cfg, share_context, clean_attribs);
    if (!ctx && major > 2) {
        clean_attribs[1] = 2;
        ctx = real_create(dpy, use_cfg, share_context, clean_attribs);
    }
    if (dbg()) {
        fprintf(stderr, "[EGL-SHIM] eglCreateContext fallback (ES %d, cfg=%p) -> %p\n",
                clean_attribs[1], use_cfg, ctx);
    }
    return ctx;
}

EGLDisplay eglGetPlatformDisplay(EGLenum platform, void *native_display, const EGLAttrib *attrib_list) {
    if (platform == EGL_PLATFORM_X11_KHR || platform == EGL_PLATFORM_XCB_EXT) {
        rejected_x11_display = 1;
        if (dbg()) fprintf(stderr, "[EGL-SHIM] eglGetPlatformDisplay(0x%x): rejected X11/XCB platform -> EGL_NO_DISPLAY\n", platform);
        return NULL;
    }
    typedef EGLDisplay (*pfn_t)(EGLenum, void *, const EGLint *);
    pfn_t pfn = (pfn_t)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (pfn) {
        EGLint buf[64];
        return pfn(platform, native_display, convert_attribs(attrib_list, buf, 64));
    }
    return eglGetDisplay(native_display);
}

EGLSurface eglCreatePlatformWindowSurface(EGLDisplay dpy, EGLConfig config, void *native_window, const EGLAttrib *attrib_list) {
    typedef EGLSurface (*pfn_t)(EGLDisplay, EGLConfig, void *, const EGLint *);
    pfn_t pfn = (pfn_t)eglGetProcAddress("eglCreatePlatformWindowSurfaceEXT");
    EGLint buf[64];
    EGLint *a = convert_attribs(attrib_list, buf, 64);
    if (pfn) return pfn(dpy, config, native_window, a);
    return eglCreateWindowSurface(dpy, config, native_window, a);
}

EGLSurface eglCreatePlatformPixmapSurface(EGLDisplay dpy, EGLConfig config, void *native_pixmap, const EGLAttrib *attrib_list) {
    typedef EGLSurface (*pfn_t)(EGLDisplay, EGLConfig, void *, const EGLint *);
    pfn_t pfn = (pfn_t)eglGetProcAddress("eglCreatePlatformPixmapSurfaceEXT");
    EGLint buf[64];
    EGLint *a = convert_attribs(attrib_list, buf, 64);
    if (pfn) return pfn(dpy, config, native_pixmap, a);
    return eglCreatePixmapSurface(dpy, config, native_pixmap, a);
}

EGLImage eglCreateImage(EGLDisplay dpy, EGLContext ctx, EGLenum target, void *buffer, const EGLAttrib *attrib_list) {
    EGLint buf[64];
    return eglCreateImageKHR(dpy, ctx, target, buffer, convert_attribs(attrib_list, buf, 64));
}

EGLBoolean eglDestroyImage(EGLDisplay dpy, EGLImage image) {
    return eglDestroyImageKHR(dpy, image);
}

EGLSync eglCreateSync(EGLDisplay dpy, EGLenum type, const EGLAttrib *attrib_list) {
    EGLint buf[64];
    return eglCreateSyncKHR(dpy, type, convert_attribs(attrib_list, buf, 64));
}

EGLBoolean eglDestroySync(EGLDisplay dpy, EGLSync sync) {
    return eglDestroySyncKHR(dpy, sync);
}

EGLint eglClientWaitSync(EGLDisplay dpy, EGLSync sync, EGLint flags, EGLTime timeout) {
    return eglClientWaitSyncKHR(dpy, sync, flags, timeout);
}

EGLBoolean eglWaitSync(EGLDisplay dpy, EGLSync sync, EGLint flags) {
    return eglWaitSyncKHR(dpy, sync, flags);
}

EGLBoolean eglGetSyncAttrib(EGLDisplay dpy, EGLSync sync, EGLint attribute, EGLAttrib *value) {
    EGLint v = 0;
    EGLBoolean ok = eglGetSyncAttribKHR(dpy, sync, attribute, &v);
    if (ok && value) *value = (EGLAttrib)v;
    return ok;
}

__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *procname) {
    if (procname) {
        if (strcmp(procname, "eglGetDisplay") == 0) return (__eglMustCastToProperFunctionPointerType)eglGetDisplay;
        if (strcmp(procname, "eglChooseConfig") == 0) return (__eglMustCastToProperFunctionPointerType)eglChooseConfig;
        if (strcmp(procname, "eglCreateContext") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreateContext;
        if (strcmp(procname, "eglGetPlatformDisplay") == 0) return (__eglMustCastToProperFunctionPointerType)eglGetPlatformDisplay;
        if (strcmp(procname, "eglCreatePlatformWindowSurface") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreatePlatformWindowSurface;
        if (strcmp(procname, "eglCreatePlatformPixmapSurface") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreatePlatformPixmapSurface;
        if (strcmp(procname, "eglCreateImage") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreateImage;
        if (strcmp(procname, "eglDestroyImage") == 0) return (__eglMustCastToProperFunctionPointerType)eglDestroyImage;
        if (strcmp(procname, "eglCreateSync") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreateSync;
        if (strcmp(procname, "eglDestroySync") == 0) return (__eglMustCastToProperFunctionPointerType)eglDestroySync;
        if (strcmp(procname, "eglClientWaitSync") == 0) return (__eglMustCastToProperFunctionPointerType)eglClientWaitSync;
        if (strcmp(procname, "eglWaitSync") == 0) return (__eglMustCastToProperFunctionPointerType)eglWaitSync;
        if (strcmp(procname, "eglGetSyncAttrib") == 0) return (__eglMustCastToProperFunctionPointerType)eglGetSyncAttrib;
    }
    __eglMustCastToProperFunctionPointerType (*real_gpa)(const char *) = REAL(eglGetProcAddress);
    return real_gpa ? real_gpa(procname) : NULL;
}
