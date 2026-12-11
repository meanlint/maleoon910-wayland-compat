#!/bin/sh
# Run a Wayland client application with the Maleoon 910 zero-copy protocol bridge.
# Useful on non-KDE Wayland compositors (GNOME, Sway, Hyprland, Labwc) where
# /etc/xdg/plasma-workspace/env/90-maleoon910.sh is not sourced automatically.
# MIT License — maleoon910-wayland-compat
if [ "$#" -eq 0 ]; then
    echo "用法: $(basename "$0") <command> [args...]" >&2
    exit 1
fi
if [ -e /dev/hvgr0 ]; then
    for _d in /usr/lib64 /usr/lib/aarch64-linux-gnu /usr/lib; do
        _b="${_d}/maleoon910-gles/libmaleoon_wl_bridge.so"
        if [ -f "$_b" ]; then
            case ":${LD_PRELOAD:-}:" in
                *:"$_b":*) ;;
                *) export LD_PRELOAD="${_b}${LD_PRELOAD:+:$LD_PRELOAD}" ;;
            esac
            export QSG_RHI_BACKEND="${QSG_RHI_BACKEND:-opengl}"
            break
        fi
    done
fi
exec "$@"
