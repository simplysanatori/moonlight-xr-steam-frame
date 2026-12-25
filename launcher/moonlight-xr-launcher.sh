#!/bin/bash
# Moonlight XR Native flat launcher (the Steam shortcut target once the launcher is installed). GPLv3.
# Moonlight's own UI (PCs, apps, pairing, settings); starting a stream hands off to the native
# VR client (moonlight-xr, next to this script) and the UI comes back when it exits.
# Logs: ~/Games/MoonlightXRNative/moonlight-launcher.log (this program, a fresh one each run, the
# last one kept as .1), moonlight-console.log (the VR client's output, written by the launcher),
# moonlight.log (the VR client's own log).
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
LOGDIR="${MLXR_LOG_DIR:-$HOME/Games/MoonlightXRNative}"
mkdir -p "$LOGDIR"
export MLXR_LOG_DIR="$LOGDIR"

# Steam injects GL overrides meant for games; they break Mesa for native apps.
unset MESA_GL_VERSION_OVERRIDE MESA_GLSL_VERSION_OVERRIDE
# Steam points LD_LIBRARY_PATH at its runtime; the launcher finds its own libraries (Qt, ICU, FFmpeg,
# SDL2_ttf in lib/) through its RUNPATH and the rest (glibc, Mesa, SDL2, X11, Wayland) on the system.
unset LD_LIBRARY_PATH
# Its Qt plugins and QML modules are the ones beside it (qt.conf), never a system Qt's: a path from the
# environment would put the system's Qt 6.10 plugins in front of its own Qt 6.8.
unset QT_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH QT_QPA_PLATFORMTHEME
# Same runtime rule as moonlight-xr.sh: only set it when the default lookup would fail.
if [ ! -e "$HOME/.config/openxr/1/active_runtime.json" ] && [ -e /opt/steamvr/steamxr_linuxarm64.json ]; then
    export XR_RUNTIME_JSON=/opt/steamvr/steamxr_linuxarm64.json
fi
# Hide the flat window while the VR client streams, as stock Moonlight hides it
# when its stream window opens (SteamVR shows a visible one in front of the VR
# picture); MLXR_LAUNCHER_HIDE_WINDOW=0 keeps it up
export MLXR_LAUNCHER_HIDE_WINDOW="${MLXR_LAUNCHER_HIDE_WINDOW:-1}"
# The Frame's controllers in SteamVR's theater gamepad mode are Steam Input's pad (28de:11ff), which SDL hides unless
# this is set, and SDL 3 (sdl2-compat, the Frame's SDL) reads it from the environment only: the sticks and the d-pad
# on the PC and app lists. Steam usually sets it for what it starts; the log says what was there.
SDL_ENV_NOTE="SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD was ${SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD:-unset}, SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS was ${SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS:-unset}; both 1 now"
export SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1 SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1
# No Steam on-screen keyboard at start: Moonlight's display check makes SDL test windows, and SDL 3 (3.4.2 under
# sdl2-compat 2.32.64 on the Frame) starts text input on each new window and, with Steam's SteamDeck=1, asks Steam
# for its keyboard (steam://open/keyboard?...&Mode=1: Full Keyboard pops up as the launcher opens). Both the hint
# and SteamDeck=0 (X11_VideoInit reads it for is_steam_deck) stop SDL from requesting the keyboard while leaving
# Qt text input and Full Keyboard typing intact. MLXR_FLAT_SCREEN_KEYBOARD=1 keeps SDL's default. Steam's SteamDeck
# goes to the VR client in MLXR_STEAMDECK_WAS, which it puts back (its flat window sets 0 only while SDL starts).
if [ "${MLXR_FLAT_SCREEN_KEYBOARD:-0}" != 1 ]; then
    SDL_ENV_NOTE="$SDL_ENV_NOTE; SDL_ENABLE_SCREEN_KEYBOARD was ${SDL_ENABLE_SCREEN_KEYBOARD:-unset}, ${SDL_ENABLE_SCREEN_KEYBOARD:-0} now"
    export SDL_ENABLE_SCREEN_KEYBOARD="${SDL_ENABLE_SCREEN_KEYBOARD:-0}"
    if [ -n "${SteamDeck:-}" ]; then
        SDL_ENV_NOTE="$SDL_ENV_NOTE; SteamDeck was $SteamDeck, 0 now"
        export MLXR_STEAMDECK_WAS="$SteamDeck" SteamDeck=0
    fi
fi
# The VR client the launcher starts for a stream
export MLXR_NATIVE_CLIENT="${MLXR_NATIVE_CLIENT:-$HERE/moonlight-xr}"

cd "$HERE" || exit 1
BIN=./moonlight-xr-launcher
[ -x "$BIN" ] || { echo "no $HERE/moonlight-xr-launcher (run launcher/install-launcher.sh)" >&2; exit 1; }
[ -f "$LOGDIR/moonlight-launcher.log" ] && mv -f "$LOGDIR/moonlight-launcher.log" "$LOGDIR/moonlight-launcher.log.1"
# An empty "Moonlight XR Native.conf.lock" is left when a launcher ends while it makes the lock; QSettings then waits on
# it for ever at the next start (an empty lock says nothing of whose it is). It goes, only when it is empty and no
# launcher with this HOME (so this settings file) runs, from any install.
LOCK="${XDG_CONFIG_HOME:-$HOME/.config}/Moonlight XR Native/Moonlight XR Native.conf.lock"
LOCKNOTE=
if [ -f "$LOCK" ] && [ ! -s "$LOCK" ]; then
    running=
    for e in /proc/[0-9]*/exe; do
        case "$(readlink "$e" 2>/dev/null)" in
            */moonlight-xr-launcher|*"/moonlight-xr-launcher (deleted)")
                tr '\0' '\n' < "${e%/exe}/environ" 2>/dev/null | grep -qxF "HOME=$HOME" && { running=1; break; };;
        esac
    done
    if [ -z "$running" ] && rm -f "$LOCK"; then LOCKNOTE="removed an empty settings lock left by an earlier run"
    else LOCKNOTE="an empty settings lock is there, but a launcher runs: left alone"; fi
fi
# SteamVR's own frame timing for the whole run (frames the compositor reused,
# dropped or reprojected), a line a second into vrtiming.log, the last run's
# kept as .1: read-only, MLXR_VRTIMING=0 turns it off.
# It ends with this script, also when a signal ends the script (MLXR_VRTIMING_PARENT)
PROBE_PID=
if [ "${MLXR_VRTIMING:-1}" != 0 ] && [ -x "$HERE/mlxr-frame-tools" ]; then
    [ -f "$LOGDIR/vrtiming.log" ] && mv -f "$LOGDIR/vrtiming.log" "$LOGDIR/vrtiming.log.1"
    MLXR_VRTIMING_PARENT=$$ "$HERE/mlxr-frame-tools" vrtiming 86400 "$LOGDIR/vrtiming.log" >/dev/null 2>&1 &
    PROBE_PID=$!
fi
{
    echo "== $(date -Is) launching $BIN $* (SteamAppId=${SteamAppId:-none}, client $MLXR_NATIVE_CLIENT)"
    [ -n "$LOCKNOTE" ] && echo "== $LOCKNOTE"
    echo "== $SDL_ENV_NOTE"
    "$BIN" "$@"
} >"$LOGDIR/moonlight-launcher.log" 2>&1
rc=$?
[ -n "$PROBE_PID" ] && kill "$PROBE_PID" 2>/dev/null
exit $rc
