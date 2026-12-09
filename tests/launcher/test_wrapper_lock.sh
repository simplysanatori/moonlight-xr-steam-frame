#!/bin/bash
# launcher/moonlight-xr-launcher.sh and a leftover "Moonlight XR Native.conf.lock": an empty one goes before the
# launcher starts (QSettings would wait on it for ever), unless a launcher runs; one with content stays. A fake
# launcher records whether the lock was there. GPLv3.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
t="$(mktemp -d)"; trap 'kill $(jobs -p) 2>/dev/null; rm -rf "$t"' EXIT
fails=0
ok() { echo "ok: $1"; }
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }
app="$t/app"; mkdir -p "$app"
cp "$here/../../launcher/moonlight-xr-launcher.sh" "$app/"
cat > "$app/moonlight-xr-launcher" <<'FAKE'
#!/bin/bash
[ -e "$HOME/.config/Moonlight XR Native/Moonlight XR Native.conf.lock" ] && echo lock > "$HOME/seen" || echo none > "$HOME/seen"
echo "${SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD:-unset} ${SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS:-unset}" > "$HOME/sdl"
echo "${SDL_ENABLE_SCREEN_KEYBOARD:-unset} ${SteamDeck:-unset} ${MLXR_STEAMDECK_WAS:-unset}" > "$HOME/kb"
FAKE
chmod +x "$app/moonlight-xr-launcher"
run() { # what the fake launcher saw; the wrapper's log in $t/log; arguments: more NAME=value for its environment
    env -i PATH="$PATH" HOME="$t/home" MLXR_VRTIMING=0 "$@" bash "$app/moonlight-xr-launcher.sh" >/dev/null 2>&1
    cat "$t/home/seen" 2>/dev/null
    cp "$t/home/Games/MoonlightXRNative/moonlight-launcher.log" "$t/log" 2>/dev/null
}
L="$t/home/.config/Moonlight XR Native/Moonlight XR Native.conf.lock"
mkdir -p "$(dirname "$L")"

: > "$L"
[ "$(run)" = none ] && [ ! -e "$L" ] && ok "an empty lock goes before the launcher starts" || fail "empty lock kept"
grep -q "removed an empty settings lock" "$t/log" && ok "the log says so" || fail "nothing in the log: $(cat "$t/log")"
printf '12345\nhost\nmoonlight\n' > "$L"
[ "$(run)" = lock ] && [ -s "$L" ] && ok "a lock with content stays" || fail "a lock with content was removed"
rm -f "$L"
[ "$(run)" = none ] && ! grep -q "settings lock" "$t/log" && ok "no lock: nothing said" || fail "no lock: $(cat "$t/log")"
# a launcher that runs with this HOME (any program file called moonlight-xr-launcher); one with another HOME (a
# launcher of the test runs beside this one, or of another user) does not count
mkdir -p "$t/other"; cp "$(command -v sleep)" "$t/other/moonlight-xr-launcher"
HOME="$t/home" "$t/other/moonlight-xr-launcher" 30 & other=$!
for _ in $(seq 50); do [ "$(readlink /proc/$other/exe 2>/dev/null)" = "$t/other/moonlight-xr-launcher" ] && break; sleep 0.1; done
: > "$L"
[ "$(run)" = lock ] && [ -e "$L" ] && ok "an empty lock stays while a launcher runs" || fail "removed while a launcher runs"
grep -q "a launcher runs: left alone" "$t/log" && ok "the log says why" || fail "no line: $(cat "$t/log")"
kill $other 2>/dev/null; wait $other 2>/dev/null
[ "$(run)" = none ] && [ ! -e "$L" ] && ok "and goes once it has ended" || fail "kept after the other launcher ended"
HOME="$t/elsewhere" "$t/other/moonlight-xr-launcher" 30 & other=$!
for _ in $(seq 50); do [ "$(readlink /proc/$other/exe 2>/dev/null)" = "$t/other/moonlight-xr-launcher" ] && break; sleep 0.1; done
: > "$L"
[ "$(run)" = none ] && [ ! -e "$L" ] && ok "a launcher with another HOME does not keep it" || fail "kept for a launcher with another HOME"
kill $other 2>/dev/null; wait $other 2>/dev/null
# 1.4.0 (Dev 5): Steam Input's pad of the Frame's controllers is not hidden from the launcher's SDL
rm -f "$L"; run >/dev/null
[ "$(cat "$t/home/sdl")" = "1 1" ] && ok "SDL may see Steam Input's pad, with background events" || fail "SDL env: $(cat "$t/home/sdl")"
grep -q "SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD was unset, SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS was unset; both 1 now" "$t/log" \
    && ok "the log says what was there" || fail "no SDL line: $(cat "$t/log")"
# No Steam on-screen keyboard from SDL: the hint and SteamDeck=0, Steam's value passed on for the VR client;
# MLXR_FLAT_SCREEN_KEYBOARD=1 leaves both as they were
run SteamDeck=1 >/dev/null
[ "$(cat "$t/home/kb")" = "0 0 1" ] && ok "screen keyboard off, SteamDeck kept for the VR client" || fail "keyboard env: $(cat "$t/home/kb")"
run >/dev/null
[ "$(cat "$t/home/kb")" = "0 unset unset" ] && ok "no SteamDeck: none made up" || fail "keyboard env, no SteamDeck: $(cat "$t/home/kb")"
run SteamDeck=1 MLXR_FLAT_SCREEN_KEYBOARD=1 >/dev/null
[ "$(cat "$t/home/kb")" = "unset 1 unset" ] && ok "MLXR_FLAT_SCREEN_KEYBOARD=1 keeps SDL's default" || fail "keyboard opt-out: $(cat "$t/home/kb")"
[ $fails = 0 ] && echo "all passed" || echo "$fails failed"
exit $((fails > 0))
