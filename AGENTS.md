# AGENTS.md

This file holds the technical detail moved out of the README, for coding agents and developers.

- Building: [docs/BUILDING.md](docs/BUILDING.md). The build runs on the Frame itself.
- Helpers: nothing that ships is Python. The Steam shortcut and art, the dock icon, the Moonlight Qt import, the SteamVR frame timing log and the Frame controller models are modes of the native `mlxr-frame-tools` (`tools/native`, C++17, no Qt), tested by `native_tools_unit`.
- Developer notes (plans, status, headset test scripts, area reports): [docs/dev/README.md](docs/dev/README.md).
- What users see, every setting and control: [docs/USER_GUIDE.md](docs/USER_GUIDE.md).
- Version history: [docs/CHANGELOG.md](docs/CHANGELOG.md); the [1.0.0 release notes](docs/RELEASE_NOTES_v1.0.0.md) describe the first release.

## What this is

A game-streaming client for the Valve Steam Frame. It plays games and the desktop from your PC on a virtual screen in SteamVR. The PC runs [Sunshine](https://github.com/LizardByte/Sunshine) or [Apollo](https://github.com/ClassicOldSong/Apollo).

It is a native Linux Arm64 program written in C, using OpenXR and Vulkan. You do not need Lepton or an Android build. The in-headset part is a port of Sean Gilleece's [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr). The flat window where you pick a PC and a game is [Moonlight](https://github.com/moonlight-stream/moonlight-qt) 6.1.0 with a few patches.

## Status

Version 1.3.3 is the current stable build. 1.0.0 was the first. It has been used on one Steam Frame (SteamOS 0.4.5 and SteamVR 2.18 at first, SteamOS 0.5.9 at 1.3.3) against one Windows PC with Sunshine and Apollo.

## What this adds to Moonlight XR

Sean Gilleece's Moonlight XR is an Android app for headsets like the Quest. This project is a native rewrite for the Steam Frame. Compared with it:

- It is a Linux Arm64 program using OpenXR and Vulkan in the Frame's own SteamVR, with no Android layer.
- Video is decoded on the Frame's Qualcomm decoder (H.264 and HEVC, and AV1 on SteamOS 0.5.10 or later) and handed to the GPU without a copy.
- Before the stream you get Moonlight's own PC list, pairing and app list (a patched moonlight-qt), shown flat in the headset, with an Artemis-style settings page.
- Apollo options are in that settings page: virtual display, resolution scale factor, custom refresh rate and clipboard sync.
- An Aspect ratio setting (4:3, 16:9, 16:10, 21:9, 32:9) with real monitor sizes, such as 3440x1440 for 21:9. The default bitrate follows the picture's pixel count, as Moonlight's does, at twice Moonlight's figure up to 150 Mbps.
- A heat guard: the headset's CPU and GPU temperatures on the stats, with 3D on the depth model run less often from 95 °C, a notice at 98 °C (repeated every 2 minutes while it stays hot), and 3D turned off at 100 °C.
- ZipDepth Full (512 x 288, the default) or ZipDepth Light (352 x 192, the same weights), or EdgePad (512 x 288, its own weights), on ncnn's Vulkan backend (fp16 where the driver has it), with the CPU path kept as a fallback.
- A Network connection setting for Wi-Fi, the Steam Frame Wireless Adapter or a USB cable, with a start bitrate for each (up to 500 Mbps). Automatic chooses by latency and drops.
- A full tenkeyless keyboard with Ctrl, Alt, Shift and Win and key repeat, next to the compact one, with a move bar, AZERTY and QWERTZ layouts and a row of media keys.
- A PC Keys sheet on the bar for keys that are awkward to reach (Esc, Win, Alt+Enter and more) and your own macros.
- Controller bindings for every button, for every app or one app, with an editor in the flat window.
- Steam Frame controller models built at install time from SteamVR's own render models, with moving buttons and sticks.
- Frame pacing ported from Moonlight on a PC, with a low-latency default.
- A texture per eye for the curved and 3D picture and the rooms, so SteamVR's size limit does not shrink them.
- An installer that adds the Steam library entry with artwork, SteamVR's per-app settings and a dock icon.
- A bug report tool that masks addresses, names and ids, and a report sheet that saves the note on the Frame.
- It builds on the Frame itself.

The rooms, 3D mode, glow and virtual surround come from Moonlight XR and are kept.

## Where the features come from

Four projects meet here. [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr) by Sean Gilleece is the in-headset app this one ports. [Moonlight](https://github.com/moonlight-stream) is the streaming client and protocol underneath. [Apollo](https://github.com/ClassicOldSong/Apollo) is a host for the PC, a fork of Sunshine with extra features; nothing of Apollo runs on the Frame, but some features here need it on the PC. [Artemis](https://github.com/ClassicOldSong/moonlight-android) is the Android Moonlight client by Apollo's author, ClassicOldSong; this client follows how Artemis asks Apollo for those features, and its Settings page follows Artemis's.

| Source | What it gives this client |
| --- | --- |
| Moonlight XR (Sean Gilleece), ported from Java and OpenGL ES to C, Vulkan and OpenXR | The flat or curved screen and its rows (distance, height, tilt, rotate, curve, size), grabbing and moving it, the bar and the cog menu. The rooms (Home Theater, Grand Cinema, Synthwave), the black void and passthrough. The glow and the picture rows (brightness, contrast, gamma, saturation, Sharpen, Supersample). 2D to 3D with the ZipDepth depth model, with Depth and Convergence. Virtual surround. Pointer mode with the ray, the dot, pointer sleep and the click sound; head aim; the hand-tracking pinch click. Gamepad mode. The compact headset keyboard. The stats window. The headset's translations into 19 languages. The logo. |
| Moonlight (moonlight-common-c, moonlight-qt 6.1.0) | The streaming protocol. The flat window: the PC list, adding a PC, pairing with a PIN, the app list, Resume and Quit, Wake-on-LAN, and the PCs and pairing imported from the Moonlight flatpak. The stream settings kept under Moonlight's own names (resolution, refresh rate, bitrate, codec, surround sound, Optimize game settings, Play audio on PC, Force software decoding, the window's language). Frame pacing and the disconnect chords. |
| Artemis (followed) | The Settings page's categories, row names and descriptions. Video frame pacing's three choices, Ultra low latency, Quick resume, the analog stick dead zone, Flip face buttons, Gamepad as mouse, stream settings profiles. How the Apollo features below are asked for. |
| Needs an Apollo host | **Use virtual display** and **Resolution scale factor**; a refresh rate with decimals such as 59.94 (**Custom...**); **Smart clipboard sync**; the PC Keys sheet's **Paste from PC**, **Send text to PC** and server commands; starting an app by its UUID; the permission part of **Check the PC before streaming**. |
| New for the Steam Frame: platform and network | A native Linux Arm64 program on OpenXR and Vulkan, decoding H.264 and HEVC, and AV1 on SteamOS 0.5.10 or later, on the Frame's hardware decoder with no copy to the GPU. **Match headset** and 72 to 144 Hz, set in SteamVR before the stream. **Network connection** (Wi-Fi, Steam Frame Wireless Adapter, USB cable, **Automatic**) with a bitrate for each, switching links when video keeps breaking up, and VPN only when the PC isn't on the local network. Reconnecting after a drop; disconnecting when the headset is off or idle. |
| New for the Steam Frame: picture and 3D | **3D source** (side by side or top-bottom from the PC), Full-size SBS, 3D edge, motion reset, depth detail, depth shape and eye balance. Sharper small text and coloured text, zoom and pan, screen presets, Bring here, Remember per app, Follow, Angular-size lock, Background dim, Glow spread, Void colour. |
| New for the Steam Frame: controls | Steam Frame controller models built from SteamVR's own files, the Gun and lightgun mode, controller bindings for every button with an editor, Click steadiness, Relative mouse, the head turning a first-person game's camera, opentrack head tracking, gyro from the headset, Bluetooth and USB gamepads passed through with rumble, gyro, touchpad and light bar, the gamepad card. The full keyboard, AZERTY and QWERTZ, media keys. The PC Keys sheet with your own macros. The Accessibility tab: pointing with the head or the eyes (experimental), Dwell click, Dot size. |
| New for the Steam Frame: menus and flat window | Notices, the Compact and Minimal stats, the battery and slow-connection badge, the first-run card, Headset language. The Settings page's Connection rows and headset rows, search and jump list, Check the PC before streaming, On start, the update check. The installer, the Steam shortcut and artwork, and the bug report tool. |

## How Apollo is detected and used

The client knows a PC is Apollo by what the PC reports about itself (its virtual display and permission fields, or its server commands), not by a version number, so a fork of Apollo that keeps those works the same way. It asks for Apollo's features with extra fields in the launch request (virtual display, scale factor, a refresh rate with decimals, the app's UUID), an HTTPS call for the clipboard, and one control-stream message for a server command.

What the user sets up on the PC is in [Setting up Apollo](docs/USER_GUIDE.md#setting-up-apollo) and [Apollo on the PC: recipes](docs/USER_GUIDE.md#apollo-on-the-pc-recipes).

## Decoding, frame pacing and textures per eye

- Video is decoded on the Frame's Qualcomm hardware decoder (H.264 and HEVC, and AV1 on SteamOS 0.5.10 or later) and handed to the GPU without a copy.
- Frame pacing is ported from Moonlight on a PC, with a low-latency default.
- The curved and 3D picture and the rooms use a texture per eye, so SteamVR's size limit does not shrink them. The Frame still holds 90 Hz at 3408 x 3408 per eye, because the app only draws the screen and its surroundings.

These points are also in the lists above; the developer notes in [docs/dev/README.md](docs/dev/README.md) have the reports for each.

## Depth model and heat guard

2D to 3D runs a depth model on the Frame's GPU (ncnn's Vulkan backend). With 3D on for minutes on the old CPU path, the Frame heated into the 90s °C and could shut down ([#6](https://github.com/simplysanatori/moonlight-xr-steam-frame/issues/6)); running the model on the GPU addresses that, and the heat guard stays on to protect the headset either way.

### ZipDepth

Two sizes of one model: ZipDepth Full, `zipdepth_512x288.ncnn.param` and `.ncnn.bin` (512 x 288), and ZipDepth Light, `zipdepth_352x192.ncnn.param` (352 x 192), which loads Full's `.ncnn.bin` (only the pooling and resize sizes differ), on ncnn's Vulkan backend with fp16 where the driver has it, with ncnn's CPU path kept as a fallback; on the CPU the model is pinned to the Frame's Cortex-A720s (CPUs 3-6), `MLXR_DEPTH_CPUS=any` to unpin. The setting is `[vr] depth_source` in `config.ini`: `zipdepth` (ZipDepth Full, the default), `zipdepth-light` (ZipDepth Light), `edgepad` (EdgePad, below), `off`, plus the test patterns; 1.4.0's `zipdepth-int8` loads as `zipdepth-light`, `midas` as `zipdepth`. It runs at 20 depth maps a second by default (`DEPTH_RATE_DEFAULT`, 5 to 45). The model is made by `tools/xr/convert_zipdepth.py` (ZipDepth's edge checkpoint, ONNX export through pnnx) and checked against the PyTorch model while it converts (`--width 352 --height 192` writes Light's `.param` and checks its weights are Full's); `depth/tools/build-ncnn.sh` builds ncnn outside the repo, with the two patches beside it (`ncnn-low-priority.patch`, `ncnn-fence-timeout.patch`).

EdgePad is Nightfall's MIT fine-tune of ZipDepth's other checkpoint, the one with the learned upsampling head (`edgepad_512x288.ncnn.param` and `.ncnn.bin`): slightly sharper depth edges than Full on most pictures. `tools/xr/convert_edgepad.py` makes it from the published ONNX file and checks it against that file.

The CPU path always runs fp32 (`MLXR_DEPTH_CPU=1` forces it; it is also the fallback when the GPU load fails). Developer switches for the depth runtime:

| Variable | Default | What it does |
|---|---|---|
| `MLXR_DEPTH_CHUNK` | 4 | How the GPU run is sliced into submissions, so the 144 Hz VR frames get the GPU in between: 4 is three milestone blobs (four submissions), 3 two, 10 or more ten (eleven submissions), 0 one submission. The milestones are blob names of the shipped exports, the same in Full and Light (`15`, `38`, `70` and so on) and others in EdgePad (`MILESTONES` in `depth/ncnn_backend.cpp`; `depth_spec` checks they fall at the same places); the `depth model ... ready` log line says how many slices it got, and a warning comes when a re-export renamed them. |
| `MLXR_NCNN_LOW_PRIORITY` | off | `1` asks for `VK_KHR_global_priority` (or the EXT) LOW on ncnn's queues (ncnn-low-priority.patch). Off by default: the slicing above already keeps the VR frames on time on Turnip. |
| `MLXR_NCNN_FENCE_TIMEOUT_MS` | 2000 | How long ncnn waits on a GPU fence before it gives up (ncnn-fence-timeout.patch); 0 waits forever. A run that fails this way counts as a GPU hang: 3D turns off with its notice, and no depth model starts again until the app restarts. |
| `MLXR_DEPTH_FP32` | off | `1` runs the GPU path in fp32. |
| `MLXR_DEPTH_THREADS`, `MLXR_DEPTH_CPUS` | | The CPU path's threads, and the CPUs the depth thread (and on the CPU path its workers) run on. |

Stopping the depth thread (the flat switch, the end of a session) waits at most 3 seconds; a thread stuck on the GPU past that is let go and frees itself if it ever ends. After 30 seconds with 3D off, the idle model hands back ncnn's pooled GPU memory; the model stays loaded so 3D comes back at once.

### Heat guard

`xr/core/xr_heat.c` reads `/sys/class/thermal/thermal_zone*` every 5 seconds on the stats tick and takes the hottest CPU and GPU zone (on the Frame, `cpu-*` and `gpuss-*`). On a desktop without those zones, nothing is read and the guard stays out of the way.

Three steps, against the hotter of the two:

1. **98 °C, notice** (`HEAT_WARN_C`, above the ease level so the depth model is eased quietly first). After two readings in a row at or above it (`HEAT_WARN_STREAK`, so 5 to 10 seconds), a toast stays up for 6 seconds (`HEAT_NOTICE_NS`): "Your headset is getting hot.", with a second line to turn off 3D when it is on, or to lower the refresh rate or turn off the glow when it is off. It repeats every 2 minutes (`HEAT_REWARN_NS`) while the headset stays that hot. Once it drops below 93 °C (5 under the warn level, `HEAT_HYST_C`) the warning is reset: the next time it gets that hot, the notice comes after the two readings instead of waiting out the 2 minutes.
2. **95 °C, ease (3D on).** At the first reading at or above 95 °C, the depth model's target rate is halved (20 to 10 maps a second). Still at 95 °C 30 seconds later (`HEAT_HOLD_NS`), it halves again, to 5, the lowest it goes. The model keeps running, so the 3D picture stays; its depth updates less often. The setting itself is not changed.
3. **100 °C, stop (3D on).** 3D is turned off, with a notice saying why. The saved 3D setting is left as it was, so the next stream starts in 3D again; the bar's 3D button turns it back on.

**Coming back.** Once the heat is under 85 °C (10 below the ease level), the rate doubles back one step every 30 seconds, 5 to 10 to 20, until it is where it was.

The guard's state (the depth cap, the notice, the count of 3D stops) is kept for the whole process: a switch to the flat window and back to VR is the same hot headset, so it does not start again at full rate.

The log has a `heat:` line for each step, and the 5-second stats line carries the temperatures. For tests, `MLXR_HEAT_LIMITS="warn,ease,stop"` moves the three levels and `MLXR_HEAT_GUARD=0` logs without acting.

## Installer internals

`./install.sh` copies the program to `~/Games/MoonlightXRNative/app`. It adds **Moonlight XR for Frame** to your Steam library as a non-Steam shortcut, with its artwork. It sets SteamVR's per-app settings for that shortcut: 90 Hz, no motion smoothing, and a render resolution of 3408 x 3408 per eye, the highest SteamVR allows (the Refresh rate in Settings can change the rate later). It also converts SteamVR's own Steam Frame controller models for the app. You can run it again at any time. The folders it writes are listed under [Files](docs/USER_GUIDE.md#files).

### FrameDrop package

The release has a `moonlight-xr-steam-frame-<version>-framedrop-linux-arm64.zip` and a `moonlight-xr-steam-frame.framedrop.json` for it. FrameDrop unpacks the zip on the Frame and adds its own library entry, which runs the `run.sh` in the zip. The first time it runs, and again after an update, `run.sh` runs `install.sh` with the Steam shortcut step turned off, so you get FrameDrop's entry and no second one from the installer, and then starts Moonlight XR through its launcher.

## Credits in detail

The README keeps a short list; [CREDITS.md](CREDITS.md) has the full list with licences and links. The old README's credits, as written:

- Built by [simplysanatori](https://github.com/simplysanatori).
- [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr) by Sean Gilleece. Every in-headset module here is a port of it: screen layout, bar and menus, rooms, 3D, virtual surround. Its logo is the base of the app icon and the Steam artwork.
- [Moonlight](https://github.com/moonlight-stream) by the Moonlight Game Streaming Project (Cameron Gutman, Diego Waxemberg, Aaron Neyer, Andrew Hennessy and contributors): [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c) for the streaming protocol, and [moonlight-qt](https://github.com/moonlight-stream/moonlight-qt) for the flat window and the host client behaviour.
- [OpenXR-SDK](https://github.com/KhronosGroup/OpenXR-SDK) from Khronos, [ncnn](https://github.com/Tencent/ncnn) for the depth model runtime, [ZipDepth](https://github.com/fabiotosi92/ZipDepth) by Fabio Tosi, KEMAR head-related transfer functions (MIT Media Lab), and Noto Sans.
- The three rooms are by Sean Gilleece / Woodford XR (CC BY 4.0).
- The Gun controller model is "[G17 Gen 5 Handgun + Olight - NSW Police Force](https://sketchfab.com/3d-models/g17-gen-5-handgun-olight-nsw-police-force-0200c248eba14385ad2bee8d4dc4e586)" by [8sianDude](https://sketchfab.com/haoliu95) (CC BY 4.0), converted and changed for the headset.

In the headset, the settings panel's About tab has a Ko-fi button for this port's page: **Open page** shows it in Steam's browser in the dashboard (see [About](docs/USER_GUIDE.md#about)).

## How this was made

I started this project and used AI (Claude: Claude Code with the Fable 5.1 and Opus 5.5 models, running on the Frame itself) to speed up development. I write, review and fix code by hand all the way through, keep the AI's work checked and reined in, and aim to keep the port as lightweight as possible. I test it on my own Steam Frame.

I had been using Moonlight to stream my PC to the Frame and wanted something like Virtual Desktop's VR environment for it, so I built a native version of Moonlight XR for the Frame. It started as a personal project for my own headset. It ended up good enough to share.

It is more than functional, and it is a starting point for anyone who wants Moonlight in a VR environment on the Frame.

## Project history and plans

It is heavily based on Moonlight XR by Gilleece. The rooms, the 2D to 3D depth mode, the menus and the virtual surround are ports of that work. The difference is that it runs natively on SteamOS instead of through Lepton. It is GPL, so take pieces for Moonlight XR or anything else.

Next steps are manual optimisation and possibly hand tracking, depending on how far the community efforts get. Developer notes are in [docs/dev](docs/dev/README.md).
