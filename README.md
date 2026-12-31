# Moonlight XR for Frame

Stream games and your desktop from your PC to a big screen on the Steam Frame. It's a native port of Sean Gilleece's [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr), and you pick your PC in a regular [Moonlight](https://github.com/moonlight-stream/moonlight-qt) window.

## What it does

- Up to 144 Hz, with 10-bit video and HDR
- Flat, curved or split screen, in one of three rooms or in passthrough
- 3D: 2D games in 3D with ZipDepth, or the PC's own 3D (SBS, Full-size SBS and Top-bottom)
- Switch between VR and SteamVR's flat theatre window, even mid-stream
- Designed around the Steam Frame controllers, with mouse and gamepad modes
- Accessibility options, including Head aim, Eye tracking and Dwell click
- Wi-Fi, plus the Steam Frame Wireless Adapter and direct connection over USB
- Ultrawide and other aspect ratios up to 32:9, in VR and in the flat window
- Steam's keyboard and [Full Keyboard](https://github.com/TaiKeid/steam-frame-full-keyboard) support (experimental)

## What I'm working on

- 3D (ZipDepth) at the full 144 Hz
- Improved foveated rendering
- Mouse and keyboard as a laser pointer, passthrough too
- Automatic SBS 3D detection
- Hand tracking

## What you need

- A Steam Frame with SteamVR, and about 250 MB free
- A PC running [Sunshine](https://github.com/LizardByte/Sunshine) or [Apollo](https://github.com/ClassicOldSong/Apollo) (a few things [need Apollo](docs/USER_GUIDE.md#setting-up-apollo))
- The PC on your network, the Wireless Adapter, or [USB](docs/USER_GUIDE.md#usb-cable)
- [Frametanium Plus](https://github.com/simplysanatori/FrametaniumPlus) to install it, or a terminal on the Frame (SSH, or Konsole from the SteamVR dashboard: Launch a program, Desktop)

## Installing

Grab `moonlight-xr-steam-frame-1.6.0-linux-arm64.tar.gz` and `SHA256SUMS` from [Releases](https://github.com/simplysanatori/moonlight-xr-steam-frame/releases), then:

```sh
sha256sum -c --ignore-missing SHA256SUMS
tar xzf moonlight-xr-steam-frame-1.6.0-linux-arm64.tar.gz
cd MoonlightXRNative
./install.sh
```

Then start **Moonlight XR for Frame** from your Steam library.

If you'd rather skip the terminal, use [Frametanium Plus](https://github.com/simplysanatori/FrametaniumPlus) or [install with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2Fmoonlight-xr-steam-frame%2Freleases%2Flatest%2Fdownload%2Fmoonlight-xr-steam-frame.framedrop.json). There's more in the [user guide](docs/USER_GUIDE.md#installing).

To update, unpack the new release and run `./install.sh` again.

## First run

Pick your PC from the list (if it's not there, press **+** and type its address). Moonlight shows a PIN: open `https://localhost:47990` on the PC, go to the PIN page and type it in. Then pick the PC again and choose an app.

If you've paired the Moonlight flatpak before, your PCs are already there.

## Controls

The controller's ray is your mouse.

| Control | What it does |
| --- | --- |
| Trigger | Left click, hold to drag |
| A, B | Right click, middle click |
| X | 3D on or off |
| Y | Keyboard |
| Thumbstick | Scroll |
| Bumpers | Back, Forward |
| Grip | Move or resize the screen |
| Right Menu | Cog menu |
| D-pad up | Recentre |
| Hold left View + left grip | Switch to gamepad and back |
| Hold Menu, View and both bumpers | Disconnect (in gamepad mode) |

Point below the screen to bring up the bar. You can remap buttons in [Controller bindings](docs/BINDINGS.md), and the [user guide](docs/USER_GUIDE.md#controllers) has the rest.

## If something's wrong

- **PC isn't listed:** make sure Sunshine or Apollo is running on it.
- **Text looks blurry:** run `./install.sh` again ([why](docs/USER_GUIDE.md#for-the-sharpest-picture)).
- **Stuttering:** lower the bitrate in **Settings**.
- **No Steam entry:** start Steam and run `./install.sh` again.

More in the [user guide](docs/USER_GUIDE.md#troubleshooting).

To report a bug, open the cog menu in the headset, go to About, Report a Problem and press **Save and zip** (or run `~/Games/MoonlightXRNative/app/bug-report.sh`). The zip lands in `~/Games/MoonlightXRNative/reports` with personal details masked ([what's in it](docs/USER_GUIDE.md#reporting-a-problem)). Have a look, then attach it to an [issue](https://github.com/simplysanatori/moonlight-xr-steam-frame/issues).

## Uninstalling

Remove **Moonlight XR for Frame** (and any **Desktop in VR**) from Steam: Manage, Remove non-Steam game from your library. Then, from the unpacked release:

```sh
MoonlightXRNative/app/mlxr-frame-tools dock-icon remove ~/Games/MoonlightXRNative/app
rm -rf ~/Games/MoonlightXRNative ~/.config/moonlight-xr "$HOME/.config/Moonlight XR Native" "$HOME/.cache/Moonlight XR Native"
```

Last, unpair the Frame on the Sunshine or Apollo web page.

## More

- [User guide](docs/USER_GUIDE.md)
- [Changelog](docs/CHANGELOG.md)
- [Building from source](docs/BUILDING.md)
- [AGENTS.md](AGENTS.md), for developers and AI agents

## Support

Moonlight XR is Gilleece's work, so please support him first: [Ko-fi: moonlightxr](https://ko-fi.com/moonlightxr).

If you'd like more Steam Frame ports, you can [buy me a coffee](https://ko-fi.com/sana748653).

## Credits

- [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr) by Sean Gilleece: the in-headset app, logo and rooms
- [Moonlight](https://github.com/moonlight-stream): [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c) and [moonlight-qt](https://github.com/moonlight-stream/moonlight-qt)
- [OpenXR-SDK](https://github.com/KhronosGroup/OpenXR-SDK), [ncnn](https://github.com/Tencent/ncnn) and [ZipDepth](https://github.com/fabiotosi92/ZipDepth) for VR and 3D
- [Gun model](https://sketchfab.com/3d-models/g17-gen-5-handgun-olight-nsw-police-force-0200c248eba14385ad2bee8d4dc4e586) by [8sianDude](https://sketchfab.com/haoliu95), CC BY 4.0

The full list with licences is in [CREDITS.md](CREDITS.md). The port itself is mine ([simplysanatori](https://github.com/simplysanatori)), under the GNU GPL v3 ([LICENSE.txt](LICENSE.txt)).

## How this was made

I started this project and used AI (Claude: Claude Code with the Fable 5.1 and Opus 5.5 models) to speed up development. I write, review and fix code by hand all the way through, keep the AI's work checked and reined in, and aim to keep the port as lightweight as possible. I test it on my own Steam Frame.
