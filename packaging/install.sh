#!/bin/bash
# Moonlight XR for Frame installer. GPLv3.
#
# Copies the app (binaries, launcher, the bundled libraries in lib/, assets,
# licences, the Moonlight Qt import script) into DEST and adds or updates the Steam library shortcut
# "Moonlight XR for Frame" through Steam's CEF debugging port, and puts its art
# in Steam's grid folder. Safe to run again.
#
#   install.sh [--seed] [--no-shortcut] [--art DIR] [--desktop-shortcut [--desktop-pc NAME]]
#
#   --seed         if ~/.config/moonlight-xr has no client identity yet, import
#                  the pairing from Moonlight Qt (seed-from-moonlight-qt.sh)
#   --no-shortcut  same as NO_SHORTCUT=1
#   --art DIR      shortcut art; DIR holds any of portrait (or poster), wide,
#                  hero, logo and icon, as <name>*.png/.jpg (default: the
#                  branding art in assets/branding)
#   --desktop-shortcut  also add a second shortcut, "Desktop in VR", that opens
#                  the PC's Desktop in the headset straight away (the flat
#                  launcher's `stream "PC" "Desktop"`); same as DESKTOP_SHORTCUT=1
#   --desktop-pc NAME   the PC for it (DESKTOP_PC); default: the PC the flat
#                  launcher streamed from last, else its only PC
#
# Environment: DEST (default ~/Games/MoonlightXRNative/app), NO_SHORTCUT=1,
# MLXR_INSTALL_LOG (default ~/Games/MoonlightXRNative/install.log),
# BUILD (source tree only, default <repo>/build), MLXR_CONFIG_DIR,
# MLXR_FRAME_RENDERMODELS (where SteamVR keeps the Frame controller models,
# default /opt/steamvr/drivers/frame_controller/resources/rendermodels).
#
# The Steam Frame's own controller models are made here from the local SteamVR
# install (mlxr-frame-tools frame-models into DEST/assets/models) and are never
# part of a release or of git; without SteamVR the client draws no Frame controller
# and the install carries on.
#
# No Python is needed: the Steam shortcut and its art, the dock icon, the Moonlight Qt import, the
# frame timing log and the controller models are all modes of the native mlxr-frame-tools
# (tools/native). Files older releases shipped for them are removed.
#
# It never asks a question and never reads the terminal, so another program (the community installers
# Frametanium and FrameDrop) can run it with no terminal and without Steam running. Everything it prints is
# also appended to the log file. When Steam cannot be reached it installs the files, says that the Steam
# shortcut was skipped and exits 0; run it again with Steam up to add the shortcut. The last two lines of the
# output are the summary (some callers show only those).
#
# Runs from a source checkout (binaries from the build directory) or from an
# unpacked release (binaries in app/ next to this script); it tells which.
set -euo pipefail
SELF="$(readlink -f "$0")"
HERE="$(cd "$(dirname "$SELF")" && pwd)"
# Log file: run again as a child with stdout and stderr copied into it. The pipe makes this wait for the copy,
# so the last lines are in the caller's output and in the log before this exits. With no writable log the
# install goes on without one.
LOG="${MLXR_INSTALL_LOG:-$HOME/Games/MoonlightXRNative/install.log}"
if [ -z "${MLXR_INSTALL_INNER:-}" ]; then
    case " $* " in *" -h "*|*" --help "*) ;; *)
        if mkdir -p "$(dirname "$LOG")" 2>/dev/null \
           && { [ ! -f "$LOG" ] || [ "$(stat -c %s "$LOG" 2>/dev/null || echo 0)" -lt 1048576 ] || mv -f "$LOG" "$LOG.1"; } \
           && : >> "$LOG" 2>/dev/null; then
            set +e
            MLXR_INSTALL_INNER=1 MLXR_INSTALL_TTY="$([ -t 0 ] && echo yes || echo none)" bash "$SELF" "$@" 2>&1 </dev/null | tee -a "$LOG"
            rc=${PIPESTATUS[0]}
            exit "$rc"
        fi
        echo "log file $LOG is not writable: installing without one" ;;
    esac
fi
exec </dev/null   # nothing below asks anything; a closed or missing terminal changes nothing
if [ -n "${MLXR_INSTALL_INNER:-}" ]; then
    echo "== $(date '+%Y-%m-%d %H:%M:%S') install.sh $* (user $(id -un), terminal: ${MLXR_INSTALL_TTY:-none}, log: $LOG)"
fi
DEST="${DEST:-$HOME/Games/MoonlightXRNative/app}"
NAME="Moonlight XR for Frame"
OLDNAME="Moonlight XR Native"   # the shortcut's name until it was renamed; it is renamed in place
SEED=0; ART=""
[ "${NO_SHORTCUT:-0}" = 1 ] && NOSC=1 || NOSC=0
DESK="${DESKTOP_SHORTCUT:-0}"; DESKPC="${DESKTOP_PC:-}"
DESKNAME="Desktop in VR"
while [ $# -gt 0 ]; do
    case "$1" in
        --seed) SEED=1 ;;
        --no-shortcut) NOSC=1 ;;
        --art) shift; ART="${1:?--art needs a directory}" ;;
        --desktop-shortcut) DESK=1 ;;
        --desktop-pc) shift; DESKPC="${1:?--desktop-pc needs a PC name}"; DESK=1 ;;
        -h|--help) sed -n '2,/^# unpacked release/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1 (try --help)"; exit 2 ;;
    esac
    shift
done

if [ -x "$HERE/app/moonlight-xr" ]; then          # unpacked release
    MODE=release
    PAY="$HERE/app"; ASSETS="$PAY/assets"; WRAPPER="$PAY/moonlight-xr.sh"
    TOOLS="$PAY/mlxr-frame-tools"
    CLI="$PAY/mlxr-cli"; MAIN="$PAY/moonlight-xr"; HELLO=""; PADPROBE="$PAY/mlxr-gamepad-probe"
    SEEDDIR="$PAY"; DOCS="$HERE"
    BUGREPORT="$PAY/bug-report.sh"; PROBE="$PAY/docs/probe/SUMMARY.md"
    LAUNCHER_BIN="$PAY/moonlight-xr-launcher"; LAUNCHER_SH="$PAY/moonlight-xr-launcher.sh"
    LIBSRC="$PAY/lib"; QTSRC="$PAY"
    [ -z "$ART" ] && [ -d "$HERE/art" ] && ART="$HERE/art"
else                                              # source checkout
    MODE=source
    SRC="$(cd "$HERE/.." && pwd)"; BUILD="${BUILD:-$SRC/build}"
    TOOLS="$BUILD/tools/native/mlxr-frame-tools"
    ASSETS="$SRC/assets"; WRAPPER="$HERE/moonlight-xr.sh"
    CLI="$BUILD/backend/mlxr-cli"; MAIN="$BUILD/moonlight-xr"; HELLO="$BUILD/hello/mlxr-hello"; PADPROBE="$BUILD/input/mlxr-gamepad-probe"
    SEEDDIR="$SRC/backend"; DOCS="$SRC"
    BUGREPORT="$SRC/tools/bug-report.sh"; PROBE="$SRC/docs/probe/SUMMARY.md"
    LAUNCHER_BIN="$SRC/build-launcher/moonlight-xr-launcher"; LAUNCHER_SH="$SRC/launcher/moonlight-xr-launcher.sh"
    LIBSRC="$BUILD/lib"   # CMake links it to the bundled libraries (tools/build-bundled-libs.sh)
    # the launcher with its own Qt, when staged after its last build (tools/stage-launcher.sh)
    QTSRC=""
    if [ -x "$SRC/build-launcher/stage/moonlight-xr-launcher" ] && ! [ "$SRC/build-launcher/stage/moonlight-xr-launcher" -ot "$LAUNCHER_BIN" ]; then
        QTSRC="$SRC/build-launcher/stage"; LAUNCHER_BIN="$QTSRC/moonlight-xr-launcher"
    fi
    [ -z "$ART" ] && [ -d "$HERE/art" ] && ART="$HERE/art"
fi
[ -z "$ART" ] && [ -d "$ASSETS/branding" ] && ART="$ASSETS/branding"
[ -x "$MAIN" ] || { echo "no moonlight-xr binary at $MAIN (run ./build.sh first)"; exit 1; }
[ -x "$CLI" ] || { echo "no mlxr-cli binary at $CLI (run ./build.sh first)"; exit 1; }
[ -x "$TOOLS" ] || { echo "no mlxr-frame-tools binary at $TOOLS (run ./build.sh first)"; exit 1; }
[ -d "$ASSETS" ] || { echo "no assets directory at $ASSETS"; exit 1; }
echo "installing ($MODE) to $DEST"
# The last two lines of every successful run: what was installed and what happened to the Steam shortcut.
finish() {   # finish <shortcut status>
    local v; v="$(cat "$DEST/VERSION" 2>/dev/null | head -n 1 | cut -d' ' -f1)"
    echo "$NAME ${v:+$v }installed."
    echo "$1"
    exit 0
}
tilde() { printf '%s' "${1/#$HOME/\~}"; }

mkdir -p "$DEST"
if [ "$(readlink -f "$DEST")" = "$(readlink -f "$(dirname "$MAIN")")" ] && [ "$MODE" = release ]; then
    echo "  the release was unpacked into DEST itself: nothing to copy"
else
    install -m755 "$MAIN" "$DEST/moonlight-xr";                    echo "  moonlight-xr"
    install -m755 "$CLI" "$DEST/mlxr-cli";                         echo "  mlxr-cli"
    [ -n "$HELLO" ] && [ -x "$HELLO" ] && { install -m755 "$HELLO" "$DEST/mlxr-hello"; echo "  mlxr-hello"; }
    # Lists the SDL gamepads as the client classifies them (docs/dev/GAMEPAD_CERT.md)
    [ -x "$PADPROBE" ] && { install -m755 "$PADPROBE" "$DEST/mlxr-gamepad-probe"; echo "  mlxr-gamepad-probe"; }
    install -m755 "$WRAPPER" "$DEST/moonlight-xr.sh";              echo "  moonlight-xr.sh (VR client wrapper)"
    # The flat Moonlight UI (patched moonlight-qt) that hands streams to the VR client
    if [ -x "$LAUNCHER_BIN" ] && [ -f "$LAUNCHER_SH" ]; then
        install -m755 "$LAUNCHER_BIN" "$DEST/moonlight-xr-launcher"
        install -m755 "$LAUNCHER_SH" "$DEST/moonlight-xr-launcher.sh"; echo "  moonlight-xr-launcher (flat Moonlight UI)"
    fi
    # The native helpers: the Steam shortcut and art, the flat screen's return after a stream, the dock icon,
    # the Moonlight Qt import, SteamVR's frame timing log (run by the launcher) and the Frame controller models
    install -m755 "$TOOLS" "$DEST/mlxr-frame-tools";               echo "  mlxr-frame-tools (Steam shortcut, dock icon, Moonlight Qt import, frame timing, controller models)"
    install -m755 "$SEEDDIR/seed-from-moonlight-qt.sh" "$DEST/seed-from-moonlight-qt.sh"
    echo "  seed-from-moonlight-qt.sh"
    install -m755 "$BUGREPORT" "$DEST/bug-report.sh"
    if [ -f "$PROBE" ]; then mkdir -p "$DEST/docs/probe"; install -m644 "$PROBE" "$DEST/docs/probe/SUMMARY.md"; fi
    echo "  bug-report.sh"
    if [ "$MODE" = release ]; then [ -f "$PAY/VERSION" ] && install -m644 "$PAY/VERSION" "$DEST/VERSION"
    else echo "$(head -n 1 "$SRC/VERSION" 2>/dev/null || echo dev) (source $(git -C "$SRC" describe --tags --always --dirty 2>/dev/null))" > "$DEST/VERSION"; fi
    [ -f "$DEST/VERSION" ] && echo "  VERSION ($(cat "$DEST/VERSION"))"
    # lib/: the bundled libraries (FFmpeg, libxml2, SDL2_ttf, and the flat launcher's Qt and ICU) the
    # binaries load first (RUNPATH $ORIGIN/lib), as regular files named by soname. Mirrored: made beside DEST/lib and swapped in, so a library a newer
    # release dropped does not linger and a running client keeps the files it mapped; a payload with
    # none (a build against the system's libraries) leaves no lib/.
    rm -rf "$DEST/lib.new" "$DEST/lib.old"; mkdir -p "$DEST/lib.new"
    if [ -d "$LIBSRC" ]; then
        for f in "$LIBSRC"/lib*.so.*; do
            n="${f##*/}"
            if [[ "$n" =~ ^lib.+\.so\.[0-9]+$ ]] && [ -f "$f" ]; then install -m755 "$f" "$DEST/lib.new/$n"; fi
        done
    fi
    # a staged launcher (source checkout): its Qt libraries go in beside the bundle
    if [ "$MODE" = source ] && [ -n "$QTSRC" ]; then
        for f in "$QTSRC"/lib/lib*.so*; do install -m755 "$f" "$DEST/lib.new/${f##*/}"; done
    fi
    if [ -n "$(ls -A "$DEST/lib.new")" ]; then
        [ -e "$DEST/lib" ] && mv "$DEST/lib" "$DEST/lib.old"
        mv "$DEST/lib.new" "$DEST/lib" && rm -rf "$DEST/lib.old"
        echo "  lib/ ($(ls "$DEST/lib" | wc -l) libraries, $(du -sh "$DEST/lib" | cut -f1)): bundled FFmpeg, libxml2, SDL2_ttf and the launcher's Qt"
    else
        rm -rf "$DEST/lib.new" "$DEST/lib"
        echo "  lib/: none (this build uses the system's FFmpeg and libxml2)"
    fi
    # the flat launcher's own Qt: qt.conf points it at plugins/ and qml/ beside it, never at the system's
    # Qt (SteamOS updates replace it). Mirrored like lib/; a payload without them removes them.
    for d in plugins qml; do
        rm -rf "$DEST/$d.new"
        if [ -n "$QTSRC" ] && [ -d "$QTSRC/$d" ] && [ -f "$QTSRC/qt.conf" ]; then
            cp -r "$QTSRC/$d" "$DEST/$d.new" && rm -rf "$DEST/$d" && mv "$DEST/$d.new" "$DEST/$d"
        else
            rm -rf "$DEST/$d"
        fi
    done
    if [ -n "$QTSRC" ] && [ -f "$QTSRC/qt.conf" ]; then
        install -m644 "$QTSRC/qt.conf" "$DEST/qt.conf"; echo "  qt.conf, plugins/, qml/ (the flat launcher's own Qt)"
    else
        rm -f "$DEST/qt.conf"
    fi
    # mirror assets/, so files removed from a newer release do not linger
    if command -v rsync >/dev/null; then
        rsync -a --delete "$ASSETS/" "$DEST/assets/"
    else
        rm -rf "$DEST/assets.new" && cp -a "$ASSETS" "$DEST/assets.new" && rm -rf "$DEST/assets" && mv "$DEST/assets.new" "$DEST/assets"
    fi
    # never Frame models that came with the source tree's assets: they are made below, from SteamVR
    rm -f "$DEST"/assets/models/frame_controller_*
    echo "  assets/ ($(du -sh "$DEST/assets" | cut -f1): rooms, hrtf, models, images, fonts, depth models, licences)"
    for f in LICENSE.txt CREDITS.md; do
        [ -f "$DOCS/$f" ] && install -m644 "$DOCS/$f" "$DEST/$f"
    done
    echo "  LICENSE.txt, CREDITS.md"
fi

# Files older releases shipped for what mlxr-frame-tools does now (Python helpers), in DEST
for f in steam_cef.py dock_icon.py seed_moonlight_qt.py vrtiming.py frame-controller-models.py; do
    [ -e "$DEST/$f" ] && [ "$DEST/$f" != "$HERE/$f" ] && { rm -f "$DEST/$f"; echo "  removed $f (older releases shipped it; mlxr-frame-tools does this now)"; }
done
TOOL="$DEST/mlxr-frame-tools"

# The Steam Frame's own controller models, converted from the SteamVR on this
# machine (Valve's files are read here and never redistributed). Optional: any
# failure leaves no Frame model (the client draws none) and the install going.
FM_SRC="${MLXR_FRAME_RENDERMODELS:-/opt/steamvr/drivers/frame_controller/resources/rendermodels}"
rm -f "$DEST"/assets/models/frame_controller_* # remade each install, so a SteamVR that went away leaves none
if [ ! -x "$TOOL" ]; then
    echo "Frame controller models: $TOOL missing, skipped (Show controllers Frame draws no model)"
elif [ ! -d "$FM_SRC" ]; then
    echo "Frame controller models: no SteamVR controller models at $FM_SRC, skipped (Show controllers Frame draws no model)"
elif "$TOOL" frame-models "$DEST/assets/models" "$FM_SRC"; then
    echo "  Frame controller models (made from the local SteamVR; the Settings switch for controller models draws them)"
else
    rm -f "$DEST"/assets/models/frame_controller_*
    echo "Frame controller models: conversion failed (see above), skipped (Show controllers Frame draws no model)"
fi

# Pairing: only when asked, and never over an existing identity.
CFG="${MLXR_CONFIG_DIR:-$HOME/.config/moonlight-xr}"
if [ "$SEED" = 1 ]; then
    if [ -f "$CFG/client.pem" ] && [ -f "$CFG/client.key" ]; then
        echo "pairing: $CFG already has a client identity, not importing (use seed-from-moonlight-qt.sh --force to replace it)"
    elif "$DEST/seed-from-moonlight-qt.sh"; then
        echo "pairing: imported from Moonlight Qt into $CFG"
    else
        echo "pairing: the Moonlight Qt import failed (see above); pair with: $DEST/mlxr-cli pair <host address>"
    fi
elif [ ! -f "$CFG/client.pem" ]; then
    echo "pairing: no client identity in $CFG yet; run with --seed to import from Moonlight Qt, or: $DEST/mlxr-cli pair <host address>"
fi

if [ "$NOSC" = 1 ]; then echo "Steam shortcut: skipped (NO_SHORTCUT)"; finish "Steam shortcut skipped (asked for)."; fi
if [ ! -x "$TOOL" ]; then echo "Steam shortcut: $TOOL missing"; exit 1; fi

cef() { "$TOOL" cef "$@"; } # a function, so a DEST path with a space still works
# The icon in SteamVR's dock is Steam's own icon for the shortcut (the icon field in shortcuts.vdf, which
# Steam turns into icon data when it starts; the dock asks Steam for it by appid). What this adds for the dock
# (the VR client's SteamVR app manifest, the launcher window's icon-theme PNGs and
# .desktop file); see tools/native/dockicon.cpp. Needs the shortcut's appid, which it finds in shortcuts.vdf by itself.
dock_icon() {
    "$TOOL" dock-icon install "$DEST" "$@" || echo "dock icon: not set up yet (see above); the rest of the install is done"
}
# The shortcut opens the flat Moonlight UI when it is installed (VR_ONLY=1:
# straight into the VR client's own PC and app lists instead)
if [ "${VR_ONLY:-0}" != 1 ] && [ -x "$DEST/moonlight-xr-launcher" ] && [ -f "$DEST/moonlight-xr-launcher.sh" ]; then
    EXE="\"$DEST/moonlight-xr-launcher.sh\""
else
    EXE="\"$DEST/moonlight-xr.sh\""
fi
# The shortcut is found by what it runs (the launcher or VR wrapper in DEST), not by its name, so
# renaming it never makes a second one, and its appid (which SteamVR's per-app settings, the game
# resolution and the art are keyed by) stays. Then by the new or the old name.
HAVE_ID=$("$TOOL" steam-shortcut find-id "$DEST" "$DESKNAME" 2>/dev/null || true)
if ! APPID=$("$TOOL" steam-shortcut main "$NAME" "$OLDNAME" "$EXE" "\"$DEST\"" "$HAVE_ID"); then
    echo "Steam shortcut: SKIPPED, Steam could not be reached (is Steam running?). The files are installed."
    dock_icon
    finish "Steam shortcut skipped (Steam not reachable): start Steam, then run $(tilde "$SELF") again."
fi
echo "Steam shortcut \"$NAME\" appid $APPID"
# Steam's game resolution for the flat window, 1080p (the owner found 1440p too small to read; gamescope's own default is 1280x720
# on a 1920x1080 screen)
app_resolution() {   # app_resolution <appid>
    cef "SteamClient.Apps.SetAppResolutionOverride($1,'1920x1080')" >/dev/null 2>&1 \
        && echo "Steam game resolution: 1920x1080" || echo "Steam game resolution: not set"
}
app_resolution "$APPID"

# SteamVR's per-app video settings for the shortcut, as the owner has them for
# Moonlight XR: 90 Hz (the Frame's default for an app is 72), motion smoothing
# off, render resolution 3408 per eye (the highest SteamVR allows on the Frame; it makes small text visibly sharper, 2160 left it soft), SteamVR's own sharpening off.
# A refresh rate the app has already is the user's and stays: this runs on every update. Set through the
# running SteamVR (vrcmd), which keeps steamvr.vrsettings itself; without it
# running they are set on the next install.
VRCMD="${MLXR_VRCMD:-/opt/steamvr/bin/linuxarm64/vrcmd}"
VRSETTINGS="${MLXR_VRSETTINGS:-$HOME/.config/openvr/config/steamvr.vrsettings}"
steamvr_app_rate() {   # steamvr_app_rate <appid>: its own refresh rate in Hz, nothing when it has none
    tr -d '\n\t ' < "$VRSETTINGS" 2>/dev/null | grep -o "\"steam\.app\.$1\":{[^}]*}" | grep -oE '"preferredRefreshRate":[1-9][0-9]*' | head -n 1 | cut -d: -f2
}
steamvr_app_settings() {   # steamvr_app_settings <appid>
    local ok kv rate new=""
    if [ -x "$VRCMD" ] && pgrep -x vrserver >/dev/null; then
        ok=1
        rate=$(steamvr_app_rate "$1" || true)
        [ -n "$rate" ] || new=preferredRefreshRate:90
        for kv in $new motionSmoothingOverride:0 resolutionOverride:3408 sharpeningOverride:0; do
            env -u LD_LIBRARY_PATH timeout 20 "$VRCMD" --set-settings-int "steam.app.$1.${kv%%:*}" "${kv##*:}" >/dev/null 2>&1 || ok=0
        done
        [ "$ok" = 1 ] && echo "SteamVR per-app settings: ${rate:-90} Hz, motion smoothing off, resolution 3408 per eye, sharpening off" \
            || echo "SteamVR per-app settings: could not set them all (set 90 Hz in SteamVR's per-app video settings)"
    else
        echo "SteamVR per-app settings: SteamVR is not running; run this again with it up to set 90 Hz"
    fi
}
steamvr_app_settings "$APPID"

# Shortcut art, for this shortcut's appid only: copied into Steam's grid folder under the names Steam
# reads (<appid>p portrait, <appid> wide, <appid>_hero, <appid>_logo, <appid>_icon), then handed to the
# running Steam too (SetCustomArtworkForApp: 0 portrait, 1 hero, 2 logo, 3 wide) so the library shows it
# without a restart, and the shortcut's icon is set. A file that is already the same is left alone.
shortcut_art() {   # shortcut_art <appid>
    local APPID="$1" n ICON g kind pat suf src dst spec mime
    if [ -n "$ART" ] && [ -d "$ART" ]; then
        n=0; ICON=""
        pick() { # pick <name prefix>...: the first file in ART that starts with one of them
            local pre f
            for pre in "$@"; do
                for f in "$ART/$pre"*.png "$ART/$pre"*.jpg "$ART/$pre"*.jpeg; do [ -f "$f" ] && { echo "$f"; return 0; }; done
            done
            return 0
        }
        for g in "$HOME"/.local/share/Steam/userdata/*/config; do
            [ -d "$g" ] || continue
            mkdir -p "$g/grid"
            for kind in "portrait poster:p" "wide:" "hero:_hero" "logo:_logo" "icon-512 icon:_icon"; do
                pat="${kind%%:*}"; suf="${kind#*:}"
                src=$(pick $pat)
                [ -n "$src" ] || continue
                dst="$g/grid/$APPID$suf.${src##*.}"
                cmp -s "$src" "$dst" 2>/dev/null || { install -m644 "$src" "$dst"; n=$((n+1)); }
                [ "$suf" = _icon ] && [ -z "$ICON" ] && ICON="$dst"
            done
        done
        echo "Steam art: $n file(s) updated in the grid folder"
        if [ -n "$ICON" ]; then
            "$TOOL" steam-art icon "$APPID" "$ICON" >/dev/null 2>&1 \
                && echo "Steam shortcut icon: $ICON (Steam loads a shortcut's icon data only at start: SteamVR's dock shows it after the next Steam restart)" || echo "Steam shortcut icon: not set"
        fi
        for spec in "portrait poster:0" "hero:1" "logo:2" "wide:3"; do
            src=$(pick ${spec%%:*})
            [ -n "$src" ] || continue
            "$TOOL" steam-art custom "$APPID" "$src" "${spec##*:}" >/dev/null 2>&1 || echo "Steam art: Steam did not take ${src##*/} (it is in the grid folder; it shows after a Steam restart)"
        done
    fi
}
shortcut_art "$APPID"

# PLAN 6.4: a second shortcut, "Desktop in VR", that opens the PC's Desktop in the headset straight away. It runs the
# flat launcher with stock Moonlight's command line, stream "PC" "Desktop": the launcher waits for the PC, hands
# Desktop to the VR client and quits when the stream ends. Only with --desktop-shortcut; otherwise one line offers it.
# The PC is --desktop-pc, else the PC of the flat launcher's last stream (mlxr/last_pc), else its only PC.
desktop_shortcut() {
    if [ "$DESK" != 1 ]; then
        echo "Steam shortcut \"$DESKNAME\": not added (run again with --desktop-shortcut for one that opens your PC's Desktop in the headset straight away)"
        return 0
    fi
    if [ "${VR_ONLY:-0}" = 1 ] || [ ! -x "$DEST/moonlight-xr-launcher" ] || [ ! -f "$DEST/moonlight-xr-launcher.sh" ]; then
        echo "Steam shortcut \"$DESKNAME\": skipped, it needs the flat launcher (moonlight-xr-launcher)"
        return 0
    fi
    local conf="${XDG_CONFIG_HOME:-$HOME/.config}/Moonlight XR Native/Moonlight XR Native.conf" pc="$DESKPC" id
    if [ -z "$pc" ] && [ -f "$conf" ]; then
        pc=$("$TOOL" last-pc "$conf" 2>/dev/null || true)
    fi
    if [ -z "$pc" ]; then
        echo "Steam shortcut \"$DESKNAME\": skipped, no PC yet (stream once from the flat launcher, or give --desktop-pc NAME)"
        return 0
    fi
    case "$pc" in *\"*|*\\*) echo "Steam shortcut \"$DESKNAME\": skipped, the PC name $pc has a quote or backslash"; return 0 ;; esac
    if ! id=$("$TOOL" steam-shortcut named "$DESKNAME" "\"$DEST/moonlight-xr-launcher.sh\"" "\"$DEST\"" "stream \"$pc\" \"Desktop\""); then
        echo "Steam shortcut \"$DESKNAME\": Steam did not add it (see above)"
        return 0
    fi
    echo "Steam shortcut \"$DESKNAME\" appid $id: Desktop on $pc"
    app_resolution "$id"
    steamvr_app_settings "$id"
    shortcut_art "$id"
}
desktop_shortcut

dock_icon --appid "$APPID"
finish "Steam shortcut ready (appid $APPID). Log: $(tilde "$LOG")"
