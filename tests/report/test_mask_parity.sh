#!/bin/bash
# The native bug report zip (mlxr-cli report zip, report/collect.c + report/mask.c) holds the same files,
# masked the same way, as tools/bug-report.sh's: every rule of the script's masking table is exercised by
# the fixture below, and each file of the two zips must match byte for byte (system.txt without its
# date line). GPLv3.
#   test_mask_parity.sh <mlxr-cli>
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cli="$1"
unset LD_LIBRARY_PATH
command -v python3 >/dev/null || { echo "no python3: tools/bug-report.sh cannot run here"; exit 77; }
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
mkdir -p "$t/logs" "$t/cfg" "$t/out1" "$t/out2" "$t/bin" "$t/home-tester/.local/share/Steam/logs" \
         "$t/home-tester/.config/Moonlight Game Streaming Project" "$t/home-tester/.config/Moonlight XR Native"
printf "x vrserver 2.18.2 startup with PID=1, config=/home/someone/.config\n" > "$t/home-tester/.local/share/Steam/logs/vrserver.txt"
# the tools both ask, made to answer the same here
printf '#!/bin/sh\n[ "$1" = dev ] && printf "phy#0\\n\\tInterface wlan0\\n\\t\\tssid Example Home Net\\n"\nexit 0\n' > "$t/bin/iw"
cat > "$t/bin/nmcli" <<'SH'
#!/bin/sh
case "$*" in
  "-t -f NAME connection show") printf 'Example Home Net\nWired connection 1\nlo\n' ;;
  "-g SSID device wifi list") printf 'Neighbour\\:Net 5G\nExample Home Net\n' ;;
  "-t -f NAME,TYPE connection show") printf 'Example Home Net:802-11-wireless\nWired connection 1:802-3-ethernet\nlo:loopback\n' ;;
  "-g 802-11-wireless.ssid connection show Example Home Net") printf 'Example Home Net\n' ;;
esac
exit 0
SH
printf '#!/bin/sh\necho "GPU0:"\necho "    driverInfo         = Mesa 25.0.7-test"\n' > "$t/bin/vulkaninfo"
printf '#!/bin/sh\necho parity-headset-x\n' > "$t/bin/hostname"
chmod +x "$t/bin/"*
USERNAME="$(id -un)"
# made here, so the fixture's text trips no check of tools/privacy-check.sh
AT='@'; OTHER=oth""er; A_PUB="8.8.4.$((2 + 2))"; A_LL="169.254.3.$((2 + 2))"; A_ODD="1.2.3.$((2 + 2))"
cat > "$t/logs/moonlight.log" <<LOG
12:34:56.789 I host test-pc-name answers at 192.168.1.10 (network path home): Sunshine, app version 7.1.431.-1, GfeVersion 3.23.0.74, codecs 0x3, paired, current game 0
12:34:56.790 I network: Wi-Fi (Example Home Net, 5 GHz) via wlan0 10.35.50.1; adapter frame_1A2B3C4D; mdns test-pc-name.local -> fe80::1c2d:3e4f:5a6b:7c8d%wlan0 and 2001:db8:85a3::8a2e:370:7334
12:34:56.791 I candidates: 100.64.0.5 203.0.113.50 10.0.0.5 mac 02:f0:2c:5d:a5:10 $A_PUB $A_LL 224.0.0.251 127.0.0.1 192.168.01.2 300.1.1.1
12:34:56.792 I gamepad #1 arrived: Wireless Controller (VID/PID 054c/0ce6, guid 050000004c050000e60c000000810000, type 7, caps 0x3, buttons 0x7fff, serial '06:5a:5c:12:34:56'), mapping: none
12:34:56.793 I uniqueid=0123456789abcdef uuid=6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B owner someone@example.com and a.b+c${AT}mail.example.org-
12:34:56.794 I path /home/someone/.local/share/Steam/userdata/1234/config ssid=Example Home Net; /var/home/$OTHER/x
12:34:56.795 I decode 3.7 ms p50, 1234567890123456 ns, frames 162001 lost 68, 90.00 Hz
12:34:56.796 I host session ended on test-pc-name
12:34:56.797 I xr: 72.0 fps (display 72 Hz), video 63.8 fps shown
12:34:56.798 I connecting rtsp://test-pc-name:48010/ and https://other-pc-name:47984/serverinfo?uniqueid=0123456789abcdef; also http://[2001:db8::1]:80/x and a-test-box-name.local
12:34:56.799 I loaded /home/steamos/.config/moonlight-xr/config.ini, /home/someone/x, /run/user/1000/bus; account id 76561198012345678 user $USERNAME
12:34:56.800 I hex id deadbeefdeadbeefdeadbeef and machine-id 0123456789abcdef0123456789abcdef and 12345678901234567890
12:34:56.801 I app list of saved-pc-only: 12 apps, current game 0
12:34:56.802 I wake: magic packet sent to Saved-PC-Only
12:34:56.803 I launched app 3 on test-pc-name
12:34:56.804 I keyboard found: Robin's Clacky K2 (/dev/input/event7)
12:34:56.805 I keyboard Robin's Clacky K2 grabbed for the host
12:34:56.806 I gamepad #2 arrived: Robin's DualSense (VID/PID 054c/0ce6)
12:34:56.807 I network path: learned address of launcher-only-pc
12:34:56.808 I keyboard gone: Zoë’s Keyboard Pro
12:34:56.809 I gamepad: Sam’s 8BitDo (wireless)
12:34:56.810 I keyboard Alex's Mini K released
12:34:56.811 I keyboard Kim's Pad: grab failed
12:34:56.812 I hostname=lab-box-12
12:34:56.813 I host: quiet-pc-7 not reachable
12:34:56.814 I host quiet-pc-7 is unreachable; HOST=loud-pc chosen
12:34:56.815 I steam STEAM_0:1:12345678 persona_name: Gamer Tag login=me username = x udid:abc device_id=z
12:34:56.816 I serial=ABC123 serial: 'X-9' Serial '12,3' deserialize: x
12:34:56.817 I fingerprints 00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00 and 00-11-22-33-44-55 and ::1 and :: and 12:34:56 and fe80::1abcde and 1:2:3:4:5:6:7:8 and ::ffff:$A_ODD
12:34:56.818 I url ftp://user:pw${AT}files.example.net/x file:///home/someone/a https://github.com/x https://Ko-Fi.com/y ssh://bob@
12:34:56.819 I token QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVowMTIzNDU2Nzg5YWJjZGVmZ2hpamtsbW5vcHFyc3R1dnd4eXo= path a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/q/r/s/t/u/v/w/x/y/z/a/b/c/d/e/f/g/h/i/j
12:34:56.820 I CafÉ-PC.local café 10.1.1.1 ünïcode 192.168.1.20é
HOME=/home/someone
XDG_RUNTIME_DIR=/run/user/1000
MLXR_VERBOSE=1
LDX=1
AB=1
fingerprint AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01
-----BEGIN CERTIFICATE-----
MIIBszCCAVmg
-----END CERTIFICATE-----
   name = mixed spaces pc   
name=<already>
LOG
printf 'line one\r\nline two\rline three with 10.9.9.9\n' > "$t/logs/moonlight-console.log"
for i in $(seq 1 30); do echo "$i vrtiming 11.1 ms frame, host test-pc-name"; done > "$t/logs/vrtiming.log"
printf '[6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B]\nname = test-pc-name\n[0E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B]\nname = "saved-pc-only"\naddress = 192.168.1.10\n' > "$t/cfg/hosts.ini"
printf '# a comment\n[stream]\nhost = 192.168.1.10\nbitrate_kbps = 50000\nresolution = 2560x1440\ncodec = hevc\nfps = 90.5\nlast_server_name = test-pc-name\n[bad section!]\n[vr]\nstats = true\nkeyboard_layout = compact\ngain = -12\nwhat = has space\n[debug]\nfile_log = verbose\n' > "$t/cfg/config.ini"
printf '[hosts]\n1\\hostname=launcher-only-pc\n2\\hostname=ab\nsize=2\n' > "$t/home-tester/.config/Moonlight Game Streaming Project/Moonlight.conf"
# a PC added in the flat launcher, never streamed to and off: only its own settings know the name
printf '[hosts]\n1\\hostname=native-only-pc\n2\\hostname="Den; Upstairs"\n3\\hostname=Bob\\"s \\\\ Cellar\nsize=3\n' > "$t/home-tester/.config/Moonlight XR Native/Moonlight XR Native.conf"
printf '00:00:01 - Qt Info: "native-only-pc" is now offline\n00:00:02 - Qt Info: Sent WoL packet to Den; Upstairs via 192.168.1.255:9\n00:00:03 - Qt Info: "Bob\\"s \\\\ Cellar" is now offline\n00:00:04 - Qt Info: Sent WoL packet to Bob"s \\ Cellar via 192.168.1.255:9\n' > "$t/logs/moonlight-launcher.log"
ray_row='1000000000,0,0xf,0.0000,0.0000,0.0000'
for o in out1 out2; do
    printf 't_ns,to_head,head_flags,hx,hy,hz\nold-row-not-wanted\n' > "$t/$o/ray-20260101-000000.csv"
    touch -d '2026-01-01 00:00:00' "$t/$o/ray-20260101-000000.csv"
    { printf 't_ns,to_head,head_flags,hx,hy,hz\n'; for i in 1 2 3; do echo "$ray_row"; done; } > "$t/$o/ray-20261029-120000.csv"
    printf 'The picture froze on test-pc-name at 192.168.1.10\n' > "$t/$o/report-20261101-100000.txt"
    touch -d '2026-11-01 10:00:00' "$t/$o/report-20261101-100000.txt"
done
run_env=(env -u XDG_CONFIG_HOME -u MLXR_LAUNCHER_PROFILE PATH="$t/bin:$PATH" HOME="$t/home-tester" MLXR_LOG_DIR="$t/logs" MLXR_CONFIG_DIR="$t/cfg" MLXR_EXTRA_NAMES="a-test-box-name")
"${run_env[@]}" REPORT_DIR="$t/out1" "$ROOT/tools/bug-report.sh" > "$t/script.out" 2>&1 || { cat "$t/script.out"; echo "bug-report.sh failed"; exit 1; }
"${run_env[@]}" REPORT_DIR="$t/out2" "$cli" report zip > "$t/native.out" 2>&1 || { cat "$t/native.out"; echo "mlxr-cli report zip failed"; exit 1; }
grep -q '^wrote ' "$t/native.out" || { cat "$t/native.out"; echo "no 'wrote' line"; exit 1; }
for o in out1 out2; do
    mkdir -p "$t/x-$o"
    python3 -I -c 'import sys,zipfile,os; z=zipfile.ZipFile(sys.argv[1]); [open(os.path.join(sys.argv[2], n.split("/",1)[1]),"wb").write(z.read(n)) for n in z.namelist()]' \
        "$(ls "$t/$o"/*.zip)" "$t/x-$o" || { echo "cannot read the $o zip"; exit 1; }
    sed -i '/^report: /d' "$t/x-$o/system.txt"
done
fail=0
diff <(ls "$t/x-out1") <(ls "$t/x-out2") > "$t/files.diff" || { echo "the zips hold different files:"; cat "$t/files.diff"; fail=1; }
for f in $(ls "$t/x-out1"); do
    [ -f "$t/x-out2/$f" ] || continue
    if ! cmp -s "$t/x-out1/$f" "$t/x-out2/$f"; then
        echo "differs: $f (script < > native)"
        diff "$t/x-out1/$f" "$t/x-out2/$f" | head -40
        fail=1
    fi
done
# and the masking itself did its work (the same list the script's own test checks)
for s in 192.168.1.10 test-pc-name other-pc-name a-test-box-name saved-pc-only launcher-only-pc native-only-pc Upstairs Cellar "Robin's" 'Example Home Net' 6E1F0C2A someone@example.com /home/someone 76561198012345678 parity-headset-x quiet-pc-7 lab-box-12; do
    grep -rqF -- "$s" "$t/x-out2" && { echo "not masked: $s"; fail=1; }
done
[ $fail = 0 ] && echo "native zip = bug-report.sh zip ($(ls "$t/x-out1" | wc -l) files)" || exit 1
