#!/bin/sh
systemctl --user unset-environment LD_LIBRARY_PATH LD_PRELOAD QT_OPENGL QSG_RHI_BACKEND QTWEBENGINE_CHROMIUM_FLAGS 2>/dev/null || true
