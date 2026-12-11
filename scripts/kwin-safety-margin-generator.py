#!/usr/bin/env python3
"""
systemd user-environment-generator for Maleoon 910 / hisi-dpu on KWin >= 6.4.

MIT License — maleoon910-wayland-compat

Why this exists:
  Starting with KDE Plasma 6.4+, KWin's DrmCommitThread sleeps until
  (targetPageflipTime - m_safetyMargin) before calling drmModeAtomicCommit().
  Its default base safety margin is 1000 us (1.0 ms), which is too short for
  Huawei's 5.10 hisi-dpu async commit pipeline + hardware register latch
  deadline, causing every frame to miss vblank and locking 60 Hz displays to
  30.0 FPS.

  This generator detects the active/preferred display refresh rate at session
  start (from ~/.config/kwinoutputconfig.json, falling back to DRM connector
  modes on /dev/dri/card*) and computes:
      KWIN_DRM_OVERRIDE_SAFETY_MARGIN = clamp(round(0.36 * 1e6 / hz), 3000, 6000)
    -  60 Hz -> 6000 us (~6.9 ms effective, proven 99.74% 60 FPS on hisi-dpu)
    -  75 Hz -> 4800 us
    -  90 Hz -> 4000 us
    - 100 Hz -> 3600 us
    - 120 Hz+ -> 3000 us

  Users can always override manually via ~/.config/environment.d/*.conf.
"""
import ctypes
import glob
import json
import os
import sys


def kwin_needs_margin() -> bool:
    for pattern in (
        "/usr/lib64/libkwin.so.6.*",
        "/usr/lib/aarch64-linux-gnu/libkwin.so.6.*",
        "/usr/lib/libkwin.so.6.*",
    ):
        for path in sorted(glob.glob(pattern)):
            if os.path.isfile(path) and not os.path.islink(path):
                ver = path.rsplit("libkwin.so.", 1)[-1]
                parts = ver.split(".")
                try:
                    maj, minor = int(parts[0]), int(parts[1])
                except (ValueError, IndexError):
                    return True
                return (maj > 6) or (maj == 6 and minor >= 4)
    return False


def hz_from_kwinoutputconfig() -> float:
    cfg_home = os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config")
    cfg_path = os.path.join(cfg_home, "kwinoutputconfig.json")
    if not os.path.isfile(cfg_path):
        return 0.0
    try:
        with open(cfg_path, "r", encoding="utf-8") as f:
            data = json.load(f)
    except Exception:
        return 0.0

    max_hz = 0.0
    for block in data if isinstance(data, list) else []:
        if not isinstance(block, dict) or block.get("name") != "outputs":
            continue
        for out in block.get("data", []):
            if not isinstance(out, dict):
                continue
            conn = str(out.get("connectorName", ""))
            if conn.startswith("Virtual-"):
                continue
            mode = out.get("mode")
            if not isinstance(mode, dict):
                continue
            hz = 0.0
            if isinstance(mode.get("refreshRate"), (int, float)) and mode["refreshRate"] > 0:
                hz = mode["refreshRate"] / 1000.0
            elif isinstance(mode.get("basic"), dict):
                rr = mode["basic"].get("refreshRate")
                if isinstance(rr, (int, float)) and rr > 0:
                    hz = rr / 1000.0
            elif isinstance(mode.get("cvt"), dict):
                cvt = mode["cvt"]
                clock = cvt.get("clock", 0)
                htotal = cvt.get("htotal", 0)
                vtotal = cvt.get("vtotal", 0)
                if clock > 0 and htotal > 0 and vtotal > 0:
                    hz = (clock * 1000.0) / (htotal * vtotal)
            if 20.0 <= hz <= 480.0 and hz > max_hz:
                max_hz = hz
    return max_hz


def hz_from_drm() -> float:
    class DrmModeRes(ctypes.Structure):
        _fields_ = [
            ("count_fbs", ctypes.c_int), ("fbs", ctypes.c_void_p),
            ("count_crtcs", ctypes.c_int), ("crtcs", ctypes.c_void_p),
            ("count_connectors", ctypes.c_int), ("connectors", ctypes.POINTER(ctypes.c_uint32)),
            ("count_encoders", ctypes.c_int), ("encoders", ctypes.c_void_p),
            ("min_width", ctypes.c_uint32), ("max_width", ctypes.c_uint32),
            ("min_height", ctypes.c_uint32), ("max_height", ctypes.c_uint32),
        ]

    class DrmModeModeInfo(ctypes.Structure):
        _fields_ = [
            ("clock", ctypes.c_uint32),
            ("hdisplay", ctypes.c_uint16), ("hsync_start", ctypes.c_uint16),
            ("hsync_end", ctypes.c_uint16), ("htotal", ctypes.c_uint16),
            ("hskew", ctypes.c_uint16),
            ("vdisplay", ctypes.c_uint16), ("vsync_start", ctypes.c_uint16),
            ("vsync_end", ctypes.c_uint16), ("vtotal", ctypes.c_uint16),
            ("vscan", ctypes.c_uint16),
            ("vrefresh", ctypes.c_uint32),
            ("flags", ctypes.c_uint32), ("type", ctypes.c_uint32),
            ("name", ctypes.c_char * 32),
        ]

    class DrmModeConnector(ctypes.Structure):
        _fields_ = [
            ("connector_id", ctypes.c_uint32), ("encoder_id", ctypes.c_uint32),
            ("connector_type", ctypes.c_uint32), ("connector_type_id", ctypes.c_uint32),
            ("connection", ctypes.c_int),
            ("mmWidth", ctypes.c_uint32), ("mmHeight", ctypes.c_uint32),
            ("subpixel", ctypes.c_int),
            ("count_modes", ctypes.c_int), ("modes", ctypes.POINTER(DrmModeModeInfo)),
            ("count_props", ctypes.c_int), ("props", ctypes.c_void_p),
            ("prop_values", ctypes.c_void_p),
            ("count_encoders", ctypes.c_int), ("encoders", ctypes.c_void_p),
        ]

    try:
        libdrm = ctypes.CDLL("libdrm.so.2")
    except OSError:
        return 0.0

    libdrm.drmModeGetResources.argtypes = [ctypes.c_int]
    libdrm.drmModeGetResources.restype = ctypes.POINTER(DrmModeRes)
    libdrm.drmModeFreeResources.argtypes = [ctypes.POINTER(DrmModeRes)]
    libdrm.drmModeGetConnectorCurrent.argtypes = [ctypes.c_int, ctypes.c_uint32]
    libdrm.drmModeGetConnectorCurrent.restype = ctypes.POINTER(DrmModeConnector)
    libdrm.drmModeFreeConnector.argtypes = [ctypes.POINTER(DrmModeConnector)]

    max_hz = 0.0
    for card in sorted(glob.glob("/dev/dri/card*")):
        fd = -1
        try:
            fd = os.open(card, os.O_RDONLY | os.O_CLOEXEC)
            res = libdrm.drmModeGetResources(fd)
            if not res:
                continue
            try:
                for i in range(res.contents.count_connectors):
                    conn = libdrm.drmModeGetConnectorCurrent(fd, res.contents.connectors[i])
                    if not conn:
                        continue
                    try:
                        if conn.contents.connection == 1 and conn.contents.count_modes > 0:
                            chosen = conn.contents.modes[0]
                            for j in range(conn.contents.count_modes):
                                if conn.contents.modes[j].type & 0x8:  # DRM_MODE_TYPE_PREFERRED
                                    chosen = conn.contents.modes[j]
                                    break
                            if chosen.htotal and chosen.vtotal and chosen.clock:
                                hz = (chosen.clock * 1000.0) / (chosen.htotal * chosen.vtotal)
                            else:
                                hz = float(chosen.vrefresh)
                            if 20.0 <= hz <= 480.0 and hz > max_hz:
                                max_hz = hz
                    finally:
                        libdrm.drmModeFreeConnector(conn)
            finally:
                libdrm.drmModeFreeResources(res)
        except OSError:
            continue
        finally:
            if fd >= 0:
                os.close(fd)
    return max_hz


def compute_margin_us(hz: float) -> int:
    if hz <= 0.0:
        hz = 60.0
    frame_us = 1_000_000.0 / hz
    margin = int(round(frame_us * 0.36))
    return max(3000, min(6000, margin))


def main() -> int:
    if not os.path.exists("/dev/hvgr0"):
        return 0
    if os.environ.get("KWIN_DRM_OVERRIDE_SAFETY_MARGIN"):
        return 0
    if not kwin_needs_margin():
        return 0

    hz = hz_from_kwinoutputconfig()
    if hz <= 0.0:
        hz = hz_from_drm()
    margin = compute_margin_us(hz)
    sys.stdout.write(f"KWIN_DRM_OVERRIDE_SAFETY_MARGIN={margin}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
