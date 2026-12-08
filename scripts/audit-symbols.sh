#!/usr/bin/env bash
# Audit exported symbols of system Mesa/GLVND libgbm, libEGL, libwayland-egl
# against Maleoon 910 libGFX_hisi + open-source compatibility shims.
# MIT License — maleoon910-wayland-compat
set -euo pipefail

ROOT=""
SHIM_DIR=""
HISI_LIB=""

while [ $# -gt 0 ]; do
    case "$1" in
        --root) ROOT="${2%/}"; shift 2 ;;
        --shim-dir) SHIM_DIR="$2"; shift 2 ;;
        --hisi-lib) HISI_LIB="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: $0 [--root <sysroot>] [--shim-dir <dir>] [--hisi-lib <path>]"
            exit 0
            ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

[ -n "$SHIM_DIR" ] || SHIM_DIR="${ROOT}/usr/lib64/maleoon910-gles"
[ -n "$HISI_LIB" ] || HISI_LIB="${ROOT}/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0"

if [ ! -f "$HISI_LIB" ]; then
    echo "ERROR: libGFX_hisi not found at $HISI_LIB" >&2
    exit 1
fi

SYS_LIBDIR="${ROOT}/usr/lib64"
[ -d "$SYS_LIBDIR" ] || SYS_LIBDIR="${ROOT}/usr/lib/aarch64-linux-gnu"

python3 - "$SYS_LIBDIR" "$SHIM_DIR" "$HISI_LIB" << 'PYEOF'
import os, subprocess, sys

sys_libdir, shim_dir, hisi_lib = sys.argv[1:4]

def exported_syms(path):
    if not os.path.exists(path):
        return None
    out = subprocess.check_output(["nm", "-D", "--defined-only", path], text=True, stderr=subprocess.DEVNULL)
    res = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[1] in ("T", "W", "D", "B", "R"):
            name = parts[2].split("@")[0]
            if not name.startswith("_"):
                res.add(name)
    return res

hisi = exported_syms(hisi_lib) or set()
total_missing = 0

checks = [
    ("libgbm.so.1", "gbm_"),
    ("libEGL.so.1", "egl"),
    ("libwayland-egl.so.1", "wl_egl_"),
]

for soname, prefix in checks:
    sys_path = os.path.join(sys_libdir, soname)
    shim_path = os.path.join(shim_dir, soname)
    sys_s = exported_syms(sys_path)
    shim_s = exported_syms(shim_path)
    if sys_s is None:
        print(f"[SKIP] {soname}: system library not found at {sys_path}")
        continue
    if shim_s is None:
        print(f"[FAIL] {soname}: shim not found at {shim_path}")
        total_missing += 1
        continue
    sys_api = {s for s in sys_s if s.startswith(prefix)}
    our_api = {s for s in (hisi | shim_s) if s.startswith(prefix)}
    missing = sorted(sys_api - our_api)
    status = "OK" if not missing else "GAP"
    print(f"[{status}] {soname}: system={len(sys_api)} covered={len(sys_api & our_api)} missing={len(missing)}")
    for m in missing:
        print(f"    missing: {m}")
    total_missing += len(missing)

sys.exit(0 if total_missing == 0 else 1)
PYEOF
