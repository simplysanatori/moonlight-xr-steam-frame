#!/bin/bash
# Uploads the unstripped binaries of a build to Sentry, so a crash report's frames (addresses with
# module names and build IDs) read as function names there. Run it for each build you release, before
# or after publishing; the release's stripped binaries keep the same build IDs (tools/release.sh checks).
# GPLv3.
#   tools/upload-symbols.sh [BUILD_DIR]      default: build
# Environment (never written into the repository):
#   SENTRY_AUTH_TOKEN   a Sentry auth token with project:write
#   SENTRY_ORG          the organization's slug
#   SENTRY_PROJECT      default moonlight-xr
#   LAUNCHER_BIN        the unstripped flat launcher (default build-launcher/moonlight-xr-launcher)
# Needs sentry-cli (https://docs.sentry.io/cli/).
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD="${1:-build}"
: "${SENTRY_AUTH_TOKEN:?set SENTRY_AUTH_TOKEN}" "${SENTRY_ORG:?set SENTRY_ORG}"
export SENTRY_PROJECT="${SENTRY_PROJECT:-moonlight-xr}"
command -v sentry-cli >/dev/null || { echo "no sentry-cli on PATH"; exit 1; }
files=()
for f in "$BUILD/moonlight-xr" "$BUILD/backend/mlxr-cli" "$BUILD/input/mlxr-gamepad-probe" \
         "${LAUNCHER_BIN:-build-launcher/moonlight-xr-launcher}"; do
    [ -f "$f" ] || { echo "skipped (not built): $f"; continue; }
    if command -v readelf >/dev/null && ! readelf -n "$f" | grep -q 'Build ID'; then
        echo "$f has no build ID: it could not be matched to a crash"; exit 1
    fi
    files+=("$f")
done
[ ${#files[@]} -gt 0 ] || { echo "nothing to upload in $BUILD"; exit 1; }
# debug information and symbol tables; the token comes from the environment and is not printed
sentry-cli debug-files upload --wait "${files[@]}"
