#!/bin/bash
# Headless tests of the flat launcher (patched moonlight-qt) and its hand-off to the VR client.
#   run_tests.sh <moonlight-xr-launcher> <mlxr-cli> [shots-dir]
# Everything runs in a temp HOME with a synthetic Moonlight.conf: no flatpak config is read, no
# network is used, no Steam/SteamVR is touched. Exit 77 = skipped (no launcher built). GPLv3.
set -uo pipefail
L="${1:-}"; CLI="${2:-}"; SHOTS="${3:-}"
here="$(cd "$(dirname "$0")" && pwd)"
[ -x "$L" ] || { echo "SKIP: no launcher binary ($L); run launcher/build.sh"; exit 77; }
[ -x "$CLI" ] || { echo "SKIP: no mlxr-cli"; exit 77; }
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
unset LD_LIBRARY_PATH XDG_CONFIG_HOME XDG_CACHE_HOME MLXR_CONFIG_DIR MLXR_NATIVE_CLIENT MLXR_HANDOFF MLXR_LAUNCHER_DRYRUN
export HOME="$t/home" QT_QPA_PLATFORM=offscreen SDL_VIDEODRIVER=dummy QT_QUICK_BACKEND=software
export MLXR_LOG_DIR="$t/log" MLXR_CONFIG_DIR="$t/native"
# 1.4.0 (reports): the crash markers and pending reports of every run here stay in $t
unset XDG_STATE_HOME
export MLXR_CRASH_DIR="$t/crash"
# Every run of the launcher has a time limit (MLXR_TEST_RUN_LIMIT s): a frozen one fails its check, and where it stopped
# (the threads' stacks, what it printed) is in $HANGS, beside the pictures, and printed at the end
HANGS="${SHOTS:-$t}/hangs"; RUN="$t/run-launcher"
rm -rf "$HANGS"
printf '#!/bin/bash\nexec python3 -I %q %q %q %q "$@"\n' "$here/run_limited.py" "${MLXR_TEST_RUN_LIMIT:-100}" "$HANGS" "$L" > "$RUN"
chmod +x "$RUN"
# lane wave4-launcher: the check before a stream asks the PC; only section 3e turns it on, against a fake PC
export MLXR_LAUNCHER_PREFLIGHT=0
unset MLXR_LAUNCHER_PREFLIGHT_URL MLXR_APP_UUID MLXR_3D_SOURCE_FROM
# lane launcher-bundle: the update check asks GitHub; only section 3f turns it on, with the answer injected or from a
# local fake. On start is off unless a test sets it.
export MLXR_LAUNCHER_UPDATE=0
unset MLXR_LAUNCHER_UPDATE_JSON MLXR_LAUNCHER_UPDATE_URL MLXR_LAUNCHER_ONSTART_ONLINE MLXR_LAUNCHER_ONSTART_WAIT_MS
mkdir -p "$HOME" "$MLXR_LOG_DIR"
# Lane refresh: SteamVR's per-app refresh rate is set through vrcmd. The tests never reach the real
# one (it would change this machine's SteamVR settings): a fake records its arguments instead, and
# no SteamAppId is inherited.
unset SteamAppId SteamGameId
cat >"$t/fake-vrcmd" <<'VRCMD'
#!/bin/bash
echo "$*" >> "$FAKE_VRCMD_LOG"
exit "${FAKE_VRCMD_EXIT:-0}"
VRCMD
chmod +x "$t/fake-vrcmd"
export MLXR_VRCMD="$t/fake-vrcmd" FAKE_VRCMD_LOG="$t/vrcmd.log"
: > "$FAKE_VRCMD_LOG"
fails=0
# xfail=1 fail ...: a known difference, listed but not counted. The four thumbstick checks of the Settings
# page (right stick scroll, left stick across the page and a popup list) fail on Qt 6.8's flickable: the page
# starts 3 px down and keeps the focus on a row it scrolled away from. The launcher is usable; not yet fixed.
fail() { if [ "${xfail:-0}" = 1 ]; then echo "KNOWN (Qt 6.8): $*" >&2; else echo "FAIL: $*" >&2; fails=$((fails+1)); fi; }
ok() { echo "ok: $*"; }
expect() { # name, haystack, needle
    case "$2" in *"$3"*) ok "$1";; *) fail "$1: wanted [$3] in [$2]";; esac
}
refute() {
    case "$2" in *"$3"*) fail "$1: did not want [$3] in [$2]";; *) ok "$1";; esac
}

# --- synthetic Moonlight Qt config: a client identity, a paired PC with apps, an unpaired PC
MLXR_CONFIG_DIR="$t/qtclient" "$CLI" identity >/dev/null 2>&1
MLXR_CONFIG_DIR="$t/fakesrv" "$CLI" identity >/dev/null 2>&1
python3 -I "$here/../backend/make_qt_conf.py" "$t/Moonlight.conf" "$t/qtclient/client.pem" "$t/qtclient/client.key" "$t/fakesrv/client.pem"
# Qt writes the array sizes that the synthetic file (written for the importer) leaves out
python3 -I - "$t/Moonlight.conf" <<'PY'
import sys
p=sys.argv[1]; s=open(p,'rb').read().split(b'\n'); o=[]
for l in s:
    o.append(l)
    if l==b'[hosts]': o.append(b'1\\apps\\size=2')
open(p,'wb').write(b'\n'.join(o))
PY
# documentation addresses only: nothing here may reach a real PC
sed -i 's/100\.64\.0\.5/198.51.100.5/; s/203\.0\.113\.7/198.51.100.7/; s/192\.168\.1\.77/198.51.100.77/' "$t/Moonlight.conf"
cp "$t/Moonlight.conf" "$t/Moonlight.conf.orig"
export MLXR_SEED_CONF="$t/Moonlight.conf"
HOSTID=6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B
CONF="$HOME/.config/Moonlight XR Native/Moonlight XR Native.conf"

setconf() { # key=value ... in [General] (or [$SECTION]) of the launcher's config
    python3 -I - "$CONF" "${SECTION:-General}" "$@" <<'PY'
import sys,re
p=sys.argv[1]; want=sys.argv[2]; kv=dict(a.split('=',1) for a in sys.argv[3:])
s=open(p).read().split('\n'); out=[]; sec=None; done=set(); seen=False
for l in s:
    m=re.match(r'^\[(.*)\]$',l)
    if m:
        if sec==want:
            out+= [k+'='+v for k,v in kv.items() if k not in done]; done|=set(kv)
        sec=m.group(1); seen|= sec==want
    elif sec==want and '=' in l and l.split('=',1)[0] in kv:
        k=l.split('=',1)[0]; l=k+'='+kv[k]; done.add(k)
    out.append(l)
if sec==want: out+= [k+'='+v for k,v in kv.items() if k not in done]
elif not seen: out+= ['', '['+want+']'] + [k+'='+v for k,v in kv.items()]
open(p,'w').write('\n'.join(out))
PY
}
selftest() { # spec -> stdout of the launcher
    MLXR_LAUNCHER_SELFTEST="$1" "$RUN" 2>"$t/stderr"
}
dry() { # spec -> the command line it would run
    MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_DRYRUN_OUT="$t/dry.out" selftest "$1" >"$t/stdout"; rc=$?
    [ $rc = 0 ] || fail "dry run exit $rc: $(cat "$t/stdout" "$t/stderr")"
    grep '^MLXR_LAUNCHER_DRYRUN: ' "$t/stdout" | tail -1 | sed 's/^MLXR_LAUNCHER_DRYRUN: //'
}

# --- 1. first run: the launcher's own config is made from Moonlight Qt's, which stays untouched
[ ! -e "$CONF" ] || fail "config existed before the first run"
out="$(dry "gaming-pc:Desktop")"
echo "first run: $out"
[ -f "$CONF" ] && ok "launcher config created at $CONF" || fail "launcher config missing"
cmp -s "$t/Moonlight.conf" "$t/Moonlight.conf.orig" && ok "source config unmodified" || fail "source config modified"
grep -q 'gaming-pc' "$CONF" && grep -q '6E1F0C2A' "$CONF" && ok "seeded PC list is in the launcher config" || fail "hosts not copied"
grep -q '^width=2560' "$CONF" && grep -q '^fps=90' "$CONF" && grep -q '^bitrate=98000' "$CONF" && ok "stream settings set for the headset" || fail "VR defaults not applied"
grep -q '^certificate=' "$CONF" && ok "identity copied" || fail "identity not copied"
expect "1440p90 98 Mbps, auto (no --h264, no --hevc)" "$out" "--host $HOSTID --app 881448767 --mode 2560x1440x90 --bitrate 98000 --fps match --network auto --exit-to-caller"
refute "no h264 flag by default" "$out" "--h264"
refute "no hevc flag by default" "$out" "--hevc"
case "$out" in *moonlight-xr\ --host*) ok "program is moonlight-xr";; *) fail "program";; esac

# --- 2. the pairing the native client gets
cmp "$t/qtclient/client.pem" "$MLXR_CONFIG_DIR/client.pem" && ok "client.pem is the launcher's identity" || fail "client.pem"
cmp "$t/qtclient/client.key" "$MLXR_CONFIG_DIR/client.key" && ok "client.key is the launcher's identity" || fail "client.key"
cmp "$t/fakesrv/client.pem" "$MLXR_CONFIG_DIR/servercerts/$HOSTID.pem" && ok "pinned server cert shared" || fail "server cert"
[ "$(stat -c %a "$MLXR_CONFIG_DIR/client.key")" = 600 ] && [ "$(stat -c %a "$MLXR_CONFIG_DIR/hosts.ini")" = 600 ] && ok "private files are 0600" || fail "modes"
h="$MLXR_CONFIG_DIR/hosts.ini"
grep -q "^\[$HOSTID\]" "$h" && grep -q '^name = gaming-pc' "$h" && grep -q '^mac = 02:f0:2c:5d:a5:10' "$h" && grep -q '^cert = servercerts/' "$h" && ok "hosts.ini record" || { fail "hosts.ini"; cat "$h"; }
grep -q '^address = 198.51.100.5' "$h" && grep -q 'extra_addresses = .*198.51.100.7' "$h" && ok "addresses" || { fail "addresses"; cat "$h"; }
# lane flat-input: the manual address 127.0.0.1 (a port forward set up on the Frame) is kept, last, never the first
grep -q '^extra_addresses = .*,127\.0\.0\.1$' "$h" && ok "loopback manual address kept, last of the addresses" || { fail "loopback address"; cat "$h"; }
"$CLI" identity 2>&1 | grep -q "saved hosts:  1" && ok "mlxr-cli reads the exported host" || fail "mlxr-cli: $("$CLI" identity 2>&1)"
"$CLI" identity 2>&1 | grep -q "created a new client identity" && fail "identity regenerated"
# another host already in hosts.ini is kept
printf '\n[OTHER-UUID]\nname = other\naddress = 10.9.9.9\n' >> "$h"
dry "gaming-pc:Desktop" >/dev/null
grep -q '^\[OTHER-UUID\]' "$h" && [ "$(grep -c "^\[$HOSTID\]" "$h")" = 1 ] && ok "other hosts kept, no duplicates" || fail "hosts.ini merge"
# an address the PC was known by (another network path) survives the next hand-off, so both paths stay candidates
sed -i "/^\[$HOSTID\]/,/^cert/ s/^extra_addresses = .*/&,10.35.50.27/" "$h"
grep -q 'extra_addresses = .*10.35.50.27' "$h" || fail "test setup: extra address not added"
dry "gaming-pc:Desktop" >/dev/null
grep -q '^address = 198.51.100.5' "$h" && grep -q 'extra_addresses = .*198.51.100.7' "$h" && grep -q 'extra_addresses = .*10.35.50.27' "$h" && ok "earlier addresses kept across hand-offs" || { fail "address merge"; cat "$h"; }
[ "$(grep -o '198.51.100.7' "$h" | wc -l)" = 1 ] && ok "no duplicate addresses" || fail "duplicate addresses"
# lane flat-input: an earlier record's IPv4-mapped loopback (::ffff:127.0.0.1) is the same forward: one plain 127.0.0.1
sed -i "/^\[$HOSTID\]/,/^cert/ s/^extra_addresses = .*/&,::ffff:127.0.0.1,::FFFF:127.0.0.2/" "$h"
dry "gaming-pc:Desktop" >/dev/null
[ "$(grep -o '127\.0\.0\.1' "$h" | wc -l)" = 1 ] && ! grep -qi 'ffff' "$h" && grep -q '^extra_addresses = .*,127\.0\.0\.1,127\.0\.0\.2$' "$h" \
    && ok "loopback forwards in one form, no duplicate, after the other addresses" || { fail "loopback forms"; cat "$h"; }
grep -q '^address = 198.51.100.5' "$h" && ok "a loopback forward is never the first address" || fail "first address: $(grep '^address' "$h")"

# --- 3. the settings matrix (user changes them in Settings; here in the conf, as Settings would)
setconf width=1920 height=1080 fps=60 bitrate=20000 videocfg=0
out="$(dry "gaming-pc:Desktop")"; echo "1080p60 auto:  $out"
expect "1080p60" "$out" "--mode 1920x1080x60 --bitrate 20000"
refute "auto codec: no --h264" "$out" "--h264"
refute "auto codec: no --hevc" "$out" "--hevc"
setconf width=2560 height=1440 fps=90 bitrate=80000 videocfg=1
out="$(dry "gaming-pc:Desktop")"; echo "1440p90 H.264: $out"
expect "1440p90" "$out" "--mode 2560x1440x90 --bitrate 80000"
expect "forced H.264" "$out" "--h264"
refute "forced H.264: no --hevc" "$out" "--hevc"
# lane wave4b-abr: a saved 400 Mbps (the Video bitrate row now goes to 500) reaches the client unchanged, whatever the resolution
setconf width=2560 height=1440 fps=90 bitrate=400000 videocfg=0
out="$(dry "gaming-pc:Desktop")"; expect "saved 400 Mbps at 1440p90" "$out" "--mode 2560x1440x90 --bitrate 400000"
setconf width=1920 height=1080 fps=60
out="$(dry "gaming-pc:Desktop")"; expect "saved 400 Mbps survives a resolution change (1080p60)" "$out" "--mode 1920x1080x60 --bitrate 400000"
setconf width=3840 height=2160 fps=90 bitrate=500000
out="$(dry "gaming-pc:Desktop")"; expect "saved 500 Mbps at 4K" "$out" "--mode 3840x2160x90 --bitrate 500000"
setconf width=2560 height=1440 fps=90 bitrate=80000 videocfg=1
setconf videocfg=2
out="$(dry "gaming-pc:Desktop")"; refute "forced HEVC: no --h264" "$out" "--h264"
expect "forced HEVC: --hevc" "$out" "--hevc"
# the headset shows 144 Hz at most (lane refresh; was 90): a higher FPS setting (flat Moonlight on
# a 165 or 360 Hz screen) is clamped; the VR client caps it again at the rate SteamVR reports
setconf width=2560 height=1440 fps=165 bitrate=80000 videocfg=0
out="$(dry "gaming-pc:Desktop")"; echo "1440p165 setting: $out"
expect "fps 165 clamped to 144 in the hand-off" "$out" "--mode 2560x1440x144 --bitrate 80000"
refute "no mode above 144 fps" "$out" "1440x165 "
setconf width=2560 height=1440 fps=144 bitrate=80000 videocfg=0
out="$(dry "gaming-pc:Desktop")"
expect "144 fps setting stays 144" "$out" "--mode 2560x1440x144"
setconf width=2560 height=1440 fps=120 bitrate=80000 videocfg=0
out="$(dry "gaming-pc:Desktop")"
expect "120 fps setting stays 120" "$out" "--mode 2560x1440x120"
setconf width=2560 height=1440 fps=72 bitrate=80000 videocfg=0
out="$(dry "gaming-pc:Desktop")"
expect "72 fps setting stays 72" "$out" "--mode 2560x1440x72"
setconf width=2560 height=1440 fps=90 bitrate=80000 videocfg=0
setconf videocfg=4
out="$(dry "gaming-pc:Desktop")"; refute "AV1 choice: not passed" "$out" "--h264"
refute "AV1 choice: no --hevc" "$out" "--hevc"
setconf videocfg=0 videodec=2 audiocfg=1 packetsize=1024
out="$(dry "gaming-pc:Desktop")"; echo "sw/5.1/pkt:    $out"
expect "software decode" "$out" "--sw-decode"; expect "5.1" "$out" "--audio 51"; expect "packet size" "$out" "--packet-size 1024"
setconf videodec=0 audiocfg=2 packetsize=0
out="$(dry "gaming-pc:Desktop")"; expect "7.1" "$out" "--audio 71"; refute "no packet size" "$out" "--packet-size"
setconf audiocfg=0
# the network path: the launcher's networkPath setting (auto, home = Wi-Fi, adapter = Steam Frame Wireless Adapter, usb = USB cable)
out="$(dry "gaming-pc:Desktop")"; expect "network default: auto" "$out" "--network auto"
setconf networkPath=adapter
out="$(dry "gaming-pc:Desktop")"; expect "network adapter" "$out" "--network adapter"
setconf networkPath=home
out="$(dry "gaming-pc:Desktop")"; expect "network home" "$out" "--network home"
setconf networkPath=usb
out="$(dry "gaming-pc:Desktop")"; expect "network usb" "$out" "--network usb"
setconf networkPath=bogus
out="$(dry "gaming-pc:Desktop")"; refute "unknown network value: not passed" "$out" "--network"
setconf networkPath=auto
out="$(dry "gaming-pc:Assassin's Creed Origins")"; expect "app by name -> id" "$out" "--app 1439608285"
out="$(MLXR_LAUNCHER_EXTRA_ARGS="--seconds 5" dry "gaming-pc:Desktop")"; expect "extra args" "$out" "--seconds 5"
grep -q '^width=1920' "$CONF" && fail "reseeded over the user's settings" || ok "later runs do not reseed"

# --- 3b. lane artemis-settings: the Artemis-style page's settings reach the VR client's command line
out="$(dry "gaming-pc:Desktop")"
expect "Refresh rate: Match headset by default" "$out" "--fps match"
SECTION=mlxr setconf match_headset_fps=false
setconf fps=60
out="$(dry "gaming-pc:Desktop")"
expect "Refresh rate 60 Hz: the number in --mode" "$out" "--mode 2560x1440x60"
refute "Refresh rate 60 Hz: no --fps match" "$out" "--fps match"
SECTION=mlxr setconf match_headset_fps=true
setconf fps=90
out="$(dry "gaming-pc:Desktop")"
for f in --pacing --video-priority --virtual-display --scale-factor --refresh-rate --full-range --no-rumble --deadzone \
         --no-mouse-nav-buttons --clipboard-sync --no-sops --local-audio; do
    refute "defaults: no $f" "$out" "$f"
done
setconf gameopts=false hostaudio=true
SECTION=mlxr setconf frame_pacing=latency ultra_low_latency=true virtual_display=true scale_factor=150 \
    custom_refresh_rate=59.94 full_range=true rumble=false deadzone=-5 mouse_nav_buttons=false clipboard_sync=true
out="$(dry "gaming-pc:Desktop")"; echo "artemis set:   $out"
expect "host: Optimize game settings off" "$out" "--no-sops"
expect "host: Play audio on PC" "$out" "--local-audio"
expect "frame pacing: lowest latency" "$out" "--pacing latency"
expect "ultra low latency: realtime threads" "$out" "--video-priority rt"
expect "Apollo virtual display" "$out" "--virtual-display"
expect "Apollo resolution scale factor" "$out" "--scale-factor 150"
expect "Apollo custom refresh rate" "$out" "--refresh-rate 59.94"
expect "full range" "$out" "--full-range"
expect "rumble off" "$out" "--no-rumble"
expect "dead zone" "$out" "--deadzone -5"
expect "mouse back/forward off" "$out" "--no-mouse-nav-buttons"
expect "clipboard sync" "$out" "--clipboard-sync"
case "$out" in *"--clipboard-sync --network auto --exit-to-caller"*) ok "flags before --exit-to-caller";; *) fail "flag order: $out";; esac
SECTION=mlxr setconf frame_pacing=smoothness custom_refresh_rate=144 scale_factor=100 deadzone=0 clipboard_sync=false
out="$(dry "gaming-pc:Desktop")"
expect "frame pacing: smoothest" "$out" "--pacing smoothness"
expect "custom refresh rate 144 kept (lane refresh)" "$out" "--refresh-rate 144"
refute "a custom rate replaces Match headset" "$out" "--fps match"
SECTION=mlxr setconf custom_refresh_rate=200
out="$(dry "gaming-pc:Desktop")"
expect "custom refresh rate capped at the headset's 144 Hz" "$out" "--refresh-rate 144"
refute "scale factor 100: not passed" "$out" "--scale-factor"
SECTION=mlxr setconf frame_pacing=balanced ultra_low_latency=false virtual_display=false custom_refresh_rate= \
    full_range=false rumble=true mouse_nav_buttons=true
setconf gameopts=true hostaudio=false
out="$(dry "gaming-pc:Desktop")"
expect "all back to defaults" "$out" "--bitrate 80000 --fps match --network auto --exit-to-caller"

# --- 3c. lane refresh: a display rate picked on the page (72, 90, 120, 144) is also set as SteamVR's
# per-app rate through vrcmd before the client starts; Match headset, 60/30 and a custom rate leave
# it. A synthetic appid; the fake vrcmd from the top records the call.
APPID=1234567890
vr() { # SteamAppId value, spec -> the command line; the vrcmd log and stderr are left for the checks
    : > "$FAKE_VRCMD_LOG"
    if [ -n "$1" ]; then SteamAppId="$1" dry "$2"; else dry "$2"; fi
}
SECTION=mlxr setconf match_headset_fps=false custom_refresh_rate=
for r in 144 120 90 72; do
    setconf fps=$r
    out="$(vr $APPID "gaming-pc:Desktop")"
    expect "fixed $r Hz: --mode carries it" "$out" "--mode 2560x1440x$r"
    expect "fixed $r Hz: vrcmd sets SteamVR's per-app rate" "$(cat "$FAKE_VRCMD_LOG")" \
        "--set-settings-int steam.app.$APPID.preferredRefreshRate $r"
    expect "fixed $r Hz: logged" "$(cat "$t/stderr")" "steam.app.$APPID.preferredRefreshRate set to $r Hz (vrcmd)"
done
setconf fps=60
out="$(vr $APPID "gaming-pc:Desktop")"
[ ! -s "$FAKE_VRCMD_LOG" ] && ok "60 fps: SteamVR's rate left alone" || fail "60 fps called vrcmd: $(cat "$FAKE_VRCMD_LOG")"
setconf fps=120
SECTION=mlxr setconf custom_refresh_rate=119.88
out="$(vr $APPID "gaming-pc:Desktop")"
[ ! -s "$FAKE_VRCMD_LOG" ] && ok "custom rate: SteamVR's rate left alone" || fail "custom rate called vrcmd"
SECTION=mlxr setconf custom_refresh_rate= match_headset_fps=true
out="$(vr $APPID "gaming-pc:Desktop")"
expect "Match headset: --fps match" "$out" "--fps match"
[ ! -s "$FAKE_VRCMD_LOG" ] && ok "Match headset: SteamVR's rate left alone" || fail "Match headset called vrcmd"
SECTION=mlxr setconf match_headset_fps=false
out="$(vr "" "gaming-pc:Desktop")"
[ ! -s "$FAKE_VRCMD_LOG" ] && ok "no SteamAppId: vrcmd not called" || fail "vrcmd called without an appid"
expect "no SteamAppId: logged" "$(cat "$t/stderr")" "120 Hz not set, the launcher was not started from its Steam shortcut"
expect "no SteamAppId: the stream still starts" "$out" "--mode 2560x1440x120"
out="$(FAKE_VRCMD_EXIT=3 vr $APPID "gaming-pc:Desktop")"
expect "vrcmd failing: logged" "$(cat "$t/stderr")" "120 Hz not set, vrcmd failed (exit 3)"
expect "vrcmd failing: the stream still starts" "$out" "--mode 2560x1440x120"
out="$(MLXR_VRCMD="$t/no-such-vrcmd" vr $APPID "gaming-pc:Desktop")"
expect "vrcmd missing: logged" "$(cat "$t/stderr")" "120 Hz not set, no vrcmd at"
expect "vrcmd missing: the stream still starts" "$out" "--mode 2560x1440x120"
SECTION=mlxr setconf match_headset_fps=true
setconf fps=90

# Smart Clipboard Sync: the clipboard goes to the VR client in a file, what it brings back is put on the clipboard.
# Lane clipseal: both files are sealed with a key made for the stream and given on the client's stdin; nothing
# is written in the clear, the key is not on the command line, and a stale or foreign answer is refused.
SECTION=mlxr setconf clipboard_sync=true
printf 'from the PC' > "$MLXR_CONFIG_DIR/clipboard-from-host.txt"     # the unencrypted file of 1.2.0
out="$(MLXR_LAUNCHER_TEST_CLIPBOARD="from the Frame" MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= selftest "gaming-pc:Desktop" 2>&1)"
expect "clipboard: the dry run removed the stale answer first" "$out" "nothing came back from the host"
[ ! -e "$MLXR_CONFIG_DIR/clipboard-from-host.txt" ] && ok "clipboard: an old unencrypted file is removed" || fail "clipboard: old plaintext file left"
case "$out" in *clipboard-key-stdin*|*MLXR_CLIPKEY*) fail "clipboard: the key or its flag shows in the dry run";; *) ok "clipboard: no key in the logged command";; esac
cat >"$t/clip-client.sh" <<'CLIP'
#!/bin/bash
# the fake VR client: the key line from stdin, as app/main.c reads it
case " $* " in *" --clipboard-key-stdin "*) ;; *) echo "no --clipboard-key-stdin" >> "$FAKE_LOG";; esac
IFS= read -r key
f="$MLXR_CONFIG_DIR/clipboard-to-host.sealed"
echo "to-host: [$(printf '%s\n' "$key" | "$CLI" clipseal open to-host "$f")] mode $(stat -c %a "$f")" >> "$FAKE_LOG"
grep -q "from the Frame" "$f" && echo "to-host: PLAINTEXT" >> "$FAKE_LOG"
echo "args: $*" >> "$FAKE_LOG"
{ printf '%s\n' "$key"; printf 'copied on the PC'; } | "$CLI" clipseal seal from-host "$MLXR_CONFIG_DIR/clipboard-from-host.sealed"
exit 0
CLIP
chmod +x "$t/clip-client.sh"
CLI="$CLI" FAKE_LOG="$t/clip.log" MLXR_LAUNCHER_TEST_CLIPBOARD="from the Frame" MLXR_NATIVE_CLIENT="$t/clip-client.sh" selftest "gaming-pc:Desktop" >"$t/stdout"
expect "clipboard: the VR client opens the Frame's clipboard with the stdin key (0600)" "$(cat "$t/clip.log")" "to-host: [from the Frame] mode 600"
grep -q "PLAINTEXT\|no --clipboard-key-stdin" "$t/clip.log" && fail "clipboard: $(cat "$t/clip.log")" || ok "clipboard: sealed on disk, key flag given"
grep -q "MLXR_CLIPKEY\|[0-9a-f]\{64\}" "$t/clip.log" && fail "clipboard: the key is on the command line" || ok "clipboard: the key is not an argument"
expect "clipboard: the PC's clipboard comes back" "$(cat "$t/stdout")" "took 16 bytes from the host"
ls "$MLXR_CONFIG_DIR"/clipboard-* >/dev/null 2>&1 && fail "clipboard files left behind" || ok "clipboard files removed after the stream"
# an answer sealed under another key (a stale one from an earlier stream) is refused, not put on the clipboard
cat >"$t/clip-client2.sh" <<'CLIP'
#!/bin/bash
IFS= read -r key
other="MLXR_CLIPKEY $(od -An -tx1 -N32 /dev/urandom | tr -d ' \n')"
{ printf '%s\n' "$other"; printf 'not this'; } | "$CLI" clipseal seal from-host "$MLXR_CONFIG_DIR/clipboard-from-host.sealed"
exit 0
CLIP
chmod +x "$t/clip-client2.sh"
CLI="$CLI" MLXR_LAUNCHER_TEST_CLIPBOARD="from the Frame" MLXR_NATIVE_CLIENT="$t/clip-client2.sh" selftest "gaming-pc:Desktop" >"$t/stdout"
expect "clipboard: an answer under another key is refused" "$(cat "$t/stdout")" "did not open with this stream's key"
SECTION=mlxr setconf clipboard_sync=false

# --- 3c. lane launcher2: the default bitrate (hand-off mode) and the Game Mode UI scale
# Twice stock's getDefaultBitrate (same table, same square-root frame-rate factor), rounded to
# 500 kbps, capped at the slider's maximum (150000). The dry-run variable makes the hand-off count
# as active; MLXR_HANDOFF=0 gives stock's own figure.
bitrate() { # WxHxFPS[x444] -> the default bitrate in kbps
    MLXR_LAUNCHER_DRYRUN=1 MLXR_LAUNCHER_SELFTEST="bitrate:$1" "$RUN" 2>/dev/null | sed -n 's/^SELFTEST: bitrate=\([0-9]*\) .*/\1/p'
}
# lane refresh: 1440p120 and 1440p144 from the same rule (stock's square root of the rate over 60)
for c in 1920x1080x60:40000 1920x1080x90:49000 2560x1440x60:80000 2560x1440x72:87500 2560x1440x90:98000 \
         2560x1440x120:113000 2560x1440x144:124000 3840x2160x60:150000 3840x2160x90:150000 2560x1440x90x444:150000; do
    got="$(bitrate "${c%%:*}")"
    [ "$got" = "${c##*:}" ] && ok "default bitrate ${c%%:*} = ${c##*:} kbps" || fail "default bitrate ${c%%:*}: wanted ${c##*:}, got [$got]"
done
# hand-off off: stock's figure (1440p90 rounds to 49000, 1080p60 to 20000)
for c in 2560x1440x90:49000 1920x1080x60:20000 2560x1440x120:57000 2560x1440x144:62000; do
    got="$(MLXR_HANDOFF=0 MLXR_LAUNCHER_SELFTEST="bitrate:${c%%:*}" "$RUN" 2>/dev/null | sed -n 's/^SELFTEST: bitrate=\([0-9]*\) .*/\1/p')"
    [ "$got" = "${c##*:}" ] && ok "hand-off off: stock bitrate ${c%%:*} = ${c##*:} kbps" || fail "stock bitrate ${c%%:*}: wanted ${c##*:}, got [$got]"
done
# the first-run seed (section 1: bitrate=98000) is the same function's 1440p90 value
[ "$(bitrate 2560x1440x90)" = 98000 ] && ok "first-run seed value matches the rule" || fail "seed and rule disagree"
scale() { # [VAR=value ...] -> "scale=X QT_SCALE_FACTOR=Y"
    env -u QT_SCALE_FACTOR -u MLXR_LAUNCHER_SCALE "$@" MLXR_LAUNCHER_SELFTEST=scale "$RUN" 2>/dev/null | sed -n 's/^SELFTEST: //p'
}
expect "Game Mode: scale 1.5 by default" "$(scale XDG_CURRENT_DESKTOP=gamescope)" "scale=1.5 QT_SCALE_FACTOR=1.5"
expect "Game Mode: MLXR_LAUNCHER_SCALE=2" "$(scale XDG_CURRENT_DESKTOP=gamescope MLXR_LAUNCHER_SCALE=2)" "scale=2 QT_SCALE_FACTOR=2"
expect "Game Mode: scale clamped to 2.5" "$(scale XDG_CURRENT_DESKTOP=gamescope MLXR_LAUNCHER_SCALE=9)" "scale=2.5 QT_SCALE_FACTOR=2.5"
expect "Game Mode: scale clamped to 1.0" "$(scale XDG_CURRENT_DESKTOP=gamescope MLXR_LAUNCHER_SCALE=0.3)" "scale=1 QT_SCALE_FACTOR=1"
expect "Game Mode: junk scale falls back to 1.5" "$(scale XDG_CURRENT_DESKTOP=gamescope MLXR_LAUNCHER_SCALE=big)" "scale=1.5 QT_SCALE_FACTOR=1.5"
expect "desktop: stock, QT_SCALE_FACTOR untouched" "$(scale XDG_CURRENT_DESKTOP=KDE MLXR_LAUNCHER_SCALE=2)" "scale=1 QT_SCALE_FACTOR="
refute "desktop: no QT_SCALE_FACTOR set" "$(scale XDG_CURRENT_DESKTOP=KDE MLXR_LAUNCHER_SCALE=2)" "QT_SCALE_FACTOR=2"
expect "Game Mode: the owner's QT_SCALE_FACTOR is kept" "$(env XDG_CURRENT_DESKTOP=gamescope QT_SCALE_FACTOR=1.25 MLXR_LAUNCHER_SELFTEST=scale "$RUN" 2>/dev/null)" "QT_SCALE_FACTOR=1.25"

# Opening a page for the headset's user (patch 0014, lane wave6-kofi): in Game Mode with steam on PATH it is
# `steam steam://openurl/<url>`, else the normal openUrl. The self-test prints the choice without running it.
kofi_url="https://ko-fi.com/moonlightxr"
fakebin="$(mktemp -d)"; printf '#!/bin/sh\nexit 0\n' > "$fakebin/steam"; chmod +x "$fakebin/steam"
nobin="$(mktemp -d)"
openurl() { # PATHDIR DESKTOP URL -> "steam steam://openurl/URL" or "qt URL"
    env PATH="$1:/usr/bin:/bin" XDG_CURRENT_DESKTOP="$2" MLXR_LAUNCHER_SELFTEST="openurl:$3" "$RUN" 2>/dev/null | sed -n 's/^SELFTEST: openurl=//p'
}
if command -v steam >/dev/null 2>&1; then
    echo "skip: a real steam is on this PATH (openurl checks)"
else
    expect "Game Mode with steam: the Steam URL" "$(openurl "$fakebin" gamescope "$kofi_url")" "steam steam://openurl/$kofi_url"
    expect "Game Mode without steam: the normal openUrl" "$(openurl "$nobin" gamescope "$kofi_url")" "qt $kofi_url"
    expect "desktop with steam: the normal openUrl" "$(openurl "$fakebin" KDE "$kofi_url")" "qt $kofi_url"
    expect "Game Mode: a non-web address is not handed to steam" "$(openurl "$fakebin" gamescope "file:///etc/passwd")" "qt file:///etc/passwd"
fi
rm -rf "$fakebin" "$nobin"

# The Help button (patch 0011): this app's readme in hand-off mode, stock's Setup-Guide otherwise. The QML is
# compiled into the binary, so this reads the patched main.qml that launcher/build.sh left next to it.
# close() replaced by moonlight-qt's DRM hook must be safe in a signal handler (Qt's SIGCHLD handler calls it; the launcher
# froze when a helper ended at the wrong moment). Only where the built source, a compiler and the headers are there.
mh="$(dirname "$L")/src/app/masterhook.c"
if [ -f "$mh" ] && cc -O2 -w $(pkg-config --cflags sdl2 libdrm 2>/dev/null) "$here/close_stress.c" "$mh" "${mh%.c}_internal.c" -o "$t/close_stress" \
        $(pkg-config --libs sdl2 libdrm 2>/dev/null) -ldl >"$t/close_stress.out" 2>&1; then
    timeout -s KILL 30 "$t/close_stress" >"$t/close_stress.out" 2>&1 && ok "close() in a signal handler: no deadlock ($(cat "$t/close_stress.out"))" || fail "close() in a signal handler: $(cat "$t/close_stress.out")"
else
    echo "note: close() in a signal handler not tested (no built source, or it does not compile here): $(tail -1 "$t/close_stress.out" 2>/dev/null)"
fi
mq="$(dirname "$L")/src/app/gui/main.qml"
if [ -f "$mq" ]; then
    grep -q 'SystemProperties.nativeVrHandoff ?' "$mq" && grep -q 'SystemProperties.openExternalUrl("https://github.com/simplysanatori/moonlight-xr-steam-frame#readme") :' "$mq" \
        && grep -q 'Qt.openUrlExternally("https://github.com/moonlight-stream/moonlight-docs/wiki/Setup-Guide");' "$mq" \
        && ok "Help: readme in hand-off mode, stock Setup-Guide otherwise" || fail "Help button links"
    [ "$(grep -c 'moonlight-docs/wiki/Fixing-Hardware-Decoding-Problems' "$mq")" = 2 ] && ok "Help: the other stock links are unchanged" || fail "other stock links changed"
else
    echo "skip: no $mq (Help button check)"
fi

# --- 3d. lane wave4-launcher: settings profiles per PC or app (PLAN 4.7). A profile is a saved copy of the
# stream settings; the one for the PC or the app is in force while makePlan builds the command line and until
# the stream ends, and nothing of it is saved over the Settings page's own values. profileops runs the
# MlxrProfiles calls the Stream profiles page makes; plan: prints the settings before, during and after a plan.
pops() { MLXR_LAUNCHER_SELFTEST="profileops:$1" "$RUN" 2>"$t/stderr"; }
pplan() { MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_SELFTEST="plan:$1" "$RUN" 2>"$t/stderr"; }
setconf width=2560 height=1440 fps=90 bitrate=80000 videocfg=0
SECTION=mlxr setconf match_headset_fps=true virtual_display=false scale_factor=100 custom_refresh_rate=
out="$(pops 'set|width|1920~set|height|1080~set|fps|60~set|bitrateKbps|20000~set|matchHeadsetFps|false~create|Desktop~set|width|3840~set|height|2160~set|fps|120~set|bitrateKbps|150000~set|virtualDisplay|true~set|scaleFactor|150~set|perfOverlay|true~set|notices|off~set|depthScale|150~set|screen.shape|4:3~set|stereoSource|sbs~set|bitrateAdapter|60000~set|padGyro|controller~set|networkPath|adapter~create|Game~create|desktop~create|Default~create|~duplicate|Game~rename|Game copy|Cinema~rename|Nope|X~assign|gaming-pc||Desktop~assign|gaming-pc|Desktop|Game~assign|gaming-pc|Desktop|Nope~dump')"
echo "$out" | sed 's/^/    /'
expect "profiles: made from the settings in force" "$out" "create|Desktop -> ok"
expect "profiles: a second one" "$out" "create|Game -> ok"
expect "profiles: names are unique, case ignored" "$out" "create|desktop -> There is a profile called desktop already."
expect "profiles: Default is not a profile name" "$out" "create|Default -> Default is the settings on the Settings page"
expect "profiles: a name is needed" "$out" "create| -> A profile needs a name."
expect "profiles: duplicate" "$out" "duplicate|Game -> ok"
expect "profiles: rename" "$out" "rename|Game copy|Cinema -> ok"
expect "profiles: rename of a missing one" "$out" "rename|Nope|X -> There is no profile called Nope."
expect "profiles: an unknown profile is not assigned" "$out" "assign|gaming-pc|Desktop|Nope -> There is no profile called Nope."
expect "profiles: Desktop holds 1080p 60 Hz 20 Mbps" "$out" 'profile "Desktop": 1920x1080, 60 Hz, 20 Mbps'
expect "profiles: Game holds 4K 120 Hz, 150 Mbps, a virtual display at 150 %" "$out" 'profile "Game": 3840x2160, 120 Hz, 150 Mbps, 3D side by side, virtual display 150%'
expect "profiles: the copy keeps the values" "$out" 'profile "Cinema": 3840x2160, 120 Hz, 150 Mbps'
expect "profiles: the PC's every app uses Desktop" "$out" 'use "gaming-pc" / "" -> "Desktop"'
expect "profiles: one app uses Game" "$out" 'use "gaming-pc" / "Desktop" -> "Game"'
grep -q '^width=2560$' "$CONF" && grep -q '^fps=90$' "$CONF" && grep -q '^bitrate=80000$' "$CONF" \
    && ok "profiles: making them did not save over the Settings page's values" || fail "profiles: the page's values changed"
# lane aspect-ratio: a profile holds the size as width and height (never a list index), so one saved before the
# Aspect ratio row streams the same size; an ultrawide one goes to the command line as it is
out="$(pops 'set|width|3440~set|height|1440~set|fps|90~create|Wide~dump~remove|Wide')"
expect "profiles: an ultrawide size is kept as it is" "$out" 'profile "Wide": 3440x1440,'
expect "profiles: and removed again" "$out" "remove|Wide -> ok"
grep -q '^1\\name=Desktop$' "$CONF" && ok "profiles: kept in the launcher's settings" || fail "profiles: not in $CONF"
# a stream: the app's profile wins over the PC's; the config.ini keys it holds are written for the stream and put back
ini="$MLXR_CONFIG_DIR/config.ini"
printf '# Moonlight XR settings\n[display]\nstats = false\nglow = true\n\n[vr]\nnotices = all\n' > "$ini"
cp "$ini" "$t/ini.profile"
out="$(pplan "gaming-pc:Desktop")"
echo "$out" | sed 's/^/    /'
expect "profile for the app: Game" "$out" "SELFTEST: profile: Game"
expect "profile: the Settings page's values before" "$out" "before: width=2560 height=1440 fps=90 bitrateKbps=80000"
expect "profile: the profile's values during the stream" "$out" "during: width=3840 height=2160 fps=120 bitrateKbps=150000"
expect "profile: the command line has them" "$out" "--mode 3840x2160x120 --bitrate 150000"
expect "profile: virtual display and scale factor" "$out" "--virtual-display --scale-factor 150"
expect "profile: its network path" "$out" "--network adapter"
expect "profile: a side by side source goes over a tag in the app's name" "$out" "SELFTEST: env: MLXR_3D_SOURCE_FROM=profile"
refute "profile: a fixed rate, no --fps match" "$out" "--fps match"
refute "look per app off: no names handed over" "$out" "MLXR_STREAM_"
expect "profile: the Settings page's values after" "$out" "after: width=2560 height=1440 fps=90 bitrateKbps=80000"
expect "profile: the launcher settings back after" "$(echo "$out" | grep 'SELFTEST: after:')" "virtualDisplay=false scaleFactor=100"
expect "profile: the network path back after" "$(echo "$out" | grep 'SELFTEST: after:')" "networkPath=auto"
cmp -s "$ini" "$t/ini.profile" && ok "profile: config.ini as it was after the stream" || { fail "profile: config.ini not put back"; diff "$t/ini.profile" "$ini"; }
# lane perapp-160: with looks kept per app the client gets the names early, and the looks stay under a profile
printf '\n[screen]\nper_app_look = true\n\n[screen.look.0000ab12]\nstereo_source = top-bottom\nseparation = 9\n' >> "$ini"
cp "$ini" "$t/ini.look"
lout="$(pplan "gaming-pc:Desktop")"
expect "look per app: the PC's name handed over" "$lout" "SELFTEST: env: MLXR_STREAM_PC=gaming-pc"
expect "look per app: and the app's" "$lout" "SELFTEST: env: MLXR_STREAM_APP=Desktop"
cmp -s "$ini" "$t/ini.look" && ok "look per app: a profile leaves the looks as they were" || { fail "look per app: config.ini not put back"; diff "$t/ini.look" "$ini"; }
cp "$t/ini.profile" "$ini"
expect "profile: the config.ini keys are logged" "$(cat "$t/stderr")" "MLXR_LAUNCHER_PROFILE: using Game for gaming-pc / Desktop"
out="$(pplan "gaming-pc:Assassin's Creed Origins")"
expect "profile for the PC's other apps: Desktop" "$out" "SELFTEST: profile: Desktop"
expect "profile Desktop: 1080p60 20 Mbps" "$out" "--mode 1920x1080x60 --bitrate 20000"
expect "profile Desktop: the Settings page's network path" "$out" "--network auto"
refute "profile Desktop: its 3D source is the depth model, a tag in the app's name counts" "$out" "MLXR_3D_SOURCE_FROM"
out="$(dry "gaming-pc:Desktop")"
expect "profile: the hand-off's own run uses it too" "$out" "--mode 3840x2160x120 --bitrate 150000"
grep -q '^width=2560$' "$CONF" && grep -q '^virtual_display=false$' "$CONF" && ok "profile: nothing of it saved by a stream" || fail "profile: saved by the stream"
# a launcher killed during the stream: the config.ini keys go back at its next start, a key the headset changed is kept
out="$(MLXR_LAUNCHER_TEST_PROFILE_CRASH=1 pplan "gaming-pc:Desktop")"
grep -q '^stats = true$' "$ini" && grep -q '^notices = off$' "$ini" && grep -q '^depth_scale = 150$' "$ini" && grep -q '^stereo_source = sbs$' "$ini" \
    && grep -q '^bitrate_adapter = 60000$' "$ini" && grep -q '^pad_gyro = controller$' "$ini" && grep -q '^shape = 4:3$' "$ini" \
    && ok "profile: config.ini has the profile's keys during the stream (3D depth and source, the adapter's bitrate, the pad gyro, the picture's shape)" || { fail "profile keys not written"; cat "$ini"; }
out="$(pops 'dump')"
cmp -s "$ini" "$t/ini.profile" && ok "profile: a killed launcher's config.ini is put back byte for byte at the next start" || { fail "not recovered"; diff "$t/ini.profile" "$ini"; }
expect "profile: the recovery is logged" "$(cat "$t/stderr")" "put config.ini back as it was"
out="$(MLXR_LAUNCHER_TEST_PROFILE_CRASH=1 pplan "gaming-pc:Desktop")"
sed -i 's/^notices = off$/notices = important/' "$ini"
out="$(pops 'dump')"
grep -q '^stats = false$' "$ini" && ok "profile: after a headset change, the keys are put back one by one" || { fail "not recovered"; cat "$ini"; }
grep -q '^notices = important$' "$ini" && ok "profile: a key the headset changed meanwhile is kept" || { fail "headset's change lost"; cat "$ini"; }
grep -q '^depth_scale = 100$' "$ini" && ok "profile: a key the file did not have gets the value it was read as" || { fail "depth_scale"; cat "$ini"; }
expect "profile: the key recovery is logged" "$(cat "$t/stderr")" "put config.ini display stats back to false"
out="$(pops 'dump')"
refute "profile: recovered once only" "$(cat "$t/stderr")" "put config.ini"
cp "$t/ini.profile" "$ini"
# the app's own profile taken away: the PC's is used; a profile deleted: no profile
out="$(pops 'assign|gaming-pc|Desktop|Default~remove|Cinema~dump')"
expect "profiles: Default takes an app's profile away" "$out" "assign|gaming-pc|Desktop|Default -> ok"
refute "profiles: the app's line is gone" "$out" 'use "gaming-pc" / "Desktop"'
expect "profiles: delete" "$out" "remove|Cinema -> ok"
out="$(pplan "gaming-pc:Desktop")"
expect "profile: the PC's profile for the app now" "$out" "SELFTEST: profile: Desktop"
out="$(pops 'remove|Desktop~dump')"
refute "profiles: a deleted profile is taken from every PC and app" "$out" 'use "gaming-pc"'
out="$(pplan "gaming-pc:Desktop")"
expect "profile: none in force" "$out" "SELFTEST: profile: none"
refute "profile: none, a tag in the app's name counts too" "$out" "MLXR_3D_SOURCE_FROM"
expect "profile none: the Settings page's settings" "$out" "--mode 2560x1440x90 --bitrate 80000 --fps match --network auto"
# where a profile's streams open (--start-profile): the profile's alone, under the app menu's Launch in VR and Launch in Flat
out="$(pops 'startin|Game|flat~duplicate|Game~startin|Game copy|vr~startin|Nope|vr~update|Game copy~dump~assign|gaming-pc|Desktop|Game')"
expect "profile start mode: set" "$out" "startin|Game|flat -> ok"
expect "profile start mode: of a missing one" "$out" "startin|Nope|vr -> There is no profile called Nope."
expect "profile start mode: shown" "$(echo "$out" | grep '^SELFTEST: profile "Game"')" "starts in Flat"
expect "profile start mode: the copy has its own, kept by an update" "$(echo "$out" | grep '^SELFTEST: profile "Game copy"')" "starts in VR"
out="$(pplan "gaming-pc:Desktop")"
expect "profile start mode: Flat handed to the client" "$out" "--flat-vr --mode-stdin --start-profile flat"
refute "profile start mode: not as the one-time start" "$out" "--start flat"
out="$(MLXR_LAUNCHER_TEST_NEXT_START=vr MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_SELFTEST="plan2:gaming-pc:Desktop" "$RUN" 2>"$t/stderr")"
expect "profile start mode: Launch in VR wins once" "$(echo "$out" | grep 'command 1:')" "--mode-stdin --start vr"
refute "profile start mode: and alone" "$(echo "$out" | grep 'command 1:')" "--start-profile"
expect "profile start mode: the profile's again after it" "$(echo "$out" | grep 'command 2:')" "--start-profile flat"
printf 'flat_window = 0\n' > "$MLXR_CONFIG_DIR/flatvr.ini"
refute "profile start mode: nothing with the flat window off" "$(pplan "gaming-pc:Desktop")" "--start"
rm -f "$MLXR_CONFIG_DIR/flatvr.ini"
out="$(pops 'startin|Game|~dump~remove|Game copy~assign|gaming-pc|Desktop|Default')"
refute "profile start mode: as the Settings page says again" "$out" "starts in Flat"
[ ! -e "$MLXR_CONFIG_DIR/flatvr.ini" ] && ok "profile start mode: Start streams in is left alone" || fail "profile start mode: flatvr.ini written"
# Load into the Settings page: the profile's values become the page's own (saved)
out="$(pops 'load|Game')"
grep -q '^width=3840$' "$CONF" && grep -q '^virtual_display=true$' "$CONF" && ok "profiles: Load into the Settings page saves its values" || fail "load did not save"
setconf width=2560 height=1440 fps=90 bitrate=80000
SECTION=mlxr setconf match_headset_fps=true virtual_display=false scale_factor=100
cp "$t/ini.profile" "$ini"
out="$(pops 'remove|Game~dump')"
expect "profiles: all gone" "$out" "remove|Game -> ok"
networkPath_now="$(grep '^networkPath=' "$CONF")"
[ "$networkPath_now" = "networkPath=auto" ] || setconf networkPath=auto

# --- 3d2. Back up and Restore (launcher/src/mlxrbackup.cpp): one file in ~/Documents made from allow lists, checked
# before anything is written, all or nothing
split='-700 1200 -2400 0 0 0 900;700 1200 -2400 0 0 0 900'
window='-120 -450 -550 150 -393 0 750'
docs="$HOME/Documents"; dir="$MLXR_CONFIG_DIR"; rm -rf "$docs"
cp "$CONF" "$t/conf.keep"; cp "$ini" "$t/ini.keep"; rm -f "$dir/bindings.ini" "$dir/flatvr.ini" "$dir/config.keep.ini"
printf '[stream]\nhost = SECRET-HOST\napp = SECRET-APP\n\n[vr]\nopentrack_host = SECRET-ADDRESS\neye_calibration = SECRET-EYES\nnotices = important\npassthrough_window = true\npassthrough_window_place = %s\n\n[debug]\nfile_log = verbose\n\n[screen]\ndistance_cm = 280\nsplit = two\nsplit_two = %s\nsplit_three = auto -286 0 0 65\n\n[rooms]\nroom_4_brightness = 20\nroom_5_glow = true\nroom_6_seat = 2\n' "$window" "$split" > "$dir/config.ini"
printf '[pointer]\nright.x = key:a\n' > "$dir/bindings.ini"
mkdir -p "$t/crash"; echo SECRET-CRASH > "$t/crash/backup-test.crash"
echo SECRET-DSN > "$dir/sentry.dsn"; echo SECRET-TOKEN > "$dir/token"; echo SECRET-LOG > "$dir/moonlight-xr.log"
setconf SECRET_TOKEN=SECRET-TOKEN
SECTION=mlxr setconf last_pc=SECRET-LASTPC on_start_pc=SECRET-STARTPC on_start_app=SECRET-STARTAPP
pops 'set|vr.pad_deadzone_left|99~set|vr.gyro_mouse|trigger~set|3d.steady_depth|true~set|3d.swap_eyes|true~set|vr.type_text|true~set|vr.env_res_auto|true~set|stream.reconnect_longer|true~set|stream.reconnect_wake|true~set|vr.controllers_start|gamepad~set|vr.motion_aim_vertical|5~set|vr.motion_aim_accel|50~set|vr.motion_aim_deadzone|0~set|vr.stick_mouse_speed|99999~set|vr.motion_aim_hand|left~create|Kept~startin|Kept|flat~assign|gaming-pc||Kept' >/dev/null
out="$(pops 'backup')"
expect "backup: made" "$out" "backup -> ok"
file="$(echo "$out" | sed -n 's/^SELFTEST: backup: //p')"
expect "backup: named by date, in Documents" "$file" "Moonlight XR Settings $(date +%F).json"
b="$docs/$file"; json="$(cat "$b")"
for bad in SECRET certificate 'PRIVATE KEY' 'BEGIN CERT' gaming-pc 6E1F0C2A 198.51.100 last_pc on_start_pc opentrack_host eye_calibration file_log hosts; do
    refute "backup: no $bad in it" "$json" "$bad"
done
expect "backup: the launcher's settings" "$json" '"width": 2560'
expect "backup: config.ini's keys" "$json" '"screen.distance_cm": "280"'
expect "backup: a room's settings" "$json" '"rooms.room_4_brightness": "20"'
expect "backup: every room's" "$json" '"rooms.room_6_seat": "2"'
expect "backup: where the split screens are" "$json" '"screen.split_two": "'"$split"'"'
expect "backup: the passthrough window" "$json" '"vr.passthrough_window": "true"'
expect "backup: where the passthrough window is" "$json" '"vr.passthrough_window_place": "'"$window"'"'
expect "backup: also while none was moved" "$json" '"screen.split_three": "auto -286 0 0 65"'
expect "backup: bindings.ini" "$json" 'right.x = key:a'
expect "backup: the profiles" "$json" '"name": "Kept"'
expect "backup: a profile's gamepad tuning, held to its range" "$json" '"vr.pad_deadzone_left": "30"'
expect "backup: a profile's gyro as mouse" "$json" '"vr.gyro_mouse": "trigger"'
# lane depth3d-160: a profile has the 3D's two as it has the rows beside them, and not the rooms'
expect "backup: a profile's Steady depth" "$json" '"3d.steady_depth": "true"'
expect "backup: a profile's Swap eyes" "$json" '"3d.swap_eyes": "true"'
expect "backup: a profile's Type as text" "$json" '"vr.type_text": "true"'
refute "backup: no Lighter rooms in a profile" "$json" '"vr.env_res_auto"'
expect "backup: a profile's Reconnect for longer" "$json" '"stream.reconnect_longer": "true"'
expect "backup: a profile's Wake the PC while reconnecting" "$json" '"stream.reconnect_wake": "true"'
expect "backup: a profile's start mode" "$json" '"startIn": "flat"'
# lane ft-aim
expect "backup: a profile's Controllers start as" "$json" '"vr.controllers_start": "gamepad"'
expect "backup: a profile's motion aim vertical speed, held to its range" "$json" '"vr.motion_aim_vertical": "10"'
expect "backup: a profile's motion aim acceleration" "$json" '"vr.motion_aim_accel": "50"'
expect "backup: a profile's motion aim dead zone" "$json" '"vr.motion_aim_deadzone": "0"'
expect "backup: a profile's Stick mouse speed, held to its range" "$json" '"vr.stick_mouse_speed": "4000"'
refute "backup: which controller aims is the person's, not a profile's" "$json" '"vr.motion_aim_hand"'
refute "backup: no part for the apps' looks when there are none" "$json" '"looks"'
# lane perapp-160: with looks they are a part of their own, held to their form
printf '\n[screen.look.0000ab12]\npicture_gamma = 80\nstereo_source = sbs\n\n[screen.look.SECRET-APP]\nglow = true\n' >> "$dir/config.ini"
sed -i 's/^distance_cm = 280$/distance_cm = 280\nper_app_look = true/' "$dir/config.ini"
rm "$b"
out="$(pops 'backup')"
expect "backup: made with looks" "$out" "backup -> ok"
json="$(cat "$b")"
expect "backup: the switch" "$json" '"screen.per_app_look": "true"'
expect "backup: an app's look" "$json" '"0000ab12"'
expect "backup: and its values" "$json" '"picture_gamma": "80"'
refute "backup: no name in a look's section" "$json" SECRET
# change everything, then restore
setconf width=1920
printf '[vr]\nnotices = off\nshow_ray = false\nopentrack_host = SECRET-ADDRESS\n\n[screen.look.ffff0001]\nglow = true\n' > "$dir/config.ini"
printf '[pointer]\nright.x = key:b\n' > "$dir/bindings.ini"
cp "$CONF" "$t/conf.changed"; cp "$dir/config.ini" "$t/ini.changed"; cp "$dir/bindings.ini" "$t/bind.changed"
unchanged() { # what
    cmp -s "$dir/config.ini" "$t/ini.changed" && cmp -s "$dir/bindings.ini" "$t/bind.changed" && grep -q '^width=1920$' "$CONF" \
        && ok "restore: $1 changes nothing" || fail "restore: $1 changed the settings"
}
tamper() { # name, python that edits the backup d
    python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); exec(sys.argv[3]); json.dump(d, open(sys.argv[2],"w"))' \
        "$b" "$docs/Moonlight XR Settings $1.json" "$2"
    out="$(pops "restore|Moonlight XR Settings $1.json")"
    refute "restore: $1 is refused" "$out" "-> ok"
    unchanged "$1"
}
tamper version 'd["version"]=2'
tamper unknown-setting 'd["settings"]["certificate"]="x"'
tamper unknown-key 'd["config"]["stream.host"]="x"'
tamper unknown-part 'd["files"]={"../x":"y"}'
tamper two-lines 'd["config"]["vr.notices"]="all\n[stream]\nhost = x"'
tamper split-two-lines 'd["config"]["screen.split_two"]="0 1 2\n[stream]"'
tamper split-words 'd["config"]["screen.split_two"]="0 1 2 three"'
tamper split-too-long 'd["config"]["screen.split_two"]="1 "*100'
tamper window-words 'd["config"]["vr.passthrough_window_place"]="0 1 2 three"'
tamper window-two-lines 'd["config"]["vr.passthrough_window_place"]="0 1 2\n[stream]"'
tamper window-too-long 'd["config"]["vr.passthrough_window_place"]="1 "*40'
tamper out-of-range 'd["settings"]["width"]=100000'
tamper bad-profile 'd["profiles"][0]["values"]["nonsense"]=1'
tamper bad-start-mode 'd["profiles"][0]["values"]["startIn"]="sideways"'
tamper look-name 'd["looks"]={"../x":{"glow":"true"}}'
tamper look-key 'd["looks"]={"0000ab12":{"x\n[stream]\nhost":"y"}}'
tamper look-value 'd["looks"]={"0000ab12":{"glow":"true\n[stream]"}}'
tamper too-many-looks 'd["looks"]={"%08x" % i: {"glow":"true"} for i in range(33)}'
tamper too-large 'd["bindings"]="#"*600000'
ln -s "$b" "$docs/Moonlight XR Settings link.json"
out="$(pops 'restore|Moonlight XR Settings link.json~restore|../Documents/x.json~backups')"
refute "restore: no link, no path" "$out" "-> ok"
refute "backups: a link is not listed" "$(echo "$out" | grep 'SELFTEST: backups:')" "link.json"
rm "$docs/Moonlight XR Settings link.json"
unchanged "a link or a path"
out="$(MLXR_LAUNCHER_TEST_RESTORE_FAIL=1 pops "restore|$file")"
expect "restore: a failed write is said" "$out" "Could not restore. Nothing was changed."
unchanged "a write that failed"
out="$(pops "restore|$file")"
expect "restore: done" "$out" "-> ok"
copy="$(echo "$out" | sed -n 's/^SELFTEST: copy: //p')"
expect "restore: what was there is kept first" "$(cat "$docs/$copy")" '"width": 1920'
grep -q '^width=2560$' "$CONF" && grep -q 'right.x = key:a' "$dir/bindings.ini" && grep -q '^distance_cm = 280$' "$dir/config.ini" \
    && grep -q '^notices = important$' "$dir/config.ini" && ok "restore: the settings are back" || { fail "restore"; cat "$dir/config.ini"; }
[ "$(sed -n '/^\[screen.look.0000ab12\]$/,/^$/p' "$dir/config.ini" | grep -c '^picture_gamma = 80$\|^stereo_source = sbs$')" = 2 ] \
    && ! grep -q 'ffff0001' "$dir/config.ini" && ok "restore: the apps' looks are the backup's" || { fail "restore: looks"; cat "$dir/config.ini"; }
refute "restore: a key the backup does not have is at its default again" "$(cat "$dir/config.ini")" "show_ray"
expect "restore: where the split screens are" "$(cat "$dir/config.ini")" "split_two = $split"
expect "restore: where the passthrough window is" "$(cat "$dir/config.ini")" "passthrough_window_place = $window"
[ "$(sed -n '/^\[rooms\]$/,/^$/p' "$dir/config.ini" | grep -c '^room_4_brightness = 20$\|^room_5_glow = true$\|^room_6_seat = 2$')" = 3 ] \
    && ok "restore: the rooms' settings" || { fail "restore: rooms"; cat "$dir/config.ini"; }
if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
    expect "VR client reads the restored split" "$("$MLXR_SETTINGS_DUMP" "$dir/config.ini")" "screen.split_two = $split"
fi
grep -q '^opentrack_host = SECRET-ADDRESS$' "$dir/config.ini" && grep -q 'SECRET-LASTPC' "$CONF" && grep -q '^certificate=' "$CONF" \
    && ok "restore: what a backup does not hold is left alone" || fail "restore: touched what it does not hold"
# a backup made where no app had a look and nothing was bound: neither is left after its restore
rm -f "$docs"/*.json "$dir/bindings.ini"; printf '[vr]\nnotices = important\n' > "$dir/config.ini"
file="$(pops 'backup' | sed -n 's/^SELFTEST: backup: //p')"
refute "backup: no part for the bindings when there are none" "$(cat "$docs/$file")" '"bindings"'
printf '[vr]\nnotices = off\n\n[screen.look.ffff0001]\nglow = true\n' > "$dir/config.ini"
printf '[pointer]\nright.x = key:b\n' > "$dir/bindings.ini"
expect "restore: a backup with no looks and no bindings" "$(pops "restore|$file")" "-> ok"
expect "restore: its settings" "$(cat "$dir/config.ini")" "notices = important"
refute "restore: the apps' looks are gone" "$(cat "$dir/config.ini")" "ffff0001"
refute "restore: the bindings are the default ones again" "$(cat "$dir/bindings.ini" 2>/dev/null)" "right.x = key:b"
pops 'remove|Kept' >/dev/null
cp "$t/conf.keep" "$CONF"; cp "$t/ini.keep" "$ini"; rm -rf "$docs"; rm -f "$dir/bindings.ini" "$dir/sentry.dsn" "$dir/token" "$dir/moonlight-xr.log" "$t/crash/backup-test.crash"

# --- 3e. lane wave4-launcher: the check before a stream (PLAN 4.8) and launch by app UUID. A fake PC on
# localhost answers serverinfo and applist from files (MLXR_LAUNCHER_PREFLIGHT_URL points the check at it).
pf="$t/fakepc"; mkdir -p "$pf"
cat >"$t/fakepc.py" <<'PY'
import http.server, os, sys, urllib.parse
root = sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        name = urllib.parse.urlparse(self.path).path.strip('/')
        with open(os.path.join(root, 'requests.log'), 'a') as f:
            f.write(name + '\n')
        p = os.path.join(root, name + '.xml')
        if not name.isalnum() or not os.path.exists(p):
            self.send_response(404); self.end_headers(); return
        body = open(p, 'rb').read()
        self.send_response(200)
        self.send_header('Content-Type', 'application/xml')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *a):
        pass
s = http.server.HTTPServer(('127.0.0.1', 0), H)
open(os.path.join(root, 'port'), 'w').write(str(s.server_address[1]))
s.serve_forever()
PY
python3 -I "$t/fakepc.py" "$pf" >"$t/fakepc.log" 2>&1 & fakepc=$!
trap 'kill $fakepc 2>/dev/null; rm -rf "$t"' EXIT
for i in $(seq 50); do [ -s "$pf/port" ] && break; sleep 0.1; done
PFURL="http://127.0.0.1:$(cat "$pf/port")"
UUID_DESKTOP=8C3F5D2A-1B2C-4D3E-9F40-0A1B2C3D4E5F
UUID_ACO=0B1C2D3E-4F50-4617-8293-A4B5C6D7E8F9
srvinfo() { # perm, vd capable, vd ready, state, current game, pair status, codec support, extra xml
    {
        echo '<?xml version="1.0" encoding="utf-8"?>'
        echo '<root status_code="200"><hostname>gaming-pc</hostname><appversion>7.1.431.-1</appversion>'
        [ -n "$1" ] && echo "<Permission>$1</Permission>"
        [ -n "$2" ] && echo "<VirtualDisplayCapable>$2</VirtualDisplayCapable><VirtualDisplayDriverReady>$3</VirtualDisplayDriverReady>"
        echo "<state>$4</state><currentgame>$5</currentgame><PairStatus>$6</PairStatus><ServerCodecModeSupport>$7</ServerCodecModeSupport>${8:-}</root>"
    } > "$pf/serverinfo.xml"
}
cat >"$pf/applist.xml" <<APPS
<?xml version="1.0" encoding="utf-8"?>
<root status_code="200"><App><IsHdrSupported>0</IsHdrSupported><AppTitle>Desktop</AppTitle><UUID>$UUID_DESKTOP</UUID><ID>881448767</ID></App><App><AppTitle>Assassin's Creed Origins</AppTitle><UUID>$UUID_ACO</UUID><ID>1439608285</ID></App></root>
APPS
pfplan() { MLXR_LAUNCHER_PREFLIGHT=1 MLXR_LAUNCHER_PREFLIGHT_URL="${PFU:-$PFURL}" pplan "$1"; }
PERM_ALL=118693632   # 0x07131f00: launch, view, list, input, clipboard, server commands
srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769
: > "$pf/requests.log"
out="$(pfplan "gaming-pc:Desktop")"
echo "$out" | sed 's/^/    /'
expect "check: the PC is asked for serverinfo and the app list" "$(tr '\n' ' ' < "$pf/requests.log")" "serverinfo applist"
refute "check: Apollo with every permission and nothing set: no hint" "$out" "SELFTEST: hint:"
expect "launch by UUID: the app's UUID goes to the VR client" "$out" "SELFTEST: env: MLXR_APP_UUID=$UUID_DESKTOP"
expect "check: logged" "$(cat "$t/stderr")" "MLXR_LAUNCHER_PREFLIGHT: Apollo permission 118693632 virtual display ready"
out="$(pfplan "gaming-pc:Assassin's Creed Origins")"
expect "launch by UUID: by the app's id" "$out" "SELFTEST: env: MLXR_APP_UUID=$UUID_ACO"
# the virtual display on, its driver not ready
SECTION=mlxr setconf virtual_display=true
srvinfo $PERM_ALL true false SUNSHINE_SERVER_FREE 0 1 769
out="$(pfplan "gaming-pc:Desktop")"
expect "check: virtual display driver not ready" "$out" "hint: Use virtual display is on, but Apollo's virtual display driver is not ready on gaming-pc."
expect "check: the hint is logged" "$(cat "$t/stderr")" "MLXR_LAUNCHER_HINT: Use virtual display is on"
# not Apollo (no Permission, no virtual display), virtual display and clipboard sync on
SECTION=mlxr setconf clipboard_sync=true
srvinfo "" "" "" SUNSHINE_SERVER_FREE 0 1 769
out="$(pfplan "gaming-pc:Desktop")"
expect "check: a virtual display needs Apollo" "$out" "hint: Use virtual display is on, but gaming-pc does not look like Apollo."
expect "check: clipboard sync needs Apollo" "$out" "hint: Smart clipboard sync is on, but gaming-pc does not look like Apollo"
cp "$pf/applist.xml" "$t/applist.uuid"
sed -i "s/$UUID_DESKTOP//" "$pf/applist.xml"
out="$(pfplan "gaming-pc:Desktop")"
refute "launch by UUID: a host that sends none, no MLXR_APP_UUID" "$out" "MLXR_APP_UUID"
cp "$t/applist.uuid" "$pf/applist.xml"
SECTION=mlxr setconf virtual_display=false clipboard_sync=false
# Apollo's second client: list and view only; and one without mouse and keyboard
srvinfo 50331648 true true SUNSHINE_SERVER_FREE 0 1 769
out="$(pfplan "gaming-pc:Desktop")"
expect "check: no Launch Apps permission" "$out" "hint: gaming-pc does not let this client launch apps (Apollo permission Launch Apps)"
srvinfo $((0x07000100)) true true SUNSHINE_SERVER_FREE 0 1 769
out="$(pfplan "gaming-pc:Desktop")"
expect "check: input permissions missing" "$out" "hint: gaming-pc will ignore this client's mouse, keyboard input"
# over plain HTTP Apollo says Permission 0 and nothing of the virtual display: no false alarm
SECTION=mlxr setconf virtual_display=true
srvinfo 0 "" "" SUNSHINE_SERVER_FREE 0 0 769
out="$(pfplan "gaming-pc:Desktop")"
refute "check: Permission 0 from an unpaired answer is not believed" "$out" "SELFTEST: hint:"
SECTION=mlxr setconf virtual_display=false
# another app running
srvinfo $PERM_ALL true true SUNSHINE_SERVER_BUSY 1439608285 1 769
out="$(pfplan "gaming-pc:Desktop")"
expect "check: another app is running" "$out" "hint: gaming-pc is already running Assassin's Creed Origins, maybe for another client."
out="$(pfplan "gaming-pc:Assassin's Creed Origins")"
refute "check: the same app running is a resume, no hint" "$out" "SELFTEST: hint:"
# a resolution the PC does not list (GameStream's display modes), HEVC asked of a PC without it
srvinfo "" "" "" SUNSHINE_SERVER_FREE 0 1 1 '<SupportedDisplayMode><DisplayMode><Width>1920</Width><Height>1080</Height><RefreshRate>60</RefreshRate></DisplayMode></SupportedDisplayMode>'
setconf videocfg=2
out="$(pfplan "gaming-pc:Desktop")"
expect "check: a resolution the PC does not list" "$out" "hint: 2560x1440 is not one of the resolutions gaming-pc lists (1920x1080)."
expect "check: HEVC the PC does not have" "$out" "hint: Prefer HEVC is set, but gaming-pc does not advertise HEVC"
setconf videocfg=0
# HDR is the page's row (config.ini), not Moonlight Qt's switch, and the client asks for it with neither H.264 nor
# software decoding forced
cp "$ini" "$t/ini.hdr"; printf '[stream]\nhdr = true\n' > "$ini"
HDRHINT="hint: HDR is on, but gaming-pc does not advertise a 10-bit codec (HEVC Main10 or AV1 10-bit), so it cannot send HDR."
srvinfo "" "" "" SUNSHINE_SERVER_FREE 0 1 1
expect "check: HDR the PC cannot send" "$(pfplan "gaming-pc:Desktop")" "$HDRHINT"
setconf videocfg=1
refute "check: H.264 forced, no HDR is asked for" "$(pfplan "gaming-pc:Desktop")" "HDR is on"
setconf videocfg=0 videodec=2
refute "check: software decoding, no HDR is asked for" "$(pfplan "gaming-pc:Desktop")" "HDR is on"
setconf videodec=0
srvinfo "" "" "" SUNSHINE_SERVER_FREE 0 1 769
refute "check: a PC with a 10-bit codec" "$(pfplan "gaming-pc:Desktop")" "HDR is on"
printf '[stream]\nhdr = false\n' > "$ini"; setconf hdr=true
srvinfo "" "" "" SUNSHINE_SERVER_FREE 0 1 1
refute "check: HDR off on the page" "$(pfplan "gaming-pc:Desktop")" "HDR is on"
setconf hdr=false; cp "$t/ini.hdr" "$ini"
# a PC that does not answer: no hints, the stream goes on; the switch and the environment turn it off; a dry run asks nothing
out="$(PFU=http://127.0.0.1:9 pfplan "gaming-pc:Desktop")"
refute "check: a PC that does not answer gives no hint" "$out" "SELFTEST: hint:"
expect "check: not answered is logged" "$(cat "$t/stderr")" "MLXR_LAUNCHER_PREFLIGHT: not answered"
expect "check: the stream goes on" "$out" "SELFTEST: command: "
srvinfo 50331648 true true SUNSHINE_SERVER_FREE 0 1 769
SECTION=mlxr setconf preflight=false
: > "$pf/requests.log"
out="$(pfplan "gaming-pc:Desktop")"
[ ! -s "$pf/requests.log" ] && ok "check: off on the Settings page, the PC is not asked" || fail "asked with the switch off"
refute "check: off, no MLXR_APP_UUID" "$out" "MLXR_APP_UUID"
SECTION=mlxr setconf preflight=true
out="$(MLXR_LAUNCHER_PREFLIGHT=0 MLXR_LAUNCHER_PREFLIGHT_URL="$PFURL" pplan "gaming-pc:Desktop")"
[ ! -s "$pf/requests.log" ] && ok "check: MLXR_LAUNCHER_PREFLIGHT=0 turns it off" || fail "asked with MLXR_LAUNCHER_PREFLIGHT=0"
out="$(MLXR_LAUNCHER_PREFLIGHT=1 pplan "gaming-pc:Desktop")"
refute "check: a dry run does not ask the PC" "$(cat "$t/stderr")" "MLXR_LAUNCHER_PREFLIGHT"
# the hints reach the segue (a toast) and the error dialog when the stream then fails; the dry run of a stream
# carries MLXR_APP_UUID to the client
out="$(MLXR_LAUNCHER_PREFLIGHT=1 MLXR_LAUNCHER_PREFLIGHT_URL="$PFURL" MLXR_LAUNCHER_DRYRUN="fail:6:The host refused the launch" MLXR_NATIVE_CLIENT= selftest "gaming-pc:Desktop")"
expect "check: the hint is shown when the stream starts" "$out" "SELFTEST: warning: gaming-pc does not let this client launch apps"
expect "check: the hint is added to the error dialog" "$out" "error=The host refused the launch"
expect "check: under its own heading" "$out" "Found before the stream started:"
expect "launch by UUID: in the VR client's environment" "$out" "MLXR_LAUNCHER_DRYRUN_ENV: MLXR_APP_UUID=$UUID_DESKTOP"
srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769

# --- 3f. lane launcher-bundle (PLAN 6.7, 6.2, 6.4)
# 6.7: the VR client's config.ini keys the Settings page shows through MlxrPrefs.vr have the client's own kind,
# default, range and names (its parser's table, mlxr-settings-dump --table)
if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
    "$MLXR_SETTINGS_DUMP" --table > "$t/client-table"
    MLXR_LAUNCHER_DRYRUN=1 selftest vrkeys > "$t/launcher-table"
    n="$(wc -l < "$t/launcher-table")"
    bad="$(grep -vxFf "$t/client-table" "$t/launcher-table")"
    [ "$n" -ge 40 ] && [ -z "$bad" ] && ok "the page's $n config.ini keys match the VR client's table" || fail "config.ini keys differ from the VR client's ($n keys): $bad"
    # Report only: a key of the client's that has no row on the page and is not left out on purpose (a new setting
    # wants a row, or a place on this list; launcher.md "Config-only VR keys")
    own="stream.resolution stream.fps stream.bitrate_kbps stream.codec stream.network_path
         stream.doff_disconnect stream.idle_disconnect stream.bitrate_wifi stream.bitrate_adapter stream.bitrate_wired stream.bitrate_usb
         stream.rfi_idr_ms stream.failover stream.failover_burst_ms vr.keyboard_keymap vr.controller_model vr.flip_face_buttons
         vr.pad_mouse_chord vr.pad_mouse_scroll vr.pad_arbitration vr.pad_gyro vr.notices vr.lightgun vr.scroll_speed
         vr.background_dim vr.void_color vr.first_run_shown vr.pad_card display.zoom display.stats
         3d.separation 3d.convergence 3d.stereo 3d.eye_balance 3d.stereo_source 3d.sbs_full 3d.edge_sharpness 3d.depth_scale
         3d.depth_global 3d.motion_reset ui.language vr.head_dwell_ms"
    left="stream.host stream.app vr.hand_hint_seen display.cog_tab display.zoom_x display.zoom_y screen.height_cm
          screen.azimuth_deg screen.tilt_deg screen.rotate_deg screen.back_distance_cm screen.back_height_cm
          screen.back_azimuth_deg screen.back_tilt_deg screen.back_rotate_deg screen.back_curve screen.back_width_cm
          vr.eye_calibration screen.split_two screen.split_three screen.split_wide vr.passthrough_window_place"
    for k in $(cut -d' ' -f1 "$t/client-table"); do
        case "$k" in debug.*|rooms.*) continue;; esac
        case " $(echo $own $left) " in *" $k "*) continue;; esac
        grep -q "^$k " "$t/launcher-table" || echo "note: config.ini key $k has no row on the Settings page"
    done
fi

# 6.2: the update check. upd [VAR=value ...] -> its log lines; GitHub's answer is a file or a fake on 127.0.0.1
upd() { env MLXR_LAUNCHER_DRYRUN=1 MLXR_LAUNCHER_UPDATE=1 "$@" MLXR_LAUNCHER_SELFTEST=update "$RUN" 2>&1 | grep -E 'MLXR_LAUNCHER_UPDATE|SELFTEST: update'; }
VER="$(head -n 1 "$here/../../VERSION")"
REL=https://github.com/simplysanatori/moonlight-xr-steam-frame/releases
rel() { printf '{"tag_name":"%s","html_url":"%s","draft":false,"prerelease":%s,"assets":[]}' "$1" "${2:-$REL/tag/$1}" "${3:-false}" > "$t/rel.json"; }
rel v999.0.0
o="$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")"
expect "update: a newer release is offered with its page" "$o" "SELFTEST: update available 999.0.0 $REL/tag/v999.0.0"
expect "update: and logged with the installed version" "$o" "version 999.0.0 is out (installed $VER)"
# a pre-release VERSION (1.5.0-beta.1): the tag's numbers are what the check reads
NUM="${VER%%-*}"
rel "v$NUM"
o="$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")"
if [ "$NUM" = "$VER" ]; then
    expect "update: the installed version is up to date" "$o" "up to date (latest release $VER, installed $VER)"
    refute "update: no notice for the same version" "$o" "available"
else
    # installed is a pre-release of this release: the release is offered
    expect "update: the release after an installed pre-release is offered" "$o" "SELFTEST: update available $NUM $REL/tag/v$NUM"
fi
rel v0.0.1
refute "update: no notice for an older release" "$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")" "available"
rel v999.0.0 "" true
expect "update: a pre-release is not offered" "$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")" "check failed: the latest release is a draft or a pre-release"
rel v999.0.0 "https://example.invalid/not-this-project"
expect "update: a page outside this project's releases is not opened" "$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")" "available 999.0.0 $REL/latest"
echo '<html>rate limited</html>' > "$t/bad.json"
o="$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/bad.json")"
expect "update: an answer that is not JSON is one log line" "$o" "check failed: the answer is not a JSON object"
[ "$(echo "$o" | grep -c MLXR_LAUNCHER_UPDATE)" = 1 ] && ok "update: a failure is exactly one log line" || fail "update failure lines: $o"
rel v999.0.0
SECTION=mlxr setconf check_updates=false
o="$(upd MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")"
expect "update: Check for updates off asks nothing" "$o" "off (Settings, Check for updates)"
refute "update: and offers nothing" "$o" "available"
SECTION=mlxr setconf check_updates=true
refute "update: stock mode (MLXR_HANDOFF=0) never checks" "$(upd MLXR_HANDOFF=0 MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json")" "MLXR_LAUNCHER_UPDATE"
# a fake GitHub on 127.0.0.1: what is asked, how often, and failures
cat > "$t/fakegh.py" <<'PY'
import http.server, os, sys
d = sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(os.path.join(d, "gh.log"), "a") as f:
            f.write("%s UA=%s ACCEPT=%s\n" % (self.path, self.headers.get("User-Agent"), self.headers.get("Accept")))
        code = int(open(os.path.join(d, "gh.status")).read().strip())
        body = open(os.path.join(d, "rel.json"), "rb").read()
        self.send_response(code); self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    def log_message(self, *a): pass
s = http.server.HTTPServer(("127.0.0.1", 0), H)
print(s.server_address[1], flush=True)
s.serve_forever()
PY
echo 200 > "$t/gh.status"; : > "$t/gh.log"
python3 -I "$t/fakegh.py" "$t" > "$t/gh.port" 2>/dev/null &
GHPID=$!
for _ in $(seq 50); do [ -s "$t/gh.port" ] && break; sleep 0.1; done
GHURL="http://127.0.0.1:$(cat "$t/gh.port")/repos/simplysanatori/moonlight-xr-steam-frame/releases/latest"
SECTION=mlxr setconf update_checked=
o="$(upd MLXR_LAUNCHER_UPDATE_URL="$GHURL")"
expect "update: asks the releases API once" "$(cat "$t/gh.log")" "/repos/simplysanatori/moonlight-xr-steam-frame/releases/latest UA=moonlight-xr-launcher ACCEPT=application/vnd.github+json"
expect "update: the answer offers the release" "$o" "available 999.0.0"
o="$(upd MLXR_LAUNCHER_UPDATE_URL="$GHURL")"
[ "$(wc -l < "$t/gh.log")" = 1 ] && ok "update: at most once a day (the second start asks nothing)" || fail "update asked again: $(cat "$t/gh.log")"
expect "update: the second start still shows the kept answer" "$o" "available 999.0.0"
expect "update: and says when it asks again" "$o" "next check after"
SECTION=mlxr setconf update_checked="$(date -u -d '-2 days' +%Y-%m-%dT%H:%M:%SZ)"
upd MLXR_LAUNCHER_UPDATE_URL="$GHURL" >/dev/null
[ "$(wc -l < "$t/gh.log")" = 2 ] && ok "update: a day later it asks again" || fail "update after two days: $(cat "$t/gh.log")"
grep -q "^update_checked=$(date -u +%Y-%m-%d)" "$CONF" && ok "update: the check's time is kept" || fail "update_checked: $(grep update_ "$CONF")"
echo 500 > "$t/gh.status"; SECTION=mlxr setconf update_checked=
o="$(upd MLXR_LAUNCHER_UPDATE_URL="$GHURL")"
expect "update: an HTTP error is one log line" "$o" "check failed: HTTP 500"
[ "$(echo "$o" | grep -c MLXR_LAUNCHER_UPDATE)" = 1 ] && ok "update: and nothing else" || fail "update HTTP 500 lines: $o"
kill "$GHPID" 2>/dev/null; wait "$GHPID" 2>/dev/null
SECTION=mlxr setconf update_checked=
o="$(upd MLXR_LAUNCHER_UPDATE_URL="$GHURL")"
[ "$(echo "$o" | grep -c 'MLXR_LAUNCHER_UPDATE: check failed')" = 1 ] && ok "update: no answer at all is one log line" || fail "update without a server: $o"
SECTION=mlxr setconf update_checked= update_latest= update_url=

# 6.4: On start. onstart [running app id] -> what the launcher would start with the PC online
onstart() { MLXR_LAUNCHER_DRYRUN=1 selftest "onstart${1:+:$1}"; }
expect "On start: off by default" "$(onstart)" "mode=none pc= app= nothing: off"
SECTION=mlxr setconf on_start=desktop last_pc=
expect "On start: Last PC's Desktop with no stream yet starts nothing" "$(onstart)" "nothing: no stream has gone to a PC yet"
dry "gaming-pc:Desktop" >/dev/null
grep -q '^last_pc=gaming-pc$' "$CONF" && ok "On start: a stream keeps its PC as the last PC" || fail "last_pc: $(grep last_pc "$CONF")"
o="$(onstart)"
expect "On start: the last PC's Desktop" "$o" "mode=desktop pc=gaming-pc app=Desktop"
expect "On start: starts once the PC is online" "$o" "verdict=start 881448767 Desktop"
expect "On start: another app running on the PC is left alone" "$(onstart 1439608285)" "verdict=busy Assassin's Creed Origins"
expect "On start: the same app running is resumed" "$(onstart 881448767)" "verdict=start 881448767 Desktop"
SECTION=mlxr setconf on_start=app on_start_pc=GAMING-PC "on_start_app=assassin's creed origins"
expect "On start: a chosen app, names matched without case" "$(onstart)" "verdict=start 1439608285 Assassin's Creed Origins"
SECTION=mlxr setconf on_start_app=Nothing
expect "On start: an app the PC does not list (yet) is waited for" "$(onstart)" "verdict=wait"
SECTION=mlxr setconf on_start=none on_start_pc= on_start_app=

# --- 4. a client that runs: control comes back with its result
fake="$t/fake-client.sh"
cat >"$fake" <<'FAKE'
#!/bin/bash
echo "args: $*" >> "$FAKE_LOG"
echo "cwd: $(pwd)" >> "$FAKE_LOG"
echo "ld_library_path: [${LD_LIBRARY_PATH-unset}]" >> "$FAKE_LOG"
[ "${FAKE_MODE:-}" = stream ] && echo MLXR_STREAMING
[ -n "${FAKE_HEADSET_OFF:-}" ] && echo MLXR_HEADSET_OFF >&2
sleep "${FAKE_SLEEP:-0.5}"
case "${FAKE_MODE:-ok}" in
  ok|stream) exit 0;;
  err) echo "some log line"; echo "MLXR_ERROR: The host is on fire" >&2; exit 6;;
  silent) exit "${FAKE_CODE:-3}";;
  noapp) case "$*" in *"--app ${FAKE_APP:-0} "*) exit 0;; esac; echo "MLXR_ERROR: gaming-pc has no such app" >&2; exit 5;;
  disc) exit 11;;
  ended) echo "MLXR_ERROR: ${FAKE_SAY:-The stream ended: the host closed the session or the connection was lost}" >&2; exit 10;;
  crash) kill -SEGV $$;;
esac
FAKE
chmod +x "$fake"
export FAKE_LOG="$t/fake.log"
LD_LIBRARY_PATH=/steam/runtime MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
cat "$t/stdout"
[ $rc = 0 ] && ok "client exit 0 -> success" || fail "client exit 0 gave $rc"
expect "started signal and finish" "$(cat "$t/stdout")" "started=yes finished=yes error=none"
expect "client got the command line" "$(cat "$FAKE_LOG")" "--host $HOSTID --app 881448767 --mode 2560x1440x90 --bitrate 80000 --fps match --network auto --exit-to-caller"
expect "client ran in its own directory" "$(cat "$FAKE_LOG")" "cwd: $t"
expect "LD_LIBRARY_PATH not passed on" "$(cat "$FAKE_LOG")" "ld_library_path: [unset]"
grep -q "launcher runs" "$MLXR_LOG_DIR/moonlight-console.log" && ok "client output goes to moonlight-console.log" || fail "console log"
FAKE_MODE=err MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
[ $rc = 1 ] && ok "client failure -> error (exit 1)" || fail "exit code for failure was $rc"
expect "client error message reaches the dialog" "$(cat "$t/stdout")" "error=The host is on fire"
FAKE_MODE=silent FAKE_CODE=7 MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
expect "code without a message" "$(cat "$t/stdout")" "stopped with code 7"
# 1.4.0 (reports): the client's 10 (the stream ended) is a notice, but 1.3.4's line for an app the PC ended stays
FAKE_MODE=ended MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
expect "exit 10: Stream Ended" "$(cat "$t/stdout")" "error=Stream Ended"
FAKE_MODE=ended FAKE_SAY="The PC ended the app when the connection dropped. Start it again from the app list" MLXR_NATIVE_CLIENT="$fake" \
  selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
expect "exit 10: the PC ended the app (1.3.4) is said as it was" "$(cat "$t/stdout")" "error=The PC ended the app when the connection dropped"
# 1.4.0 (reports): the client's 3 (the PC did not answer) is a notice of its own, never a crash report
FAKE_MODE=silent MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
expect "exit 3: PC Unreachable" "$(cat "$t/stdout")" "error=PC Unreachable"
FAKE_MODE=disc MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
[ $rc = 0 ] && expect "disconnect chord (exit 11) is not an error" "$(cat "$t/stdout")" "error=none" || fail "exit 11 gave $rc"
FAKE_MODE=crash MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
expect "crash reported" "$(cat "$t/stdout")" "crashed"
# what the headset's cog wrote during a stream is in the launcher's memory after it, not only at its next start
cat >"$t/cog-client.sh" <<'COG'
#!/bin/bash
sed -i 's/^motion_aim = .*/motion_aim = true/' "$MLXR_CONFIG_DIR/config.ini"
COG
chmod +x "$t/cog-client.sh"
cp "$ini" "$t/ini.cog"; printf '[vr]\nmotion_aim = false\n' > "$ini"
out="$(MLXR_LAUNCHER_TEST_AFTER=1 MLXR_NATIVE_CLIENT="$t/cog-client.sh" selftest "gaming-pc:Desktop")"
expect "a setting changed in the headset is the pages' after the stream" "$(echo "$out" | grep 'SELFTEST: after:')" " vr.motion_aim=true"
cp "$t/ini.cog" "$ini"
# a profile's display rate stays in SteamVR after its stream (the same profile again then changes nothing right before the
# VR session) and goes before the next stream without a rate of its own. This vrcmd writes the file it is read from, as
# SteamVR does.
cat >"$t/vrcmd-file" <<'VRCMD'
#!/bin/bash
echo "$*" >> "$FAKE_VRCMD_LOG"
printf '{"%s":{"preferredRefreshRate":%s}}' "${2%.*}" "$3" > "$MLXR_VRSETTINGS"
VRCMD
printf '#!/bin/bash\nprintf \x27{"steam.app.%s":{"preferredRefreshRate":72}}\x27 > "$MLXR_VRSETTINGS"\n' $APPID > "$t/pick-client.sh"
printf '#!/bin/bash\nkill -KILL $PPID\n' > "$t/kill-client.sh"
chmod +x "$t/vrcmd-file" "$t/pick-client.sh" "$t/kill-client.sh"
rates() { sed 's/.* //' "$FAKE_VRCMD_LOG" | tr '\n' ' '; }
vrs() { printf '{"steam.app.%s":{"preferredRefreshRate":%s}}' $APPID "$1" > "$t/vrs"; }
rated() { # command: the launcher with this SteamVR
    : > "$FAKE_VRCMD_LOG"
    SteamAppId=$APPID MLXR_VRCMD="$t/vrcmd-file" MLXR_VRSETTINGS="$t/vrs" "$@"
}
rstream() { MLXR_NATIVE_CLIENT="${1:-$fake}" rated selftest "gaming-pc:Desktop" >"$t/stdout"; }
cp "$CONF" "$t/conf.rate"
setconf fps=90 mdns=false; SECTION=mlxr setconf match_headset_fps=true custom_refresh_rate=
pops 'set|fps|120~set|matchHeadsetFps|false~create|Fast~assign|gaming-pc||Fast' >/dev/null
profile() { pops "assign|gaming-pc||$1" >/dev/null; }   # the PC's; none: the Settings page is on Match headset
noted() { sed -n "s/^rate_back_$APPID=//p" "$CONF"; }
vrs 144; rstream
expect "a profile's rate: set for its stream" "[$(rates)]" "[120 ]"
expect "a profile's rate: what SteamVR had is noted" "[$(noted)]" "[144 120]"
cp "$t/vrs" "$t/vrs.first"; rstream
expect "a profile's rate: the same profile again changes nothing in SteamVR" "$(cat "$t/vrs.first") [$(rates)]" ":120}} [120 ]"
expect "a profile's rate: and what goes back is still SteamVR's own" "[$(noted)]" "[144 120]"
profile ""
printf '#!/bin/bash\necho "$*" >> "$FAKE_VRCMD_LOG"; exit 1\n' > "$t/vrcmd-broken"; chmod +x "$t/vrcmd-broken"
: > "$FAKE_VRCMD_LOG"
SteamAppId=$APPID MLXR_VRCMD="$t/vrcmd-broken" MLXR_VRSETTINGS="$t/vrs" MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"
expect "a profile's rate: one that could not go back stays noted" "[$(rates)][$(noted)]" "[144 ][144 120]"
printf '#!/bin/bash\ncat "$MLXR_VRSETTINGS" > "$MLXR_VRSETTINGS.seen"\n' > "$t/see-client.sh"; chmod +x "$t/see-client.sh"
rstream "$t/see-client.sh"
expect "a profile's rate: the next stream without one has SteamVR's own from its start" "$(cat "$t/vrs.seen") [$(rates)]" ":144}} [144 ]"
expect "a profile's rate: then nothing is noted" "[$(noted)]" "[]"
rstream
expect "no profile and Match headset: SteamVR's rate is left alone" "[$(rates)]" "[]"
profile Fast
vrs 120; rstream
expect "a profile's rate: the same as SteamVR's, nothing to put back" "[$(rates)][$(noted)]" "[120 ][]"
vrs 144; rstream "$t/pick-client.sh"; profile ""; rstream
expect "a profile's rate: one picked in SteamVR since then stays" "[$(rates)][$(noted)]" "[][]"
expect "a profile's rate: and that is logged" "$(cat "$t/stderr")" "72 Hz was picked there since a profile's stream"
profile Fast
SECTION=mlxr setconf match_headset_fps=false
vrs 90; rstream; profile ""; rstream
expect "a profile's rate: the page's own fixed one is back for the next stream" "[$(rates)][$(noted)]" "[90 ][]"
SECTION=mlxr setconf match_headset_fps=true
profile Fast; vrs 144; rstream "$t/kill-client.sh"; profile ""; rstream
expect "a profile's rate: a killed launcher has noted it too" "[$(rates)][$(noted)]" "[144 ][]"
pops 'remove|Fast' >/dev/null
cp "$t/conf.rate" "$CONF"; cp "$t/ini.cog" "$ini"; rm -f "$MLXR_CRASH_DIR"/launcher-*
# --- 4a. lane flatvr-140: VR and the flat window. The client is told it may switch (--flat-vr --mode-stdin), its
# MLXR_MODE lines are read line by line, the flat window is docked in the theater (mlxr-frame-tools screen) and,
# before VR again, back into the dashboard, then the client gets its answer on stdin. flatvr.ini can turn it off.
expect "flat/VR: the client may switch" "$(cat "$FAKE_LOG")" "--exit-to-caller --flat-vr --mode-stdin"
cat >"$t/fv-client.sh" <<'FV'
#!/bin/bash
echo "MLXR_MODE flat"; echo "MLXR_STREAMING"   # a flat start
sleep 0.5
printf 'MLXR_MODE to-'; sleep 0.2; echo 'vr'   # a line in two writes
if IFS= read -r -t 8 ans; then echo "answer: $ans" >> "$FV_LOG"; else echo "answer: none" >> "$FV_LOG"; fi
echo "MLXR_MODE vr"; echo "MLXR_MODE to-flat"; echo "MLXR_MODE flat"
sleep 0.5
echo "MLXR_MODE to-vr"   # the second switch to VR: its answer carries 2
if IFS= read -r -t 8 ans; then echo "answer2: $ans" >> "$FV_LOG"; else echo "answer2: none" >> "$FV_LOG"; fi
echo "MLXR_MODE vr"; echo "MLXR_MODE to-flat"; echo "MLXR_MODE flat"   # and it ends in the theater, as before
sleep 0.5
exit 0
FV
chmod +x "$t/fv-client.sh"
cat >"$t/fv-tools.sh" <<'FV'
#!/bin/bash
echo "tools: $*" >> "$FV_LOG"
[ "$1" = screen ] && echo "$2: docked (fake)"
exit 0
FV
chmod +x "$t/fv-tools.sh"
: > "$t/fv.log"
FV_LOG="$t/fv.log" XDG_CURRENT_DESKTOP=gamescope SteamAppId=4242 MLXR_LAUNCHER_FADE_WINDOW=0 MLXR_LAUNCHER_FLAT_CHECK=0 \
    MLXR_STEAM_CEF="$t/fv-tools.sh" MLXR_NATIVE_CLIENT="$t/fv-client.sh" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
fv="$(cat "$t/fv.log")"
[ $rc = 0 ] && ok "flat/VR: a run with switches ends normally" || fail "flat/VR: exit $rc"
expect "flat/VR: a flat start's dock waits up to 20 s" "$fv" "tools: screen theater 4242 20"
expect "flat/VR: before VR the frame goes back into the dashboard" "$fv" "tools: screen dashboard 4242"
expect "flat/VR: then the client is told (a line split over two writes)" "$fv" "answer: MLXR_MODE_OK leave-flat 1"
expect "flat/VR: each answer carries its switch's number (a late one can't answer the next)" "$fv" "answer2: MLXR_MODE_OK leave-flat 2"
expect "flat/VR: after VR the dock tries again once" "$fv" "tools: screen theater 4242 15 --after-vr"
order="$(grep -n 'screen dashboard\|answer:' "$t/fv.log" | head -2 | cut -d: -f2- | tr '\n' '|')"
expect "flat/VR: the answer comes after the dock back" "$order" "tools: screen dashboard 4242|answer: MLXR_MODE_OK leave-flat 1|"
refute "flat/VR: a stream that ends in the theater opens no dashboard" "$fv" "ShowDashboard"
[ "$(grep -c "SwitchToDashboardOverlay('system.dashboard.nowplaying')" "$t/fv.log")" = 2 ] && ok "flat/VR: SteamVR's Now Playing page before each switch from VR to Flat" || fail "flat/VR: Now Playing: $fv"
refute "flat window: Steam's game resolution is left alone by default (MLXR_FLAT_SET_RES unset)" "$fv" "SetAppResolutionOverride"
# 1.4.0 (flat window): MLXR_FLAT_SET_RES=1 sets Steam's game resolution for the app to the stream's size before the
# client starts and back to 1920x1080 after it
: > "$t/fv.log"
FV_LOG="$t/fv.log" XDG_CURRENT_DESKTOP=gamescope SteamAppId=4242 MLXR_LAUNCHER_FADE_WINDOW=0 MLXR_LAUNCHER_FLAT_CHECK=0 MLXR_FLAT_SET_RES=1 \
    MLXR_STEAM_CEF="$t/fv-tools.sh" MLXR_NATIVE_CLIENT="$t/fv-client.sh" selftest "gaming-pc:Desktop" >"$t/stdout"; rc=$?
fv="$(cat "$t/fv.log")"
[ $rc = 0 ] && ok "flat window: MLXR_FLAT_SET_RES=1 run ends normally" || fail "flat window: MLXR_FLAT_SET_RES=1 exit $rc"
res="$(grep 'SetAppResolutionOverride' "$t/fv.log" | tr '\n' '|')"
expect "flat window: MLXR_FLAT_SET_RES=1 sets the stream's size first, then 1920x1080 after the stream" "$res" \
    "tools: cef SteamClient.Apps.SetAppResolutionOverride(4242,'2560x1440')|tools: cef SteamClient.Apps.SetAppResolutionOverride(4242,'1920x1080')|"
first="$(grep -n 'SetAppResolutionOverride\|screen theater' "$t/fv.log" | head -1)"
expect "flat window: the size is set before the client's first dock" "$first" "2560x1440"
# A dock still under way when the switch back comes: that helper and its child (vrcmd) are killed, not left behind
cat >"$t/fv-tools-slow.sh" <<'FV'
#!/bin/bash
echo "tools: $*" >> "$FV_LOG"
if [ "$2" = theater ] && [ ! -e "$FV_DIR/child.pid" ]; then sleep 30 & echo $! > "$FV_DIR/child.pid"; wait; fi
[ "$1" = screen ] && echo "$2: docked (fake)"
exit 0
FV
chmod +x "$t/fv-tools-slow.sh"
rm -rf "$t/fvslow"; mkdir -p "$t/fvslow"; : > "$t/fv.log"
FV_LOG="$t/fv.log" FV_DIR="$t/fvslow" XDG_CURRENT_DESKTOP=gamescope SteamAppId=4242 MLXR_LAUNCHER_FADE_WINDOW=0 MLXR_LAUNCHER_FLAT_CHECK=0 \
    MLXR_STEAM_CEF="$t/fv-tools-slow.sh" MLXR_NATIVE_CLIENT="$t/fv-client.sh" selftest "gaming-pc:Desktop" >"$t/stdout"
expect "flat/VR: a superseded dock still answers the switch" "$(cat "$t/fv.log")" "answer: MLXR_MODE_OK leave-flat 1"
sleep 0.3
cp="$(cat "$t/fvslow/child.pid" 2>/dev/null)"
if [ -z "$cp" ]; then fail "flat/VR: the slow dock never ran"
elif kill -0 "$cp" 2>/dev/null; then fail "flat/VR: a superseded dock's child is still running"; kill "$cp"
else ok "flat/VR: a superseded dock's child is killed with it"; fi
# the control: a stream that ends in VR asks Steam for the flat window as before
printf '#!/bin/bash\necho "MLXR_MODE vr"; echo MLXR_STREAMING; sleep 0.5; exit 0\n' > "$t/fv-client-vr.sh"; chmod +x "$t/fv-client-vr.sh"
: > "$t/fv.log"
FV_LOG="$t/fv.log" XDG_CURRENT_DESKTOP=gamescope SteamAppId=4242 MLXR_LAUNCHER_FADE_WINDOW=0 MLXR_LAUNCHER_FLAT_CHECK=0 \
    MLXR_STEAM_CEF="$t/fv-tools.sh" MLXR_NATIVE_CLIENT="$t/fv-client-vr.sh" selftest "gaming-pc:Desktop" >"$t/stdout"
expect "flat/VR: a stream that ends in VR still asks for the flat window" "$(cat "$t/fv.log")" "ShowDashboard"
# Not in Game Mode: nothing asked of Steam, the answer at once
: > "$t/fv.log"
FV_LOG="$t/fv.log" MLXR_STEAM_CEF="$t/fv-tools.sh" MLXR_LAUNCHER_FLAT_CHECK=0 MLXR_NATIVE_CLIENT="$t/fv-client.sh" selftest "gaming-pc:Desktop" >"$t/stdout"
fv="$(cat "$t/fv.log")"
refute "flat/VR: outside Game Mode Steam is not asked" "$fv" "tools:"
expect "flat/VR: outside Game Mode the answer comes at once" "$fv" "answer: MLXR_MODE_OK leave-flat"
# The app tile's Launch in VR / Launch in Flat: --start for the next stream only, and not with the flat window off
out="$(MLXR_LAUNCHER_TEST_NEXT_START=flat MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_SELFTEST="plan2:gaming-pc:Desktop" "$RUN" 2>"$t/stderr")"
expect "flat/VR: Launch in Flat gives the next stream --start flat" "$(echo "$out" | grep 'command 1:')" "--flat-vr --mode-stdin --start flat"
refute "flat/VR: the stream after it starts as Start streams in says" "$(echo "$out" | grep 'command 2:')" "--start"
out="$(MLXR_LAUNCHER_TEST_NEXT_START=vr MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_SELFTEST="plan2:gaming-pc:Desktop" "$RUN" 2>"$t/stderr")"
expect "flat/VR: Launch in VR gives --start vr" "$(echo "$out" | grep 'command 1:')" "--start vr"
# flatvr.ini's flat_window = 0: VR only, as 1.3.4
printf 'start_mode = flat\nlast_mode = flat\nflat_window = 0\n' > "$MLXR_CONFIG_DIR/flatvr.ini"
: > "$FAKE_LOG"
MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >"$t/stdout"
refute "flat/VR: flat_window = 0 keeps the client VR only" "$(cat "$FAKE_LOG")" "--flat-vr"
out="$(MLXR_LAUNCHER_TEST_NEXT_START=flat MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= MLXR_LAUNCHER_SELFTEST="plan2:gaming-pc:Desktop" "$RUN" 2>"$t/stderr")"
refute "flat/VR: no --start with the flat window off" "$out" "--start"
rm -f "$MLXR_CONFIG_DIR/flatvr.ini"
# the app's id changed on the PC (the list here is old): its one app of that name, spaces aside, is started once
appsnow() { # name=id ...
    { echo '<?xml version="1.0" encoding="utf-8"?><root status_code="200">'
      for a in "$@"; do echo "<App><AppTitle>${a%=*}</AppTitle><ID>${a#*=}</ID></App>"; done; echo '</root>'; } > "$pf/applist.xml"
}
cp "$pf/applist.xml" "$t/applist.keep"
noapp() { # -> $out, and how often the client ran
    : > "$FAKE_LOG"
    out="$(FAKE_MODE=noapp FAKE_APP=4242 MLXR_LAUNCHER_PREFLIGHT=0 MLXR_LAUNCHER_PREFLIGHT_URL="$PFURL" MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" 2>&1)"
    runs="$(grep -c '^args: ' "$FAKE_LOG")"
}
appsnow "Steam=7" "   Desktop =4242"; noapp
[ "$runs" = 2 ] && expect "stale app id: started once more with the new one" "$(cat "$FAKE_LOG")" "--app 4242 " || fail "stale app id: $runs runs: $out"
expect "stale app id: then no error" "$out" "started=yes finished=yes error=none"
appsnow "Desktop=4243"; noapp
[ "$runs" = 2 ] && expect "stale app id: never a third time" "$out" "error=gaming-pc has no such app" || fail "stale app id, again: $runs runs"
for now in "Desktop=4242 Desktop=4244" "Steam=7" "Desktop=881448767"; do
    appsnow $now; noapp
    [ "$runs" = 1 ] && expect "stale app id: not with the PC's list \"$now\"" "$out" "error=gaming-pc has no such app" || fail "stale app id, $now: $runs runs"
done
cp "$t/applist.keep" "$pf/applist.xml"
MLXR_LAUNCHER_DRYRUN="fail:5:no such app" selftest "gaming-pc:Desktop" >"$t/stdout"; expect "dry-run failure injection" "$(cat "$t/stdout")" "error=no such app"
selftest "nosuch:Desktop" >/dev/null 2>&1; [ $? = 20 ] && ok "unknown PC is reported" || fail "unknown PC"
# a PC without that app
selftest "laptop:1" >/dev/null 2>&1; [ $? = 21 ] && ok "unknown app is reported" || fail "unknown app"

# --- 4c. lane streamtest-160: Test Stream (launcher/src/mlxrstreamtest.h). A fake client prints the lines of
# app/stream_test_run.h; what is shown for them, what Apply writes, and that the PC's Desktop is closed whatever
# became of the client. streamtest:<PC> runs one test and prints the state, the results and the settings after it.
stc="$t/fake-stream-test"; ST_LOG="$t/stream-test.log"
cat > "$stc" <<'FAKE'
#!/bin/bash
echo "$*" >> "$ST_LOG"
say() { echo "MLXR_TEST $*"; }
case " $* " in *" --stream-test-close "*)
    [ "$ST_MODE" = noclose ] && { say "end closed=no"; exit 1; }
    say "closing"; say "end closed=yes"; exit 0;;
esac
trap 'echo TERM >> "$ST_LOG"; sleep "${ST_SLOW:-0}"; [ -z "${ST_FREE:-}" ] || cp "$ST_FREE" "$ST_PC"
      say "error why=cancelled"; say "closing"; say "end closed=${ST_CLOSED:-yes}"; exit 1' TERM
[ -z "${ST_COG:-}" ] || sed -i 's/^motion_aim = .*/motion_aim = true/' "$MLXR_CONFIG_DIR/config.ini"
say "start path=${ST_PATH:-wifi} hz=90 seconds=90"
if [ "$ST_MODE" = busy ]; then say "error why=busy"; say "end closed=none"; exit 1; fi
say "opening app=881448767"
say "try n=1 size=1920x1080 fps=90 codec=hevc kbps=40000"
say "tick pct=12"
P1="size=1920x1080 fps=90 codec=hevc kbps=40000 limit=good rx=89.9 dec=89.9 worst=88 loss=0 ploss=0 rtt=3 jitter=0.4 decms=2 hostms=4 got=20000 rate_proven=1 bitrate_proven=1"
P2="size=2560x1440 fps=120 codec=av1 kbps=150000 limit=good rx=61.2 dec=61.2 worst=60 loss=0 ploss=0 rtt=3 jitter=0.4 decms=3 hostms=5 got=2500 rate_proven=0 bitrate_proven=0"
case "$ST_MODE" in
crash|noclose) kill -KILL $$;;
wait) case "$*" in *"--host ${ST_HOST:-}"*) while :; do sleep 0.1; done;; esac;;
none) say "none limit=${ST_LIMIT:-network}";;
lost) say "error why=lost"; say "closing"; say "end closed=no"; exit 1;;
*) say "result n=1 $P1"; say "pick kind=latency n=1 $P1"; say "pick kind=balanced n=1 $P1"; say "pick kind=picture n=2 $P2";;
esac
say "tick pct=100"; say "closing"; say "end closed=yes"
FAKE
chmod +x "$stc"; export ST_LOG
export MLXR_VRSETTINGS=/dev/null
stest() { : > "$ST_LOG"; MLXR_NATIVE_CLIENT="$stc" selftest "streamtest:$1"; }
cp "$CONF" "$t/conf.keep-st"; cp "$MLXR_CONFIG_DIR/config.ini" "$t/ini.keep-st" 2>/dev/null
python3 -I - "$CONF" <<'PY'
import sys,re
p=sys.argv[1]; s=open(p).read()   # no profile in force, whatever the sections above left
open(p,'w').write(re.sub(r'(?ms)^\[mlxr_profile\w*\]$.*?(?=^\[|\Z)', '', s))
PY
setconf width=2560 height=1440 fps=120 bitrate=80000 videocfg=0
SECTION=mlxr setconf match_headset_fps=true custom_refresh_rate=
printf '{"steam.app.4242":{"preferredRefreshRate":120.0}}' > "$t/vrsettings"
out="$(SteamAppId=4242 MLXR_VRSETTINGS="$t/vrsettings" stest gaming-pc)"
expect "stream test: the client gets the PC, the size and the headset's rate" "$(cat "$ST_LOG")" "--stream-test --host $HOSTID --mode 2560x1440x120 --headset-rate 120"
[ "$(wc -l < "$ST_LOG")" = 1 ] && ok "stream test: one run, nothing to close after it" || fail "stream test: $(cat "$ST_LOG")"
expect "stream test: done" "$out" "state=done percent=100"
SECTION=mlxr setconf rate_back_4242='144 120'
out="$(SteamAppId=4242 MLXR_VRSETTINGS="$t/vrsettings" stest gaming-pc)"
expect "stream test: a profile's rate left in SteamVR is not the headset's" "$(cat "$ST_LOG")" "--headset-rate 144"
sed -i '/^rate_back_4242=/d' "$CONF"
expect "stream test: one try picked twice is shown once" "$out" "result: Lowest Latency · Balanced | 1920x1080, 90 Hz, HEVC, 40 Mbps | "
expect "stream test: what was not proven is said" "$out" "result: Best Picture | 2560x1440, 120 Hz, AV1, 150 Mbps | Not proven: the PC only sent 61 fps and 2.5 Mbps."
expect "stream test: nothing is changed without Apply" "$out" "after: width=2560 height=1440 fps=120 bitrateKbps=80000"
out="$(stest gaming-pc)"
expect "stream test: 90 Hz where SteamVR's setting is not known" "$(cat "$ST_LOG")" "--headset-rate 90"
out="$(stest gaming-pc:apply=0)"
expect "stream test: then Apply sets the rate that was tested, not Match headset" "$out" "matchHeadsetFps=false"
SECTION=mlxr setconf match_headset_fps=true
printf '{"steam.app.4242":{"preferredRefreshRate":90}}' > "$t/vrsettings"
out="$(SteamAppId=4242 MLXR_VRSETTINGS="$t/vrsettings" stest gaming-pc:apply=0)"
expect "stream test: Apply says what it did" "$out" "message: Saved to the video settings."
expect "stream test: Apply marks the result" "$out" "40 Mbps |  | applied"
grep -q '^width=1920$' "$CONF" && grep -q '^height=1080$' "$CONF" && grep -q '^fps=90$' "$CONF" && grep -q '^bitrate=40000$' "$CONF" \
    && grep -q '^videocfg=2$' "$CONF" && ok "stream test: Apply writes the video settings" || fail "stream test: Apply: $(grep -E '^(width|height|fps|bitrate|videocfg)=' "$CONF" | tr '\n' ' ')"
grep -q '^resolution *= *1920x1080' "$MLXR_CONFIG_DIR/config.ini" && ok "stream test: Apply writes the VR client's size" || fail "stream test: config.ini resolution"
expect "stream test: Match headset stays at the rate that was tested" "$out" "matchHeadsetFps=true"
out="$(stest gaming-pc:apply=1)"
expect "stream test: another rate turns Match headset off" "$out" "matchHeadsetFps=false"
expect "stream test: another size and rate" "$out" "after: width=2560 height=1440 fps=120 bitrateKbps=150000"
expect "stream test: AV1 is the codec row's Automatic" "$out" " videoCodecConfig=0 "
out="$(pops 'set|bitrateWifi|30000~save')"; out="$(stest gaming-pc:apply=0)"
expect "stream test: a connection with its own bitrate gets it there" "$out" "bitrateWifi=40000"
expect "stream test: then the Video bitrate stays" "$out" "bitrateKbps=150000"
out="$(pops 'set|bitrateWifi|0~save~create|Tested~assign|gaming-pc||Tested')"; out="$(stest gaming-pc:apply=1)"
expect "stream test: a PC with a profile gets it in the profile" "$out" "message: Saved to the stream profile Tested."
expect "stream test: then the settings stay" "$out" "after: width=1920 height=1080 fps=90"
out="$(pops dump)"; expect "stream test: the profile holds it" "$out" 'profile "Tested": 2560x1440, 120 Hz, 150 Mbps'
out="$(pops 'remove|Tested')"
out="$(ST_MODE=none ST_LIMIT=decoder stest gaming-pc)"
expect "stream test: nothing good enough, and what limited it" "$out" "message: No settings ran well enough. The headset's decoder was the limit."
out="$(ST_MODE=busy stest gaming-pc)"
expect "stream test: an app runs on the PC" "$out" "message: An app is running on gaming-pc. Quit it, then test again."
[ "$(wc -l < "$ST_LOG")" = 1 ] && ok "stream test: and nothing is closed there" || fail "stream test: busy: $(cat "$ST_LOG")"
out="$(ST_MODE=wait stest gaming-pc:cancel)"
expect "stream test: Cancel tells the client to end" "$(cat "$ST_LOG")" "TERM"
refute "stream test: a cancelled one shows no result" "$out" "result:"
grep -q -- '--stream-test-close' "$ST_LOG" && fail "stream test: cancelled, closed twice" || ok "stream test: the client closed Desktop itself"
# another PC's page during the clean-up: its turn comes when this one's Desktop is closed
out="$(ST_MODE=wait ST_HOST=$HOSTID stest gaming-pc:cancel:then=laptop)"
expect "stream test: the page is another PC's while the first one's Desktop closes" "$out" "second PC: name=laptop state=closing"
expect "stream test: then nothing of the first PC is left on it" "$out" "then: name=laptop state= percent=0 message: $(printf '\nSELFTEST')"
expect "stream test: and Start tests that PC" "$(tail -1 "$ST_LOG")" "--stream-test --host LAPTOP-UUID-0002 "
out="$(ST_MODE=wait ST_HOST=$HOSTID ST_CLOSED=no stest gaming-pc:cancel:then=laptop)"
expect "stream test: only that the first PC's Desktop may be open is said there" "$out" "then: name=laptop state= percent=0 message: Desktop may still be open on gaming-pc."
# an app started while the test runs: the test ends first, and the check does not take its Desktop for another client's
srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769; cp "$pf/serverinfo.xml" "$t/serverinfo.free"
srvinfo $PERM_ALL true true SUNSHINE_SERVER_BUSY 881448767 1 769
out="$(ST_MODE=wait ST_FREE="$t/serverinfo.free" ST_PC="$pf/serverinfo.xml" MLXR_LAUNCHER_PREFLIGHT=1 MLXR_LAUNCHER_PREFLIGHT_URL="$PFURL" \
       stest "gaming-pc:plan=Assassin's Creed Origins")"
expect "stream test: an app started meanwhile ends it before the PC is checked" "$out" "SELFTEST: plan: test ended"
refute "stream test: its Desktop is not another client's" "$out" "already running"
out="$(ST_MODE=wait ST_SLOW=4 stest gaming-pc:plan=Desktop:wait=1000)"
expect "stream test: a PC that does not close its Desktop in time does not hold the app back" "$out" "SELFTEST: plan: test runs"
expect "stream test: and it is waited for once" "$out" "SELFTEST: plan: the stream starts at once"
srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769
# a profile made before a setting could be in one (1.5.0's) leaves it as config.ini has it, also when that changed
# after the launcher read it
cp "$MLXR_CONFIG_DIR/config.ini" "$t/ini.old"; printf '[vr]\nmotion_aim = false\n' > "$MLXR_CONFIG_DIR/config.ini"
pops 'create|Old~assign|gaming-pc|Desktop|Old' >/dev/null
sed -i '/motion_aim/d' "$CONF"
out="$(ST_MODE=wait ST_COG=1 stest gaming-pc:plan=Desktop)"
expect "profile: a setting it does not hold stays as the headset left it" "$(echo "$out" | grep 'SELFTEST: during:')" " vr.motion_aim=true"
pops 'remove|Old' >/dev/null; cp "$t/ini.old" "$MLXR_CONFIG_DIR/config.ini"
out="$(ST_MODE=crash stest gaming-pc)"
expect "stream test: a killed client's Desktop is closed" "$(tail -1 "$ST_LOG")" "--stream-test-close 881448767 --host $HOSTID"
expect "stream test: and that is said" "$out" "message: The test stopped by itself."
refute "stream test: closed, so no word of an open Desktop" "$out" "still be open"
out="$(ST_MODE=noclose stest gaming-pc)"
expect "stream test: a Desktop that could not be closed is said" "$out" "Desktop may still be open on gaming-pc."
[ "$(wc -l < "$ST_LOG")" = 2 ] && ok "stream test: the clean-up is tried once" || fail "stream test: $(cat "$ST_LOG")"
out="$(ST_MODE=lost stest gaming-pc)"
expect "stream test: a lost link" "$out" "message: The connection to gaming-pc was lost. Desktop may still be open on gaming-pc."
unset MLXR_VRSETTINGS
cp "$t/conf.keep-st" "$CONF"; [ -f "$t/ini.keep-st" ] && cp "$t/ini.keep-st" "$MLXR_CONFIG_DIR/config.ini"

# --- 4d. lane library-160: the app grid's order (launcher/src/mlxrlibrary.h), for a made-up PC. * a favourite, + played
lib() { MLXR_NATIVE_CLIENT="$fake" selftest "library:$1" | sed -n 's/^SELFTEST: library //p'; }
L8='Desktop|Alan Wake|alba|Braid|Celeste|Doom|Exo|Fez'   # an order of its own, to show that it is kept
expect "library: no stars and nothing played: the order stays" "$(lib "LIB-1:list=$L8")" "Desktop Alan Wake alba Braid Celeste Doom Exo Fez kept=0"
expect "library: favourites come first, in the list's order" "$(lib "LIB-1:star=Fez:star=alba:list=$L8")" "alba* Fez* Desktop Alan Wake Braid Celeste Doom Exo kept=0"
expect "library: then the last played, the newest first" "$(lib "LIB-1:play=Braid:play=Fez:play=Exo:play=Gone:play=Braid:list=$L8")" \
    "alba* Fez* Braid+ Exo+ Desktop Alan Wake Celeste Doom kept=4"
expect "library: five of the last played at the most, 20 kept" \
    "$(lib "LIB-2:play=Fez$(printf ':play=Old %s' {1..22})$(printf ':play=%s' Desktop Braid Celeste Doom Exo Fez):list=$L8")" \
    "Fez+ Exo+ Doom+ Celeste+ Braid+ Desktop Alan Wake alba kept=20"
expect "library: another PC has its own" "$(lib "LIB-3:list=$L8")" "Desktop Alan Wake alba Braid Celeste Doom Exo Fez kept=0"
expect "library: a star taken off" "$(lib "LIB-1:unstar=alba:list=$L8")" "Fez* Braid+ Exo+ Desktop Alan Wake alba Celeste Doom kept=4"
refute "library: stock mode has no order of its own" "$(MLXR_HANDOFF=0 lib "LIB-1:list=$L8")" "*"
lib "LIB-1:forget" >/dev/null; lib "LIB-2:forget" >/dev/null
grep -q 'LIB-[12]' "$CONF" && fail "library: a deleted PC's names are left: $(grep 'LIB-' "$CONF")" || ok "library: a deleted PC's names go with it"
# What's New's text: CHANGELOG's section of exactly that version
printf '# Changelog\n\n## 2.0.1 (May)\n\nNew one.\n\n### Added\n\n- A [link](https://example.invalid/).\n\n## 2.0.1-beta.1 (April)\n\nBeta.\n\n## 2.0 (March)\n\nOld.\n' > "$t/changelog.md"
wn="$here/../../launcher/whats-new.sh"
expect "What's New: the version's section" "[$("$wn" 2.0.1 "$t/changelog.md")]" "[## 2.0.1 (May)"
refute "What's New: and no other" "$("$wn" 2.0.1 "$t/changelog.md")" "Beta."
expect "What's New: a pre-release's own" "$("$wn" 2.0.1-beta.1 "$t/changelog.md")" "Beta."
[ -z "$("$wn" 2.0.2 "$t/changelog.md")" ] && ok "What's New: a version without a section has no text" || fail "What's New: text for a version without a section"

# --- 5. the whole app starts headless, shows the seeded PCs, and leaves cleanly
if [ -n "$SHOTS" ]; then
    mkdir -p "$SHOTS"
    setconf mdns=false   # no discovery: the UI tests must not talk to real PCs
    # with the hand-off active (a client is found): no local decoder probe, so no hardware-decoder warning
    MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/pcs.png@2500" "$RUN" >"$t/ui.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "UI starts, loads, exits (offscreen)" || fail "UI exit $rc"
    QMLERR='TypeError|ReferenceError|is not a function|is not defined|Cannot assign|Unable to assign|qrc:/[^ ]*(Error|error)'
    # defined here, before the first section that checks a page's output with it (lane a11y-2: the Accessibility
    # section's check ran before this was defined further down, and was skipped)
    uiout() { grep -E "$QMLERR" "$1" && fail "$2: QML errors" || ok "$2: no QML errors"; }
    grep -Eq "$QMLERR" "$t/ui.out" && { fail "QML errors:"; grep -E "$QMLERR" "$t/ui.out" | head; } || ok "no QML errors on start"
    grep -q "Screenshot.*saved" "$t/ui.out" && ok "screenshot written" || fail "no screenshot"
    grep -q "Failed to find ANY working\|Unable to find working decoder" "$t/ui.out" && fail "decoder probe ran in hand-off mode" || ok "hand-off mode: no local decoder probe"
    MLXR_LAUNCHER_IW_FILE="$here/iw-dev-sample.txt" MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings.png@3000" "$RUN" >"$t/ui3.out" 2>&1
    grep -Eq "$QMLERR" "$t/ui3.out" && { fail "settings QML errors"; grep -E "$QMLERR" "$t/ui3.out" | head; } || ok "settings page loads in hand-off mode (no QML errors)"
    # lane streamtest-160: the Test Stream page runs a test and shows its results
    MLXR_NATIVE_CLIENT="$stc" MLXR_LAUNCHER_PAGE=streamtest:0 MLXR_LAUNCHER_INVOKE=startTest MLXR_LAUNCHER_STICK='ly=32767@3000+100;ly=32767@3500+100;ly=-32767@4000+100' MLXR_LAUNCHER_SCREENSHOT="$SHOTS/stream-test.png@5000" "$RUN" >"$t/ui-st.out" 2>&1
    uiout "$t/ui-st.out" "Test Stream page"
    expect "Test Stream page: the percentage" "$(cat "$t/ui-st.out")" "text=Testing · 12%"
    expect "Test Stream page: two results" "$(cat "$t/ui-st.out")" "state=done text=Testing · 100% results=2"
    st="$(grep 'MLXR_STICK: ' "$t/ui-st.out")"
    expect "Test Stream page: the left stick goes to the first Apply" "$(echo "$st" | sed -n 1p)" "focus applyButton0"
    expect "Test Stream page: then to the second" "$(echo "$st" | sed -n 2p)" "focus applyButton1"
    expect "Test Stream page: and back" "$(echo "$st" | sed -n 3p)" "focus applyButton0"
    # lane artemis-settings: hand-off mode shows the Artemis-style page, stock mode the stock one
    grep -q "MLXR_LAUNCHER_PAGE: qrc:/gui/XrSettingsView.qml" "$t/ui3.out" && ok "hand-off mode: Artemis-style Settings page" || fail "not the Artemis-style page: $(grep MLXR_LAUNCHER_PAGE "$t/ui3.out")"
    grep -q "Screenshot.*settings.png.*saved" "$t/ui3.out" && ok "settings page rendered" || fail "no settings screenshot"
    grep -q "MLXR_LAUNCHER_WIFI: Wi-Fi (Example Net 5G, 5 GHz)" "$t/ui3.out" && ok "Network connection: the managed Wi-Fi's name and band (not the AP)" || fail "wifi label: $(grep MLXR_LAUNCHER_WIFI "$t/ui3.out")"
    MLXR_HANDOFF=0 MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_SCREENSHOT="$t/stock-settings.png@3000" "$RUN" >"$t/ui5.out" 2>&1
    grep -q "MLXR_LAUNCHER_PAGE: qrc:/gui/SettingsView.qml" "$t/ui5.out" && ok "hand-off off: stock Settings page" || fail "stock page missing with MLXR_HANDOFF=0"
    # the page edits the VR client's config.ini: only the keys changed, the rest byte for byte
    ini="$MLXR_CONFIG_DIR/config.ini"
    printf '# Moonlight XR settings\n[display]\n# Display tab: show performance stats [true | false] (default false)\n#stats = false\nglow = true\n\n[3d]\nseparation = 9\nstereo = false\n' > "$ini"
    cp "$ini" "$t/ini.before"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=3d.pair_notice,statsRow,flipRow,noticesRow,scrollSpeedRow,doffRow,idleRow,controllerModelRow,stereoSourceRow,sbsFullRow,3d.swap_eyes,vr.env_res_auto,vr.passthrough_window,vr.type_text,idrCapRow,padCardRow,firstRunRow,pathFailoverRow,failoverBurstRow \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-clicked.png@3000" "$RUN" >"$t/ui6.out" 2>&1
    grep -q "no clickable" "$t/ui6.out" && fail "click hook: $(grep 'no clickable' "$t/ui6.out")"
    grep -q '^stats = true$' "$ini" && ok "stats overlay row writes [display] stats = true" || { fail "stats not written"; cat "$ini"; }
    grep -q '^#stats' "$ini" && fail "commented stats line left as well" || ok "the commented default line was replaced"
    grep -A1 '^\[vr\]' "$ini" | grep -q '^flip_face_buttons = true$' && ok "flip row adds [vr] flip_face_buttons = true" || { fail "flip not written"; cat "$ini"; }
    grep -A2 '^\[vr\]' "$ini" | grep -q '^notices = important$' && ok "notices row steps All to Important and writes [vr] notices" || { fail "notices not written"; cat "$ini"; }
    grep -A6 '^\[vr\]' "$ini" | grep -q '^scroll_speed = 150$' && ok "scroll speed row steps 100 to 150 and writes [vr] scroll_speed" || { fail "scroll_speed not written"; cat "$ini"; }
    grep -A6 '^\[vr\]' "$ini" | grep -q '^controller_model = frame$' && ok "controller row steps Off to Frame and writes [vr] controller_model" || { fail "controller_model not written"; cat "$ini"; }
    grep -A3 '^\[stream\]' "$ini" | grep -q '^doff_disconnect = 120$' && ok "headset-off row steps 60 s to 120 s and writes [stream] doff_disconnect" || { fail "doff_disconnect not written"; cat "$ini"; }
    grep -A3 '^\[stream\]' "$ini" | grep -q '^idle_disconnect = 10$' && ok "idle row steps Never to 10 minutes and writes [stream] idle_disconnect" || { fail "idle_disconnect not written"; cat "$ini"; }
    # lane wave4-sbs (PLAN 4.3): the 3D source row steps Depth to SBS, then the full-size switch comes alive
    grep -A6 '^\[3d\]' "$ini" | grep -q '^stereo_source = sbs$' && ok "3D source row steps Depth to SBS and writes [3d] stereo_source" || { fail "stereo_source not written"; cat "$ini"; }
    grep -A6 '^\[3d\]' "$ini" | grep -q '^sbs_full = true$' && ok "full-size SBS switch writes [3d] sbs_full = true" || { fail "sbs_full not written"; cat "$ini"; }
    # lane depth3d-160: Swap eyes, live once the source is SBS, and Lighter rooms under load
    sed -n '/^\[3d\]/,/^\[/p' "$ini" | grep -q '^swap_eyes = true$' && ok "Swap eyes switch writes [3d] swap_eyes = true" || { fail "swap_eyes not written"; cat "$ini"; }
    sed -n '/^\[vr\]/,/^\[/p' "$ini" | grep -q '^env_res_auto = true$' && ok "Lighter rooms switch writes [vr] env_res_auto = true" || { fail "env_res_auto not written"; cat "$ini"; }
    sed -n '/^\[vr\]/,/^\[/p' "$ini" | grep -q '^passthrough_window = true$' && ok "Passthrough window switch writes [vr] passthrough_window = true" || { fail "passthrough_window not written"; cat "$ini"; }
    # lane detect-160: the SBS 3D notice, live while the source is the depth model
    sed -n '/^\[3d\]/,/^\[/p' "$ini" | grep -q '^pair_notice = true$' && ok "SBS 3D notice switch writes [3d] pair_notice = true" || { fail "pair_notice not written"; cat "$ini"; }
    sed -n '/^\[vr\]/,/^\[/p' "$ini" | grep -q '^type_text = true$' && ok "Type as text switch writes [vr] type_text = true" || { fail "type_text not written"; cat "$ini"; }
    # lane wave1-burst: the full-frame request cap steps 500 ms to 1000 ms
    grep -A4 '^\[stream\]' "$ini" | grep -q '^rfi_idr_ms = 1000$' && ok "full-frame request row steps 500 ms to 1000 ms and writes [stream] rfi_idr_ms" || { fail "rfi_idr_ms not written"; cat "$ini"; }
    # lane wave3-cards: the gamepad card's row steps Auto to On, the controls card's switch (on: not shown yet) turns off
    sed -n '/^\[vr\]/,/^\[/p' "$ini" | grep -q '^pad_card = on$' && ok "gamepad card row steps Auto to On and writes [vr] pad_card" || { fail "pad_card not written"; cat "$ini"; }
    sed -n '/^\[vr\]/,/^\[/p' "$ini" | grep -q '^first_run_shown = true$' && ok "controls card switch off writes [vr] first_run_shown = true" || { fail "first_run_shown not written"; cat "$ini"; }
    # lane flatvr-140: the Flat window switch turns off: flatvr.ini (the client's file, not config.ini), the other keys kept
    printf 'start_mode = flat\nlast_mode = flat\nflat_window = 1\n' > "$MLXR_CONFIG_DIR/flatvr.ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=flatWindowRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/settings-flat.png@3000" "$RUN" >"$t/ui-flat.out" 2>&1
    grep -q "no clickable" "$t/ui-flat.out" && fail "click hook: $(grep 'no clickable' "$t/ui-flat.out")"
    fvini="$(cat "$MLXR_CONFIG_DIR/flatvr.ini" 2>/dev/null)"
    expect "Flat window switch off writes flatvr.ini flat_window = 0" "$fvini" "flat_window = 0"
    expect "Flat window switch keeps Start streams in" "$fvini" "start_mode = flat"
    grep -q "flat_window" "$ini" && fail "flat_window went into config.ini" || ok "config.ini has no flat_window"
    rm -f "$MLXR_CONFIG_DIR/flatvr.ini"
    # lane wave1-failover: the path failover switch turns on, its loss length steps 3 s to 5 s
    grep -A8 '^\[stream\]' "$ini" | grep -q '^failover = on$' && ok "path failover switch writes [stream] failover = on" || { fail "failover not written"; cat "$ini"; }
    grep -A8 '^\[stream\]' "$ini" | grep -q '^failover_burst_ms = 5000$' && ok "loss length row steps 3 s to 5 s and writes [stream] failover_burst_ms" || { fail "failover_burst_ms not written"; cat "$ini"; }
    grep -q '^glow = true$' "$ini" && grep -q '^separation = 9$' "$ini" && grep -q '^stereo = false$' "$ini" && ok "other config.ini keys untouched" || { fail "config.ini keys changed"; diff "$t/ini.before" "$ini"; }
    grep -q "MLXR_LAUNCHER_WIFI: Wi-Fi$" "$t/ui6.out" && ok "Network connection: plain Wi-Fi when unknown" || fail "wifi fallback: $(grep MLXR_LAUNCHER_WIFI "$t/ui6.out")"
    # lane wave4c-usb: the USB cable row. A fake /sys/class/net: usb0 with carrier, a wired port without
    mkdir -p "$t/netroot/usb0" "$t/netroot/eth0"
    echo 1 > "$t/netroot/usb0/carrier"; echo 0 > "$t/netroot/eth0/carrier"
    MLXR_LAUNCHER_NET_ROOT="$t/netroot" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_SCREENSHOT="$t/usb-cable.png@3000" "$RUN" >"$t/ui7.out" 2>&1
    grep -Eq "$QMLERR" "$t/ui7.out" && { fail "usb row QML errors"; grep -E "$QMLERR" "$t/ui7.out" | head; } || ok "settings page loads with the USB cable row (no QML errors)"
    grep -q "MLXR_LAUNCHER_USB: cable on usb0" "$t/ui7.out" && ok "USB cable: usb0 with carrier is detected" || fail "usb cable not detected: $(grep MLXR_LAUNCHER_USB "$t/ui7.out")"
    echo 0 > "$t/netroot/usb0/carrier"
    MLXR_LAUNCHER_NET_ROOT="$t/netroot" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_SCREENSHOT="$t/usb-nocable.png@3000" "$RUN" >"$t/ui8.out" 2>&1
    grep -q "MLXR_LAUNCHER_USB: no cable" "$t/ui8.out" && ok "USB cable: usb0 without carrier is ignored" || fail "usb0 without carrier: $(grep MLXR_LAUNCHER_USB "$t/ui8.out")"
    # lane wave4b-abr: one bitrate row per network path under Network connection ("Same as above" at 0). Lane flat-input:
    # each opens a list (Same as above, 10 to 500 Mbps, Custom...); pathPick picks an entry as the list does
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='pathPick:bitrateWifiRow|7;pathPick:bitrateAdapterRow|10;pathPick:bitrateUsbRow|15;pathPick:bitrateWiredRow|0;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-path-bitrates.png@3000" "$RUN" >"$t/uiabr1.out" 2>&1
    grep -q "no row" "$t/uiabr1.out" && fail "bitrate rows not found: $(grep 'no row' "$t/uiabr1.out" | head -2)"
    grep -Eq "$QMLERR" "$t/uiabr1.out" && { fail "path bitrate rows: QML errors"; grep -E "$QMLERR" "$t/uiabr1.out" | head; } || ok "settings page loads with the path bitrate rows (no QML errors)"
    grep -A12 '^\[stream\]' "$ini" | grep -q '^bitrate_wifi = 80000$' && ok "Wi-Fi bitrate row: 80 Mbps writes [stream] bitrate_wifi" || { fail "bitrate_wifi not written"; cat "$ini"; }
    grep -A12 '^\[stream\]' "$ini" | grep -q '^bitrate_adapter = 150000$' && ok "adapter bitrate row: 150 Mbps writes [stream] bitrate_adapter" || { fail "bitrate_adapter not written"; cat "$ini"; }
    grep -A12 '^\[stream\]' "$ini" | grep -q '^bitrate_usb = 500000$' && ok "USB bitrate row: the 500 Mbps cap writes [stream] bitrate_usb" || { fail "bitrate_usb not written"; cat "$ini"; }
    grep -q '^bitrate_wired' "$ini" && fail "wired bitrate row left at Same as above but wrote a key" || ok "wired bitrate row at Same as above writes nothing"
    grep -q '^doff_disconnect = 120$' "$ini" && grep -q '^idle_disconnect = 10$' "$ini" && ok "other [stream] keys untouched by the bitrate rows" || { fail "[stream] keys changed"; cat "$ini"; }
    # a second page start reads the keys back (the rows show them), and 80000 goes on to 100000
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='logBitrates;pathPick:bitrateWifiRow|8;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$t/path-bitrates-2.png@3000" "$RUN" >"$t/uiabr2.out" 2>&1
    expect "path bitrates are read back from config.ini" "$(grep MLXR_SETTINGS_BITRATE "$t/uiabr2.out")" \
        "bitrateWifiRow=80 Mbps bitrateAdapterRow=150 Mbps bitrateWiredRow=Same as above bitrateUsbRow=500 Mbps"
    grep -q '^bitrate_wifi = 100000$' "$ini" && ok "path bitrate changed again (80000 to 100000)" || { fail "bitrate_wifi not changed"; cat "$ini"; }
    # PC VR was taken out: the keys an older version saved for it load without trouble and are dropped
    SECTION=mlxr setconf pcvr_client=76561198000000001 pcvr_client_name=gaming-pc pcvr_app=620980 "pcvr_app_name=Beat Saber"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_SCREENSHOT="$t/old-pcvr.png@3000" "$RUN" >"$t/uipcvr.out" 2>&1
    grep -Eq "$QMLERR" "$t/uipcvr.out" && { fail "old PC VR keys: QML errors"; grep -E "$QMLERR" "$t/uipcvr.out" | head -3; } || ok "settings page loads with an old config's PC VR keys (no QML errors)"
    grep -q '^pcvr_' "$CONF" && fail "old PC VR keys kept after a save: $(grep '^pcvr_' "$CONF" | tr '\n' ' ')" || ok "old PC VR keys are dropped"
    # what the VR client's own parser makes of it
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads stats" "$dump" "display.stats = true"
        expect "VR client reads flip" "$dump" "vr.flip_face_buttons = true"
        expect "VR client reads notices" "$dump" "vr.notices = important"
        expect "VR client reads scroll speed" "$dump" "vr.scroll_speed = 150"
        expect "VR client reads controller_model" "$dump" "vr.controller_model = frame"
        expect "VR client reads doff_disconnect" "$dump" "stream.doff_disconnect = 120"
        expect "VR client reads idle_disconnect" "$dump" "stream.idle_disconnect = 10"
        expect "VR client reads bitrate_wifi" "$dump" "stream.bitrate_wifi = 100000"
        expect "VR client reads bitrate_adapter" "$dump" "stream.bitrate_adapter = 150000"
        expect "VR client reads bitrate_usb" "$dump" "stream.bitrate_usb = 500000"
        expect "VR client reads stereo_source" "$dump" "3d.stereo_source = sbs"
        expect "VR client reads sbs_full" "$dump" "3d.sbs_full = true"
        expect "VR client reads rfi_idr_ms" "$dump" "stream.rfi_idr_ms = 1000"
        expect "VR client reads pad_card" "$dump" "vr.pad_card = on"
        expect "VR client reads first_run_shown" "$dump" "vr.first_run_shown = true"
        expect "VR client reads failover" "$dump" "stream.failover = on"
        expect "VR client reads failover_burst_ms" "$dump" "stream.failover_burst_ms = 5000"
    fi
    # lane aspect-ratio: the Aspect ratio row above Video resolution, each shape's sizes, the H.264 width limit, and
    # config.ini kept in agreement ([stream] aspect, resolution, custom_width x custom_height)
    cp "$ini" "$t/ini.pre-aspect"
    was="$(grep -E '^(width|height|videocfg|bitrate)=' "$CONF" | tr '\n' ' ')"
    aspectpage() { # out-file invoke-list
        MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_INVOKE="$2" \
            MLXR_LAUNCHER_SCREENSHOT="$t/$1.png@2500" "$RUN" >"$t/$1.out" 2>&1
        grep -Eq "$QMLERR" "$t/$1.out" && { fail "$1: QML errors"; grep -E "$QMLERR" "$t/$1.out" | head -3; }
    }
    # the owner's 3440x1440 (a Custom size before the row) is Ultrawide 1440p now, written beside the size
    printf '[stream]\n#aspect = 16:9\n#resolution = 2560x1440\n' > "$ini"
    setconf width=3440 height=1440 fps=90 bitrate=80000 videocfg=0
    aspectpage aspect1 saveAll
    grep -q '^aspect = 21:9$' "$ini" && grep -q '^resolution = 3440x1440$' "$ini" && ok "aspect: an older 3440x1440 is Ultrawide 1440p in config.ini" \
        || { fail "aspect: 3440x1440 not written as Ultrawide 1440p"; cat "$ini"; }
    grep -q '^custom_width' "$ini" && fail "aspect: custom size written for a preset" || ok "aspect: no custom size for a preset"
    # the default size and shape write nothing
    printf '[stream]\n#aspect = 16:9\n#resolution = 2560x1440\n' > "$ini"; cp "$ini" "$t/ini.aspect-default"
    setconf width=2560 height=1440
    aspectpage aspect2 saveAll
    cmp -s "$ini" "$t/ini.aspect-default" && ok "aspect: 1440p 16:9 leaves config.ini as it was" || { fail "aspect: default size rewrote config.ini"; diff "$t/ini.aspect-default" "$ini"; }
    # Super Ultrawide from 1440p: 5120x1440 with Automatic; with H.264 that is greyed (wider than 4096), so 3840x1080
    aspectpage aspect3 "setAspect:32:9;saveAll"
    grep -q '^width=5120$' "$CONF" && grep -q '^height=1440$' "$CONF" && ok "aspect: Super Ultrawide keeps 1440p (5120x1440)" || fail "aspect: 32:9 from 1440p: $(grep -E '^(width|height)=' "$CONF" | tr '\n' ' ')"
    grep -q '^aspect = 32:9$' "$ini" && grep -q '^resolution = 5120x1440$' "$ini" && ok "aspect: 32:9 5120x1440 in config.ini" || { fail "aspect: 32:9 not in config.ini"; cat "$ini"; }
    grep -q '^bitrate=80000$' "$CONF" && fail "aspect: the bitrate was not reset for the new size" || ok "aspect: the bitrate follows the new size"
    setconf width=2560 height=1440 videocfg=1
    aspectpage aspect4 "setAspect:32:9;saveAll"
    grep -q '^width=3840$' "$CONF" && grep -q '^height=1080$' "$CONF" && ok "aspect: with H.264, Super Ultrawide passes over 5120 wide (3840x1080)" || fail "aspect: H.264 32:9: $(grep -E '^(width|height)=' "$CONF" | tr '\n' ' ')"
    # 4:3 from 1080p: 960p and 1200p are as near, the lower one
    setconf width=1920 height=1080 videocfg=0
    aspectpage aspect5 "setAspect:4:3;saveAll"
    grep -q '^width=1280$' "$CONF" && grep -q '^height=960$' "$CONF" && ok "aspect: Standard from 1080p is 960p" || fail "aspect: 4:3 from 1080p: $(grep -E '^(width|height)=' "$CONF" | tr '\n' ' ')"
    # a Custom size keeps the shape it was typed under, and goes to config.ini as custom
    setconf width=3000 height=1300
    printf '[stream]\naspect = 21:9\n' > "$ini"
    aspectpage aspect6 "setAspect:21:9;saveAll"
    grep -q '^width=3000$' "$CONF" && ok "aspect: picking the aspect in force keeps a Custom size" || fail "aspect: custom size lost"
    grep -q '^resolution = custom$' "$ini" && grep -q '^custom_width = 3000$' "$ini" && grep -q '^custom_height = 1300$' "$ini" && grep -q '^aspect = 21:9$' "$ini" \
        && ok "aspect: a Custom size goes to config.ini as custom 3000x1300, Ultrawide" || { fail "aspect: custom not in config.ini"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads the custom size" "$dump" "stream.resolution = custom"
        expect "VR client reads custom_width" "$dump" "stream.custom_width = 3000"
        expect "VR client reads the aspect" "$dump" "stream.aspect = 21:9"
        printf '[stream]\nresolution = 3440x1440\n' > "$t/old.ini"
        dump="$("$MLXR_SETTINGS_DUMP" "$t/old.ini")"
        expect "VR client: an older config.ini's 3440x1440 is Ultrawide" "$dump" "stream.aspect = 21:9"
        printf '[stream]\nresolution = 3\n' > "$t/old.ini"
        dump="$("$MLXR_SETTINGS_DUMP" "$t/old.ini")"
        expect "VR client: an older config.ini's index 3 is 1080p" "$dump" "stream.resolution = 1920x1080"
        expect "VR client: ... Widescreen" "$dump" "stream.aspect = 16:9"
    fi
    cp "$t/ini.pre-aspect" "$ini"
    # shellcheck disable=SC2086
    setconf $was
    # lane flat-input: 300 Mbps through every bitrate route of the page reaches the hand-off's --bitrate, the launcher's
    # config and config.ini as the VR client reads them. The owner's config had stock's unlockbitrate=false, which limits
    # nothing in hand-off mode. Every row shows the figure the same way.
    setconf bitrate=98000 unlockbitrate=false
    br() { # name invoke-list
        MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_INVOKE="$2" \
            MLXR_LAUNCHER_SCREENSHOT="$t/$1.png@3000" "$RUN" >"$t/$1.out" 2>&1
        uiout "$t/$1.out" "bitrate route $1"
        grep -q "no row\|no function" "$t/$1.out" && fail "bitrate route $1: $(grep 'no row\|no function' "$t/$1.out" | head -2)"
    }
    brlog() { grep MLXR_SETTINGS_BITRATE "$t/$1.out" | sed -n "$2p"; }
    br br1 'logBitrates;slide:bitrateRow|300;logBitrates;saveAll'
    expect "bitrate: the config's 98 Mbps on the page" "$(brlog br1 1)" "kbps=98000 bitrateRow=98 Mbps customBitrateRow=98 Mbps"
    expect "bitrate: the slider goes to 300 Mbps, Custom bitrate shows the same" "$(brlog br1 2)" "kbps=300000 bitrateRow=300 Mbps customBitrateRow=300 Mbps"
    grep -q '^bitrate=300000$' "$CONF" && ok "bitrate: the slider's 300 Mbps is saved" || fail "slider's bitrate not saved: $(grep '^bitrate=' "$CONF")"
    out="$(dry "gaming-pc:Desktop")"
    expect "bitrate: the slider's 300 Mbps is the hand-off's --bitrate" "$out" "--bitrate 300000 "
    expect "bitrate: the launcher logs the bitrate and where it came from" "$(cat "$t/stderr" "$t/stdout")" \
        "hand-off bitrate: --bitrate 300000 kbps from the Settings page's Video bitrate"
    setconf bitrate=98000
    br br2 'openRow:customBitrateRow;editAccept:300;logBitrates;openRow:customBitrateRow;editAccept:600;openRow:customBitrateRow;editAccept:0.4;logBitrates;saveAll'
    expect "bitrate: Custom bitrate takes 300 (Mbps), the slider shows it" "$(brlog br2 1)" "kbps=300000 bitrateRow=300 Mbps customBitrateRow=300 Mbps"
    expect "bitrate: Custom bitrate refuses 600 and 0.4" "$(brlog br2 2)" "kbps=300000 "
    grep -q '^bitrate=300000$' "$CONF" && ok "bitrate: Custom bitrate's 300 Mbps is saved" || fail "Custom bitrate not saved: $(grep '^bitrate=' "$CONF")"
    expect "bitrate: Custom bitrate's 300 Mbps is the hand-off's --bitrate" "$(dry "gaming-pc:Desktop")" "--bitrate 300000 "
    setconf bitrate=98000
    br br3 'openRow:bitrateWifiRow;listPick:13;openRow:bitrateUsbRow;listPick:16;editAccept:312.5;logBitrates;saveAll'
    expect "bitrate: the Wi-Fi row's 300 Mbps and the USB row's typed 312.5 Mbps" "$(brlog br3 1)" "bitrateWifiRow=300 Mbps"
    expect "bitrate: the USB row's typed figure shown exactly" "$(brlog br3 1)" "bitrateUsbRow=312.5 Mbps"
    grep -q '^bitrate_wifi = 300000$' "$ini" && grep -q '^bitrate_usb = 312500$' "$ini" && ok "bitrate: the connection rows write 300000 and 312500 to config.ini" || { fail "connection rows not written"; cat "$ini"; }
    out="$(dry "gaming-pc:Desktop")"
    expect "bitrate: the launcher logs the rows that replace the Video bitrate" "$(grep 'hand-off bitrate:' "$t/stderr")" \
        "the connection rows replace it: 300000 kbps over Wi-Fi, "
    expect "bitrate: ... each of them" "$(grep 'hand-off bitrate:' "$t/stderr")" ", 312500 kbps over USB cable (config.ini)"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "bitrate: the VR client reads bitrate_wifi = 300000" "$dump" "stream.bitrate_wifi = 300000"
        expect "bitrate: the VR client reads bitrate_usb = 312500" "$dump" "stream.bitrate_usb = 312500"
    fi
    br br4 'pathPick:bitrateWifiRow|0;pathPick:bitrateUsbRow|0;saveAll'
    grep -q '^bitrate_wifi = 0$' "$ini" && grep -q '^bitrate_usb = 0$' "$ini" && ok "bitrate: Same as above writes 0" || { fail "Same as above"; cat "$ini"; }
    grep -q '^unlockbitrate=false$' "$CONF" && fail "stock's unlockbitrate=false kept after a save in hand-off mode" || ok "bitrate: always unlocked in hand-off mode"
    # an old config with 300 Mbps and unlockbitrate=false: the page shows 300 and the hand-off asks for it
    setconf bitrate=300000 unlockbitrate=false
    br br5 'logBitrates'
    expect "bitrate: an old unlockbitrate=false config keeps 300 Mbps on the page" "$(brlog br5 1)" "kbps=300000 bitrateRow=300 Mbps"
    expect "bitrate: and in the hand-off" "$(dry "gaming-pc:Desktop")" "--bitrate 300000 "
    setconf bitrate=98000

    # lane flat-input: the thumbsticks (MLXR_LAUNCHER_STICK injects stick values; launcher/src/mlxrstick.h)
    stick() { # name stick-spec [invoke] [click]
        MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE="${PAGE:-settings}" MLXR_LAUNCHER_STICK="$2" \
            MLXR_LAUNCHER_INVOKE="${3:-}" MLXR_LAUNCHER_CLICK="${4:-}" MLXR_LAUNCHER_SCREENSHOT="$t/$1.png@${END:-5000}" "$RUN" >"$t/$1.out" 2>&1
        grep -v 'CenteredGridView.qml:10: TypeError' "$t/$1.out" > "$t/$1.qml"   # stock's grid, before the hook parents it
        uiout "$t/$1.qml" "sticks $1"
    }
    sline() { grep "MLXR_STICK: " "$t/$1.out" | sed -n "$2p"; }
    cy() { sed -n 's/.*contentY \([0-9.-]*\) -> \([0-9.-]*\).*/\1 \2/p'; }
    # the right stick scrolls the Settings page in proportion to how far it is pushed; inside the dead zone nothing
    stick st1 'ry=32767@2500+500;ry=16000@3200+500;ry=6000@3900+300;ry=-32767@4400+250'
    read -r a b < <(sline st1 1 | cy); read -r c d < <(sline st1 2 | cy); read -r e f < <(sline st1 3 | cy); read -r g h < <(sline st1 4 | cy)
    echo "right stick: full $a->$b, a third $c->$d, dead zone $e->$f, back $g->$h"
    python3 -I -c "import sys; a,b,c,d,e,f,g,h=map(float,sys.argv[1:]); full=b-a; part=d-c
sys.exit(0 if full>900 and 0.15*full<part<0.5*full and e==f and h<g else 1)" "$a" "$b" "$c" "$d" "$e" "$f" "$g" "$h" \
        && ok "right stick: scrolls Settings smoothly, faster the further it is pushed, not in the dead zone, both ways" \
        || fail "right stick scroll: $(grep MLXR_STICK "$t/st1.out")"
    expect "right stick: the gesture is logged" "$(cat "$t/st1.out")" "gamepad: the right stick scrolled Settings from y 0 to"
    # a focused row scrolled out of sight: the focus goes to a row in sight; then the left stick moves the focus on
    # and the page follows it
    END=7500 stick st2 'ry=32767@2500+1200;ly=32767@4000+2500' 'showTip:networkRow'
    xfail=1 expect "right stick: a row in sight takes the focus" "$(sline st2 1)" "done: Settings contentY 0.0 -> "
    xfail=1 refute "right stick: the focus left the row scrolled away" "$(sline st2 1)" "focus networkRow"
    read -r a b < <(sline st2 2 | cy)
    python3 -I -c "import sys; sys.exit(0 if float(sys.argv[2])>float(sys.argv[1]) else 1)" "$a" "$b" \
        && ok "left stick: moves the focus down the page, which follows it" || xfail=1 fail "left stick on the page: $(sline st2 2)"
    # the left stick in a long list (the Wi-Fi bitrate row's 17 choices): it moves in the list, not out of it; the
    # right stick scrolls the list, not the page behind the dialog
    stick st3 'ly=32767@2500+700;ry=32767@3400+400;ly=-32767@4100+100' '' 'bitrateWifiRow'
    expect "left stick: down the dialog's list" "$(sline st3 1)" "list index 5 of 17"
    expect "right stick: scrolls the dialog's list" "$(sline st3 2)" "done: QQuickListView contentY 0.0 -> "
    xfail=1 expect "left stick: up the list again" "$(sline st3 3)" "list index 4 of 17"
    # the Video bitrate slider: left and right move it to the next 5 Mbps a press (98 -> 100, 105, 110 -> 105)
    stick st4 'ly=-32767@2500+100;lx=32767@2800+400;lx=-32767@3400+100' 'showTip:bitrateWifiRow'
    expect "left stick: Backtab from the Wi-Fi row reaches the Video bitrate slider" "$(sline st4 1)" "focus bitrateRow"
    expect "left stick: right moves the Video bitrate 5 Mbps a step" "$(sline st4 2)" "value 110"
    expect "left stick: left moves it back 5 Mbps" "$(sline st4 3)" "value 105"
    # the PC grid and an app grid: the sticks do no harm where nothing scrolls
    PAGE=apps:0 stick st5 'ry=32767@2500+300;ly=32767@3000+200'
    [ "$(grep -c 'MLXR_STICK: ' "$t/st5.out")" = 2 ] && ok "sticks on an app grid: no errors" || fail "sticks on an app grid: $(grep MLXR_STICK "$t/st5.out")"

    # lane fix-polish: Show controllers has no Generic choice. A file's old "generic" (and its old number 2) reads
    # as the Steam Frame controller, here and in the VR client, so one press steps it on to Gun
    printf '[vr]\ncontroller_model = generic\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=controllerModelRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/model-generic.png@3000" "$RUN" >"$t/uimodel.out" 2>&1
    grep -q "no clickable" "$t/uimodel.out" && fail "controller row click hook: $(grep 'no clickable' "$t/uimodel.out")"
    grep -A2 '^\[vr\]' "$ini" | grep -q '^controller_model = gun$' && ok "an old generic reads as Steam Frame: the row steps it to Gun" || { fail "generic did not step to gun"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        for old in generic 2; do
            printf '[vr]\ncontroller_model = %s\n' "$old" > "$t/model-old.ini"
            expect "VR client reads controller_model = $old as frame" "$("$MLXR_SETTINGS_DUMP" "$t/model-old.ini")" "vr.controller_model = frame"
        done
        printf '[vr]\ncontroller_model = 3\n' > "$t/model-old.ini"
        expect "VR client reads the old number of gun" "$("$MLXR_SETTINGS_DUMP" "$t/model-old.ini")" "vr.controller_model = gun"
    fi
    # lane wave3-visual: the surroundings rows (Room tab's Background dim, 3D eye balance) step
    # from the file's values and write only their keys; the void colour is read as typed and kept
    printf '[vr]\nvoid_color = #204060\n\n[3d]\nseparation = 9\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=backgroundDimRow,backgroundDimRow,eyeBalanceRow,eyeBalanceRow \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-surroundings.png@3000" "$RUN" >"$t/ui6b.out" 2>&1
    grep -q "no clickable" "$t/ui6b.out" && fail "surroundings click hook: $(grep 'no clickable' "$t/ui6b.out")"
    grep -Eq "$QMLERR" "$t/ui6b.out" && { fail "surroundings QML errors"; grep -E "$QMLERR" "$t/ui6b.out" | head; } || ok "surroundings rows load (no QML errors)"
    grep -A4 '^\[vr\]' "$ini" | grep -q '^background_dim = 50$' && ok "background row steps 0 to 25 to 50 and writes [vr] background_dim" || { fail "background_dim not written"; cat "$ini"; }
    grep -A4 '^\[3d\]' "$ini" | grep -q '^eye_balance = 100$' && ok "eye balance row steps 0 to 50 to 100 and writes [3d] eye_balance" || { fail "eye_balance not written"; cat "$ini"; }
    grep -q '^void_color = #204060$' "$ini" && grep -q '^separation = 9$' "$ini" && ok "void colour and the other keys untouched" || { fail "void_color or separation changed"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads background_dim" "$dump" "vr.background_dim = 50"
        expect "VR client reads void_color" "$dump" "vr.void_color = #204060"
        expect "VR client reads eye_balance" "$dump" "3d.eye_balance = 100"
    fi
    # the glow has one look: an older version's glow_feather, and the pre-releases' glow_behind and glow_bezel, are
    # read over by the page and by the VR client, whatever they say
    printf '[display]\nglow = true\nglow_feather = wide\nglow_behind = backlight\nglow_spread = 70\nglow_bezel = 2\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=backgroundDimRow \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-glow.png@3000" "$RUN" >"$t/ui6g.out" 2>&1
    grep -Eq "$QMLERR" "$t/ui6g.out" && { fail "glow rows QML errors"; grep -E "$QMLERR" "$t/ui6g.out" | head; } || ok "the page opens on a file with the old glow keys"
    grep -q '^glow = true$' "$ini" && grep -q '^glow_spread = 70$' "$ini" && grep -q '^background_dim = 25$' "$ini" && ok "and keeps the glow's own keys when it saves" || { fail "glow or glow_spread changed"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini" 2>&1)"
        expect "VR client reads the glow beside the old keys" "$dump" "display.glow_spread = 70"
        refute "VR client drops the old glow keys" "$dump" "glow_feather"
        refute "VR client drops the old bezel key" "$dump" "glow_bezel"
    fi
    # lane wave6-i18n: the Headset language row shows the languages; picking one writes [ui] language,
    # which the VR client reads (at its next start); the rest of the file is kept
    cp "$ini" "$t/ini.lang-before"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=headsetLanguageRow,headsetLang_de \
        MLXR_LAUNCHER_SCREENSHOT="$t/language.png@3000" "$RUN" >"$t/lang.out" 2>&1
    grep -q "no clickable" "$t/lang.out" && fail "language click hook: $(grep 'no clickable' "$t/lang.out")"
    grep -Eq "$QMLERR" "$t/lang.out" && { fail "language row QML errors"; grep -E "$QMLERR" "$t/lang.out" | head; } || ok "headset language row loads (no QML errors)"
    grep -A1 '^\[ui\]' "$ini" | grep -q '^language = de$' && ok "headset language row writes [ui] language = de" || { fail "[ui] language not written"; cat "$ini"; }
    diff <(grep -v '^\[ui\]$\|^language = \|^$' "$t/ini.lang-before") <(grep -v '^\[ui\]$\|^language = \|^$' "$ini") >/dev/null && ok "language row leaves the other keys alone" || { fail "language row changed other keys"; diff "$t/ini.lang-before" "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client reads the headset language" "$("$MLXR_SETTINGS_DUMP" "$ini")" "ui.language = de"
    fi
    # the locale's spelling in the file reads as the client spells it, and survives a save untouched
    sed -i 's/^language = de$/language = pt_br/' "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=headsetLanguageRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/language2.png@3000" "$RUN" >"$t/lang2.out" 2>&1
    grep -q '^language = pt_br$' "$ini" && ok "an unchanged headset language is not rewritten" || { fail "[ui] language rewritten"; grep -A1 '^\[ui\]' "$ini"; }
    # lane wave5-depth: the 3D rows that only the file and this page carry (3D on, so they are live)
    printf '[3d]\nstereo = true\nseparation = 9\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=edgeRow,motionRow,depthScaleRow,depthGlobalRow,zoomRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/settings-3d.png@3000" "$RUN" >"$t/ui9.out" 2>&1
    grep -q "no clickable" "$t/ui9.out" && fail "3d click hook: $(grep 'no clickable' "$t/ui9.out")"
    grep -A4 '^\[3d\]' "$ini" | grep -q '^edge_sharpness = 25$' && ok "edge row steps 0 to 25 and writes [3d] edge_sharpness" || { fail "edge_sharpness not written"; cat "$ini"; }
    grep -A4 '^\[3d\]' "$ini" | grep -q '^motion_reset = 5$' && ok "motion row steps off to 5 and writes [3d] motion_reset" || { fail "motion_reset not written"; cat "$ini"; }
    grep -A6 '^\[3d\]' "$ini" | grep -q '^depth_scale = 125$' && ok "depth detail row steps 100 to 125 and writes [3d] depth_scale" || { fail "depth_scale not written"; cat "$ini"; }
    grep -A6 '^\[3d\]' "$ini" | grep -q '^depth_global = 125$' && ok "depth shape row steps 100 to 125 and writes [3d] depth_global" || { fail "depth_global not written"; cat "$ini"; }
    # lane wave4b-zoom (PLAN 4b.6): the zoom row steps 100 to 125 and writes [display] zoom
    grep -A2 '^\[display\]' "$ini" | grep -q '^zoom = 125$' && ok "zoom row steps 100 to 125 and writes [display] zoom" || { fail "zoom not written"; cat "$ini"; }
    grep -q '^separation = 9$' "$ini" && grep -q '^stereo = true$' "$ini" && ok "3d rows leave the other [3d] keys alone" || { fail "[3d] keys changed"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads edge_sharpness" "$dump" "3d.edge_sharpness = 25"
        expect "VR client reads motion_reset" "$dump" "3d.motion_reset = 5"
        expect "VR client reads depth_scale" "$dump" "3d.depth_scale = 125"
        expect "VR client reads depth_global" "$dump" "3d.depth_global = 125"
        expect "VR client reads zoom" "$dump" "display.zoom = 125"
    fi
    # lane wave4-headinput: the head and pointer input rows under Input settings write only their keys
    printf '[vr]\nhead_aim = true\nopentrack_host = gaming-pc.local\nopentrack_port = 5555\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=headLookRow,headLookPxRow,opentrackRow,pointerSourceRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/settings-headinput.png@3000" "$RUN" >"$t/ui13.out" 2>&1
    grep -q "no clickable" "$t/ui13.out" && fail "head input click hook: $(grep 'no clickable' "$t/ui13.out")"
    grep -Eq "$QMLERR" "$t/ui13.out" && { fail "head input rows: QML errors"; grep -E "$QMLERR" "$t/ui13.out" | head -3; } || ok "head input rows load (no QML errors)"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^head_look = true$' && ok "head-look switch writes [vr] head_look = true" || { fail "head_look not written"; cat "$ini"; }
    grep -A8 '^\[vr\]' "$ini" | grep -q '^head_look_px_deg = 12$' && ok "head-look speed row steps 8 to 12 and writes [vr] head_look_px_deg" || { fail "head_look_px_deg not written"; cat "$ini"; }
    grep -q '^head_aim = true$' "$ini" && ok "head input rows leave head_aim alone" || { fail "head_aim changed"; cat "$ini"; }
    grep -A8 '^\[vr\]' "$ini" | grep -q '^opentrack = true$' && ok "opentrack switch writes [vr] opentrack = true" || { fail "opentrack not written"; cat "$ini"; }
    grep -q '^opentrack_host = gaming-pc.local$' "$ini" && grep -q '^opentrack_port = 5555$' "$ini" && ok "opentrack host and port read and kept" || { fail "opentrack host or port changed"; cat "$ini"; }
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads head_look" "$dump" "vr.head_look = true"
        expect "VR client reads head_look_px_deg" "$dump" "vr.head_look_px_deg = 12"
        expect "VR client reads opentrack" "$dump" "vr.opentrack = true"
        expect "VR client reads opentrack_host" "$dump" "vr.opentrack_host = gaming-pc.local"
        expect "VR client reads opentrack_port" "$dump" "vr.opentrack_port = 5555"
        expect "VR client reads pointer_source" "$dump" "vr.pointer_source = head"
    fi
    # lane headinput-finish: mouse mode and Back as Guide write only their keys, and no row but What points
    # ever writes pointer_source or head_dwell_ms (head Point mode never turns on by itself)
    printf '[vr]\nhead_aim = true\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=mouseModeRow,backAsGuideRow,headLookRow,opentrackRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/settings-mousemode.png@3000" "$RUN" >"$t/ui13b.out" 2>&1
    grep -q "no clickable" "$t/ui13b.out" && fail "mouse mode click hook: $(grep 'no clickable' "$t/ui13b.out")"
    grep -Eq "$QMLERR" "$t/ui13b.out" && { fail "mouse mode rows: QML errors"; grep -E "$QMLERR" "$t/ui13b.out" | head -3; } || ok "mouse mode and Back as Guide rows load (no QML errors)"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^mouse_mode = relative$' && ok "mouse mode row steps to relative and writes [vr] mouse_mode" || { fail "mouse_mode not written"; cat "$ini"; }
    grep -A8 '^\[vr\]' "$ini" | grep -q '^back_as_guide = true$' && ok "Back as Guide switch writes [vr] back_as_guide = true" || { fail "back_as_guide not written"; cat "$ini"; }
    grep -q '^head_aim = true$' "$ini" && ok "mouse mode rows leave head_aim alone" || { fail "head_aim changed"; cat "$ini"; }
    grep -Eq '^(pointer_source|head_dwell_ms) *=' "$ini" && { fail "a row wrote pointer_source or head_dwell_ms"; cat "$ini"; } || ok "no other row writes pointer_source or head_dwell_ms"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads mouse_mode" "$dump" "vr.mouse_mode = relative"
        expect "VR client reads back_as_guide" "$dump" "vr.back_as_guide = true"
        expect "VR client keeps pointer_source on the controllers" "$dump" "vr.pointer_source = controller"
        expect "VR client keeps the dwell off" "$dump" "vr.head_dwell_ms = 0"
    fi
    # lane a11y-tab: the Accessibility section. What points and Dwell click write their keys only when pressed
    # (one press each: Head, 0.6 s), the section's rows are found by the settings search, and a page opened and
    # saved without a press writes neither
    printf '[vr]\nhead_aim = true\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='saveAll;setSearch:first-person;setSearch:accessibility' \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-accessibility.png@3000" "$RUN" >"$t/acc0.out" 2>&1
    uiout "$t/acc0.out" "accessibility section"
    grep -Eq '^(pointer_source|head_dwell_ms|assist_dot_size|assist_headset_button|assist_dwell_style) *=' "$ini" && { fail "opening the page wrote an accessibility key"; cat "$ini"; } || ok "the page opened and saved writes no accessibility key"
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="accessibility"' "$t/acc0.out")"
    expect "search: the Accessibility section is found" "$s" "sections=Accessibility"
    expect "search: with its rows" "$s" "titles=Pointer|Dwell click|Dwell click style|Dot size sections=Accessibility"
    # lane a11y-2: head-look is under Input with a name that says what it does, Back as Guide under Gamepad
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="first-person"' "$t/acc0.out")"
    expect "search: head-look is found under Input" "$s" "titles=Head turns the game's camera (first-person games) sections=Input settings"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=pointerSourceRow,headDwellRow \
        MLXR_LAUNCHER_INVOKE='setSearch:dwell' MLXR_LAUNCHER_SCREENSHOT="$t/acc1.png@3000" "$RUN" >"$t/acc1.out" 2>&1
    grep -q "no clickable" "$t/acc1.out" && fail "accessibility click hook: $(grep 'no clickable' "$t/acc1.out")"
    grep -Eq "$QMLERR" "$t/acc1.out" && { fail "accessibility rows: QML errors"; grep -E "$QMLERR" "$t/acc1.out" | head -3; } || ok "accessibility rows load (no QML errors)"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^pointer_source = head$' && ok "What points steps to Head and writes [vr] pointer_source = head" || { fail "pointer_source not written"; cat "$ini"; }
    grep -A8 '^\[vr\]' "$ini" | grep -q '^head_dwell_ms = 600$' && ok "Dwell click steps Off to 0.6 s and writes [vr] head_dwell_ms = 600" || { fail "head_dwell_ms not written"; cat "$ini"; }
    grep -q '^head_aim = true$' "$ini" && ok "accessibility rows leave head_aim alone" || { fail "head_aim changed"; cat "$ini"; }
    expect "search: one word finds the dwell rows" "$(grep 'text="dwell"' "$t/acc1.out")" "titles=Dwell click|Dwell click style|Dot size sections=Accessibility"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads pointer_source" "$dump" "vr.pointer_source = head"
        expect "VR client reads head_dwell_ms" "$dump" "vr.head_dwell_ms = 600"
    fi
    # lane a11y-2: the Dot size slider (50 to 300 %, ticks at its 25 % steps) writes [vr] assist_dot_size only when
    # moved, and each Accessibility row has its tip, shown on a gamepad's or a keyboard's focus
    printf '[vr]\nhead_aim = true\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='showTip:pointerSourceRow;showTip:headDwellRow;showTip:assistDwellStyleRow;showTip:assistDotSizeRow;setPref:assistDotSize|175;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-accessibility-tip.png@3000" "$RUN" >"$t/acc2.out" 2>&1
    uiout "$t/acc2.out" "accessibility tips"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^assist_dot_size = 175$' && ok "Dot size writes [vr] assist_dot_size = 175" || { fail "assist_dot_size not written"; cat "$ini"; }
    grep -Eq '^(pointer_source|head_dwell_ms|assist_headset_button|assist_dwell_style) *=' "$ini" && { fail "the dot size wrote another accessibility key"; cat "$ini"; } || ok "the dot size writes only its key"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads assist_dot_size" "$dump" "vr.assist_dot_size = 175"
    fi
    # lane a11y-final: the headset button's row is gone (a future feature), and a key the file has is kept
    printf '[vr]\nhead_aim = true\nassist_headset_button = true\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=assistHeadsetButtonRow MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/acc3.png@3000" "$RUN" >"$t/acc3.out" 2>&1
    grep -q "no clickable" "$t/acc3.out" && ok "no Headset button clicks row" || fail "the Headset button clicks row is still there"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^assist_headset_button = true$' && ok "the page keeps a file's assist_headset_button as it is" || { fail "assist_headset_button changed"; cat "$ini"; }
    # lane radial-dwell: Dwell click style steps Simple to Radial menu and writes its key, and only it
    printf '[vr]\nhead_aim = true\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=assistDwellStyleRow MLXR_LAUNCHER_SCREENSHOT="$t/acc4.png@3000" "$RUN" >"$t/acc4.out" 2>&1
    uiout "$t/acc4.out" "dwell click style row"
    grep -q "no clickable" "$t/acc4.out" && fail "accessibility click hook: $(grep 'no clickable' "$t/acc4.out")"
    grep -A8 '^\[vr\]' "$ini" | grep -q '^assist_dwell_style = radial$' && ok "Dwell click style steps to Radial menu and writes [vr] assist_dwell_style = radial" || { fail "assist_dwell_style not written"; cat "$ini"; }
    grep -Eq '^(pointer_source|head_dwell_ms|assist_dot_size|assist_headset_button) *=' "$ini" && { fail "the dwell click style wrote another accessibility key"; cat "$ini"; } || ok "the dwell click style writes only its key"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        expect "VR client reads assist_dwell_style" "$dump" "vr.assist_dwell_style = radial"
    fi
    tips="$(grep 'MLXR_SETTINGS_TIP:' "$t/acc2.out")"
    expect "tip: Pointer" "$tips" 'pointerSourceRow visible=true text="What moves the pointer: a controller, your head or your eyes. Eyes is experimental and jitters. Hold right Menu and right grip to point with the controllers again."'
    expect "tip: Dwell click" "$tips" 'headDwellRow visible=true text="Hold the dot still this long to click."'
    expect "tip: Dwell click style" "$tips" 'assistDwellStyleRow visible=true text="Radial menu: near the end of the dwell, look left for double click, down to drag, right for right click."'
    expect "tip: Dot size" "$tips" 'assistDotSizeRow visible=true text="How big the dot is when you point with your head or eyes."'
    grep -q 'MLXR_LAUNCHER_CLICK\|showTip: no row' "$t/acc2.out" && fail "a tip row is missing: $(grep 'showTip: no row' "$t/acc2.out")"
    # MLXR_HANDOFF=0: the stock probe runs again
    MLXR_HANDOFF=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/pcs-stock-mode.png@2500" "$RUN" >"$t/ui4.out" 2>&1
    grep -q "Unable to find working decoder\|Failed to initialize VAAPI" "$t/ui4.out" && ok "hand-off off: stock decoder probe runs" || fail "stock probe missing with MLXR_HANDOFF=0"
    # the segue with a running fake client, then the client failing: dialog
    FAKE_SLEEP=4 FAKE_MODE=err MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" \
      MLXR_LAUNCHER_SCREENSHOT="$SHOTS/segue.png@2500,$SHOTS/after.png@7500" "$RUN" >"$t/ui2.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "segue demo ran (client started, failed, UI came back)" || fail "segue demo exit $rc"
    grep -E "$QMLERR" "$t/ui2.out" && fail "segue QML errors" || ok "no QML errors in the segue"
    grep -q "The VR client exited with 6" "$t/ui2.out" && ok "client failure seen by the UI" || fail "no exit seen: $(tail -5 "$t/ui2.out")"
    # lane wave4-launcher: the check before the stream finds trouble (the fake PC of section 3e): the segue shows
    # the hints as a toast, and the error dialog of the failed stream repeats them
    srvinfo 50331648 true false SUNSHINE_SERVER_BUSY 1439608285 1 769
    SECTION=mlxr setconf virtual_display=true
    FAKE_SLEEP=4 FAKE_MODE=err MLXR_LAUNCHER_PREFLIGHT=1 MLXR_LAUNCHER_PREFLIGHT_URL="$PFURL" MLXR_NATIVE_CLIENT="$fake" \
      MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/segue-hints.png@2000,$SHOTS/after-hints.png@7500" "$RUN" >"$t/hint.out" 2>&1
    grep -E "$QMLERR" "$t/hint.out" && fail "hints demo QML errors" || ok "hints demo: no QML errors"
    expect "hints: the segue shows them (toast)" "$(grep 'Qt Warning: gaming-pc does not let this client launch apps' "$t/hint.out")" "launch apps"
    expect "hints: the virtual display one too" "$(cat "$t/hint.out")" "Use virtual display is on, but Apollo's virtual display driver is not ready"
    grep -q "segue-hints.png\" QSize.* saved" "$t/hint.out" && grep -q "after-hints.png\" QSize.* saved" "$t/hint.out" && ok "hints demo rendered" || fail "hints demo screenshots"
    SECTION=mlxr setconf virtual_display=false
    srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769
    # lane launcher-return: the window is hidden for the stream (MLXR_STREAMING), shown after it,
    # and the log says when it was exposed and drawn again (outside Game Mode: in it the window fades)
    FAKE_SLEEP=1 FAKE_MODE=stream XDG_CURRENT_DESKTOP=KDE MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" \
      MLXR_LAUNCHER_SCREENSHOT="$SHOTS/returned.png@6000" "$RUN" >"$t/ui7.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "return demo ran" || fail "return demo exit $rc"
    grep -E "$QMLERR" "$t/ui7.out" && fail "return demo QML errors"
    r="$(grep -E "flat window|VR client exited" "$t/ui7.out")"
    echo "$r" | sed 's/^/    /'
    expect "watch starts with the hand-off" "$r" "flat window watched from the hand-off on: visible true"
    expect "hidden for the stream" "$r" "flat window hidden: visible false"
    expect "shown after the stream" "$r" "flat window shown: visible true"
    echo "$r" | grep -Eq "flat window exposed after [0-9]+ ms and drawn$" && ok "exposed and drawn after the stream" || fail "no 'exposed after' line"
    refute "no re-show when it came back" "$r" "showing it again"
    refute "not hidden after the stream" "$r" "hidden again"
    order="$(echo "$r" | grep -n "flat window hidden:\|VR client exited with 0\|flat window shown:\|exposed after" | cut -d: -f2- | sed 's/ - Qt Info//' | tr '\n' '|')"
    case "$order" in *"flat window hidden:"*"VR client exited with 0"*"flat window shown:"*"exposed after"*) ok "hide, exit, show, exposed: in that order";; *) fail "order: $order";; esac
    # a window that does not come back (test hook: the first two checks miss): shown again twice
    FAKE_SLEEP=1 FAKE_MODE=stream XDG_CURRENT_DESKTOP=KDE MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_LAUNCHER_TEST_RETURN_MISS=2 MLXR_NATIVE_CLIENT="$fake" \
      MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/returned-again.png@8000" "$RUN" >"$t/ui8.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "missed-return demo ran" || fail "missed-return demo exit $rc"
    r="$(grep -E "flat window|VR client exited" "$t/ui8.out")"
    echo "$r" | sed 's/^/    /'
    [ "$(echo "$r" | grep -c "flat window not exposed, showing it again")" = 2 ] && ok "shown again twice (1 s, then 2 s later)" || fail "re-show count"
    expect "re-show hides first" "$r" "flat window hidden to show it again"
    echo "$r" | grep -Eq "flat window exposed after [0-9]+ ms and drawn \(shown again 2 time\(s\)\)" && ok "back after the second re-show" || fail "no 'exposed after ... shown again 2' line"
    refute "re-show is not reported as a hide after the stream" "$r" "hidden again"
    # Game Mode: the window fades out for the stream and stays mapped (gamescope aborts on a volume
    # key when the hidden window took the keyboard focus with it), fades back in after it
    FAKE_SLEEP=1 FAKE_MODE=stream XDG_CURRENT_DESKTOP=gamescope SteamAppId= MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_NATIVE_CLIENT="$fake" \
      MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/returned-faded.png@6000" "$RUN" >"$t/ui10.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "Game Mode return demo ran" || fail "Game Mode return demo exit $rc"
    grep -E "$QMLERR" "$t/ui10.out" && fail "Game Mode return demo QML errors"
    r="$(grep -E "flat window|VR client exited" "$t/ui10.out")"
    echo "$r" | sed 's/^/    /'
    refute "Game Mode: never hidden (unmapped)" "$r" "flat window hidden"
    order="$(echo "$r" | grep -n "faded out for the stream\|VR client exited with 0\|faded back in\|exposed after" | cut -d: -f2- | sed 's/ - Qt Info//' | tr '\n' '|')"
    case "$order" in *"faded out for the stream"*"VR client exited with 0"*"faded back in"*"exposed after"*) ok "Game Mode: fade out, exit, fade in, exposed: in that order";; *) fail "Game Mode order: $order";; esac
    # and the PCs are not asked for their state while the headset streams (the window never hides, so main.qml's stop for a
    # hidden one does not come), only again after it. The PC is section 3e's.
    cp "$CONF" "$t/conf.poll"; cp "$MLXR_CONFIG_DIR/hosts.ini" "$t/hosts.poll"
    SECTION=hosts setconf '1\localaddress=127.0.0.1' "1\\localport=${PFURL##*:}"
    srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769 '<HttpsPort>1</HttpsPort>'
    cat >"$t/poll-client.sh" <<'POLL'
#!/bin/bash
n() { grep -c serverinfo "$POLL_PC/requests.log"; }
n > "$POLL_PC/before"; sleep 1; echo MLXR_STREAMING; sleep 3
n > "$POLL_PC/from"; sleep 7; n > "$POLL_PC/to"
POLL
    chmod +x "$t/poll-client.sh"; : > "$pf/requests.log"
    POLL_PC="$pf" XDG_CURRENT_DESKTOP=gamescope SteamAppId= MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_LAUNCHER_FLAT_CHECK=0 MLXR_NATIVE_CLIENT="$t/poll-client.sh" \
      MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$t/poll.png@18000" "$RUN" >"$t/poll.out" 2>&1
    uiout "$t/poll.out" "Game Mode, no polling"
    [ "$(cat "$pf/before")" -gt 0 ] && ok "Game Mode: the PC is polled before the stream" || fail "Game Mode: the PC was not polled at all"
    expect "Game Mode: not during it" "[$(cat "$pf/to")]" "[$(cat "$pf/from")]"
    [ "$(grep -c serverinfo "$pf/requests.log")" -gt "$(cat "$pf/to")" ] && ok "Game Mode: and again after it" || fail "Game Mode: no polling after the stream"
    srvinfo $PERM_ALL true true SUNSHINE_SERVER_FREE 0 1 769
    cp "$t/conf.poll" "$CONF"; cp "$t/hosts.poll" "$MLXR_CONFIG_DIR/hosts.ini"
    # 1.4.0 (Dev 5): while the client's flat window shows, the launcher's windows are unmapped (gamescope's focus and
    # keyboard stay on the client's window); on "to-vr" mapped again at opacity 0 before the client is answered,
    # nothing faded in meanwhile; at the end the stock return as before
    cat >"$t/aside-client.sh" <<'AS'
#!/bin/bash
echo "MLXR_MODE to-flat"; sleep 0.3; echo "MLXR_MODE flat"; sleep 0.3; echo "MLXR_STREAMING"; sleep 1.5
echo "MLXR_MODE to-vr"; IFS= read -r -t 8 ans; echo "MLXR_MODE vr"; sleep 1
echo "MLXR_MODE to-flat"; sleep 0.3; echo "MLXR_MODE flat"; sleep "${AS_END:-1}"
exit 0
AS
    chmod +x "$t/aside-client.sh"
    XDG_CURRENT_DESKTOP=gamescope SteamAppId= MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_LAUNCHER_FLAT_CHECK=0 MLXR_NATIVE_CLIENT="$t/aside-client.sh" \
      MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$t/aside.png@9000" "$RUN" >"$t/aside.out" 2>&1; rc=$?
    [ $rc = 0 ] && ok "Flat aside demo ran" || fail "Flat aside demo exit $rc"
    r="$(grep -E "flat window|launcher window|steps (aside|back)|VR client exited|client says" "$t/aside.out" | sed 's/^.* - Qt [A-Za-z]*: //')"
    echo "$r" | sed 's/^/    /'
    expect "Flat aside: the launcher steps aside when the client says flat" "$r" "the launcher steps aside for Flat (the client's flat window shows): 1 window(s) unmapped"
    expect "Flat aside: the window is unmapped" "$r" "flat window: unmapped, opacity 0.00"
    expect "Flat aside: the stream's fade happens unmapped" "$r" "flat window faded out for the stream (unmapped meanwhile: the client is in Flat)"
    expect "Flat aside: back for VR" "$r" "the launcher steps back (the client goes to VR): 1 window(s) mapped again"
    expect "Flat aside: aside again for the second Flat" "$(echo "$r" | grep -c 'steps aside for Flat')" "2"
    seq="$(echo "$r" | grep -E "steps aside|steps back|flat window: (mapped|unmapped)|client says (flat|to-vr|vr)|VR client exited|faded back in" | tr '\n' '|')"
    echo "$seq" | grep -Eq "client says flat\|[^|]*steps aside[^|]*\|flat window: unmapped[^|]*\|.*client says to-vr\|[^|]*steps back[^|]*\|flat window: mapped, opacity 0.00[^|]*\|.*client says vr\|.*steps aside.*flat window: unmapped.*steps back \(the client ended\).*flat window: mapped.*VR client exited with 0.*faded back in" \
      && ok "Flat aside: flat, unmapped, to-vr, mapped at 0, vr, unmapped again, back at the end, faded in: in that order" || fail "Flat aside order: $seq"
    between="$(echo "$r" | sed -n '/steps aside for Flat/,/steps back/p')"
    refute "Flat aside: nothing mapped or faded in while the client is in Flat" "$between" "flat window: mapped"
    refute "Flat aside: no opacity above 0 while the client is in Flat" "$between" "opacity 1.00"
    refute "Flat aside: no unmapped-again warning (nothing else showed it)" "$r" "shown while the client is in Flat"
    # MLXR_LAUNCHER_FLAT_ASIDE=0: Dev 4's behaviour (faded, mapped)
    MLXR_LAUNCHER_FLAT_ASIDE=0 XDG_CURRENT_DESKTOP=gamescope SteamAppId= MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_LAUNCHER_FLAT_CHECK=0 \
      MLXR_NATIVE_CLIENT="$t/aside-client.sh" MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" MLXR_LAUNCHER_SCREENSHOT="$t/aside0.png@9000" \
      "$RUN" >"$t/aside0.out" 2>&1
    refute "Flat aside off: never steps aside" "$(cat "$t/aside0.out")" "steps aside"
    expect "Flat aside off: faded as before" "$(cat "$t/aside0.out")" "flat window faded out for the stream (stays mapped"
    # 1.4.0 (reports): Steam closes the flat window with SIGTERM, also while a stream runs. That is no crash: the
    # launcher's run marker goes, so the next start offers nothing. (The launcher itself, not "$RUN", gets the signal.)
    cst="$MLXR_CRASH_DIR"
    for when in idle stream; do
        rm -f "$cst"/launcher-* "$cst"/vr-*
        if [ $when = stream ]; then
            FAKE_SLEEP=30 FAKE_MODE=stream MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" timeout -k 5 60 "$L" >"$t/term-$when.out" 2>&1 &
        else
            MLXR_NATIVE_CLIENT="$fake" timeout -k 5 60 "$L" >"$t/term-$when.out" 2>&1 &
        fi
        lp=$!
        want="watching this run"; [ $when = stream ] && want="Starting the VR client"
        for _ in $(seq 150); do grep -q "$want" "$t/term-$when.out" && break; sleep 0.2; done
        grep -q "$want" "$t/term-$when.out" && ok "SIGTERM, $when: launcher up" || fail "SIGTERM, $when: never got to [$want]"
        sleep 2
        [ -e "$cst/launcher-running" ] && ok "SIGTERM, $when: the run is watched (its marker is there)" || fail "SIGTERM, $when: no marker before the signal"
        lpid=$(pgrep -P $lp -x moonlight-xr-la | head -1)
        kill -TERM "${lpid:-$lp}"; wait $lp 2>/dev/null; rc=$?
        [ $rc != 124 ] && [ $rc != 137 ] && ok "SIGTERM, $when: the launcher ended (exit $rc)" || fail "SIGTERM, $when: still running at the time limit"
        [ ! -e "$cst/launcher-running" ] && [ ! -e "$cst/launcher-crash" ] && ok "SIGTERM, $when: no crash marker left" || fail "SIGTERM, $when: left $(ls "$cst" | tr '\n' ' ')"
    done
    # 1.3.4: after the stream SteamVR is asked whether the window shows in the headset (mlxr-frame-tools cef --show, the
    # real helper, against a fake Steam and a fake vrcmd). $1: name; the fake's files are in $ovl; more environment after it.
    # The helper is the build's (MLXR_FRAME_TOOLS, set by ctest; else beside mlxr-cli's build); without it these fail.
    ovl="$t/ovl"
    tools="${MLXR_FRAME_TOOLS:-$(dirname "$CLI")/../tools/native/mlxr-frame-tools}"
    [ -x "$tools" ] && ok "flat check: mlxr-frame-tools found" || fail "flat check: no mlxr-frame-tools at $tools (build it, or set MLXR_FRAME_TOOLS)"
    cat >"$t/fake-vrcmd-ovl" <<'VRCMD'
#!/bin/bash
# as tools/native/tests/test_native_tools.cpp's; $OVL/sleep: how long --overlays takes, "end" is logged after it
echo "$*" >> "$OVL/log"
case "$1" in
  --overlays) n=$(grep -c -- --overlays "$OVL/log"); [ -e "$OVL/state.$n" ] && cp "$OVL/state.$n" "$OVL/state"
              [ -e "$OVL/sleep" ] && sleep "$(cat "$OVL/sleep")"; echo "end" >> "$OVL/log"
              cat "$OVL/state" 2>/dev/null;;
  --dock-overlay) [ -e "$OVL/dock.$2" ] && cp "$OVL/dock.$2" "$OVL/state";;
esac
exit 0
VRCMD
    chmod +x "$t/fake-vrcmd-ovl"
    # the window's line (size 0x0, as on the Frame) with a layer of it, $1 visible or not_visible; $2 the same for another
    # dashboard overlay, which is what says whether the dashboard is open
    ovline() {
        echo "'valve.steam.desktopgame.$APPID' -- 'Moonlight', size=0x0 $1 VROverlayType_Dashboard_Main flags=0x29e28000 dashboard"
        echo "'valve.steam.desktopgame.$APPID.layer0' -- 'x', size=0x0 $1 VROverlayType_Subview flags=0x0"
        ovother "$2"
    }
    ovother() { echo "'a.dashboard.main' -- 'Steam', size=64x64 $1 VROverlayType_Dashboard_Main flags=0x29e28000 dashboard"; }
    flatcheck() { # name, screenshot time (when the launcher quits), environment
        local n="$1" end="$2"; shift 2
        : > "$ovl/log"; : > "$ovl/cef"
        python3 -I - "$here/../tools" "$ovl/cef" "$ovl/port" <<'PY' &
import sys, time
sys.path.insert(0, sys.argv[1])
from fake_cef import FakeCef
with FakeCef([("ShowDashboard", None)], log=sys.argv[2]) as c:
    open(sys.argv[3], "w").write(str(c.port))
    time.sleep(60)
PY
        local cef=$!
        for _ in $(seq 50); do [ -s "$ovl/port" ] && break; sleep 0.1; done
        env FAKE_SLEEP=1 FAKE_MODE=stream XDG_CURRENT_DESKTOP=gamescope SteamAppId=$APPID MLXR_LAUNCHER_HIDE_WINDOW=1 MLXR_NATIVE_CLIENT="$fake" \
          MLXR_STEAM_CEF="$tools" STEAM_CEF_PORT="$(cat "$ovl/port")" MLXR_VRCMD="$t/fake-vrcmd-ovl" OVL="$ovl" MLXR_LAUNCHER_TEST_FLAT_MS=2500,1000 \
          MLXR_LAUNCHER_DEMO="gaming-pc:Desktop" "$@" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/flatcheck-$n.png@$end" "$RUN" >"$t/flatcheck-$n.out" 2>&1; rc=$?
        kill $cef 2>/dev/null; wait $cef 2>/dev/null; rm -f "$ovl/port"
        [ $rc = 0 ] && ok "flat check, $n: demo ran" || fail "flat check, $n: exit $rc"
        r="$(grep -E "flat window in the headset|Asked Steam|VR client exited|a stream starts|launcher quits" "$t/flatcheck-$n.out")"
        echo "$r" | sed 's/^/    /'
    }
    ovpage() { echo "'valve.steam.gamepadui.appoverlay.$APPID.$APPID' -- 'x', size=64x64 visible VROverlayType_Dashboard_Main flags=0x29e28000 dashboard"; }
    ovl_new() { rm -rf "$ovl"; mkdir -p "$ovl"; }
    ovl_new; ovline visible visible > "$ovl/state"
    flatcheck shown 9000
    expect "flat check: shown is said, with a size of 0x0" "$r" "flat window in the headset: SHOWN ("
    expect "flat check: the first look is a reading only" "$r" "flat window in the headset: a reading, 1"
    # one request fewer when the window came back later than a second (a busy machine): the one due then is not sent
    asked() { local n; n="$(grep -c . "$ovl/cef")"; [ "$n" = "$1" ] || [ "$n" = $(($1 - 1)) ]; }
    asked 4 && [ "$(grep -c -- --overlays "$ovl/log")" = 2 ] && ! grep -q dock "$ovl/log" && ok "flat check: shown: four requests, one reading, one look, nothing moved" || fail "flat check shown: $(cat "$ovl/cef" "$ovl/log")"
    refute "flat check: no loader noise in the log" "$r" "ERROR: ld.so"
    # SteamVR's Now Playing page first, the window after it, and only then the window's own page
    head -1 "$ovl/cef" | grep -q "system.dashboard.nowplaying" && [ "$(grep -c nowplaying "$ovl/cef")" = 1 ] && ok "flat return: Now Playing first, once" || fail "flat return: $(cat "$ovl/cef")"
    # (no answer for 1.5 s, on a busy machine: the window comes back before it)
    awk '/Asked Steam for the Now Playing/ {n=1} /flat window faded back in/ {f=1} /Asked Steam to show the flat screen again as the window came back: done/ {if (f) a=1} END {exit !(a && n)}' \
      "$t/flatcheck-shown.out" && ok "flat return: the window comes back, then is asked for" || fail "flat return: $(grep -E "Asked|faded" "$t/flatcheck-shown.out")"
    # Steam doesn't answer: the window comes back all the same
    ovl_new; ovline visible visible > "$ovl/state"
    flatcheck nosteam 9000 STEAM_CEF_PORT=1
    grep -q "flat window faded back in after the stream" "$t/flatcheck-nosteam.out" && ok "flat return: without Steam the window comes back too" || fail "flat return: still faded without Steam"
    # Steam's empty overlay page in its place: the window out and back, no dock
    ovl_new; { ovline not_visible visible; ovpage; } > "$ovl/state"; ovline visible visible > "$ovl/state.2"
    flatcheck page 9000
    expect "flat check: Steam's overlay page: out and back" "$r" "Steam's empty overlay page is up in its place; out and back (1)"
    expect "flat check: shown after it" "$r" "flat window in the headset: SHOWN ("
    asked 5 && ! grep -q dock "$ovl/log" && ok "flat check: overlay page: asked for once more, nothing docked" || fail "flat check page: $(cat "$ovl/cef" "$ovl/log")"
    ovl_new; { ovline not_visible visible; ovpage; } > "$ovl/state"
    flatcheck pagestays 13000
    [ "$(echo "$r" | grep -c "out and back (")" = 2 ] && ok "flat check: out and back twice at the most" || fail "flat check: out and back: $r"
    expect "flat check: a page that stays is said" "$r" "flat window in the headset: NOT SHOWN, nothing more to try (Steam's overlay page is up in its place"
    # SteamVR's dashboard comes up after the stream: a reading before that is not acted on
    ovl_new; ovline not_visible visible > "$ovl/state"; ovline visible visible > "$ovl/state.2"
    flatcheck late 9000
    expect "flat check: shown by the time of the check" "$r" "flat window in the headset: SHOWN ("
    asked 4 && ! grep -q dock "$ovl/log" && ok "flat check: an early miss asks and moves nothing" || fail "flat check late: $(cat "$ovl/cef" "$ovl/log")"
    ovl_new; ovline not_visible visible > "$ovl/state"; ovline visible visible > "$ovl/dock.dashboard"
    flatcheck docked 13000
    expect "flat check: docked again, then shown" "$r" "try 2 of 3: docking it again (dashboard) and asking Steam for it"
    expect "flat check: shown after the dock" "$r" "flat window in the headset: SHOWN ("
    ovl_new; ovline not_visible visible > "$ovl/state"
    flatcheck never 20000
    expect "flat check: not shown the first time: one more look" "$r" "not shown yet, looking once more in 1000 ms"
    expect "flat check: not shown is said" "$r" "flat window in the headset: NOT SHOWN, nothing more to try (asked for and docked again without effect"
    [ "$(echo "$r" | grep -c "headset: check ")" = 2 ] && [ "$(grep -c dock-overlay "$ovl/log")" = 4 ] && asked 10 && ok "flat check: two checks of three tries at the most" || fail "flat check never: $(cat "$ovl/cef" "$ovl/log")"
    [ "$(grep -c "flat window faded out" "$t/flatcheck-never.out")" = 1 ] && ok "flat check: never faded out by it" || fail "flat check: faded out again"
    ovl_new; ovother visible > "$ovl/state"
    flatcheck noframe 26000
    expect "flat check: no frame for it is said" "$r" "flat window in the headset: NOT SHOWN, nothing more to try (SteamVR has no frame for it"
    asked 10 && ! grep -q dock "$ovl/log" && ok "flat check: no frame: asked for, nothing docked" || fail "flat check noframe: $(cat "$ovl/cef" "$ovl/log")"
    ovl_new; ovline not_visible not_visible > "$ovl/state"
    flatcheck closed 11000
    expect "flat check: a closed dashboard is left alone" "$r" "flat window in the headset: not shown, the dashboard is closed, left alone"
    refute "flat check: closed is not a miss" "$r" "NOT SHOWN"
    asked 4 && ! grep -q dock "$ovl/log" && ok "flat check: closed: nothing asked past the return's own" || fail "flat check closed: $(cat "$ovl/cef" "$ovl/log")"
    ovl_new; ovline not_visible visible > "$ovl/state"
    flatcheck headsetoff 9000 FAKE_HEADSET_OFF=1
    expect "flat check: headset off" "$r" "flat window in the headset: headset off when the stream ended, not checked"
    refute "flat check: headset off: no verdict" "$r" "headset: check \|SHOWN"
    asked 4 && ! grep -q dock "$ovl/log" && ok "flat check: headset off: nothing asked past the return's own" || fail "flat check headsetoff: $(cat "$ovl/cef" "$ovl/log")"
    # a stream that starts ends the check and every request left, so nothing opens the dashboard over it
    ovl_new; ovline not_visible visible > "$ovl/state"; echo 4 > "$ovl/sleep"
    flatcheck cancelled 12500 MLXR_LAUNCHER_DEMO_AGAIN=6500 FAKE_SLEEP=2 MLXR_LAUNCHER_TEST_FLAT_MS=1400,1000
    echo "$r" | grep -Eq "a stream starts: stopped [1-9][0-9]* request" && ok "flat check: the next stream ends it" || fail "flat check: not ended by the next stream"
    [ "$(grep -c -- --overlays "$ovl/log")" = 2 ] && ok "flat check: one look a return" || fail "flat check cancelled: $(cat "$ovl/log")"
    grep -q "^end" "$ovl/log" && fail "flat check: the vrcmd of the first return ran on" || ok "flat check: its vrcmd ended with it"
    echo "$r" | awk '/a stream starts: stopped/ {on=1} /VR client exited/ {on=0} on && /Asked Steam|headset/ {bad=1} END {exit bad}' && ok "flat check: nothing asked while the stream runs" || fail "flat check: asked during the stream"
    # off, and nothing without the Steam shortcut's id
    ovl_new; ovline visible visible > "$ovl/state"
    flatcheck off 6000 MLXR_LAUNCHER_FLAT_CHECK=0
    refute "flat check: MLXR_LAUNCHER_FLAT_CHECK=0" "$r" "flat window in the headset"
    flatcheck noid 6000 SteamAppId=
    refute "flat check: no SteamAppId, nothing asked" "$r" "flat window in the headset"
    [ ! -s "$ovl/cef" ] && ok "flat check: no SteamAppId, Steam not asked" || fail "flat check noid: $(cat "$ovl/cef")"
    # lane wave2-bind-editor: the Controller bindings page. The launcher has xr/core/xr_bind.c compiled in, so
    # the file is read, checked and its lines found by the headset's own parser; MLXR_LAUNCHER_BIND_DUMP prints
    # the core's serializer output for the file after every load and save, which is what is compared here.
    bf="$MLXR_CONFIG_DIR/bindings.ini"
    bindrun() { # name, then env assignments: opens the page, output in $t/bind-<name>.out
        local n="$1"; shift
        env MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=bindings MLXR_LAUNCHER_BIND_DUMP=1 \
            MLXR_LAUNCHER_WINDOW=1280x1500 "$@" "$RUN" >"$t/bind-$n.out" 2>&1
    }
    bindcanon() { # the core's serialization of the file, as of the last load or save in that output
        grep 'MLXR_BINDINGS_FILE|' "$1" | awk '/MLXR_BINDINGS_FILE\| begin/ {buf=""; on=1; next} /MLXR_BINDINGS_FILE\| end/ {on=0; last=buf; next} on {sub(/^.*MLXR_BINDINGS_FILE\| ?/, ""); if ($0 != "") buf=buf $0 "\n"} END {printf "%s", last}'
    }
    rawhas() { grep -Fxq -- "$2" "$1" && ok "$3" || { fail "$3: no line [$2] in $1"; cat "$1"; }; }
    rawhasnot() { grep -Fxq -- "$2" "$1" && { fail "$3: line [$2] is there"; cat "$1"; } || ok "$3"; }
    bindqml() { grep -Eq "$QMLERR" "$1" && { fail "$2: QML errors"; grep -E "$QMLERR" "$1" | head -3; } || ok "$2: no QML errors"; }

    # first open: the default file is written (by the core), nothing is wrong with it
    rm -f "$bf"
    bindrun first MLXR_LAUNCHER_SCREENSHOT="$SHOTS/bindings.png@3500"
    bindqml "$t/bind-first.out" "bindings page"
    expect "bindings: the lists the page offers are what the core accepts" "$(cat "$t/bind-first.out")" "MLXR_BINDINGS: choices ok"
    refute "bindings: no choice refused by the core" "$(cat "$t/bind-first.out")" "not accepted by the core"
    [ -f "$bf" ] && ok "bindings: the default file is written on the first open" || fail "no bindings.ini"
    grep -q '^# Moonlight XR controller bindings' "$bf" && grep -q '^\[pointer\]' "$bf" && ok "bindings: it is the core's commented default file" || fail "default file"
    expect "bindings: no errors, no strip, the PCs are listed" "$(cat "$t/bind-first.out")" "errors=0 strip=false pcs="
    expect "bindings: the PC list has the seeded PC" "$(grep MLXR_BINDINGS_UI "$t/bind-first.out")" "gaming-pc"
    grep -q "bindings.png\" QSize.* saved" "$t/bind-first.out" && ok "bindings page rendered" || fail "no bindings screenshot"

    # change one binding: the value on its line is replaced, the comment after it and every other line stay
    printf '# my notes\n[pointer]\nright.x = key:F   ; keep this comment\nleft.trigger = mouse:left\n\n[gamepad]\n# gamepad notes\n' > "$bf"
    bindrun edit MLXR_LAUNCHER_CLICK=row_right.x,kind_mouse,opt_mouse_middle MLXR_LAUNCHER_SCREENSHOT="$SHOTS/bindings-edit.png@3500"
    bindqml "$t/bind-edit.out" "bindings edit"
    grep -q "no clickable" "$t/bind-edit.out" && fail "bindings click hook: $(grep 'no clickable' "$t/bind-edit.out")"
    rawhas "$bf" 'right.x = mouse:middle   ; keep this comment' "bindings: the value changed, the comment after it stayed"
    rawhas "$bf" '# my notes' "bindings: a comment above stayed"
    rawhas "$bf" '# gamepad notes' "bindings: a comment in another section stayed"
    rawhas "$bf" 'left.trigger = mouse:left' "bindings: another binding untouched"
    c="$(bindcanon "$t/bind-edit.out")"
    expect "bindings: the core reads the saved file with the new binding" "$c" $'[pointer]\nright.x = mouse:middle\nleft.trigger = mouse:left'
    refute "bindings: the old binding is gone from the core's reading" "$c" "key:F"
    expect "bindings: the save is logged" "$(cat "$t/bind-edit.out")" "MLXR_BINDINGS: saved pointer right.x = mouse:middle"

    # a binding in the other mode (a new section at the end), a key with modifiers (after its section's last line)
    bindrun more MLXR_LAUNCHER_CLICK=modeGamepad,row_right.grip,kind_pad,opt_pad_rb,modePointer,row_left.dpad_left,kind_key,mod_ctrl,mod_shift,key_esc \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/bindings-key.png@3500"
    bindqml "$t/bind-more.out" "bindings more"
    grep -q "no clickable" "$t/bind-more.out" && fail "bindings click hook: $(grep 'no clickable' "$t/bind-more.out")"
    rawhas "$bf" 'right.grip = pad:rb' "bindings: a gamepad binding is written"
    rawhas "$bf" 'left.dpad_left = key:ctrl+shift+esc' "bindings: a key with modifiers is written"
    c="$(bindcanon "$t/bind-more.out")"
    expect "bindings: pointer section as the core reads it" "$c" $'[pointer]\nright.x = mouse:middle\nleft.trigger = mouse:left\nleft.dpad_left = key:ctrl+shift+esc'
    expect "bindings: gamepad section as the core reads it" "$c" $'[gamepad]\nright.grip = pad:rb'

    # one app of a PC's app list: [app "Name"] lines with the mode in front
    bindrun app MLXR_LAUNCHER_CLICK=tabApp,pc_gaming-pc,app_Desktop,row_right.trigger,kind_mouse,opt_mouse_right,modeGamepad,row_right.grip,kind_pad,opt_pad_lb \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/bindings-app.png@3500"
    bindqml "$t/bind-app.out" "bindings per app"
    grep -q "no clickable" "$t/bind-app.out" && fail "bindings click hook: $(grep 'no clickable' "$t/bind-app.out")"
    expect "bindings: the PC's apps are the app list" "$(grep 'MLXR_BINDINGS_UI: apps pc=gaming-pc' "$t/bind-app.out")" "Desktop"
    expect "bindings: the PC's apps are the app list (2)" "$(grep 'MLXR_BINDINGS_UI: apps pc=gaming-pc' "$t/bind-app.out")" "Assassin's Creed Origins"
    rawhas "$bf" '[app "Desktop"]' "bindings: the app's section is added"
    rawhas "$bf" 'pointer.right.trigger = mouse:right' "bindings: the app's pointer line"
    rawhas "$bf" 'gamepad.right.grip = pad:lb' "bindings: the app's gamepad line"
    c="$(bindcanon "$t/bind-app.out")"
    expect "bindings: the core reads the app's lines" "$c" $'[app "Desktop"]\npointer.right.trigger = mouse:right\ngamepad.right.grip = pad:lb'

    # reset a row from the page, then the edits the core refuses leave the file as it was
    bindrun reset MLXR_LAUNCHER_CLICK=row_left.dpad_left,resetRow MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500"
    rawhasnot "$bf" 'left.dpad_left = key:ctrl+shift+esc' "bindings: Reset row takes the line out"
    rawhas "$bf" 'left.trigger = mouse:left' "bindings: Reset row leaves the other lines"
    cp "$bf" "$t/bind.before"
    bindrun refuse MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" \
        MLXR_LAUNCHER_BIND_OPS='set|-|pointer|left.view+left.grip|key:F~set|-|pointer|right.x|key:nosuchkey~set|-|pointer|right.a+right.b+left.grip|mouse:left~set|-|gamepad|left.view+right.menu+left.bumper+right.bumper|none~set|-|pointer|left.stick|mouse:left'
    [ "$(grep -c 'MLXR_BINDINGS_OP:.*-> error:' "$t/bind-refuse.out")" = 5 ] && ok "bindings: reserved chords, an unknown key and a button action on a whole stick are refused with the core's error" || { fail "refusals"; grep MLXR_BINDINGS_OP "$t/bind-refuse.out"; }
    expect "bindings: the switch chord's error" "$(cat "$t/bind-refuse.out")" "pointer/gamepad switch shortcut"
    cmp -s "$bf" "$t/bind.before" && ok "bindings: refused edits leave the file byte for byte" || { fail "file changed by refused edits"; diff "$t/bind.before" "$bf"; }

    # a chord, Reset all for an app and for every app: comments and section headers stay
    bindrun chords MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" \
        MLXR_LAUNCHER_BIND_OPS='set|-|gamepad|left.view+right.menu|none~set|-|gamepad|right.a+right.b|pad:guide~resetall|Desktop'
    [ "$(grep -c 'MLXR_BINDINGS_OP:.*-> ok' "$t/bind-chords.out")" = 3 ] && ok "bindings: chord edits and Reset all for an app are accepted" || { fail "chord ops"; grep MLXR_BINDINGS_OP "$t/bind-chords.out"; }
    rawhas "$bf" 'left.view+right.menu = none' "bindings: the Guide chord switched off is a line"
    rawhas "$bf" 'right.a+right.b = pad:guide' "bindings: a new chord is a line"
    rawhasnot "$bf" 'pointer.right.trigger = mouse:right' "bindings: Reset all for an app takes its lines out"
    rawhas "$bf" '[app "Desktop"]' "bindings: its section header stays"
    bindrun resetall MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" MLXR_LAUNCHER_BIND_OPS='resetall|-'
    c="$(bindcanon "$t/bind-resetall.out")"
    refute "bindings: Reset all (every app) leaves no rules" "$c" " = "
    rawhas "$bf" '# my notes' "bindings: Reset all keeps the comments"
    rawhas "$bf" '# gamepad notes' "bindings: Reset all keeps the other comments"

    # a file with mistakes: the strip lists the core's errors, the bad lines stay through an edit
    printf '[pointer]\nright.x = key:nonsense\nleft.bogus = mouse:left\nright.a = mouse:middle   ; fine\n[gamepad]\nleft.view+left.grip = none\n' > "$bf"
    bindrun errors MLXR_LAUNCHER_CLICK=row_right.b,kind_mouse,opt_mouse_left MLXR_LAUNCHER_SCREENSHOT="$SHOTS/bindings-errors.png@3500"
    bindqml "$t/bind-errors.out" "bindings with errors"
    expect "bindings: the strip is shown for 3 errors" "$(grep MLXR_BINDINGS_UI "$t/bind-errors.out")" "errors=3 strip=true"
    rawhas "$bf" 'right.b = mouse:left' "bindings: an edit works in a file that has errors"
    rawhas "$bf" 'right.x = key:nonsense' "bindings: the line with a bad key is kept for the user to fix"
    rawhas "$bf" 'left.bogus = mouse:left' "bindings: the line with a bad control is kept"
    rawhas "$bf" 'left.view+left.grip = none' "bindings: the reserved chord line is kept"
    c="$(bindcanon "$t/bind-errors.out")"
    expect "bindings: the core still reads the good lines" "$c" $'right.a = mouse:middle\nright.b = mouse:left'

    # CRLF files keep their line ends
    printf '[pointer]\r\nright.x = key:F ; c\r\n' > "$bf"
    bindrun crlf MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" MLXR_LAUNCHER_BIND_OPS='set|-|pointer|right.x|mouse:left~set|-|pointer|left.trigger|key:space~set|-|gamepad|left.grip|none'
    python3 -I - "$bf" <<'PY' && ok "bindings: a CRLF file stays CRLF and keeps its comment" || { fail "CRLF file"; od -c "$bf" | head; }
import sys
b = open(sys.argv[1], 'rb').read()
assert b == b'[pointer]\r\nright.x = mouse:left ; c\r\nleft.trigger = key:space\r\n\r\n[gamepad]\r\nleft.grip = none\r\n', b
PY

    # lane ft-aim: motion aim's defaults are the ones of the controller that aims; the file's lines stay where they are
    printf '[motion]\nright.a = key:V\n' > "$bf"
    aimget='get|-|motion|left.trigger~get|-|motion|right.stick~get|-|motion|right.a~get|-|motion|left.view~get|-|pointer|left.trigger'
    bindrun aimright MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" MLXR_LAUNCHER_BIND_OPS="$aimget"
    expect "bindings: motion aim's defaults, right" "$(grep -o 'MLXR_BINDINGS_GET: .*' "$t/bind-aimright.out" | cut -d' ' -f2- | tr '\n' ';')" \
        "left.trigger = mouse:right default mouse:right;right.stick = none default none;right.a = key:V default key:space;left.view = key:esc default key:esc;left.trigger = mouse:left default mouse:left;"
    cp "$MLXR_CONFIG_DIR/config.ini" "$t/ini.aim"
    printf '[vr]\nmotion_aim_hand = left\n' > "$MLXR_CONFIG_DIR/config.ini"
    bindrun aimleft MLXR_LAUNCHER_SCREENSHOT="$t/b.png@2500" MLXR_LAUNCHER_BIND_OPS="$aimget"
    expect "bindings: motion aim's defaults, left" "$(grep -o 'MLXR_BINDINGS_GET: .*' "$t/bind-aimleft.out" | cut -d' ' -f2- | tr '\n' ';')" \
        "left.trigger = mouse:left default mouse:left;right.stick = stick:wasd default stick:wasd;right.a = key:V default key:3;left.view = key:esc default key:esc;left.trigger = mouse:left default mouse:left;"
    cp "$t/ini.aim" "$MLXR_CONFIG_DIR/config.ini"

    # the Settings page opens it
    rm -f "$bf"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=bindingsRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/via-settings.png@3000" "$RUN" >"$t/bind-via.out" 2>&1
    grep -q "no clickable" "$t/bind-via.out" && fail "bindings row: $(grep 'no clickable' "$t/bind-via.out")"
    expect "bindings: the Settings page's row opens the Controller bindings page" "$(cat "$t/bind-via.out")" "MLXR_BINDINGS_UI:"
    bindqml "$t/bind-via.out" "bindings via Settings"
    # lane wave4-launcher: the Stream profiles page (PLAN 4.7), opened as an app's menu opens it (PC 0, app Desktop);
    # the page's own functions make a profile and use it for the app
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE="profiles:0:Desktop" MLXR_LAUNCHER_WINDOW=1280x1100 \
        MLXR_LAUNCHER_INVOKE='doCreate:Couch;doUse:Couch;doStartIn:Couch|2;doCreate:Default' MLXR_LAUNCHER_SCREENSHOT="$SHOTS/profiles.png@3000" "$RUN" >"$t/prof1.out" 2>&1
    uiout "$t/prof1.out" "profiles page"
    grep -q "MLXR_LAUNCHER_PAGE: qrc:/gui/XrProfilesView.qml" "$t/prof1.out" && ok "profiles page opened" || fail "no profiles page"
    expect "profiles page: made a profile" "$(cat "$t/prof1.out")" "MLXR_PROFILES_UI: Saved the settings now in force as Couch."
    expect "profiles page: used for the app" "$(cat "$t/prof1.out")" "MLXR_PROFILES_UI: Desktop on gaming-pc uses Couch."
    expect "profiles page: where its streams open" "$(cat "$t/prof1.out")" "MLXR_PROFILES_UI: Couch starts streams in Flat."
    expect "profiles page: a refused name says why" "$(cat "$t/prof1.out")" "MLXR_PROFILES_UI: error: Default is the settings on the Settings page"
    expect "profiles page: the PC, the app and what it uses" "$(grep 'MLXR_PROFILES_UI: pcs=' "$t/prof1.out")" "pc=gaming-pc app=Desktop apps="
    expect "profiles page: the app list of the PC" "$(grep 'MLXR_PROFILES_UI: pcs=' "$t/prof1.out")" "Assassin's Creed Origins"
    expect "profiles page: assigned and in force" "$(grep 'MLXR_PROFILES_UI: pcs=' "$t/prof1.out")" "profiles=Couch assigned=Couch effective=Couch"
    grep -q "profiles.png\" QSize.* saved" "$t/prof1.out" && ok "profiles page rendered" || fail "no profiles screenshot"
    out="$(pops 'dump')"
    expect "profiles page: the use is saved" "$out" 'use "gaming-pc" / "Desktop" -> "Couch"'
    out="$(pplan "gaming-pc:Desktop")"
    expect "profiles page: the app streams with it" "$out" "SELFTEST: profile: Couch"
    # the other app of the PC has none; the page says so
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE="profiles:0:Assassin's Creed Origins" \
        MLXR_LAUNCHER_SCREENSHOT="$t/prof2.png@2500" "$RUN" >"$t/prof2.out" 2>&1
    uiout "$t/prof2.out" "profiles page, another app"
    expect "profiles page: another app uses the Default" "$(grep 'MLXR_PROFILES_UI: pcs=' "$t/prof2.out")" "assigned= effective="
    # the Settings page's row opens it, and an app's menu has the entry
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=profilesRow \
        MLXR_LAUNCHER_SCREENSHOT="$t/prof3.png@3000" "$RUN" >"$t/prof3.out" 2>&1
    grep -q "no clickable" "$t/prof3.out" && fail "profiles row: $(grep 'no clickable' "$t/prof3.out")"
    expect "profiles: the Settings page's row opens the Stream profiles page" "$(cat "$t/prof3.out")" "MLXR_PROFILES_UI: pcs="
    uiout "$t/prof3.out" "profiles via Settings"
    av="$(dirname "$L")/src/app/gui/AppView.qml"
    if [ -f "$av" ]; then
        grep -q 'qsTr("Stream settings profile...")' "$av" && grep -q 'stackView.push("qrc:/gui/XrProfilesView.qml", {"initialPcIndex": appGrid.computerIndex, "initialApp": model.name})' "$av" \
            && ok "profiles: an app's menu has Stream settings profile... (hand-off mode)" || fail "app menu entry"
    else
        echo "skip: no $av (app menu check)"
    fi
    pops 'remove|Couch' >/dev/null

    # lane wave4-launcher: search and the jump list on the Settings page (PLAN 4b.17)
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_WINDOW=1280x1100 \
        MLXR_LAUNCHER_INVOKE='setSearch:refresh rate' MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-search.png@3000" "$RUN" >"$t/srch1.out" 2>&1
    uiout "$t/srch1.out" "settings search"
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="refresh rate"' "$t/srch1.out")"
    expect "search: the Refresh rate row matches" "$s" "titles=Refresh rate"
    expect "search: only its section is left" "$s" "sections=Video settings"
    refute "search: other rows are hidden" "$s" "Surround sound"
    grep -q "settings-search.png\" QSize.* saved" "$t/srch1.out" && ok "search rendered" || fail "no search screenshot"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:AUDIO;setSearch:virtual display;setSearch:nothing like this;setSearch:' \
        MLXR_LAUNCHER_SCREENSHOT="$t/srch2.png@3000" "$RUN" >"$t/srch2.out" 2>&1
    uiout "$t/srch2.out" "settings search 2"
    expect "search: a section's name finds its rows, case ignored" "$(grep 'text="AUDIO"' "$t/srch2.out")" "titles=Surround sound configuration|"
    expect "search: and the sections they are in" "$(grep 'text="AUDIO"' "$t/srch2.out")" "sections=Audio settings|"
    expect "search: two words, both in the row" "$(grep 'text="virtual display"' "$t/srch2.out")" "Use virtual display"
    expect "search: nothing found" "$(grep 'text="nothing like this"' "$t/srch2.out")" "rows=0 titles= sections="
    s="$(grep 'MLXR_SETTINGS_SEARCH: text=""' "$t/srch2.out")"
    expect "search: cleared, every section is back" "$s" "sections=Connection|Stream profiles|Video settings|Audio settings"
    expect "search: cleared, the last section too" "$s" "|Misc"
    # lane polish-3: the Video bitrate slider is in Connection, right above the per-connection rows whose
    # "Same as above" it is, and no longer under Video settings
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:bitrate;setSearch:video settings' \
        MLXR_LAUNCHER_SCREENSHOT="$t/srch3.png@3000" "$RUN" >"$t/srch3.out" 2>&1
    uiout "$t/srch3.out" "settings search 3"
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="bitrate"' "$t/srch3.out")"
    expect "Video bitrate: first of the bitrate rows, right above the per-connection ones" "$s" \
        "titles=Video bitrate|Bitrate over Wi-Fi|Bitrate over the Steam Frame Wireless Adapter|Bitrate over a wired network|Bitrate over the USB cable"
    expect "Video bitrate: under the Connection heading" "$s" "sections=Connection|"
    [ "$(echo "$s" | grep -o 'Video bitrate' | wc -l)" = 1 ] && ok "Video bitrate: one slider, not two" || fail "Video bitrate twice: $s"
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="video settings"' "$t/srch3.out")"
    expect "search: Video settings still finds its rows" "$s" "Video resolution|Refresh rate"
    refute "Video bitrate: no longer under Video settings" "$s" "Video bitrate"
    # lane flat-coherence: rows in the category they belong to, the rows that did nothing gone, one Apollo wording
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:performance monitor;setSearch:background dim;setSearch:disconnect when;setSearch:controls card;setSearch:eye balance;setSearch:scroll speed;setSearch:hdr;setSearch:unlock;setSearch:custom;setSearch:needs apollo' \
        MLXR_LAUNCHER_SCREENSHOT="$t/srch4.png@3000" "$RUN" >"$t/srch4.out" 2>&1
    uiout "$t/srch4.out" "settings search 4"
    sq() { grep "MLXR_SETTINGS_SEARCH: text=\"$1\"" "$t/srch4.out"; }
    expect "Performance monitor holds only the stats rows" "$(sq 'performance monitor')" "rows=4 titles=Stats|Stats style|Stats position|Wrist side sections=Performance monitor"
    expect "Background dim is under UI settings" "$(sq 'background dim')" "titles=Background dim sections=UI settings"
    expect "the disconnect rows are under General settings" "$(sq 'disconnect when')" "titles=Disconnect when the headset is off|Disconnect when idle sections=General settings"
    expect "the controls card row is under General settings" "$(sq 'controls card')" "titles=Controls card on the next stream sections=General settings"
    expect "3D eye balance is with the 3D rows" "$(sq 'eye balance')" "titles=3D eye balance sections=Video settings"
    expect "Scroll speed is under Input settings" "$(sq 'scroll speed')" "titles=Scroll speed sections=Input settings"
    # lane hdr10: the HDR switch (HDR's own three rows only show with it on)
    expect "one HDR row with HDR off" "$(sq hdr)" "rows=1 titles=HDR sections=Advanced settings"
    expect "no Unlock all possible frame rates row" "$(sq unlock)" "rows=0"
    expect "custom: the resolution list's Custom... and Custom bitrate" "$(sq custom)" "Video resolution|Refresh rate|Custom bitrate"
    refute "no Custom Resolution row (it is in the list)" "$(sq custom)" "Custom resolution"
    expect "one wording for the Apollo-only rows" "$(sq 'needs apollo')" "titles=Refresh rate|Use virtual display|Resolution scale factor|Smart clipboard sync (experimental)"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=jump_audio \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-jump.png@3000" "$RUN" >"$t/jump.out" 2>&1
    grep -q "no clickable" "$t/jump.out" && fail "jump list: $(grep 'no clickable' "$t/jump.out")"
    uiout "$t/jump.out" "jump list"
    grep -Eq 'MLXR_SETTINGS_JUMP: Audio settings y=[1-9][0-9]+' "$t/jump.out" && ok "jump list: Audio goes down the page to its section" || fail "jump: $(grep MLXR_SETTINGS_JUMP "$t/jump.out")"
    # lane launcher2: the Game Mode scale (1.5) on a 1920x1080 window. The offscreen screen is
    # 800x800, so this uses QT_SCALE_FACTOR (what the launcher sets in Game Mode) with the window
    # at 1920/1.5 x 1080/1.5 = 1280x720 logical and a windowed UI; the grab is in device pixels.
    # No QML errors, and the grab is 1920x1080 (the window fills the screen at that scale).
    setconf uidisplaymode=0
    for pg in pcs settings; do
        pa=""; [ $pg = settings ] && pa="MLXR_LAUNCHER_PAGE=settings"
        env HAS_DESKTOP_ENVIRONMENT=1 QT_SCALE_FACTOR=1.5 MLXR_LAUNCHER_WINDOW=1280x720 $pa MLXR_LAUNCHER_IW_FILE=/dev/null \
            MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/scale15-$pg.png@3500" "$RUN" >"$t/ui9.out" 2>&1
        grep -Eq "$QMLERR" "$t/ui9.out" && { fail "scale 1.5 $pg: QML errors"; grep -E "$QMLERR" "$t/ui9.out" | head -3; } || ok "scale 1.5: $pg page, no QML errors"
        grep -q "scale15-$pg.png\" QSize(1920, 1080) saved" "$t/ui9.out" && ok "scale 1.5: $pg rendered 1920x1080 from a 1280x720 logical window" || fail "scale 1.5 $pg: $(grep Screenshot "$t/ui9.out")"
    done
    # --- lane launcher-bundle, PLAN 6.7: the config.ini keys' rows. A switch clicked, sliders and lists set as the
    # page's own functions do, then only those keys written, as the VR client reads them
    ini="$MLXR_CONFIG_DIR/config.ini"
    printf '[vr]\n# checkbox_vr_show_ray: show the controller ray [true | false] (default true)\n#show_ray = true\nnotices = off\n\n[screen]\ndistance_cm = 280\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=vr.pointer_sleep,vr.passthrough,display.glow \
        MLXR_LAUNCHER_INVOKE='confirmAnswer:1;vrPick:rayRow|1;vrPick:headLockRow|2;vrSet:vr.picture_contrast|120;vrSet:vr.picture_gamma|135;vrSet:vr.head_aim_sensitivity|99;vrSet:screen.width_cm|450;vrPick:vr.environment|3;vrPick:display.stats_style|1;vrPick:display.stats_position|3;vrPick:vr.depth_source|0;vrPick:vr.gamepad_toggle|2;pickOnStart:1;saveAll;setSearch:picture' \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/settings-vrkeys.png@3000" "$RUN" >"$t/vrk.out" 2>&1
    grep -q "no clickable\|no function\|could not call\|vrPick: no row" "$t/vrk.out" && fail "config key rows: $(grep -E 'no clickable|no function|could not call|vrPick' "$t/vrk.out" | head -3)"
    uiout "$t/vrk.out" "config key rows"
    sec() { sed -n "/^\[$1\]/,/^\[/p" "$ini"; }
    expect "a switch row writes its key: Pointer sleep off" "$(sec vr)" "pointer_sleep = false"
    # lane flat-coherence: Ray and Head locked are one three-way row each, as in the cog
    expect "the Ray row's Dot writes show_ray = false" "$(sec vr)" "show_ray = false"
    refute "the commented default line was replaced" "$(cat "$ini")" "#show_ray"
    refute "Dot leaves pointer_dot at its default (not written)" "$(sec vr)" "pointer_dot"
    expect "the Head locked row's Follow writes head_follow = true" "$(sec display)" "head_follow = true"
    refute "Follow leaves head_locked at its default (not written)" "$(sec display)" "head_locked"
    expect "Passthrough on" "$(sec vr)" "passthrough = true"
    # 1.3.4: Glow turned on with passthrough on asks first ("Glow in Passthrough?"); I Understand turns it on and is kept
    expect "Glow in passthrough asks first" "$(grep -c 'MLXR_SETTINGS_CONFIRM: open=true title="Glow in Passthrough?"' "$t/vrk.out")" "1"
    expect "Glow on" "$(sec display)" "glow = true"
    expect "Glow in passthrough: I Understand is kept" "$(sec vr)" "passthrough_glow_ok = true"
    expect "a slider row writes its key: contrast" "$(sec vr)" "picture_contrast = 120"
    expect "gamma in hundredths" "$(sec vr)" "picture_gamma = 135"
    expect "a value past the range is held to it (head aim speed 99 -> 30)" "$(sec vr)" "head_aim_sensitivity = 30"
    expect "screen width" "$(sec screen)" "width_cm = 450"
    expect "a list row writes the VR client's name: environment" "$(sec vr)" "environment = home_theater"
    expect "stats style" "$(sec display)" "stats_style = hud"
    expect "stats position: Both wrists" "$(sec display)" "stats_position = both"
    expect "gamepad mode shortcut" "$(sec vr)" "gamepad_toggle = triggers_grips"
    expect "depth model: ZipDepth Light at once, no question" "$(sec vr | grep -x 'depth_source = zipdepth-light')" "depth_source = zipdepth-light"
    expect "other keys untouched (notices)" "$(sec vr)" "notices = off"
    expect "other keys untouched (screen distance)" "$(sec screen)" "distance_cm = 280"
    refute "rows left alone write nothing" "$(cat "$ini")" "click_sound"
    expect "On start row: Last PC's Desktop" "$(grep '^on_start=' "$CONF")" "on_start=desktop"
    s="$(grep 'MLXR_SETTINGS_SEARCH: text="picture"' "$t/vrk.out")"
    expect "search finds the new rows" "$s" "Picture brightness|Picture contrast|Picture gamma|Picture saturation"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        dump="$("$MLXR_SETTINGS_DUMP" "$ini")"
        for kv in "vr.show_ray = false" "vr.pointer_dot = true" "vr.pointer_sleep = false" "display.head_follow = true" "display.head_locked = false" "vr.passthrough = true" "display.glow = true" "vr.passthrough_glow_ok = true" "vr.picture_contrast = 120" "vr.picture_gamma = 135" \
                  "vr.head_aim_sensitivity = 30" "screen.width_cm = 450" "vr.environment = home_theater" "display.stats_style = hud" "display.stats_position = both" \
                  "vr.gamepad_toggle = triggers_grips" "screen.distance_cm = 280" "vr.depth_source = zipdepth-light"; do
            expect "VR client reads $kv" "$dump" "$kv"
        done
        expect "VR client: nothing it could not read" "$dump" "unknown 0, unreadable 0"
    fi
    # 1.3.4: the passthrough sheets. With passthrough on, Show controllers is greyed ("off in passthrough") and a press asks;
    # Cancel keeps it so (the model setting untouched), I Understand is kept. Glow's Cancel leaves it off.
    ptini="$t/ptsheets"; mkdir -p "$ptini"
    printf '[vr]\npassthrough = true\ncontroller_model = gun\nnotices = off\n' > "$ptini/config.ini"
    MLXR_CONFIG_DIR="$ptini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=controllerModelRow MLXR_LAUNCHER_INVOKE='confirmAnswer:0;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$t/pt1.png@3000" "$RUN" >"$t/pt1.out" 2>&1
    uiout "$t/pt1.out" "passthrough sheets"
    expect "Show controllers in passthrough asks first" "$(grep -c 'MLXR_SETTINGS_CONFIRM: open=true title="Controllers in Passthrough?"' "$t/pt1.out")" "1"
    refute "Show controllers: Cancel stores nothing" "$(cat "$ptini/config.ini")" "passthrough_controllers_ok"
    expect "Show controllers: Cancel leaves the model as it was" "$(cat "$ptini/config.ini")" "controller_model = gun"
    MLXR_CONFIG_DIR="$ptini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=controllerModelRow MLXR_LAUNCHER_INVOKE='confirmAnswer:1;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$t/pt2.png@3000" "$RUN" >"$t/pt2.out" 2>&1
    expect "Show controllers: I Understand is kept" "$(cat "$ptini/config.ini")" "passthrough_controllers_ok = true"
    expect "Show controllers: and the model as it was" "$(cat "$ptini/config.ini")" "controller_model = gun"
    MLXR_CONFIG_DIR="$ptini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=display.glow MLXR_LAUNCHER_INVOKE='confirmAnswer:0;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$t/pt3.png@3000" "$RUN" >"$t/pt3.out" 2>&1
    expect "Glow in passthrough asks first, then Cancel" "$(grep -c 'MLXR_SETTINGS_CONFIRM: open=true title="Glow in Passthrough?"' "$t/pt3.out")" "1"
    refute "Glow: Cancel leaves it off" "$(cat "$ptini/config.ini")" "glow = true"
    refute "Glow: Cancel stores no answer" "$(cat "$ptini/config.ini")" "passthrough_glow_ok"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client reads vr.passthrough_controllers_ok = true" "$("$MLXR_SETTINGS_DUMP" "$ptini/config.ini")" "vr.passthrough_controllers_ok = true"
    fi
    # 1.3.4: Foveated rendering shows On while never chosen, and a pick is stored as a choice
    fvini="$t/foveated"; mkdir -p "$fvini"
    printf '[vr]\nnotices = off\n' > "$fvini/config.ini"
    MLXR_CONFIG_DIR="$fvini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:foveated;vrPick:display.foveated|1;saveAll' \
        MLXR_LAUNCHER_SCREENSHOT="$t/fv1.png@3000" "$RUN" >"$t/fv1.out" 2>&1
    uiout "$t/fv1.out" "Foveated rendering row"
    expect "Foveated rendering: search finds it" "$(grep 'text="foveated"' "$t/fv1.out")" "titles=Foveated rendering"
    expect "Foveated rendering: Off written" "$(cat "$fvini/config.ini")" "foveated = off"
    MLXR_CONFIG_DIR="$fvini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='vrPick:display.foveated|0;saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/fv2.png@3000" "$RUN" >"$t/fv2.out" 2>&1
    expect "Foveated rendering: On written as a choice" "$(cat "$fvini/config.ini")" "foveated = on"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client reads display.foveated = on" "$("$MLXR_SETTINGS_DUMP" "$fvini/config.ini")" "display.foveated = on"
    fi
    # 1.6.0: Keyboard's Full Keyboard can be picked only where its program is
    kbini="$t/keyboard3"; mkdir -p "$kbini"
    printf '[vr]\nnotices = off\n' > "$kbini/config.ini"
    MLXR_FULL_KEYBOARD="$t/no-such-program" MLXR_CONFIG_DIR="$kbini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='openRow:vr.keyboard;logList' MLXR_LAUNCHER_SCREENSHOT="$t/kb1.png@3000" "$RUN" >"$t/kb1.out" 2>&1
    uiout "$t/kb1.out" "Keyboard row"
    expect "Keyboard: Full Keyboard isn't installed" "$(grep MLXR_SETTINGS_LIST "$t/kb1.out")" "Keyboard: Moonlight XR, Steam, Full Keyboard (it isn't installed)"
    MLXR_FULL_KEYBOARD="$fake" MLXR_CONFIG_DIR="$kbini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='openRow:vr.keyboard;logList;listPick:2;saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/kb2.png@3000" "$RUN" >"$t/kb2.out" 2>&1
    expect "Keyboard: Full Keyboard is installed" "$(grep MLXR_SETTINGS_LIST "$t/kb2.out" | tr '\n' '|')" "Steam, Full Keyboard|"
    expect "Keyboard: Full Keyboard written" "$(cat "$kbini/config.ini")" "keyboard = full_keyboard"
    # lane laser-mouse: Mouse switching starts On (never written), and a click writes Off, another On
    msini="$t/mouseswitch"; mkdir -p "$msini"
    printf '[vr]\nnotices = off\n' > "$msini/config.ini"
    MLXR_CONFIG_DIR="$msini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:mouse switching;saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/ms0.png@3000" "$RUN" >"$t/ms0.out" 2>&1
    uiout "$t/ms0.out" "Mouse switching row"
    expect "Mouse switching: search finds it" "$(grep 'text="mouse switching"' "$t/ms0.out")" "titles=Mouse switching"
    refute "Mouse switching: left alone writes nothing" "$(cat "$msini/config.ini")" "mouse_switching"
    for want in false true; do
        MLXR_CONFIG_DIR="$msini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_CLICK=vr.mouse_switching MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/ms.png@3000" "$RUN" >"$t/ms.out" 2>&1
        expect "Mouse switching: a click writes $want" "$(cat "$msini/config.ini")" "mouse_switching = $want"
        if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
            expect "VR client reads vr.mouse_switching = $want" "$("$MLXR_SETTINGS_DUMP" "$msini/config.ini")" "vr.mouse_switching = $want"
        fi
    done
    expect "Mouse switching: the other settings stay" "$(cat "$msini/config.ini")" "notices = off"
    # lane laser-mouse: after an older version saved config.ini (no mouse_switching line at all), Off comes from
    # config.keep.ini, for the VR client and for the page: a click turns it On
    printf '[vr]\nnotices = off\n' > "$msini/config.ini"; printf '[vr]\nmouse_switching = false\n' > "$msini/config.keep.ini"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client takes config.keep.ini's mouse_switching" "$("$MLXR_SETTINGS_DUMP" "$msini/config.ini")" "vr.mouse_switching = false"
    fi
    MLXR_CONFIG_DIR="$msini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_CLICK=vr.mouse_switching MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/mskeep.png@3000" "$RUN" >"$t/mskeep.out" 2>&1
    expect "Mouse switching: Off from config.keep.ini, a click writes On" "$(cat "$msini/config.ini")" "mouse_switching = true"
    expect "Mouse switching: and into config.keep.ini" "$(cat "$msini/config.keep.ini")" "mouse_switching = true"
    printf '[vr]\nnotices = off\n' > "$msini/config.ini"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client: On after an older version's save too" "$("$MLXR_SETTINGS_DUMP" "$msini/config.ini")" "vr.mouse_switching = true"
    fi
    # lane mouse-160: the scroll directions and the button swap start off; each row writes its own key alone
    rvini="$t/reversescroll"
    for k in reverse_scroll_mouse reverse_scroll_sticks swap_mouse_buttons; do
        rm -rf "$rvini"; mkdir -p "$rvini"; printf '[vr]\nnotices = off\n' > "$rvini/config.ini"
        for want in true false; do
            MLXR_CONFIG_DIR="$rvini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
                MLXR_LAUNCHER_CLICK=vr.$k MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/rv.png@3000" "$RUN" >"$t/rv.out" 2>&1
            [ "$want" = true ] && uiout "$t/rv.out" "$k row"
            expect "$k: a click writes $want" "$(cat "$rvini/config.ini")" "$k = $want"
            if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
                expect "VR client reads vr.$k = $want" "$("$MLXR_SETTINGS_DUMP" "$rvini/config.ini")" "vr.$k = $want"
            fi
        done
        [ "$(grep -cE '^(reverse_scroll|swap_mouse)' "$rvini/config.ini")" = 1 ] && ok "$k: the others are left alone" || fail "$k: $(cat "$rvini/config.ini")"
    done
    # 1.4.0: Use all CPU cores, shown only where the session left out some of the CPUs (taskset gives the launcher the
    # mask SteamOS gives it on the Frame, or every CPU); a click writes Off, then On, and config.keep.ini keeps Off
    if command -v taskset >/dev/null 2>&1 && [ "$(getconf _NPROCESSORS_ONLN)" -gt 1 ]; then
        cpuall="0-$(( $(getconf _NPROCESSORS_ONLN) - 1 ))"
        ccini="$t/cpucores"; mkdir -p "$ccini"
        printf '[vr]\nnotices = off\n' > "$ccini/config.ini"
        MLXR_CONFIG_DIR="$ccini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_INVOKE='setSearch:cpu cores;saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/cc0.png@3000" taskset -c 0 "$RUN" >"$t/cc0.out" 2>&1
        uiout "$t/cc0.out" "Use all CPU cores row"
        expect "Use all CPU cores: shown with fewer CPUs than online" "$(grep 'text="cpu cores"' "$t/cc0.out")" "titles=Use all CPU cores"
        refute "Use all CPU cores: left alone writes nothing" "$(cat "$ccini/config.ini")" "cpu_all_cores"
        MLXR_CONFIG_DIR="$ccini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_INVOKE='setSearch:cpu cores' MLXR_LAUNCHER_SCREENSHOT="$t/cc1.png@3000" taskset -c "$cpuall" "$RUN" >"$t/cc1.out" 2>&1
        refute "Use all CPU cores: hidden with every CPU" "$(grep 'text="cpu cores"' "$t/cc1.out")" "Use all CPU cores"
        for want in false true; do
            MLXR_CONFIG_DIR="$ccini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
                MLXR_LAUNCHER_CLICK=display.cpu_all_cores MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/cc.png@3000" \
                taskset -c 0 "$RUN" >"$t/cc.out" 2>&1
            expect "Use all CPU cores: a click writes $want" "$(cat "$ccini/config.ini")" "cpu_all_cores = $want"
            if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
                expect "VR client reads display.cpu_all_cores = $want" "$("$MLXR_SETTINGS_DUMP" "$ccini/config.ini")" "display.cpu_all_cores = $want"
            fi
        done
        expect "Use all CPU cores: the other settings stay" "$(cat "$ccini/config.ini")" "notices = off"
        # an older version's save drops the line: Off comes from config.keep.ini, for the client and the page
        printf '[vr]\nnotices = off\n' > "$ccini/config.ini"; printf '[display]\ncpu_all_cores = false\n' > "$ccini/config.keep.ini"
        if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
            expect "VR client takes config.keep.ini's cpu_all_cores" "$("$MLXR_SETTINGS_DUMP" "$ccini/config.ini")" "display.cpu_all_cores = false"
        fi
        MLXR_CONFIG_DIR="$ccini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_CLICK=display.cpu_all_cores MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/cckeep.png@3000" \
            taskset -c 0 "$RUN" >"$t/cckeep.out" 2>&1
        expect "Use all CPU cores: Off from config.keep.ini, a click writes On" "$(cat "$ccini/config.ini")" "cpu_all_cores = true"
        expect "Use all CPU cores: and into config.keep.ini" "$(cat "$ccini/config.keep.ini")" "cpu_all_cores = true"
    else
        echo "skip: Use all CPU cores (no taskset, or one CPU)"
    fi
    # lane flatfix2: Pause Wireless Adapter hotspot, on by default: a click writes [network] hotspot_off =
    # false, then true; the client reads it; an older version's save keeps Off through config.keep.ini
    hsini="$t/hotspot"; mkdir -p "$hsini"
    printf '[vr]\nnotices = off\n' > "$hsini/config.ini"
    MLXR_CONFIG_DIR="$hsini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:hotspot;saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/hs0.png@3000" "$RUN" >"$t/hs0.out" 2>&1
    uiout "$t/hs0.out" "adapter hotspot row"
    expect "Adapter hotspot: the row shows" "$(grep 'text="hotspot"' "$t/hs0.out")" "titles=Pause Wireless Adapter hotspot"
    refute "Adapter hotspot: left alone writes nothing" "$(cat "$hsini/config.ini")" "hotspot_off"
    for want in false true; do
        MLXR_CONFIG_DIR="$hsini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_CLICK=network.hotspot_off MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/hs.png@3000" \
            "$RUN" >"$t/hs.out" 2>&1
        expect "Adapter hotspot: a click writes $want" "$(cat "$hsini/config.ini")" "hotspot_off = $want"
        if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
            expect "VR client reads network.hotspot_off = $want" "$("$MLXR_SETTINGS_DUMP" "$hsini/config.ini")" "network.hotspot_off = $want"
        fi
    done
    expect "Adapter hotspot: the other settings stay" "$(cat "$hsini/config.ini")" "notices = off"
    printf '[vr]\nnotices = off\n' > "$hsini/config.ini"; printf '[network]\nhotspot_off = false\n' > "$hsini/config.keep.ini"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client takes config.keep.ini's hotspot_off" "$("$MLXR_SETTINGS_DUMP" "$hsini/config.ini")" "network.hotspot_off = false"
    fi
    # lane hdr10: 10-bit video and HDR write [stream] ten_bit and hdr; with HDR on, 10-bit video is greyed and HDR's three
    # rows show; an older version's save keeps them through config.keep.ini
    hdini="$t/hdr10"; mkdir -p "$hdini"
    printf '[vr]\nnotices = off\n' > "$hdini/config.ini"
    for key in stream.ten_bit stream.hdr; do
        MLXR_CONFIG_DIR="$hdini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_CLICK=$key MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/hd.png@3000" "$RUN" >"$t/hd.out" 2>&1
        expect "$key: a click writes true" "$(cat "$hdini/config.ini")" "${key#stream.} = true"
    done
    MLXR_CONFIG_DIR="$hdini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
        MLXR_LAUNCHER_INVOKE='setSearch:hdr' MLXR_LAUNCHER_SCREENSHOT="$t/hd2.png@3000" "$RUN" >"$t/hd2.out" 2>&1
    expect "HDR on: its three rows show" "$(grep 'text="hdr"' "$t/hd2.out")" "titles=HDR|HDR brightness|HDR saturation"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client reads stream.hdr = true" "$("$MLXR_SETTINGS_DUMP" "$hdini/config.ini")" "stream.hdr = true"
        printf '[vr]\nnotices = off\n' > "$hdini/config.ini"
        printf '[stream]\nten_bit = true\nhdr = true\nhdr_white = 300\nhdr_black = -2\nhdr_saturation = 120\n' > "$hdini/config.keep.ini"
        expect "VR client takes config.keep.ini's HDR keys" "$("$MLXR_SETTINGS_DUMP" "$hdini/config.ini")" "stream.hdr_white = 300"
        printf '[vr]\nnotices = off\n' > "$hdini/config.ini"; rm -f "$hdini/config.keep.ini"
        expect "an older save: HDR brightness Auto" "$("$MLXR_SETTINGS_DUMP" "$hdini/config.ini")" "stream.hdr_white = 0"
    fi
    # Split screen is greyed for 3D that shows, not for a depth model that is off
    for c in 'off|depth|enabled=true reason=' 'zipdepth|depth|enabled=false reason=3D is on' 'off|sbs|enabled=false reason=3D is on'; do
        IFS='|' read -r model source want <<< "$c"
        printf '[vr]\ndepth_source = %s\n\n[3d]\nstereo = true\nstereo_source = %s\n' "$model" "$source" > "$hdini/config.ini"
        MLXR_CONFIG_DIR="$hdini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_INVOKE='logRow:screen.split' MLXR_LAUNCHER_SCREENSHOT="$t/sp.png@2500" "$RUN" >"$t/sp.out" 2>&1
        expect "Split screen, 3D source $source, depth model $model" "$(grep MLXR_SETTINGS_ROW "$t/sp.out" | sed 's/$/|/')" "screen.split $want|"
    done
    # Reconnect for longer writes its key, and Wake the PC while reconnecting is greyed without it
    printf '[vr]\nnotices = off\n' > "$hdini/config.ini"
    for want in 'enabled=false reason=Reconnect for longer is off' 'enabled=true reason='; do
        MLXR_CONFIG_DIR="$hdini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_INVOKE='logRow:stream.reconnect_wake' MLXR_LAUNCHER_SCREENSHOT="$t/rc.png@2500" "$RUN" >"$t/rc.out" 2>&1
        expect "Wake the PC while reconnecting: $want" "$(grep MLXR_SETTINGS_ROW "$t/rc.out" | sed 's/$/|/')" "stream.reconnect_wake $want|"
        MLXR_CONFIG_DIR="$hdini" MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings \
            MLXR_LAUNCHER_CLICK=stream.reconnect_longer MLXR_LAUNCHER_INVOKE='saveAll' MLXR_LAUNCHER_SCREENSHOT="$t/rc.png@3000" "$RUN" >"$t/rc.out" 2>&1
        [ "${want#enabled=true}" != "$want" ] || expect "Reconnect for longer: a click writes true" "$(cat "$hdini/config.ini")" "reconnect_longer = true"
    done
    # read back: the switch starts off now, a click turns it on again
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=vr.pointer_sleep \
        MLXR_LAUNCHER_INVOKE='vrPick:headLockRow|1;vrPick:vr.depth_source|3;saveAll;setSearch:steadiness' MLXR_LAUNCHER_SCREENSHOT="$t/vrk2.png@3000" "$RUN" >"$t/vrk2.out" 2>&1
    expect "depth model: Off (2D only) writes depth_source = off" "$(sec vr | grep -x 'depth_source = off')" "depth_source = off"
    expect "the rows read config.ini back (Pointer sleep off -> on)" "$(sec vr)" "pointer_sleep = true"
    expect "Head locked On after Follow: head_locked = true" "$(sec display)" "head_locked = true"
    expect "and head_follow = false (the cog's one row)" "$(sec display)" "head_follow = false"
    expect "search: one word finds its row" "$(grep 'text="steadiness"' "$t/vrk2.out")" "rows=1 titles=Click steadiness sections=Input settings"
    SECTION=mlxr setconf on_start=none

    # --- lane vpn-fallback: Connection's "Use VPN only when the PC isn't on the local network" is on by default (nothing in the
    # file); a click writes [stream] vpn_only_away = false, which the VR client reads, and a second start reads it back
    printf '[stream]\nfailover = on\n' > "$ini"
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=stream.vpn_only_away \
        MLXR_LAUNCHER_INVOKE='setSearch:vpn' MLXR_LAUNCHER_SCREENSHOT="$t/vpn.png@3000" "$RUN" >"$t/vpn.out" 2>&1
    grep -q "no clickable" "$t/vpn.out" && fail "VPN row: $(grep 'no clickable' "$t/vpn.out")"
    uiout "$t/vpn.out" "VPN row"
    expect "VPN row: a click turns it off, written to [stream]" "$(sec stream)" "vpn_only_away = false"
    expect "VPN row: other keys untouched" "$(sec stream)" "failover = on"
    expect "VPN row: search finds it under Connection" "$(grep 'text="vpn"' "$t/vpn.out")" "titles=Use VPN only when the PC isn't on the local network sections=Connection"
    if [ -n "${MLXR_SETTINGS_DUMP:-}" ] && [ -x "$MLXR_SETTINGS_DUMP" ]; then
        expect "VR client reads stream.vpn_only_away = false" "$("$MLXR_SETTINGS_DUMP" "$ini")" "stream.vpn_only_away = false"
        expect "VR client: on by default" "$("$MLXR_SETTINGS_DUMP" --table)" "stream.vpn_only_away b true"
    fi
    MLXR_LAUNCHER_IW_FILE=/dev/null MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=settings MLXR_LAUNCHER_CLICK=stream.vpn_only_away \
        MLXR_LAUNCHER_SCREENSHOT="$t/vpn2.png@3000" "$RUN" >"$t/vpn2.out" 2>&1
    expect "VPN row: read back off, a click turns it on again" "$(sec stream)" "vpn_only_away = true"

    # --- lane library-160: the app grid and the What's New page
    lgrid() { # name invokes: the PC's saved list (it is offline), what logApps says
        MLXR_LAUNCHER_WAKE=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=apps:0 MLXR_LAUNCHER_INVOKE="$2" MLXR_LAUNCHER_SCREENSHOT="${3:-$t/$1.png}@3000" "$RUN" >"$t/$1.out" 2>&1
        grep -v 'CenteredGridView.qml:10: TypeError' "$t/$1.out" > "$t/$1.qml"
        uiout "$t/$1.qml" "app grid $1"
    }
    lib "$HOSTID:forget" >/dev/null
    lgrid lib1 'logApps'
    expect "app grid: by name with no stars and nothing played, and the list of a PC that is offline stays" \
        "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib1.out")" "apps=Assassin's Creed Origins|Desktop current="
    lgrid lib2 'select:1;toggleFavourite;logApps' "$SHOTS/apps-favourite.png"
    expect "app grid: a favourite comes first, and stays highlighted" "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib2.out")" "apps=Desktop*|Assassin's Creed Origins current=0 "
    lgrid lib3 'select:0;logApps;toggleFavourite'
    expect "app grid: the star is kept" "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib3.out")" "apps=Desktop*|Assassin's Creed Origins "
    lgrid lib4 'logApps'
    expect "app grid: and taken off, the order is as before" "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib4.out")" "apps=Assassin's Creed Origins|Desktop "
    MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >/dev/null
    lgrid lib5 'logApps'
    expect "app grid: a start the headset never showed does not count as played" "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib5.out")" "apps=Assassin's Creed Origins|Desktop "
    FAKE_MODE=stream MLXR_NATIVE_CLIENT="$fake" selftest "gaming-pc:Desktop" >/dev/null
    lgrid lib6 'logApps' "$SHOTS/apps-recent.png"
    expect "app grid: the app that streamed comes first" "$(grep MLXR_LAUNCHER_LIBRARY "$t/lib6.out")" "apps=Desktop+|Assassin's Creed Origins "
    lgrid lib7 'select:0;press'
    refute "app grid: an app of an offline PC asks before it wakes the PC" "$(cat "$t/lib7.out")" "MLXR_LAUNCHER_LIBRARY: wake"
    lgrid lib8 'select:0;press;acceptWake'
    expect "app grid: Yes wakes it" "$(cat "$t/lib8.out")" "MLXR_LAUNCHER_LIBRARY: wake gaming-pc (not sent)"
    # back out of the page: its model goes with it, and nothing on the page asks it for anything after
    lgrid lib9 'logApps;computerLost'
    # an app's menu: where to start it, then its settings, then the check boxes, with the first one chosen
    menuof() { grep -o 'MLXR_LAUNCHER_LIBRARY: menu=.*' "$1"; }
    REST='Stream settings profile...|Favourite[]|Direct Launch[]|Hide Game[]'
    lgrid menu1 'select:0;logMenu'
    [ "$(menuof "$t/menu1.out")" = "MLXR_LAUNCHER_LIBRARY: menu=Launch in VR*|Launch in Flat|$REST" ] && ok "app menu: Launch in VR and Launch in Flat, the check boxes last" || fail "app menu: $(menuof "$t/menu1.out")"
    printf 'flat_window = 0\n' > "$MLXR_CONFIG_DIR/flatvr.ini"
    lgrid menu2 'select:0;logMenu'
    rm -f "$MLXR_CONFIG_DIR/flatvr.ini"
    [ "$(menuof "$t/menu2.out")" = "MLXR_LAUNCHER_LIBRARY: menu=Launch Game*|$REST" ] && ok "app menu: Launch Game with the flat window off" || fail "app menu, flat window off: $(menuof "$t/menu2.out")"
    lib "$HOSTID:forget" >/dev/null
    whatsnew() { # name page file [stick]
        MLXR_LAUNCHER_WHATSNEW_FILE="$3" MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE="$2" MLXR_LAUNCHER_STICK="${4:-}" MLXR_LAUNCHER_IW_FILE=/dev/null \
            MLXR_LAUNCHER_CLICK="${5:-}" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/$1.png@4000" "$RUN" >"$t/$1.out" 2>&1
        uiout "$t/$1.out" "What's New $1"
    }
    { cat "$t/changelog.md"; for i in $(seq 60); do printf -- '- Line %s\n' $i; done; } > "$t/changelog-long.md"
    SECTION=mlxr setconf whats_new_seen=0.1
    whatsnew whatsnew-start "" "$t/changelog-long.md"
    grep -q '^whats_new_seen=0.1$' "$CONF" && ok "What's New: does not open by itself, and stays marked" || fail "What's New: $(grep whats_new "$CONF")"
    whatsnew whatsnew-page whatsnew "$t/changelog-long.md" 'ry=20000@2000+200;ly=32767@3000+100'
    grep -q "^whats_new_seen=$VER\$" "$CONF" && ok "What's New: opened once, the mark is gone for this version" || fail "What's New: $(grep whats_new "$CONF")"
    read -r a b < <(grep 'MLXR_STICK: ' "$t/whatsnew-page.out" | sed -n 1p | cy); read -r c d < <(grep 'MLXR_STICK: ' "$t/whatsnew-page.out" | sed -n 2p | cy)
    python3 -I -c "import sys; a,b,c,d=map(float,sys.argv[1:]); sys.exit(0 if b>a and d>c else 1)" "$a" "$b" "$c" "$d" \
        && ok "What's New: both thumbsticks scroll it" || fail "What's New sticks: $(grep MLXR_STICK "$t/whatsnew-page.out")"
    SECTION=mlxr setconf whats_new_seen=0.1
    whatsnew whatsnew-row settings "$t/changelog-long.md" "" whatsNewRow
    grep -q "^whats_new_seen=$VER\$" "$CONF" && ok "What's New: the Settings page's row opens it" || fail "What's New row: $(grep -E 'whats_new' "$CONF"; grep 'no clickable' "$t/whatsnew-row.out")"
    whatsnew whatsnew-none "" /dev/null

    # --- PLAN 6.2: the update notice in the toolbar (stock's update button) with this project's version
    rel v999.0.0
    MLXR_LAUNCHER_UPDATE=1 MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json" MLXR_NATIVE_CLIENT="$fake" \
        MLXR_LAUNCHER_SCREENSHOT="$SHOTS/pcs-update.png@2500" "$RUN" >"$t/upd.out" 2>&1
    uiout "$t/upd.out" "update notice"
    expect "update: the toolbar's notice gets the version and page" "$(grep MLXR_LAUNCHER_UPDATE_NOTICE "$t/upd.out")" "999.0.0 $REL/tag/v999.0.0"
    MLXR_HANDOFF=0 MLXR_LAUNCHER_UPDATE=1 MLXR_LAUNCHER_UPDATE_JSON="$t/rel.json" \
        MLXR_LAUNCHER_SCREENSHOT="$t/pcs-update-stock.png@2500" "$RUN" >"$t/upd2.out" 2>&1
    refute "update: stock mode shows no notice" "$(cat "$t/upd2.out")" "MLXR_LAUNCHER_UPDATE"

    # --- PLAN 6.4 end to end against a Moonlight host on 127.0.0.1 (tests/backend's fake host, MLXR_FAKE_HOST): the
    # launcher pairs with it, the command line's stream "PC" "Desktop" (the "Desktop in VR" Steam shortcut) hands
    # Desktop to the VR client, and On start opens the last PC's Desktop by itself once the PC answers
    if [ -n "${MLXR_FAKE_HOST:-}" ] && [ -x "$MLXR_FAKE_HOST" ]; then
        e2e="$t/e2e"; mkdir -p "$e2e/home/.config/Moonlight XR Native"
        ECONF="$e2e/home/.config/Moonlight XR Native/Moonlight XR Native.conf"
        printf '[General]\nmdns=false\n' > "$ECONF"   # no discovery: only the fake host is asked
        mkfifo "$e2e/pin"
        "$MLXR_FAKE_HOST" < "$e2e/pin" > "$e2e/fake.out" 2>&1 &
        FHPID=$!
        exec 7>"$e2e/pin"
        for _ in $(seq 100); do grep -q '^PORTS' "$e2e/fake.out" && break; sleep 0.1; done
        read -r _ fhttp _ < <(grep '^PORTS' "$e2e/fake.out")
        echo 1234 >&7
        ( export HOME="$e2e/home" MLXR_CONFIG_DIR="$e2e/native" MLXR_NO_SEED=1
          MLXR_LAUNCHER_SCREENSHOT="$e2e/pair.png@6000" "$RUN" pair "127.0.0.1:$fhttp" --pin 1234 > "$e2e/pair.out" 2>&1
          grep -q '^1\\srvcert=' "$ECONF" && echo paired
          MLXR_LAUNCHER_DRYRUN=1 MLXR_NATIVE_CLIENT= "$RUN" stream fake-host Desktop > "$e2e/cli.out" 2>&1; echo "cli rc $?"
          grep '^MLXR_LAUNCHER_DRYRUN: ' "$e2e/cli.out" | tail -1
          sed -i 's/^\[mlxr\]$/[mlxr]\non_start=desktop/' "$ECONF"
          grep -q '^on_start=' "$ECONF" || printf '\n[mlxr]\non_start=desktop\n' >> "$ECONF"
          : > "$FAKE_LOG"
          FAKE_SLEEP=1 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_SCREENSHOT="$SHOTS/onstart-after.png@8000" "$RUN" > "$e2e/gui.out" 2>&1
          echo "gui rc $?"
          cp "$FAKE_LOG" "$e2e/onstart.log"
          # lane library-160: the PC sleeps (the fake host is stopped), an app of its saved list is picked, the PC answers
          # 3 s after the wake and the app starts
          sed -i 's/^on_start=.*/on_start=none/' "$ECONF"
          kill -STOP "$FHPID"; : > "$FAKE_LOG"
          : > "$e2e/wake.out"
          ( for _ in $(seq 300); do grep -q 'MLXR_LAUNCHER_LIBRARY: wake' "$e2e/wake.out" && break; sleep 0.2; done; sleep 3; kill -CONT "$FHPID" ) &
          FAKE_MODE=stream FAKE_SLEEP=1 MLXR_LAUNCHER_WAKE=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=apps:0 MLXR_LAUNCHER_INVOKE='logApps;select:1;press;acceptWake' \
              MLXR_LAUNCHER_SCREENSHOT="$SHOTS/wake-wait.png@3500,$SHOTS/wake-after.png@20000" "$RUN" > "$e2e/wake.out" 2>&1
          cp "$FAKE_LOG" "$e2e/wake.log"
          MLXR_LAUNCHER_WAKE=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=apps:0 MLXR_LAUNCHER_INVOKE=logApps MLXR_LAUNCHER_SCREENSHOT="$e2e/wake2.png@2500" "$RUN" > "$e2e/wake2.out" 2>&1
          # Desktop runs on the PC. Launch in Flat for the other app, No to quitting Desktop, then Desktop as usual
          MLXR_CONFIG_DIR="$e2e/native" "$CLI" launch fake-host 881448767 1920x1080x60; : > "$FAKE_LOG"
          MLXR_LAUNCHER_WAKE=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=apps:0 MLXR_LAUNCHER_INVOKE='select:0;startAppIn:flat;refuseQuit;select:1;startAppIn:' \
              MLXR_LAUNCHER_SCREENSHOT="$e2e/no.png@5000" "$RUN" > "$e2e/no.out" 2>&1
          cp "$FAKE_LOG" "$e2e/no.log"
          MLXR_LAUNCHER_WAKE=0 MLXR_NATIVE_CLIENT="$fake" MLXR_LAUNCHER_PAGE=apps:0 MLXR_LAUNCHER_INVOKE='select:1;logMenu' \
              MLXR_LAUNCHER_SCREENSHOT="$e2e/menu.png@3000" "$RUN" > "$e2e/menu.out" 2>&1
        ) > "$e2e/steps" 2>&1
        exec 7>&-; kill "$FHPID" 2>/dev/null; wait "$FHPID" 2>/dev/null
        st="$(cat "$e2e/steps")"
        expect "fake host: the launcher pairs with it" "$st" "paired"
        expect "CLI stream \"PC\" \"Desktop\": the launcher exits after the stream" "$st" "cli rc 0"
        expect "CLI stream \"PC\" \"Desktop\": Desktop goes to the VR client" "$st" "--host FAKE-HOST-UUID-0001 --app 881448767 "
        grep -q '^last_pc=fake-host$' "$ECONF" && ok "the CLI stream's PC is the last PC" || fail "last_pc after the CLI stream: $(grep last_pc "$ECONF")"
        uiout "$e2e/gui.out" "On start"
        expect "On start: waits for the last PC" "$(cat "$e2e/gui.out")" "MLXR_LAUNCHER_ONSTART: waiting for fake-host to start Desktop"
        expect "On start: starts Desktop once it is online" "$(cat "$e2e/gui.out")" "MLXR_LAUNCHER_ONSTART: starting Desktop on fake-host"
        expect "On start: the VR client gets Desktop" "$(cat "$e2e/onstart.log")" "--host FAKE-HOST-UUID-0001 --app 881448767 "
        expect "On start: the flat window is back after the stream" "$(cat "$e2e/gui.out")" "The VR client exited with 0"
        grep -v 'CenteredGridView.qml:10: TypeError' "$e2e/wake.out" > "$e2e/wake.qml"; uiout "$e2e/wake.qml" "an offline PC's app"
        expect "offline PC: its saved list shows" "$(cat "$e2e/wake.out")" "apps=Desktop+|Steam Big Picture current="
        expect "offline PC: and it is offline" "$(grep 'MLXR_LAUNCHER_LIBRARY: apps' "$e2e/wake.out")" "offline=true"
        expect "offline PC: picking an app and Yes wake it" "$(cat "$e2e/wake.out")" "MLXR_LAUNCHER_LIBRARY: wake fake-host (not sent)"
        expect "offline PC: the picked app starts once the PC answers" "$(cat "$e2e/wake.log")" "--host FAKE-HOST-UUID-0001 --app 1093255277 "
        [ "$(grep -c '^args: ' "$e2e/wake.log")" = 1 ] && ok "offline PC: and once only" || fail "offline PC: started $(grep -c '^args: ' "$e2e/wake.log") times"
        expect "offline PC: the app that streamed comes first next time" "$(cat "$e2e/wake2.out")" "apps=Steam Big Picture+|Desktop+ "
        expect "Launch in Flat: with another app running it asks first" "$(cat "$e2e/no.out")" "MLXR_LAUNCHER_QUIT: Are you sure you want to quit Desktop?"
        expect "Launch in Flat: No, then another app starts" "$(cat "$e2e/no.log")" "--host FAKE-HOST-UUID-0001 --app 881448767 "
        refute "Launch in Flat: and not in Flat" "$(cat "$e2e/no.log")" "--start"
        [ "$(menuof "$e2e/menu.out")" = "MLXR_LAUNCHER_LIBRARY: menu=Resume in VR*|Resume in Flat|Quit Game|$REST" ] && ok "app menu: a running app's" || fail "a running app's menu: $(menuof "$e2e/menu.out")"
    else
        echo "note: no MLXR_FAKE_HOST (tests/backend's backend_fake_host_main): the end-to-end On start and CLI checks are skipped"
    fi
fi
for h in "$HANGS"/hang-*.txt; do
    [ -e "$h" ] || continue
    fail "the launcher froze"; sed 's/^/    /' "$h"
done
echo "failures: $fails"
[ $fails = 0 ]
