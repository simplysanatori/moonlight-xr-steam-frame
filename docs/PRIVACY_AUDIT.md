# Privacy audit for 1.0.1

First done on 2026-10-11 on 0.6.0-alpha.1, before the repository was made public. The counts below are from that run; the same checks run on every release. The goal: nothing personal about the owner in the repository, in the release tarball, or in what the app writes for a tester to share.

This file names categories and counts, never the values themselves.

## What was searched

Every tracked file outside `third_party/` (524 files): source, tests and fixtures, launcher patches, packaging, tools, the CI workflow, `docs/probe/*` dumps, the developer notes and reports, and the asset READMEs. Then the unpacked release tarball.

| Category | Looked for |
| --- | --- |
| Names and accounts | Fragments of the previous owner identity and account names, e-mail addresses |
| Network | The owner's PC host name, the client host name fixture, home LAN addresses, Frame hotspot (adapter link) addresses, VPN addresses, the public IP, MAC addresses, the Frame's access point name, Wi-Fi names and bands in log excerpts |
| Ids and secrets | The host UUID, the Moonlight client unique id, the Steam user id, serial numbers, device and driver UUIDs in probe dumps, session cookies, access tokens (`ghp_`, `github_pat_`, `sk-` and similar), API keys, private keys and certificates, certificate fingerprints, the SteamGridDB key path |
| Paths and devices | Home directories other than the default `/home/steamos`, personal folder names, device models (keyboard, router) |
| Git history | Tokens and keys in `git log -p` |

## What was found and changed

| Category | Found | Change |
| --- | --- | --- |
| Previous owner identity | 0 in the tree | none |
| PC host name | 60 lines, 18 files | `gaming-pc` in tests; "the owner's PC" in notes |
| Client host name fixture | 3 lines, 1 file | `GAMING-PC` |
| Home LAN addresses | 53 lines, 15 files | 192.168.1.x placeholders |
| Hotspot addresses | 24 lines, 4 files | 10.35.50.x placeholders |
| VPN addresses | 13 lines, 8 files | 100.64.0.5 |
| Public IP | 6 lines, 2 files | 203.0.113.50 (documentation range) |
| Host UUID | 17 lines, 10 files | a made-up UUID |
| PC MAC address | 9 lines, 8 files | a locally administered placeholder MAC |
| Frame access point name | 1 line, 1 file | `frame_1A2B3C4D` |
| Client unique id, Steam user id | 0 | none |
| Certificate fingerprints | 3 lines, 1 file | `<fingerprint>` |
| SteamGridDB key path | 1 line, 1 file | removed |
| Probe dump ids (device, driver and pipeline cache UUIDs, audio cookies, host name) | 16 lines, 6 files | `<uuid>`, `<cookie>`, `<hostname>` |
| Keyboard model | 4 lines, 4 files | "a Bluetooth keyboard" |
| Personal folder and tool paths | 6 lines, 3 files | removed or made generic |
| Tokens, API keys, private keys | 0 | none (`BEGIN PRIVATE KEY` appears only in code that handles keys) |
| E-mail addresses | only `noreply` and `example.com` addresses and licence texts of bundled code | none |

Placeholders come from documentation ranges (RFC 5737) or obviously made-up values. The Steam shortcut appid 2761093165 stays: it is derived from the install path and the shortcut name.

Byte-level fixtures in the backend tests (an mDNS answer, a binary MAC in a Qt settings file) were rewritten to the placeholders, and the tests pass.

## Git history

`git log -p` holds no access tokens, API keys or private keys. One commit adds a code comment that mentions a PEM header.

Older commits still contain the values listed above, before this scrub: the PC host name, addresses, host UUID, MAC and access point name, and one old test fixture string with a fragment of the previous owner name. The history was not rewritten. Publishing the repository publishes that history. To avoid it, publish a single squashed commit of this tree instead, or rewrite the history before making the repository public.

## The release tarball

`tools/release.sh` now:

- copies only tracked files from `assets/`, so nothing generated locally gets in;
- leaves out the converted Steam Frame controller models (Valve's), which `install.sh` makes on each Frame;
- stops if the staged tree has `config.ini`, `hosts.ini`, `uniqueid`, keys, certificates, `servercerts`, logs, reports, `.conf` files, backup files or the ncnn build;
- runs `tools/privacy-check.sh` on the finished tarball and stops on any finding.

`.gitignore` keeps build directories and the converted controller models out of git. Configuration, pairing and logs live outside the repository (`~/.config/moonlight-xr`, `~/Games/MoonlightXRNative`).

## What the app writes

The live logs (`moonlight.log`, `moonlight-launcher.log`, `moonlight-console.log`, `vrtiming.log`) keep host names and addresses, so users can debug their own network. The README says not to post them as they are.

`bug-report.sh` is the thing to share. It bundles only the app logs (last 20000 lines each), the newest headset notes, a filtered `config.ini` (changed settings with numeric, on/off or fixed-choice values; any key that looks like an address, host, id, name, path, key, token or certificate is dropped), `VERSION`, and `system.txt` (SteamOS, SteamVR and Mesa versions, kernel release, display rate). It masks, in every file:

- IPv4 and IPv6 addresses (each gets a stable token such as `<ip1:lan>`, so lines about one address still match up);
- MAC and Bluetooth addresses;
- host names: the headset's own host name unless it is a SteamOS default, `*.local` names, host names in URLs and in "host ..." log lines;
- the user name (in paths and as a word), home directories, `/run/user/<uid>`, e-mail addresses;
- UUIDs, Moonlight unique ids, hex ids of 16 digits or more, Steam ids, account and machine ids, serial numbers;
- Wi-Fi network names (from `iw`, NetworkManager and the logs, including the Frame's own access point), keeping the band;
- PEM blocks, certificate fingerprints, base64 keys, and environment-variable dump lines.

What some of the files hold:

- `session-history.txt`, beside `config.ini`, has a line for each stream of 10 seconds or more: a hash of the PC and app names, the start time, the length and the figures. It has no names or addresses and is not in the zip. `session_history = false` stops it.
- The `[screen.<hash>]` and `[screen.look.<hash>]` sections in `config.ini` are named by a 32-bit hash of the PC and app names. They can be in the zip. Someone who guesses both names could check the guess.
- The flat window's settings file keeps the names of favourite and recent apps under each PC's UUID. It is never in the zip, and deleting the PC deletes them.
- With Steam's keyboard, `moonlight.log` counts what was typed and never has the text. It says if BetterFrame Keyboard or polykey is installed. The test variable `MLXR_STEAM_KEYBOARD_PROBE=1` does log the characters typed during its test.
- The Japanese keyboard reads the dictionary in `~/.anthy` if there is one, and writes nothing there.

Timestamps, timings, counters, rates, codec lines and version numbers stay. It never includes `hosts.ini`, `client.key`, `client.pem`, `uniqueid`, `servercerts/`, the flat window's settings file, kernel logs, `hostname`, or the output of `ip`, `iw` or `nmcli` (those are read only to find names to mask). It prints every file in the zip and asks the user to look inside before sharing.

The in-headset "Report a Problem" sheet said it would send the note and the log. It never sent anything. It now says that it saves the note on the Frame, and its button reads **Save**. `bug-report.sh` includes the newest notes, masked.

## Reports sent from the app

Since the reports lane (after 1.3.1), a release build can send three kinds of report to the project's Sentry: Report a Problem, Suggest a Feature and Crash (see the user guide's [Reports](USER_GUIDE.md#reports)). The rules:

- Nothing is sent without a press on **Send**, and nothing in the background. There is no setting that sends by itself, and a report that could not go is only sent again by a press on **Send Saved Reports**. A crash is only offered at the next start; **Don't Send** is the default and deletes it. The first **Send** shows one screen saying what is masked (never again).
- Our own limits: one send every 30 seconds, 10 a day (counted from `reports/sent.log`). Sentry's `Retry-After` on a 429 is kept (`~/.local/state/moonlight-xr/sentry-retry-until`) and nothing is sent before it. The same report twice (a note's hash; a crash's event ID) is not sent again.
- **See What's Sent** shows the exact text, and `~/Games/MoonlightXRNative/reports/outgoing` holds a copy of every file. Send sends those bytes.
- Everything is masked by the same rules as `bug-report.sh`, now in C (`report/mask.c`): the masked zip from the headset and the script's zip are the same file for file (`tests/report/test_mask_parity.sh`). The streaming PC's name and address are added to the names to mask, so neither ever leaves the headset unmasked.
- Report a Problem and Crash send the note, the main settings, the app, SteamOS, SteamVR and driver versions, the GPU name, the kernel release and the display rate, the last 2000 lines of the log and 600 of `vrtiming.log`. A crash adds the signal and the stack as addresses with module names and build IDs. Report a Problem adds a five-line summary of the stream's last minute (frame rate, missed frames, latency, bitrate, codec) and, if picked, when it happened (stream, menu, start). Suggest a Feature sends the words (500 characters at most), the area if picked, the app version and the SteamOS and SteamVR versions, and no logs or settings. A crash's tags may say that the headset slept or ran hot (yes or no only) and how many crashes of the kind it folds.
- The request is built by hand (`report/sentry.c`), not by a Sentry SDK, so nothing is added: no user, no host name (`server_name`), no module list, no breadcrumbs, no sessions, and `infer_ip` is `never`. It goes over HTTPS only, with no redirects, checked against the system's certificate store. With no store, nothing is sent.
- The DSN is given at build time (`tools/sentry-dsn.sh`: the CI secret `MLXR_SENTRY_DSN`, or a mode-600 file outside the repository on a developer's machine) and is never in the repository. `tools/privacy-check.sh` fails on a DSN in any text file. A build without one has **Save** only.

Files the reports write: `~/.local/state/moonlight-xr` (a run marker while the app runs, with the boot ID, a heartbeat time and the hottest thermal zone; a crash record after a fatal signal; a waiting report and that run's log until it is answered, 7 days at most; and one-number files: `dont-send`, `dont-ask`, `consent`, `sentry-retry-until`) and `~/Games/MoonlightXRNative/reports` (saved notes and zips, `outgoing/` with what See What's Sent showed, `outgoing/queue/` with up to 5 reports waiting for Send Saved Reports, 7 days at most, and `sent.log`: the time, the kind, the full event ID and the note's hash of each report sent). None of them leave the headset except a report's own files on **Send**.

## Verification

`tools/privacy-check.sh` checks for tokens, keys, certificates, e-mail addresses, MAC addresses, IPv4 addresses outside the placeholder ranges, Steam user ids, home directories and Sentry DSNs. The owner's own values are not written anywhere in the repository, not even as search patterns. They are in a local list outside it (`~/.config/moonlight-xr-privacy-patterns.txt`, one regular expression per line), which the script also reads.

```sh
tools/privacy-check.sh
tools/privacy-check.sh ~/Games/MoonlightXRNative/releases/moonlight-xr-steam-frame-1.0.1-linux-arm64.tar.gz
tests/tools/test_bug_report.sh
env -u LD_LIBRARY_PATH ctest --test-dir build -R tools_
```

Results of the first run: the tree check found 0, with the local list loaded. The tarball check found 0. The bug report test passed: every planted address, name, id, SSID, serial, e-mail and certificate was masked, and the planted timings and counters were kept.
