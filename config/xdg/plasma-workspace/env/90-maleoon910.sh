# Maleoon 910 zero-copy Wayland protocol bridge for KDE Plasma Wayland clients
# (EGL/GLES/GL via native GLVND 10_maleoon910.json; GBM via native <libdir>/gbm/hisi-dpu_gbm.so)
# Rollback: remove this file.
if [ "${XDG_SESSION_TYPE:-}" = "wayland" ] && [ -e /dev/hvgr0 ]; then
    _maleoon_bridge=""
    for _d in /usr/lib64 /usr/lib/aarch64-linux-gnu /usr/lib; do
        if [ -f "${_d}/maleoon910-gles/libmaleoon_wl_bridge.so" ]; then
            _maleoon_bridge="${_d}/maleoon910-gles/libmaleoon_wl_bridge.so"
            break
        fi
    done
    if [ -n "$_maleoon_bridge" ]; then
        case ":${LD_PRELOAD:-}:" in
            *:"${_maleoon_bridge}":*) ;;
            *) export LD_PRELOAD="${_maleoon_bridge}${LD_PRELOAD:+:$LD_PRELOAD}" ;;
        esac
        export QSG_RHI_BACKEND=opengl
    fi
    unset _maleoon_bridge _d
fi
