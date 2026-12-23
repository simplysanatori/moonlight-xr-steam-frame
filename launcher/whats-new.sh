#!/bin/bash
# The notes the flat window's What's New page shows: CHANGELOG's section of one version, or nothing when it has none.
# launcher/build.sh compiles the output into the launcher (app/res/mlxr_whatsnew.md). GPLv3.
#   launcher/whats-new.sh <version> <CHANGELOG.md>
set -euo pipefail
awk -v v="$1" '/^## /{on = ($2 == v)} on' "$2"
