# Reports through Sentry (lane sentry-reports)

What the user sees is in the user guide ([Reports](../../USER_GUIDE.md#reports)); what is sent and masked is in [PRIVACY_AUDIT.md](../../PRIVACY_AUDIT.md#reports-sent-from-the-app). This note is for building and maintaining it.

## Where the code is

| File | What it does |
| --- | --- |
| `report/crash.c` | The run marker and the fatal-signal handler (async-signal-safe: the signal, the faulting address, the thread, the stack as addresses, `/proc/self/maps`). The next start turns a marker that is still there into a waiting report. Pure C; the flat launcher compiles it in too. |
| `report/mask.c` | `tools/bug-report.sh`'s masking rules in C, in the script's order, with its regular expressions' exact behaviour (lookarounds, backtracking, token numbering). |
| `report/collect.c` | The log tails, the system versions, the names to mask, `config.ini` filtered, and the bug report zip itself (`mlxr-cli report zip` = `bug-report.sh`'s zip). |
| `report/report.c` | The three reports: `report.txt`, the attachments, the event, Save, the preview. |
| `report/sentry.c` | The DSN, the envelope and the request (libcurl, `curl_global_init` once). A send ends as one of `MlxrSendResult`: sent, offline, timeout (and 5xx), rate-limited (429, `Retry-After` kept), rejected (any other HTTP answer), already sent, no DSN, unreadable (Send Saved Reports with nothing it can read). |
| `report/outbox.c` | `reports/sent.log`, the limits (30 s, 10 a day), the queue (`reports/outgoing/queue/<event id>`, 5 at most, 7 days) and Send Saved Reports. |
| `report/report_cli.c` | `mlxr-cli report ...`: what the flat launcher runs, and the tests' way in. |
| `xr/xr_report.c` | The worker thread behind the headset's report sheet, and the crash offer after the session is focused. |
| `launcher/src/mlxrreport.cpp`, `launcher/qml/XrReportDialog.qml` | The launcher's crash offer (patch 0022). |

There is no Sentry SDK. The envelope is a header line and one item per file, so what See What's Sent shows is byte for byte what Send posts, nothing has to be stripped from an SDK's defaults (user, `server_name`, modules, breadcrumbs, sessions), and no third-party code, licence or build step comes with it. Crash capture is our own handler either way.

## How a run's end is read

`crash.c` keeps a marker while the app runs: the boot ID, `cause=` and `detail=` (the first of `device-lost` from a Vulkan call, `xr-lost` from an OpenXR call or a loss-pending event, `decoder` from a decoder that failed or gave no picture for 5 s; a decoder note goes again once pictures come), and from a watchdog thread every 5 s `alive=`, `heartbeat=` (the frame loop's, or the launcher's 2 s timer), `slept=` and `thermal_max=`. The handler runs on a per-thread alternate stack (`mlxr_crash_thread_start` at the top of the worker, decoder and audio threads), ends at once on a fault inside itself on the same thread, and an `alarm(5)` ends it if it hangs. `report.c` reads the end in this order: the cause, `SIGABRT` (abort), another fatal signal with or without a record (crashed), the cgroup's `oom_kill` rising (out of memory), a heartbeat 20 s behind `alive` (froze), another signal (killed), else unexpected. A different boot ID means the headset powered off: no report. The same kind folds into one waiting report (one event ID, a count, since when), offered twice at most; two Don't Send answers in a row or Don't Ask Again leave only a badge. The fingerprint is the reason and the top frame.

## The DSN

Never in the repository. `build.sh` runs `tools/sentry-dsn.sh --file <temp>`, which takes `$MLXR_SENTRY_DSN` (CI: the repository secret of that name) or else `~/.config/moonlight-xr-dev/sentry-dsn` (mode 600), writes it into a mode-600 temporary file for cmake's `MLXR_SENTRY_DSN_FILE`, and `build.sh` deletes the file after configuring. The value is not printed, cached or logged; it ends up only in `build/report/generated/mlxr_sentry_dsn.h` (mode 600) and in the binaries, as Sentry intends for a DSN. Without one the build has **Save** only and no **Send** or **See What's Sent**. `tools/privacy-check.sh` fails on a DSN in any text file.

## Symbols

A crash frame is an address, the module's name and its build ID. `LINKER:--build-id=sha1` gives every shipped binary one, `tools/release.sh` checks that the stripped binaries keep it, and `tools/upload-symbols.sh [build]` uploads the unstripped ones with `sentry-cli` (`SENTRY_AUTH_TOKEN`, `SENTRY_ORG` and `SENTRY_PROJECT`, default `moonlight-xr`, from the environment). Run it for each release build.

## Tests

- `report_test`: masking cases (the PC's name and address, the home folder, MACs, the user), the envelopes built without a network, the crash round trip through a real `SIGSEGV`, an out-of-memory kill, the DSN parsing, the debug id, and a build without a DSN refusing to send.
- `report_mask_parity`: `bug-report.sh`'s zip and the native zip, file for file, on a fixture that hits every masking rule.
- `report_privacy_dsn`: `privacy-check.sh` stops a DSN.
- `report_test` (1.4.0): a crash inside the handler and a hanging handler (the alarm), a stack overflow on a thread with its own alternate stack, a fatal end without a record, a stale heartbeat, another boot ID, folding and the two-offer limit, one event ID per report, the masking of thread names and `detail=`, and, with the test hooks, every send result through a stand-in for the network (offline, timeout, rejected to a zip, 429 with `Retry-After` honoured, sent, already sent, our 30 s limit, the queue's cap, Send Saved Reports).
- `ui_panels`: the sheet's buttons for each kind, with and without Send, the chips, the first Send's screen, and the About tab's buttons.

`-DMLXR_REPORT_TEST_HOOKS=ON` (never in a release) adds `MLXR_TEST_CRASH=start|vr` to the VR client: a crash at start, or once the headset shows the session.
