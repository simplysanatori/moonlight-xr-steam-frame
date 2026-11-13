#!/bin/bash
# tools/privacy-check.sh must stop a release when a Sentry DSN is written into a text file. The DSN is
# made up here at run time, so no DSN-shaped text is in the repository. GPLv3.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
command -v python3 >/dev/null || { echo "no python3: privacy-check.sh cannot run here"; exit 77; }
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
key="$(printf '0f%.0s' $(seq 16))"
mkdir "$t/clean" "$t/dirty"
printf 'Send is in this build when MLXR_SENTRY_DSN is set at configure time.\n' > "$t/clean/notes.txt"
printf 'set(MLXR_SENTRY_DSN "https://%s@%s/%s")\n' "$key" "o1.ingest.example.invalid" "4507" > "$t/dirty/cache.cmake"
printf '#define MLXR_SENTRY_DSN "https://%s@%s/%s"\n' "$key" "example.invalid:9000/sentry" "17" > "$t/dirty/dsn.h"
MLXR_PRIVACY_PATTERNS=/nonexistent "$ROOT/tools/privacy-check.sh" "$t/clean" > "$t/clean.out" \
    || { echo "FAIL: a clean folder was flagged"; cat "$t/clean.out"; exit 1; }
MLXR_PRIVACY_PATTERNS=/nonexistent "$ROOT/tools/privacy-check.sh" "$t/dirty" > "$t/dirty.out"
rc=$?
[ "$rc" = 1 ] || { echo "FAIL: a DSN was not flagged (exit $rc)"; cat "$t/dirty.out"; exit 1; }
[ "$(grep -c 'sentry dsn' "$t/dirty.out")" = 2 ] || { echo "FAIL: expected two sentry dsn findings"; cat "$t/dirty.out"; exit 1; }
grep -q "$key" "$t/dirty.out" && { echo "FAIL: the finding printed the key"; exit 1; }
echo "ok"
