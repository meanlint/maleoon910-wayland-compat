# Maleoon 910 full hardware acceleration for KDE Plasma Wayland clients
# (Zero-copy maleoon_buffer_sharing <-> zwp_linux_dmabuf_v1 HEBC 2-plane bridge)
# Rollback: remove this file.
if [ "${XDG_SESSION_TYPE:-}" = "wayland" ] && [ -e /dev/hvgr0 ] && [ -f /usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so ]; then
    case ":${LD_LIBRARY_PATH:-}:" in
        *:/usr/lib64/maleoon910-gles:*) ;;
        *) export LD_LIBRARY_PATH="/usr/lib64/maleoon910-gles${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ;;
    esac
    case ":${LD_PRELOAD:-}:" in
        *:/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so:*) ;;
        *) export LD_PRELOAD="/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so${LD_PRELOAD:+:$LD_PRELOAD}" ;;
    esac
    export QSG_RHI_BACKEND=opengl
    case " ${QTWEBENGINE_CHROMIUM_FLAGS:-} " in
        *" --disable-gpu-compositing "*) ;;
        *) export QTWEBENGINE_CHROMIUM_FLAGS="${QTWEBENGINE_CHROMIUM_FLAGS:+$QTWEBENGINE_CHROMIUM_FLAGS }--disable-gpu-compositing" ;;
    esac
fi
