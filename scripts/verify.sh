#!/usr/bin/env bash
# Read-only health check for Maleoon 910 Wayland & KDE Plasma compatibility layer.
# MIT License — maleoon910-wayland-compat
set -u

PASS=0
WARN=0
FAIL=0

pass() { printf '[PASS] %s\n' "$1"; PASS=$((PASS + 1)); }
warn() { printf '[WARN] %s\n' "$1"; WARN=$((WARN + 1)); }
fail() { printf '[FAIL] %s\n' "$1"; FAIL=$((FAIL + 1)); }

echo "=== Maleoon 910 Wayland Compat Self-Check ==="

# 1. Kernel & device nodes
KVER="$(uname -r)"
echo "Kernel: $KVER"
if [ -e /dev/hvgr0 ]; then
    if [ -r /dev/hvgr0 ] && [ -w /dev/hvgr0 ]; then
        pass "/dev/hvgr0 present and read/write accessible"
    else
        fail "/dev/hvgr0 exists but is not read/write for current user ($(ls -l /dev/hvgr0))"
    fi
else
    fail "/dev/hvgr0 missing (Kirin 9000C vendor kernel required)"
fi

if [ -e /dev/dri/renderD128 ]; then
    if [ -r /dev/dri/renderD128 ] && [ -w /dev/dri/renderD128 ]; then
        pass "/dev/dri/renderD128 present and read/write accessible"
    else
        warn "/dev/dri/renderD128 not read/write for current user ($(ls -l /dev/dri/renderD128))"
    fi
else
    fail "/dev/dri/renderD128 missing"
fi

# 2. Installed blobs & shims
for f in \
    /usr/lib64/maleoon910/libGFX_hisi.so.0.8.0 \
    /usr/lib64/maleoon910/libhvgr.so \
    /vendor/firmware/jmcp_riscv_cf.bin \
    /usr/lib64/maleoon910-gles/libEGL.so.1 \
    /usr/lib64/maleoon910-gles/libGLESv2.so.2 \
    /usr/lib64/maleoon910-gles/libgbm.so.1 \
    /usr/lib64/maleoon910-gles/libwayland-egl.so.1 \
    /usr/lib64/maleoon910-gles/libmaleoon_wl_shim.so \
    /usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so; do
    if [ -f "$f" ]; then
        pass "Found $f"
    else
        fail "Missing $f"
    fi
done

# 3. kwin_wayland capability bits
if [ -x /usr/bin/kwin_wayland ]; then
    if command -v getcap >/dev/null 2>&1; then
        CAPS="$(getcap /usr/bin/kwin_wayland 2>/dev/null || true)"
        if [ -z "$CAPS" ]; then
            pass "/usr/bin/kwin_wayland has no file capabilities (LD_LIBRARY_PATH honored)"
        else
            fail "/usr/bin/kwin_wayland has capabilities ($CAPS); run: sudo setcap -r /usr/bin/kwin_wayland"
        fi
    else
        warn "getcap not installed; skipping kwin_wayland capability check"
    fi
fi

# 4. Session environment
if [ "${XDG_SESSION_TYPE:-}" = "wayland" ]; then
    pass "XDG_SESSION_TYPE=wayland"
else
    warn "XDG_SESSION_TYPE='${XDG_SESSION_TYPE:-unset}' (run inside KDE Plasma Wayland for live checks)"
fi

case ":${LD_LIBRARY_PATH:-}:" in
    *:/usr/lib64/maleoon910-gles:*) pass "LD_LIBRARY_PATH contains /usr/lib64/maleoon910-gles" ;;
    *) warn "LD_LIBRARY_PATH does not contain /usr/lib64/maleoon910-gles" ;;
esac

case ":${LD_PRELOAD:-}:" in
    *:/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so:*) pass "LD_PRELOAD contains libmaleoon_wl_bridge.so" ;;
    *) warn "LD_PRELOAD does not contain libmaleoon_wl_bridge.so" ;;
esac

# 5. Live process checks (kwin_wayland & Xwayland)
if command -v pgrep >/dev/null 2>&1; then
    KPID="$(pgrep -u "$(id -u)" -x kwin_wayland 2>/dev/null | head -n 1 || true)"
    if [ -n "$KPID" ] && [ -r "/proc/$KPID/maps" ]; then
        if grep -q 'libGFX_hisi' "/proc/$KPID/maps" 2>/dev/null; then
            pass "kwin_wayland (pid $KPID) loaded libGFX_hisi"
        else
            fail "kwin_wayland (pid $KPID) is NOT using libGFX_hisi"
        fi
    else
        warn "No readable kwin_wayland process found for current user"
    fi

    XPID="$(pgrep -u "$(id -u)" -x Xwayland 2>/dev/null | head -n 1 || true)"
    if [ -n "$XPID" ] && [ -r "/proc/$XPID/environ" ]; then
        if tr '\0' '\n' < "/proc/$XPID/environ" 2>/dev/null | grep -qx 'XWAYLAND_NO_GLAMOR=1'; then
            pass "Xwayland (pid $XPID) running with XWAYLAND_NO_GLAMOR=1 (wl_shm mode)"
        else
            warn "Xwayland (pid $XPID) does not have XWAYLAND_NO_GLAMOR=1 (24-bit X11 apps may corrupt)"
        fi
    fi
fi

# 6. Live Wayland EGL & Vulkan probes
if [ -n "${WAYLAND_DISPLAY:-}" ] && command -v eglinfo >/dev/null 2>&1; then
    EGL_OUT="$(eglinfo -p wayland 2>/dev/null || true)"
    if printf '%s\n' "$EGL_OUT" | grep -q 'Maleoon 910'; then
        pass "eglinfo -p wayland reports Maleoon 910"
    else
        fail "eglinfo -p wayland did NOT report Maleoon 910"
    fi
else
    warn "Skipping live eglinfo check (WAYLAND_DISPLAY unset or eglinfo missing)"
fi

if command -v vulkaninfo >/dev/null 2>&1; then
    if vulkaninfo --summary 2>/dev/null | grep -q 'Maleoon 910'; then
        pass "vulkaninfo reports Maleoon 910"
    else
        warn "vulkaninfo did not report Maleoon 910"
    fi
fi

echo "--- Summary: PASS=$PASS WARN=$WARN FAIL=$FAIL ---"
[ "$FAIL" -eq 0 ]
