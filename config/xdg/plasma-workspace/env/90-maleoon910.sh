# Maleoon 910 zero-copy Wayland protocol bridge for KDE Plasma Wayland clients
# (EGL/GLES/GL via native GLVND 10_maleoon910.json; GBM via native /usr/lib64/gbm/hisi-dpu_gbm.so)
# Rollback: remove this file.
if [ "${XDG_SESSION_TYPE:-}" = "wayland" ] && [ -e /dev/hvgr0 ] && [ -f /usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so ]; then
    case ":${LD_PRELOAD:-}:" in
        *:/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so:*) ;;
        *) export LD_PRELOAD="/usr/lib64/maleoon910-gles/libmaleoon_wl_bridge.so${LD_PRELOAD:+:$LD_PRELOAD}" ;;
    esac
    export QSG_RHI_BACKEND=opengl
fi
