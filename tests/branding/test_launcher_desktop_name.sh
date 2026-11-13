#!/bin/bash
# The launcher patches name the window class and desktop file moonlight-xr-launcher, as the dock icon
# files written by mlxr-frame-tools dock-icon (tools/native) do. GPLv3.
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
txt="$(cat "$ROOT"/launcher/patches/*.patch)"
case "$txt" in *'setDesktopFileName("moonlight-xr-launcher")'*'SDL_VIDEO_X11_WMCLASS", "moonlight-xr-launcher"'*) ;; *) echo "FAIL: the launcher patches no longer set the desktop file name and window class moonlight-xr-launcher"; exit 1 ;; esac
grep -q 'kId = "moonlight-xr-launcher"' "$ROOT/tools/native/dockicon.cpp" || { echo "FAIL: dockicon.cpp lost its icon name"; exit 1; }
echo ok
