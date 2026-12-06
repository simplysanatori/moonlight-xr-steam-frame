#!/bin/sh
# Builds the FrameDrop zip's launch file (packaging/framedrop-launcher.c) for the Frame (arm64).
#   tools/build-framedrop-launcher.sh [OUT]   (default: build/framedrop/Moonlight-XR-for-Frame)
# Needs an arm64 C compiler: CC, else aarch64-linux-gnu-gcc, else cc on an arm64 machine. Linked
# statically so it does not depend on the Frame's libraries.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$here/build/framedrop/Moonlight-XR-for-Frame}
mkdir -p "$(dirname "$out")"
if [ -z "$CC" ]; then
    if command -v aarch64-linux-gnu-gcc > /dev/null 2>&1; then CC=aarch64-linux-gnu-gcc
    elif [ "$(uname -m)" = aarch64 ]; then CC=cc
    else echo "set CC to an arm64 C compiler" >&2; exit 1; fi
fi
$CC -O2 -Wall -Wextra -static -o "$out" "$here/packaging/framedrop-launcher.c"
echo "$out"
