#!/bin/bash
# Moonlight XR Native: configure, build and audit on the Steam Frame. GPLv3.
#   ./build.sh [target...]      default: all
#
# The SteamOS image on the Frame ships clang 19, cmake, ninja, glslc and the
# -dev headers, so the build runs on the host and links only host libraries.
#
# Environment:
#   BUILD=build           build directory
#   JOBS=3                parallel jobs
#   NO_DEPTH=1            do not build ncnn; the depth targets are skipped
#                         (the app then has no 3D depth)
#   MLXR_NCNN_ROOT=...    where depth/tools/build-ncnn.sh puts ncnn
#                         (default ~/Games/MoonlightXRNative/third-party-build/ncnn)
#   NO_BUNDLE=1           link the system's FFmpeg and libxml2 instead of the bundled
#                         ones (tools/build-bundled-libs.sh, about 3 minutes the first
#                         time); such a build is not for a release (tools/release.sh)
#   MLXR_BUNDLE_ROOT=...  where tools/build-bundled-libs.sh puts them
#                         (default ~/Games/MoonlightXRNative/third-party-build/bundled)
#   MLXR_SENTRY_DSN=...   the Sentry DSN for the reports' Send button (CI: the repository
#                         secret); else ~/.config/moonlight-xr-dev/sentry-dsn; with neither
#                         the build has Save only (tools/sentry-dsn.sh)
#   SKIP_AUDIT=1          skip the ldd audit (it needs pacman, so it is
#                         skipped by itself on non-SteamOS hosts)
set -euo pipefail
cd "$(dirname "$0")"
for t in clang clang++ cmake ninja glslc pkg-config; do
    command -v "$t" >/dev/null || { echo "missing host tool: $t (did a SteamOS update drop it?)"; exit 1; }
done
git submodule update --init --recursive

# ncnn (depth model runtime) is built outside the repository, once per
# machine: the first run fetches ncnn and its glslang submodule from GitHub
# and builds (about 10 minutes).
NCNN_ROOT="${MLXR_NCNN_ROOT:-$HOME/Games/MoonlightXRNative/third-party-build/ncnn}"
cmake_args=()
if [ "${NO_DEPTH:-0}" = 1 ]; then
    echo "NO_DEPTH=1: not building ncnn; depth targets are skipped if it is absent"
elif [ ! -f "$NCNN_ROOT/dist/lib/libncnn.a" ] || [ ! -f "$NCNN_ROOT/dist/lib/libglslang.a" ] || [ ! -f "$NCNN_ROOT/dist/include/ncnn/net.h" ]; then
    echo "ncnn missing or stale in $NCNN_ROOT/dist: rebuilding it (about 10 minutes the first time; NO_DEPTH=1 skips this)"
    MLXR_NCNN_ROOT="$NCNN_ROOT" JOBS="${JOBS:-3}" ./depth/tools/build-ncnn.sh
fi
[ -f "$NCNN_ROOT/dist/lib/libncnn.a" ] && cmake_args+=("-DMLXR_NCNN_DIR=$NCNN_ROOT/dist")

# FFmpeg and libxml2 ship with the app (app/lib), since SteamOS updates move them to new
# sonames; built outside the repository, once per machine (again only when the script changes)
if [ "${NO_BUNDLE:-0}" = 1 ]; then
    echo "NO_BUNDLE=1: linking the system's FFmpeg and libxml2 (not for a release)"
    cmake_args+=("-DMLXR_BUNDLED_LIBS_DIR=")
else
    BUNDLE_ROOT="${MLXR_BUNDLE_ROOT:-$HOME/Games/MoonlightXRNative/third-party-build/bundled}"
    MLXR_BUNDLE_ROOT="$BUNDLE_ROOT" JOBS="${JOBS:-3}" ./tools/build-bundled-libs.sh
    cmake_args+=("-DMLXR_BUNDLED_LIBS_DIR=$BUNDLE_ROOT/dist")
    export MLXR_BUNDLED_LIBS_DIR="$BUNDLE_ROOT/dist"   # for launcher/build.sh
fi

# The reports' Send button: the DSN goes to cmake in a mode-600 file that is deleted right after
dsn_file="$(mktemp)"
trap 'rm -f "$dsn_file"' EXIT
dsn_rc=0
./tools/sentry-dsn.sh --file "$dsn_file" || dsn_rc=$?
case $dsn_rc in
    0) cmake_args+=("-DMLXR_SENTRY_DSN_FILE=$dsn_file") ;;
    1) cmake_args+=("-DMLXR_SENTRY_DSN_FILE=") ;;
    *) exit 1 ;;
esac

BUILD="${BUILD:-build}"
# Configure every time: it is quick, and it notices an ncnn that appeared
# since the last run.
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "${cmake_args[@]}"
rm -f "$dsn_file"
nice -n 5 ninja -C "$BUILD" -j"${JOBS:-3}" "$@"

# The flat Moonlight UI (patched moonlight-qt 6.1.0): full builds only, NO_LAUNCHER=1 skips it
if [ $# -eq 0 ] && [ "${NO_LAUNCHER:-0}" != 1 ] && [ -x launcher/build.sh ]; then
    ./launcher/build.sh
fi

if [ "${SKIP_AUDIT:-0}" = 1 ]; then
    echo "SKIP_AUDIT=1: ldd audit skipped"
elif ! command -v pacman >/dev/null; then
    echo "no pacman on this host: ldd audit skipped (it checks libraries against SteamOS packages)"
else
    # With no target named, both shipped binaries must exist and pass.
    for bin in "$BUILD/moonlight-xr" "$BUILD/backend/mlxr-cli" build-launcher/moonlight-xr-launcher; do
        [ "$bin" = build-launcher/moonlight-xr-launcher ] && [ ! -x "$bin" ] && continue
        if [ -x "$bin" ]; then ./tools/ldd-audit.sh "$bin"
        elif [ $# -eq 0 ]; then echo "expected $bin after a full build"; exit 1; fi
    done
fi
