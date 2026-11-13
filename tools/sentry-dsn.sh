#!/bin/bash
# Finds the Sentry DSN that gives a build its Send button, and prints only whether it was found. GPLv3.
#   tools/sentry-dsn.sh               "found (...)" and exit 0, or "not found" and exit 1
#   tools/sentry-dsn.sh --file FILE   also writes it into FILE (mode 600) for cmake's MLXR_SENTRY_DSN_FILE;
#                                     the caller deletes FILE after configuring (build.sh does)
# Where from: $MLXR_SENTRY_DSN (CI: the repository secret of that name), else
# ~/.config/moonlight-xr-dev/sentry-dsn (a developer's machine, mode 600). The DSN is never committed,
# printed or logged; without one the build has Save and no Send.
set -euo pipefail
out=""
case "${1:-}" in
    --file) [ $# -eq 2 ] || { echo "usage: $0 [--file FILE]" >&2; exit 2; }; out="$2" ;;
    "") ;;
    *) echo "usage: $0 [--file FILE]" >&2; exit 2 ;;
esac
local_file="$HOME/.config/moonlight-xr-dev/sentry-dsn"
dsn="" from=""
if [ -n "${MLXR_SENTRY_DSN:-}" ]; then
    dsn="$MLXR_SENTRY_DSN" from="the environment"
elif [ -r "$local_file" ]; then
    dsn="$(head -n 1 "$local_file" | tr -d ' \t\r')" from="~/.config/moonlight-xr-dev/sentry-dsn"
fi
if [ -z "$dsn" ]; then
    echo "Sentry DSN: not found (Save only, no Send)"
    exit 1
fi
if ! [[ "$dsn" =~ ^https://[A-Za-z0-9]+@[A-Za-z0-9.:-]+/([A-Za-z0-9._/-]*/)?[0-9]+$ ]]; then
    echo "Sentry DSN: found in $from, but it is not an https Sentry DSN (its value is not printed)" >&2
    exit 2
fi
if [ -n "$out" ]; then
    ( umask 077; printf '%s\n' "$dsn" > "$out" )
    chmod 600 "$out"
fi
echo "Sentry DSN: found ($from)"
