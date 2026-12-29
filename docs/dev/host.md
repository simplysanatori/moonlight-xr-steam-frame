# The Host sheet, macros, sticky modifiers and media keys

PLAN.md Wave 4b rows 4b.1, 4b.2 (data half), 4b.13 and 3.11. User side: USER_GUIDE "Host: keys for the PC".

## Where things are

| What | File |
| --- | --- |
| Quick actions, `macros.ini` parser, sequence runner, "Send keys" chord capture, the sheet's cell and zone geometry | `xr/core/xr_hostkeys.[ch]` (pure; `tests/xrcore/test_hostkeys.c`) |
| The sheet's art and hits (`UI_PANEL_HOST`, `UI_HIT_HOST_CELL`, `UI_BTN_HOST_*`) | `ui/panel_host.c`, `UiView.host_*` in `ui/panels.h` |
| Context side: pose, open/close, press, one key event a frame | `xr/xr_host.[ch]`; fields `host*`, `macros`, `hostRun`, `hostChord` in `XrCtx` |
| Layer and panel drawing | `addHostLayers` in `xr/xr_layers.c` (`FADE_HOST`), `updateHost` in `xr/xr_panels.c` |
| Media keys row | `kbMedia*` in `xr/core/xr_keys.[ch]`; Compact keys 44..49 (`ui/panel_keyboard.c`), Full keys `KBF_MEDIA_FIRST`.. (`xr/core/xr_kbfull.c`) |
| Sticky modifiers on Compact | `KbSticky` in `xr/core/xr_keys.[ch]`; `compactSticky` and `xrKeyboardPress` in `xr/xr_keyboard.c` |
| New key flags for the host path | `KBF_FLAG_CHORD/HOLD/LET` in `xr/core/xr_kbfull.h`, handled in `stream/vr_keyboard.c` |

## On a wrist (lane deck-160)

`[vr] pc_keys_position = wrist` puts the same sheet on a controller (`[vr] pc_keys_wrist`; the right one's place is the left's in a mirror, `wristKeysMirror`, and `keysPresser` is the other controller): the same page, question, hover and atlas slot (`UiView.host_wrist` leaves out Close, moves the page button to its corner and draws the hints at 19 px), so only one of the two is ever up (`wristKeysMay`).

| What | Where |
| --- | --- |
| Where it is, when it faces the eyes, the hysteresis | `wristWindowLocal`, `wristWindowStep` in `xr/core/xr_statswrist.[ch]`, shared with the stats |
| Its side (never the stats'), whose the right trigger is, the press (down and up on one cell) | `xr/core/xr_wristkeys.[ch]` (pure; `tests/xrcore/test_wristkeys.c`) |
| The input pass | `wristKeysPlace` before the rays are read, `wristKeysClaim` after, `updateWristKeys` after the panels; `HOVER_WRISTKEYS`; `updatePad` keeps the trigger from the game |
| The layer | `addWristKeysLayer`, one quad under the beam, only while it is up |

The quad comes and goes ahead of the beam, so the beam changes places with it. `xrSettleLayers` settles the 8 frames after that, and after the ray goes on or off the sheet, whatever `MLXR_QUAD_SETTLE` says; with the setting on Panel it does nothing. `tests/m4/test_wristkeys.c` runs it through the overlay model.

The stats can be on either controller or both (`statsOnWrist`). On the same wrist the sheet takes the other side; on the controller that presses the sheet `statsWristUp` is 0 while it is up.

## Left open (lane pckeys-160)

`pc_keys_position = floating` (`PC_KEYS_FLOAT`): `xrHostOpen` sets `keysFloat` in place of `hostOpen`, so nothing is modal and a key does not close it. It has the hover, the press state and the input pass of the wrist's (`HOVER_WRISTKEYS`, `keysPress` a source each, `keysOver` and `keysWoken` a bit each), and the panel's art, zones and layer (`addHostLayers`, one quad under the keyboard's).

- `keysFloatPlace`: right of the picture or of the split's rightmost screen, at most 60 degrees from their middle, read off the head once. A grip (`GRAB_KEYSMOVE`) moves it for the session; `resetKeyboardPlacement` puts it back.
- A trigger pulled elsewhere has no ray on it until it is let go, so a drag crosses it. One pulled on it is swallowed until it is let go.
- One layer more. The most there is is 18, split in three with the ray on the bar and a toast up: the toast and the controllers go until the ray is off the bar (without the sheet the toast alone goes). With the keyboard up the bar's row does not show. `budget` in `tests/m4/test_split.c` has the split in three, the stats, the keyboard and the toast with it.

## Macro pages and editing (lane pckeys-160)

`XrHostSheet` and `xrHostSheetZone` (`xr/core/xr_hostkeys.[ch]`) are the sheet as it shows, all pages and places. The numbered buttons (`XR_HOST_ZONE_MACROS`) are there from the ninth macro.

`XR_HOST_PAGE_EDIT` is reached from the PC page. `editPress` in `xr/xr_host.c` does its cells. Add is `XrHostChord`, then `XrHostCompose` for the name (`hostEditStep`, `XR_HOSTEDIT_`); `xrHostFrame` goes back to the page if the keyboard is put away. Every change reads `macros.ini` afresh and touches the macro's own line only (`xr/core/xr_macroedit.[ch]`, pure text work; `tests/xrcore/test_macroedit.c`).

The app's own macros (1.6.0) are `XrMacros.macro[XR_MACRO_APP]` and up, from the `[app "Name"]` sections that match `ctx->bindApp`, read as `readSection` in `xr/core/xr_bind.c` reads them. Their page is `XR_HOST_MACRO_PAGE_APP`, which is the page number that index is on, so a cell's macro is found as on the others. Its button is in the header once the app has a macro, and always where they are edited (`xrHostHeaderPages`). `xrBindSetApp` calls `xrHostSetApp`, which shows it first. The text functions take the app and look at nothing outside its sections; `hostEditApp` says which kind is being edited.

## Macros held down (`hold:`, 1.6.0)

`XrHostHold` (`xr/core/xr_hostkeys.[ch]`) is apart from `hostRun`, so a macro can play during it. The runner, `pressZone` and the question never take a macro of `hold:` steps; only a trigger going down on its cell starts one (`holdHostKeys` in `xr/xr_input.c`, from `updateHostSheet` and `updateWristKeys`).

Nothing has to remember to end it. `keepHostKeys`, near the end of the pointer's frame, asks for one more frame while the trigger is down, the sheet is up, the hand is tracked, and its profile and the mode are those it was pressed with. `holdStep` in `xr/xr_host.c`, from `xrHostFrame`, lets go in the first frame without that, which every early return of `xrUpdateInput` is. A session that ends with no frame after it goes through `letHeldKeysGo` in `xr/xr_session.c`. VR to Flat, a reconnect and the stream's end are `vrkb_release_all` in `app/main.c`.

The keys are `KBF_FLAG_DOWN` and `UP`, one a frame. The modifiers are a level in `IN_KB_MODS` with the keyboard's, so neither lets go of the other's. `VrKeyboard` has room for four keys of it beside the keyboards' own.

## The PC page (lane wave4-apollo: PLAN 4.6, 4b.4, 4b.5)

A second page of the same sheet, reached by `XR_HOST_ZONE_PAGE` (a header button left of Close; the label flips to Back). The header (Close, the page button) is the same on both pages, so `xrHostPress` handles it before it hands a PC page press to `pcPress`. `ctx->hostPage` is the page showing, `xrHostOpen` starts on the main one. Geometry and cell kinds are in the "PC page" block at the end of `xr/core/xr_hostkeys.[ch]` (`xrHostZoneAtPage`, `xrHostPcCellKind`), so it stays apart from the main page's entries: cells 0 and 1 are Paste and Send text, cells 5..12 are the host's commands. A command cell always asks first (the same confirmation box; `UiView.host_confirm_cmd` makes it say Run and name the command).

| What | Where |
| --- | --- |
| What the host offers (`XrHostInfo`: Apollo or not, clipboard read/set, command names, why none) | filled by `hostInfoFrom` in `app/main.c` from serverinfo (`mlxr_clipboard_gate`, `mlxr_server_cmd_gate` in `backend/hostcmd.c`) when a stream starts, `xr_app_set_host_info` (any thread) to `ctx->hostInfo` |
| A press on the page | `pcPress` in `xr/xr_host.c` sets `ctx->hostActKind` (`XR_HOSTACT_PASTE`, `_COPY` with `hostActText`, `_CMD` with `hostActArg`); `dispatchInput` in `xr/xr_session.c` hands it once to `XrAppHooks.hostAction` (or toasts "Not streaming") |
| The app's side | `hostActionHook` in `app/main.c`: a command goes at once (`stream_exec_server_cmd`); the two clipboard calls run on a thread each over `mlxr_server_clone` of the stream's server handle, one at a time. Results come back as `xr_app_notice` toasts |
| Paste from PC | `mlxr_server_get_clipboard`, then `vrkb_type_text` (stream/vr_keyboard.c) on a local `VrKeyboard`: the keyboard's own text sink, pieces of 64 bytes between characters, Enter and Tab as keys, at most 4096 bytes |
| Send text to PC | `XrHostCompose` (`xr_hostkeys.c`): the keyboard is forced to Compact/QWERTY like for the report sheet (`textEntry` in `xr/xr_keyboard.c`), the characters the input pass emits in `IN_KEY` are taken by `xrHostComposeFeed` in `dispatchInput` instead of `hk->key` (and no modifiers are held on the host meanwhile), Enter makes `XR_HOSTACT_COPY`, `mlxr_server_set_clipboard` does the upload. The space bar shows the tail (`UiView.kb_compose_text`) |

The report sheet's note field is the only other text field there is; there is no field on the VR keyboard itself, so "Paste from PC" cannot insert into one: it types on the PC. `xr_input.c` is untouched, which is why there are no `app:paste_pc` / `app:copy_pc` binding actions: `bindAppCommand` there is the only dispatcher for `app:` codes, so adding them needs its `switch` extended (two cases that set `hostActKind` as `pcPress` does) and `APP_NAMES` in `xr/core/xr_bind.c`.

### Server commands on the wire

Apollo runs a command when it gets a reliable 4-byte control packet `{index, 0, 0, 0}` of type `0x3000` on the encrypted control stream (ClassicOldSong's `LiSendExecServerCmd`; types `0x3001` set clipboard and `0x3002` file transfer nonce are in the same table). The vendored moonlight-common-c is upstream's and has none of it, and only `ControlStream.c` can send on that stream, so `stream/CMakeLists.txt` builds that one file through a generated wrapper that includes it and then `stream/commonc_servercmd.inc`, which defines `mlxrSendExecServerCmd` (declared in `stream/commonc_ext.h`). The submodule is not touched; configure stops with a message if upstream renames what the `.inc` uses. `index` is the command's place in serverinfo's `<ServerCommand>` list (the order Apollo gave). The host sends no answer. `tests/stream/test_servercmd.c` holds the packet's shape and that nothing is sent without a connection; `tests/backend` has the list and the gating against the fake Apollo (`more_cmds`, `cmd_denied`, `clipboard_404`).

## `macros.ini`

`app:macro:<name>` is **not** reserved by the binding core (`docs/dev/bindings.md` lists `keyboard ray recentre cog 3d gamepad bringhere`), so the macros have their own file: `$MLXR_CONFIG_DIR/macros.ini`, else `~/.config/moonlight-xr/macros.ini`. Nothing is written on first run. When `app:macro` is added to `bindings.ini`, `xrMacrosParse` is the thing to call for the names; the `[macros]` section here uses the same key syntax (`xrBindActionParse("key:...")`) so the two can merge.

```
[macros]                       ; optional heading
name = step step, step ...     ; steps are separated by spaces or commas
[app "Name"]                   ; the macros of that app alone, up to 8 (1.5.0 and older pass over them)
name = step
```

- Step `mods+key`: tap (`ctrl+shift+esc`, `esc`, `volumeup`, `0x41`), a `key:` prefix is allowed.
- `down:<key>` / `up:<key>`: one key, no modifiers in front. A modifier key holds or lets go of that modifier for the taps after it; the run lets go of whatever it still holds when it ends, is aborted or is replaced.
- `wait:<ms>`: 1 to 5000.
- `hold:<mods+key>`: down for as long as the cell is pressed. All of a macro's steps or none, no `!`, at most four keys that are not modifiers. 1.5.0 and older leave the line out.
- A `!` as the first character of the first step makes the macro ask first.
- Comments: a line starting `#` or `;`, or ` ;` / ` #` after the steps. UTF-8 BOM and `\r\n` are fine. Names are at most 27 characters, case blind, the first of two with one name stands. At most 32 macros (four pages of eight) and 32 steps.
- Errors: `line N: why`, a bad line is left out, `XrMacros.errors` counts them and `.error` has the first. `xrHostLoadMacros` logs both.

## How a key reaches the host

One event a frame goes into `out[IN_KEY]` / `out[IN_KEY_MODS]` (the key slot the keyboards use), then `keyHook` -> `vrkb_type`:

| Emit | `IN_KEY_MODS` | `vrkb_type` does |
| --- | --- | --- |
| tap of `vk` with `mods` | `mods` plus `KBF_FLAG_CHORD` | holds `mods`, presses `vk`, lets go of the modifiers it brought (it never leaves one held, so no `IN_KB_MODS` bookkeeping is needed) |
| `DOWN` / `UP` | `mods` plus `KBF_FLAG_DOWN` or `KBF_FLAG_UP` | the Full keyboard's path |
| `HOLD` / `LET` | `bits` plus `KBF_FLAG_HOLD` or `KBF_FLAG_LET` | puts modifiers down / up on the host, no key |

With `[vr] type_text` a character of the keyboards has `KBF_FLAG_TEXT` in `IN_KEY_MODS` and the character itself in `IN_KEY` (`asText` in `xr/xr_keyboard.c` says when), plus `KBF_FLAG_DEAD` for a dead key. Only a down is ever text. The Full keyboard's up still comes, and `vrkb_type` drops it for a key that isn't down.

`xrHostFrame` is called from the top of `xrKeyboardFrame` (end of each input pass), so macro playback needs no hook in `xr_input.c`.

## Media keys

Six keys under the main block on both keyboards, every sheet, every map: previous `0xB1`, play/pause `0xB3`, next `0xB0`, mute `0xAD`, volume down `0xAE`, volume up `0xAF`, sent as `KB_CODE_VK + vk`. The keyboard panel is now `KB_TEX_H` 512 tall; the main block keeps its pixel layout in the first `KB_MAIN_TEX_H` 448 rows (`kbMainV`). The atlas slot moved to the bottom of the atlas (`UI_ATLAS_H` 3472); the Host sheet took its old place. Whether the Windows host passes the media VKs needs the headset check (the host may need them as extended keys: `vkExtended` in `app/main.c` does not list them).

## Sticky modifiers on Compact

`kbPress` (tap = lit for the next key, a second tap puts it out) is unchanged. `KbSticky` adds the lock: `xrKeyboardPress` calls `kbStickyPress` (a tap on a locked modifier lets it go; a press on a modifier starts its hold clock, with the hand), `compactSticky` in `xrKeyboardFrame` ticks it with the Full keyboard's hold time (`keyboard_hold_ms`), then re-lights the locked bits in `kbMods` and keeps the capitals sheet for a locked Shift. `kbMods` goes to the host as it always did (`IN_KB_MODS`), so a locked Ctrl is held down on the PC.

## Wiring (done in lane wave2-bind-wire)

The bar button, the press branch and `app:host` are in. What was asked for, as built:

1. **A bar button.** `BAR_SLOT_HOST` in `xr/core/xr_layout.[ch]` (`BAR_SLOTS` 9, its `OUT`/`LEFT` placement entries), a `BTN_CELL_HOST` face in `ui/icons.c` and `panel_bar.c`'s `FACE_CELL`, a `HOVER_HOSTBUTTON` in `furnitureHover`'s `OUTER` list, `addBarButton` in `xr_layers.c`, and `barSlotShown` in `xr_ui.c`.
2. **A press branch.** On the button: `xrHostOpen(ctx)`. A modal branch next to `updateKofiSheet`: project the ray on `ctx->hostPose` (`screenProject` as `updateExitPrompt` does), set `ctx->hostHoverZone = xrHostZone(ctx, u, v)`, on `ctx->triggerEdge[h]` call `xrHostPress(ctx, u, v, &tick)` (set `ctx->clickPending = tick`, `swallowTrigger`), and a press off the sheet calls `xrHostClose`. Add `hostOpen` to `panelUp`, to the places that list `kofiOpen` (`xr_input.c`) and to `closeAllPanels`-style resets.
3. A binding action `app:host` is the natural second way in (PLAN 4b.2), once the binding integration lane lands.

## PC VR: not offered

Version 1.1.0 took PC VR out: the VR tile before a PC's apps (flat launcher and headset list), the Host
sheet's PC VR button, the Settings page's PC VR rows, the client's exit code 12 and `mlxr-frame-tools cef`'s
`--pcvr`, `--devices` and `--apps`. The hand-off itself worked (Steam's `Apps.StreamGame(250820, client, 0)`
did start SteamVR from the PC), but the owner's test in the headset on 2026-10-30 found two things that
make it unusable here:

1. Once SteamVR is open on the PC, the Steam Frame defaults to that connection: it says SteamVR is open and
   gives it priority over everything else.
2. SteamVR cannot stream at the same time as Moonlight; having both breaks the VR environment.

Do not add it back without a way around both. PC VR games are played with Valve's Steam Link on its own,
outside this app. Old launcher configs with `mlxr/pcvr_*` keys load and the keys are dropped
(`MlxrPrefs::load` and `save`); `mlxr-frame-tools cef --probe` stays for the flat window's return after a stream
(`ShowDashboard`) and `tools/probe/doctor.py`.

