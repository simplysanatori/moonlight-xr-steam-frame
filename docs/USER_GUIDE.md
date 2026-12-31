# Moonlight XR for Frame: user guide

For install, update and uninstall, see the [README](../README.md).

## Contents

- [How it fits together](#how-it-fits-together)
- [Installing](#installing)
- [The flat window](#the-flat-window)
- [Settings page](#settings-page)
- [In the headset: the bar](#in-the-headset-the-bar)
- [The cog menu](#the-cog-menu)
- [Accessibility](#accessibility)
- [Controllers](#controllers)
- [Moving and sizing the screen](#moving-and-sizing-the-screen)
- [Split screen](#split-screen)
- [Zoom and pan](#zoom-and-pan)
- [Rooms and passthrough](#rooms-and-passthrough)
- [3D](#3d)
- [SBS 3D](#sbs-3d)
- [Keyboards, mice and gamepads](#keyboards-mice-and-gamepads)
- [PC Keys](#pc-keys)
- [Language](#language)
- [Flat and VR](#flat-and-vr)
- [Ending a stream](#ending-a-stream)
- [Setting up Apollo](#setting-up-apollo)
- [Apollo on the PC: recipes](#apollo-on-the-pc-recipes)
- [Recommended PC settings](#recommended-pc-settings)
- [Troubleshooting](#troubleshooting)
- [Reporting a problem](#reporting-a-problem)
- [Reports](#reports)
- [Advanced: config.ini](#advanced-configini)
- [Advanced: environment variables](#advanced-environment-variables)

## How it fits together

There are two programs.

- **The flat window** is Moonlight 6.1.0 with patches. SteamVR shows it as a flat screen in the headset. You pick a PC and an app here, and change the stream settings.
- **The VR client** (`moonlight-xr`) starts when you select an app. It decodes the stream and draws it in the headset. It has its own bar and cog menu for the screen, rooms, 3D and the pointer.

When the stream ends, the VR client closes and the flat window comes back.

## Installing

The basic install is in the [README](../README.md#installing). This section has the rest.

### Install options

`./install.sh --help` lists its options. You can run it again at any time.

From 1.1.0 on, releases also carry the same files as a `.zip` (`moonlight-xr-steam-frame-<version>-linux-arm64.zip`). [Frametanium Plus](https://github.com/simplysanatori/FrametaniumPlus) installs the release from the `.tar.gz` and runs `install.sh` without a terminal. FrameDrop uses its own zip (see [Installing with FrameDrop](#installing-with-framedrop)). If Steam is not running then, the files are installed and the Steam shortcut is skipped; the installer says so (the last lines of its output, and `~/Games/MoonlightXRNative/install.log`), and running `install.sh` again with Steam up adds it.

The icon in the SteamVR dock stays grey until Steam has been restarted once after the first install.

To update, download the new tarball, unpack it and run `./install.sh` again. Your settings, your pairing and the Steam shortcut are kept.

### Installing with FrameDrop

[FrameDrop](https://framedropvr.com) can install this too: [Install with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2Fmoonlight-xr-steam-frame%2Freleases%2Flatest%2Fdownload%2Fmoonlight-xr-steam-frame.framedrop.json). FrameDrop adds its own library entry, and you get no second one from the installer. Nothing else is needed; pair with your PC as usual.

### Desktop in VR shortcut

To get a second shortcut, **Desktop in VR**, that opens your PC's Desktop in the headset straight away, run `./install.sh --desktop-shortcut` after you have streamed once from the flat window. It uses the PC you streamed from last (or the only one); `--desktop-pc "PC name"` picks another. When the stream ends, that shortcut closes. More under [Opening a stream by itself](#opening-a-stream-by-itself).

### For the sharpest picture

Keep SteamVR's render resolution for Moonlight XR at **3408 x 3408 per eye**, the highest SteamVR allows on the Frame. It makes a visible difference to text. Set it in SteamVR Settings, Video, **Per-application video settings**, Moonlight XR for Frame, **Render resolution**: Custom, set so the slider is at its maximum and the figure under it reads 3408 x 3408. The installer sets this for you; a lower figure (SteamVR's default for the Frame is lower) makes small text blurry. The Frame still holds 90 Hz at this size, because the app only draws the screen and its surroundings. To check what is in effect, `moonlight.log` says `curved picture: projection layer 3408x3408 per eye` near the start of a stream.

### Files

| What | Where |
| --- | --- |
| Program | `~/Games/MoonlightXRNative/app` |
| Headset settings, pairing keys, saved PCs | `~/.config/moonlight-xr` (`config.ini`, `hosts.ini`, `client.pem`, `client.key`, `servercerts/`; `config.keep.ini` while **Mouse switching** is off, a copy that keeps it if an older version saves `config.ini`) |
| Controller bindings, PC Keys macros, your own controller models | `~/.config/moonlight-xr` (`bindings.ini`, `macros.ini`, `models/`) |
| Flat and VR: Start streams in, Flat window, where the last stream was | `~/.config/moonlight-xr/flatvr.ini` (`flat-running` next to it while a stream shows in Flat) |
| Flat window settings and PC list | `~/.config/Moonlight XR Native/Moonlight XR Native.conf` |
| Logs | `~/Games/MoonlightXRNative/moonlight.log`, `moonlight-launcher.log`, `moonlight-console.log`, `vrtiming.log`, `install.log`; with Stats on, `perf-<date>-<time>.csv` next to `vrtiming.log` |
| Bug reports | `~/Games/MoonlightXRNative/reports` |

The installer changes nothing outside these folders, the Steam shortcut and SteamVR's settings for that shortcut.

The logs keep your PC's name and addresses, so you can check your own network. Do not post them as they are. Use the zip from `bug-report.sh` instead (see [Reporting a problem](#reporting-a-problem)).

## The flat window

It works like Moonlight on a PC.

| Screen | What you do there |
| --- | --- |
| PC list | Your PCs. A PC on the same network appears by itself. The **+** button (Add PC manually) adds one by address. Select a PC to pair with it or to open its apps. |
| Pairing | Moonlight shows a PIN. Type it on the Sunshine or Apollo PIN page (`https://localhost:47990` on the PC). The dialog closes when pairing is done. |
| App list | The apps your PC offers. Select one to start it. An app's menu has **Launch in VR** and **Launch in Flat** (see [Flat and VR](#flat-and-vr)), or **Resume in VR**, **Resume in Flat** and **Quit Game** while the app is running. With **Flat window** off it has **Launch Game** or **Resume Game** instead. **Stream settings profile...** opens the [Stream profiles](#stream-profiles) page for that app. **Favourite** in the menu moves an app to the front, see [Favourites and recent apps](#favourites-and-recent-apps). |
| Settings | The cog at the top. See [Settings page](#settings-page). |

With a gamepad (in Game Mode the Steam Frame controllers count as one, through Steam Input):

| Control | In the flat window |
| --- | --- |
| D-pad, left thumbstick | Move from one item to the next (a PC, an app, a row of Settings). The page follows, so the item with the focus stays on screen. In a list that opens from a row (the choices of Video resolution, for example) up and down move through the list, which scrolls with them; past its last entry they go on to the dialog's buttons. On a slider, left and right move it (the Video bitrate by 5 Mbps a press). |
| Right thumbstick | Scrolls the page you are on (the PC list, the app list, the Settings page) up and down; not while the window is docked in the SteamVR dashboard, which keeps that input, so undock it first. The further you push it, the faster it scrolls; a light touch does nothing. With a list dialog open it scrolls that list. When you let go and the item you had was scrolled away, the first item in sight takes the focus, so the next press carries on from what you see. |
| A | Select, or switch a Settings row. |
| B | Back, or close a dialog. |
| X | An app's menu (Launch or Resume, Quit, Stream settings profile..., Favourite). |
| Y, Menu | Settings. |

While a stream starts, the window shows a tip: "Tip: Press Start+Select+L1+R1 to disconnect your session". With no gamepad connected it names Ctrl+Alt+Shift+Q instead.

In the headset, the Moonlight XR logo with "Connecting to *PC name*..." under it hangs in front of you from the moment a stream is the picture's source until the first frame arrives, then fades out over about a third of a second. It shows again, as "Reconnecting...", while the headset reconnects after a dropped link (see When the connection drops). It has no setting and is not shown once a picture is there.

In the headset (Game Mode) the window is drawn 1.5 times larger than on a desktop, so the text is easier to read. Set `MLXR_LAUNCHER_SCALE` to change it, for example `MLXR_LAUNCHER_SCALE=1.25`. It takes 1.0 (no scaling) to 2.5. On a desktop the window is not scaled.

The **Help** button (the question mark at the top) opens this project's readme: <https://github.com/simplysanatori/moonlight-xr-steam-frame#readme>. In Game Mode it opens in Steam's browser (`steam steam://openurl/...` on the Frame), which SteamVR shows in the dashboard; on a desktop it is your normal browser.

If you used the Moonlight flatpak on the Frame before, its PC list and pairing are copied the first time the flat window starts. The flatpak's own files are not changed.

### Updates

Once a day at most, the flat window asks GitHub for this project's latest release (`api.github.com`, nothing else). When it is newer than the installed version, an update button (the round arrow icon) appears at the top, with "Update available for Moonlight XR for Frame: Version N" for a few seconds; it opens the release page, in Steam's browser in Game Mode. Nothing is downloaded or installed: update as under "Update" in the readme. No information about you, the headset or your PCs is sent, and if GitHub cannot be reached nothing is shown (`moonlight-launcher.log` has one `MLXR_LAUNCHER_UPDATE: check failed` line). Between checks the last answer is used. Turn it off with **Check for updates** (General settings).

### Favourites and recent apps

**Favourite** in an app's menu puts a star on it and moves it to the front of the app list. The last five apps you streamed come next, newest first, with a clock on them. The rest stay in alphabetical order. An app counts once its stream has shown in the headset. Each PC has its own favourites and recent apps, and deleting the PC deletes them. They aren't in **Back up settings**.

### Apps of a PC that is asleep

**View All Apps** in an offline PC's menu shows the apps and box art saved the last time it was online. Pick one, select **Yes**, and the PC is woken with Wake-on-LAN. The app starts once the PC answers. **Cancel** stops waiting, and after 2 minutes it gives up. The PC has to be set up for Wake-on-LAN. If its MAC address isn't saved, turn the PC on yourself while it waits.

### What's New

The page button at the top of the PC list, or **What's New** in Settings (Misc), shows the changes in this version. It has a dot until you open it. It never opens by itself.

### Test Stream

**Test Stream** in a PC's menu finds video settings for that PC on the connection you are on. It opens Desktop on the PC and streams it with one setting after another for about 90 seconds, with no picture or sound on the headset, then closes it. If an app is already running on the PC, the test does not start. **Cancel**, or leaving the page, ends it and closes Desktop.

It shows up to three results: **Lowest Latency**, **Balanced** and **Best Picture**. **Apply** writes one to the video settings, or to the stream profile the PC uses. If nothing ran well enough, it says whether the network, the headset's decoder or the PC was the limit.

A still desktop sends little video. A result the PC never sent enough for says "Not proven" with what it did send. Play a video on the PC during the test for a better answer. The PC's own sound is left as it is.

### Opening a stream by itself

**On start** (General settings) makes the flat window start a stream as soon as it opens and the PC answers, as if you had selected the app: **Last PC's Desktop** (the Desktop app of the PC you streamed from last) or **An app** (choose it in **App to open on start** from the apps of your PCs). The default is **Nothing**. It waits up to 2 minutes for the PC (and wakes it, as Moonlight's own command line does), then gives up quietly. If another app is already running on that PC, it does not start, so nothing of yours is quit. When the stream ends you are back in the PC list. `moonlight-launcher.log` has `MLXR_LAUNCHER_ONSTART:` lines for each step.

The installer can add a second Steam shortcut, **Desktop in VR**, that goes straight to the Desktop: `./install.sh --desktop-shortcut` (see [Desktop in VR shortcut](#desktop-in-vr-shortcut)). It runs `moonlight-xr-launcher.sh stream "PC" "Desktop"`, Moonlight's own command line. The flat window shows "Establishing connection to PC..." and closes when the stream ends. The PC is the one you streamed from last, or the only one, or `--desktop-pc "PC name"`. Run the installer again with another `--desktop-pc` to change it, or edit the shortcut's launch options in Steam.

## Settings page

The page has the categories below, in this order. A greyed row shows "Not available:" and the reason. Settings are saved when you leave the page.

### Search and jump list

The top of the page has a **Search settings** field and a row of buttons, one for each category.

- Type in the field and the page shows only the settings whose name, value or description has every word you typed, and the categories they are in. A category's name finds all its settings (for example `audio`). Case does not matter. The cross next to the field, or Esc, clears it and the whole page is back. "No setting matches" means nothing has all the words.
- A category button scrolls the page to that category and puts the focus on its first setting, so a gamepad carries on from there. A button disappears while the search leaves its category empty.
- Each category heading has an arrow at its right that goes back to the top of the page and the search field.

### Connection

| Setting | Options | Notes |
| --- | --- | --- |
| Network connection | **Automatic**, **Wi-Fi (*network name*, *band*)**, **Steam Frame Wireless Adapter (6 GHz)**, **USB cable** | Automatic (the default) tries every link that is there when a stream starts (Wi-Fi, the adapter and a USB cable, see [USB cable](#usb-cable)) and uses the one with the lower latency and the fewer losses. It sends about 15 short probes down each link (about a second in all) and gives each link a score in milliseconds, lower is better: the median round trip, plus the jitter, plus how far the slowest probes run above the median, plus 50 ms for every probe that failed, plus a penalty from the last stream on that link. That penalty applies when the last stream lost more than 0.5 percent of its frames on the network: 20 ms for each percent, at most 150 ms. A link with no history gets no penalty. The lowest score wins. When two scores are within 3 ms of each other, the stronger signal and faster link rate break the tie, and Wi-Fi wins a tie after that. Signal and link rate no longer decide on their own. A link that does not answer is never used. The client keeps the last stream's numbers for each link in `netpath-history.ini` next to `config.ini` (frames received, frames lost, jitter, round trip and the time; no addresses or names). It writes them when a stream ends, after at least 500 frames. Delete the file to forget them. History older than 14 days is ignored. Wi-Fi streams over your home network. The adapter option streams over the Steam Frame Wireless Adapter plugged into your PC. The USB cable option streams over a USB data cable between the headset and your PC. Before it tries the adapter, the client checks that the adapter is there: the headset's own adapter network (`wlanap`) must be up and your PC must be connected to it. With no adapter found, Automatic uses Wi-Fi without trying the adapter, and if you chose the adapter the client uses Wi-Fi and shows a notice in the headset ("Steam Frame Wireless Adapter not reachable (no adapter found: ...). Using Wi-Fi."). If the chosen link does not answer, the client uses the other one and says so in the headset. The Steam Frame Wireless Adapter can have worse latency than a good 5 GHz network. Automatic measures latency and drops on each link before it chooses, so do not assume the adapter wins. |
| Use VPN only when the PC isn't on the local network | **On**, **Off** | On (the default). When your PC also has a VPN address, the headset uses it only when the PC does not answer on the local network. **Off**: whichever address answers best. See [Streaming through a VPN](#streaming-through-a-vpn). It is `vpn_only_away` in `config.ini`'s `[stream]` section. |
| Video bitrate | 0.5 to 500 Mbps | The stream's bitrate, and what **Same as above** in the four rows below it means. The default is twice Moonlight's own default for the size and rate you pick under Video settings: 98 Mbps at 1440p and 90 Hz, 113 Mbps at 1440p and 120 Hz, 124 Mbps at 1440p and 144 Hz, 49 Mbps at 1080p and 90 Hz, 80 Mbps at 1440p and 60 Hz. With Match headset it is the 90 Hz figure. It is set again to this value whenever you change the resolution or the refresh rate, and the default itself tops out at 150 Mbps (4K). The slider goes up to 500 Mbps, for a good 5 GHz Wi-Fi or a wired link: drag it in 0.5 Mbps steps, or press left and right (d-pad or left stick) for 5 Mbps steps. **Custom bitrate** (under Video settings) types the same figure in Mbps. There is no "Unlock bitrate" switch: up to 500 Mbps is always allowed, also with a configuration saved by an older version. When a row below replaces this bitrate on a connection, this row's description says so ("The rows below replace it: ..."). Whether the PC sends that much is up to the PC: see [Recommended PC settings](#recommended-pc-settings). |
| Bitrate over Wi-Fi | **Same as above**, 10 to 500 Mbps, **Custom...** | The bitrate a stream starts with when it goes over Wi-Fi. **Same as above** uses the Video bitrate. The row opens a list; **Custom...** takes any figure from 0.5 to 500 Mbps. See [Bitrate for each connection](#bitrate-for-each-connection). |
| Bitrate over the Steam Frame Wireless Adapter | the same | The same for the Steam Frame Wireless Adapter. |
| Bitrate over a wired network | the same | The same for a wired network (the headset on ethernet). |
| Bitrate over the USB cable | the same | The same for the [USB cable](#usb-cable). |
| Reconnect for longer | **Off**, **On** | Off (the default). After a lost connection the headset tries to reconnect twice, within ten seconds. With **On** it tries eight times over about a minute. See [When the connection drops](#when-the-connection-drops). It is `reconnect_longer` in `config.ini`'s `[stream]` section. |
| Wake the PC while reconnecting | **Off**, **On** | Off (the default). Sends the PC a Wake-on-LAN packet once, when the first try to reconnect gets no answer. Greyed with Reconnect for longer off. The PC has to be set up for Wake-on-LAN. It is `reconnect_wake` in `config.ini`'s `[stream]` section. |
| Full-frame requests after lost video | **No limit**, **250 ms**, **500 ms**, **1 s**, **2 s** | 500 ms (the default). When video is lost and the PC's quick repair does not come, the headset asks the PC for a full picture (an IDR frame). A full picture is large: asked for again while the Wi-Fi is still losing packets, it lands in the same bad moment and makes the freeze longer. This is the least time between two such requests of the headset's own. Pressing the row steps through the choices. It is `rfi_idr_ms` in `config.ini`'s `[stream]` section. |
| Switch network when video keeps breaking up | **Off**, **On** | Off (the default). With **On** and Network connection on **Automatic**, a stream that keeps losing video on its link moves to another link. See [Switching links when video keeps breaking up](#switching-links-when-video-keeps-breaking-up). It is `failover` in `config.ini`'s `[stream]` section. |
| Video loss before switching | **1.5 s**, **3 s**, **5 s**, **8 s** | 3 s (the default). How much lost video within ten seconds makes the stream switch links. Tapping the row steps through the choices. Greyed while the switch above is off. It is `failover_burst_ms` in `config.ini` (500 to 9000 ms). |

### Switching links when video keeps breaking up

The client picks one link when a stream starts, and the PC sends the video to that one address, so it cannot use two links at once. A link that measured well at the start can still go bad later, for example the 6 GHz link in one corner of the room. With **Switch network when video keeps breaking up** on, the client watches for this. When the video has lost 3 seconds (or what you set) within the last 10 seconds, it looks at what it measured on the other links when the stream started. It moves the stream only if all of this holds:

- Network connection is **Automatic**. A link you chose yourself is never left.
- Another link was there at the start and answered the probe: the Steam Frame Wireless Adapter with a station connected, Wi-Fi, or a USB cable that was plugged in. A link that was not there is never used.
- That link scored clearly better than the current link, at least 15 ms lower, where the current link's score includes what its recent losses cost (20 ms for each percent of frames lost, at most 150 ms). So a link with a worse round trip, such as the adapter against a good 5 GHz link, wins only because the current link is really losing frames; it does not win on its name.
- The stream has run for at least 20 seconds and the last switch was at least 5 minutes ago, so it cannot flap between two bad links.

Then the client writes `network path: switching from Wi-Fi to Steam Frame Wireless Adapter after 3450 ms of loss` to `moonlight.log`, shows a notice with the new link's name (the Notices setting decides whether you see it), and reconnects like after a dropped connection: the room, the screen's place and the 3D state stay, the PC resumes the same app, and the picture is back in a few seconds. The loss burst it left is written to the log with `network path switched from X to Y` at its end. The link it left is tried again only at the next stream start, when Automatic measures every link again. If the new link does not answer, the client falls back to whatever answers, and no new switch is tried for 5 minutes. It is off by default because it has not been measured on the Frame yet.

A switch disconnects for a moment, and a PC set to end the app when its last client leaves ends the game with it (see [PCs that end the app when you disconnect](#pcs-that-end-the-app-when-you-disconnect)). On a PC not yet seen keeping the app, the switch's notice says "Switching to Steam Frame Wireless Adapter. A PC set to end the app on disconnect will close it". Once the headset has seen that PC end that app twice, it does not switch: it says "Video keeps breaking up. Not switching networks: this PC would end the app" once in the stream, and `moonlight.log` says `network path: staying on ...`.

### Streaming through a VPN

A VPN (Tailscale, WireGuard, ZeroTier or similar) lets the headset reach your PC from another network. On the PC's own network the VPN address answers too, but a stream through it is worse than one over the local network: it can drop audio and frames. So the headset treats two kinds of address differently. A VPN address is one in `100.64.0.0/10`, one in `fd7a:115c:a1e0::/48`, a loopback address such as `127.0.0.1` (a local port forward), or one reached through a VPN network interface (a name starting with `tailscale`, `wg`, `tun`, `tap`, `zt` or `utun`). Every other address is local: Wi-Fi or ethernet, the Steam Frame Wireless Adapter, the USB cable.

**Use VPN only when the PC isn't on the local network** (Settings, Connection; on by default):

- **On**: when a stream starts the headset tries every address it knows for the PC. If the PC answers on a local address, that one is used and the VPN address is ignored. Only when no local address answers is the VPN address used. **Switch network when video keeps breaking up** never moves a stream from a local link to the VPN.
- **Off**: whichever address answers best is used, VPN or not.

To give the headset your PC's VPN address: connect the VPN on the PC and on the headset, then in the flat window press **+** (Add PC manually) and type the PC's VPN address. Moonlight recognises the PC you already paired. Start one stream from the flat window, and the headset keeps the address with the PC (in `~/.config/moonlight-xr/hosts.ini`, under `extra_addresses`, where you can also add it by hand, commas between addresses).

The PC's local address is learned by itself the first time the PC answers on the local network, and addresses are only ever added, never removed.

`moonlight.log` says which was used, on a line beginning `network path:`, for example `the PC answered on the local network (Wi-Fi 192.168.1.10); its VPN address 100.64.0.5 is not used`, or `the PC did not answer on the local network; using its VPN address 100.64.0.5`. A stream over a VPN address is not counted in the per-link history (`netpath-history.ini`).

### Bitrate for each connection

A stream's bitrate cannot be changed once it is running (Apollo and Sunshine take it only when the stream starts), so the one moment to choose it is the start. The client already knows which link a stream will use at that moment, after Automatic has decided, so each link can have its own starting bitrate: a lower one for a Wi-Fi that drops frames above 60 Mbps, a higher one for the adapter or the cable.

- Set it in Settings, Connection, under the Video bitrate slider: one row each for Wi-Fi, the Steam Frame Wireless Adapter, a wired network and the USB cable. **Same as above** (the default) means that link uses the Video bitrate just above, or the bitrate the flat window passes.
- A link's own bitrate replaces that bitrate only when a stream goes over that link. When the client did not choose the link (a stream started by a direct address, or a probe that found nothing), no link is known and the Video bitrate is used.
- The values are held to 0.5 to 500 Mbps, the same range as the Video bitrate and Custom bitrate, and every row shows its figure the same way, in Mbps. In `config.ini` they are `bitrate_wifi`, `bitrate_adapter`, `bitrate_wired` and `bitrate_usb` in the `[stream]` section, in kbps; 0 is Same as above.
- The log has one line at the start of every stream that says the bitrate and where it came from, for example `stream bitrate: 300000 kbps (300 Mbps) over Wi-Fi, from the flat launcher's Video bitrate (--bitrate)` or `stream bitrate: 60000 kbps (60 Mbps) over the USB cable, from config.ini [stream] bitrate_usb (Bitrate over the USB cable)`; the `starting stream` line after it repeats the source. The flat window's log (`moonlight-launcher.log`) has `hand-off bitrate: --bitrate ... kbps from the Settings page's Video bitrate` (or the stream profile in force) and any connection row that replaces it. The Stats overlay in the Compact style shows the rate it started with beside the rate arriving ("54 of 98 Mb/s"), and the full style's stream line says `bitrate set` and the number in kbps.
- A link that is rated higher than the connection can carry will drop frames; the slow connection badge and the loss figure in the Stats overlay show it. Lower that link's row and try again.

### USB cable

A USB data cable between the headset's USB-C port and your PC carries the stream with no radio in between. It avoids Wi-Fi interference and the packet loss the adapter showed at high bitrates. It has not been measured in the headset yet; the notes below say what is expected.

What you need:

- The headset in developer mode. The headset only creates its USB network in developer mode.
- A USB data cable, not a charge-only one, from the headset to a USB port on the PC.
- On the PC, Windows 11 sets up the network adapter by itself. The first time, set that network to **Private** (Settings, Network and Internet, the new Ethernet adapter, Network profile type) so the firewall lets the headset in, and check that Apollo or Sunshine is allowed through the firewall on it. The headset gives the PC an address on a small private network of its own; there is no internet on it and Windows will say so.

How to use it:

- Choose **USB cable** in Settings, Connection, Network connection, or leave **Automatic**. Automatic probes the cable like the other links and uses it when its score is the lowest, which it normally is. The row says whether a cable is detected; it looks again every 10 seconds, so you can plug the cable in after starting the app.
- The same choice in `config.ini` is `network_path = usb` in the `[stream]` section. On the command line it is `--network usb`, and `MLXR_NETWORK=usb` overrides both.
- If you choose USB cable and no cable is there, the stream uses the other link and the headset shows a notice, for example "USB cable not reachable: Using Wi-Fi". Why it was not reachable (no cable, or the PC not answering on it) is in `moonlight.log`.
- Pulling the cable out during a stream is a lost connection: the headset tries to reconnect twice, or for about a minute with **Reconnect for longer** (see [When the connection drops](#when-the-connection-drops)), before the flat window comes back. `moonlight.log` has `USB cable link lost`.
- Power: over the cable the headset draws from the PC's USB port, which gives far less than the headset uses while streaming, so the battery may still drain slowly. Whether a hub with USB Power Delivery pass-through fixes that has not been tested.

If the cable is never used, see Troubleshooting. The developer notes (`docs/dev/reports/usb-cable.md`) have the details.

### Stream profiles

A profile is a saved copy of the stream settings on this page, with a name. It holds Network connection, the bitrates (with the one for each connection), Reconnect for longer, Wake the PC while reconnecting, Offer a lower bitrate and Full-frame requests after lost video, the resolution, the refresh rate, frame pacing, Ultra low latency, the virtual display and its Resolution scale factor, Picture shape, the 3D rows (with Swap eyes, the eye balance and where the 3D comes from), Surround sound configuration, the gamepad's dead zones, trigger thresholds, stick responses, trackpad and left and right rumble strength, Flip face buttons, Enable rumble, Lightgun mode, Gyro from the headset, Gyro as mouse, Gamepad as mouse and its scroll stick, When a gamepad is connected, Controllers start as, Motion aim with its speeds, acceleration and dead zone, Pointing controller, Type as text, Scroll speed, Stick mouse speed, the forward/back mouse buttons, Optimize game settings, Play audio on PC, Smart clipboard sync, stats, notices, the disconnect times, the codec, full range and software decoding. For example a desktop profile at 1080p and 60 Hz, and a game profile at 1440p and 120 Hz with Apollo's virtual display. The other rows aren't in a profile, such as Split screen, SBS 3D notice, Depth model, the sharpening and picture rows, 10-bit video and HDR, Virtual surround, the microphone, Mouse mode, Motion aim controller, Grips in gamepad mode, the room's look (background dim, void colour, glow spread), the headset keyboard layout, Show controllers, Quick resume, Enable full screen, Language and Check the PC before streaming.

The **Profiles** row (or **Stream settings profile...** in an app's menu) opens the Stream profiles page:

- **Save the settings now in force as a profile** asks for a name and saves the page's settings as they are. Set the Settings page the way you want the profile first. "Default" cannot be a name: it means the Settings page itself.
- Select a profile for **Use for** (the PC or app chosen below), **Rename...**, **Duplicate**, **Update from the settings in force now**, **Load into the Settings page** (its values become the page's own, saved), **Start streams in** or **Delete...**.
- **Start streams in** makes every stream of the profile open in **VR** or in **Flat**. **As on the Settings page** (the default) uses the Settings page's own row. It isn't a copy of that row, so Update and Load leave it alone. It's shown with Flat window on. See [Flat and VR](#flat-and-vr).
- **PC**, **App** and **Profile for ...** choose which profile a PC uses for every app, or one app uses. **Default (the Settings page's settings)** takes it away. An app's own profile wins over its PC's. The **In use** list shows every PC and app that has one; select a line to change it. Opened from an app's menu, the page starts on that PC and app.

When a stream starts, the profile of the app, or else of its PC, is in force for that stream: the flat window passes its values to the VR client, and writes the headset's settings it holds into `config.ini` for the stream. When the stream ends, the Settings page's own values are back and `config.ini` is as it was; a headset setting you changed in the cog during the stream keeps your change. If the flat window is closed or killed during a stream, `config.ini` is put back the next time it starts. `moonlight-launcher.log` has `MLXR_LAUNCHER_PROFILE: using <name> for <PC> / <app>` for each stream. An app with its own place from **Remember per app** keeps the 3D on or off, the depth and the convergence it had, over its profile's; **Forget** on the Screen tab clears them. With **Look per app** on, only the on or off is kept that way: what you changed in the headset for that app comes first, then its profile, then the Settings page, so a profile's 3D depth isn't used in an app whose depth you set yourself, and the rest of the profile is. A PC and an app are matched by name, case ignored, as the headset matches its per-app bindings. A stream started from the command line (`moonlight-xr-launcher stream PC App`) uses the profile too, over the command line's own options.

### Video settings

| Setting | Options | Default |
| --- | --- | --- |
| Aspect ratio | Standard (4:3), Widescreen (16:9), 16:10, Ultrawide (21:9), Super Ultrawide (32:9) | Widescreen (16:9). The shape of the picture, and the sizes Video resolution lists. A wider shape makes the screen in the headset wider at the same height; 4:3 makes it narrower. Changing it picks that shape's size nearest the height you had. |
| Video resolution | The Aspect ratio's sizes, then Custom... | 1440p (2560x1440). Each shape lists real monitor sizes, named by their height. 4:3: 480p (640x480), 600p, 768p, 960p, 1200p, 1536p (2048x1536). 16:9: 360p, 480p, 720p, 1080p, 1440p, 4K. 16:10: 800p (1280x800), 900p, 1050p, 1200p, 1600p, 2400p (3840x2400). 21:9: 1080p (2560x1080), 1440p (3440x1440), 1600p (3840x1600), 2160p (5120x2160). 32:9: 1080p (3840x1080), 1440p (5120x1440), 2160p (7680x2160). Sizes wider than 4096 are greyed with Prefer H.264, since H.264 stops there. **Custom...** asks for any width x height and keeps the Aspect ratio it was typed under. |
| Refresh rate | **Match headset**, 144 Hz, 120 Hz, 90 Hz, 72 Hz, 60 Hz, 30 Hz, Custom... | Match headset. It uses the rate SteamVR runs the headset's display at for this app: 90 Hz unless you changed it in SteamVR's settings. The app also measures the rate the headset really runs at once the stream is up. If SteamVR reported an old rate when the app started, or moves the rate while you stream, the stream stays as it is and a notice says "Headset at 144 Hz, stream at 90 fps: start the stream again to match". Only a switch from Flat to VR can reconnect by itself, see Match rate in VR [below](#audio-gamepad-input-host-general-ui). Pick 72, 90, 120 or 144 Hz here to choose the headset's rate: when the stream starts, the launcher sets that rate in SteamVR's per-app video settings for this app, and the stream runs at it. 120 and 144 Hz need the stream and your PC to keep up: the PC has to render and encode that many frames a second, and the network has to carry the higher bitrate. The stream never goes above the rate the headset runs at, 144 Hz at most. If SteamVR still runs the app at its old rate, the stream uses that rate and the toast says "Headset at 90 Hz, not 144: set 144 Hz for this app in SteamVR"; set it there and start the stream again, or start the app again. Custom takes values such as 59.94 and needs Apollo. |
| Split screen | Off, Two, Three, Wide centre | Off. Shows the picture as separate screens in the headset. See [Split screen](#split-screen). |
| Video frame pacing | Prefer lowest latency, Balanced, Prefer smoothest video | Balanced. Lowest latency shows the newest frame at once; smoothest shows every frame in turn, a frame or two later. |
| Ultra low latency (experimental) | on, off | off. Runs the network and decoder threads at realtime priority. |
| Use virtual display | on, off | off. Needs Apollo. Apollo makes a display that matches the stream. |
| Resolution scale factor | 20 to 200 % | 100 %. Needs Apollo. The virtual display is made this much of the stream's size. |
| Custom bitrate | 0.5 to 500 Mbps | The Video bitrate (Connection), typed in. |
| 3D | on, off | on. This is the 3D switch; the bar's 3D button and the headset's 3D tab change it too. See [3D](#3d). |
| 3D source | Depth model, SBS from the PC, Top-bottom from the PC | Depth model. Press to step through them. See [SBS 3D](#sbs-3d). The headset's 3D tab has the same row. |
| Full-size SBS | on, off | off. On: the PC's pair has a full picture per eye (3840x1080 for two 1920x1080 eyes). Off: half-size, both eyes squeezed into one 1920x1080 frame. Greyed with the depth model. |
| Swap eyes | on, off | off. For an SBS or Top-bottom picture with the right eye first. Greyed with the depth model. In `config.ini`: `[3d] swap_eyes`. |
| SBS 3D notice | on, off | off. Shows a notice, once a stream, when 3D is off and the picture looks like SBS or Top-bottom 3D. See [SBS 3D](#sbs-3d). In `config.ini`: `[3d] pair_notice`. |
| Depth model | ZipDepth Light, ZipDepth Full, EdgePad, Off (2D only) | ZipDepth Full. All run on the GPU, fp16 where the driver has it: Full and EdgePad at 512x288, Light at 352x192 (about a third less GPU time per depth map, coarser depth edges). EdgePad: see [3D](#3d). Greyed with SBS or Top-bottom. The headset's 3D tab has the three models too. In `config.ini`: `[vr] depth_source`. |
| 3D depth | 1 to 100 | The depth model's own value. The headset's 3D tab calls it Depth. Greyed with the 3D off, and with SBS or Top-bottom as the 3D source. |
| 3D convergence | 0 to 100 | 50. Greyed with the 3D off. With SBS or Top-bottom it moves the two halves apart or together. |
| 3D edge | 0, 25, 50, 75, 100 (press to step) | 0. See [3D](#3d). Greyed with the 3D off. |
| 3D motion reset | Off, 5, 10, 20, 30 % (press to step) | Off. See [3D](#3d). Greyed with the 3D off. |
| Steady depth | on, off | off. See [3D](#edges). Greyed with the 3D off, and with SBS or Top-bottom. In `config.ini`: `[3d] steady_depth`. |
| 3D depth detail | 50 to 200 % (press to step) | 100 %. See [3D](#3d). Greyed with the 3D off. |
| 3D depth shape | 50 to 200 % (press to step) | 100 %. See [3D](#3d). Greyed with the 3D off. |
| 3D eye balance | Right eye 100 %, 50 %, Even, Left eye 50 %, 100 % (press to step) | Even. See `[3d] eye_balance` under [Advanced: config.ini](#advanced-configini). Greyed with the 3D off. |
| Sharpen | Off, Normal, Quality | Normal. In `config.ini`: `[display] sharpening`. |
| Supersample | Off, Normal, Quality | Normal. Not used while the 3D is on. In `config.ini`: `[display] supersampling`. |
| Sharper small text, Sharper coloured text | on, off | on, on. On a curved or 3D screen. In `config.ini`: `[display] picture_filter`, `chroma_from_luma`. |
| Picture brightness, contrast, gamma, saturation | -50 to 50; 50 to 150 %; 0.50 to 2.00; 0 to 200 % | 0, 100 %, 1.00, 100 %. In `config.ini`: `[vr] picture_brightness`, `picture_contrast`, `picture_gamma` (hundredths), `picture_saturation`. |

The stream never goes above the headset's rate, so the page has no "Unlock all possible frame rates" row.

### Audio, gamepad, input, host, general, UI

| Setting | Options | Default |
| --- | --- | --- |
| Surround sound configuration | Stereo, 5.1 surround sound, 7.1 surround sound | Stereo. 5.1 and 7.1 are mixed down to stereo unless Virtual surround places them around you. |
| Adjust analog stick dead zone | -20 to 20 % | 0 %. Above 0 it is also the dead zone of the Frame controllers in gamepad mode, which use 7 % at 0. |
| Flip face buttons | on, off | off. Swaps A/B and X/Y. |
| Back button as Guide (Gamepad) | on, off | off. In the headset's gamepad mode the View (Back) button is Guide, see [Gamepad mode](#gamepad-mode). |
| Mouse mode (Input) | Absolute, Relative | Absolute. See [Relative mouse](#relative-mouse). |
| Head turns the game's camera (first-person games), Head camera speed (Input) | on, off; 4 to 30 px a degree | off, 8. See [Head-look](#head-look-experimental). |
| Pointer, Dwell click, Dwell click style, Dot size (Accessibility) | Controller, Head, Eyes (experimental); Off, 0.6, 0.9, 1.2, 1.5 s; Simple, Radial menu; 50 to 300 % | Controller, Off, Simple, 100 %. See [Accessibility](#accessibility). Pointing at a row (or giving it a gamepad's focus) shows what it does. |
| Moonlight XR keyboard layout | QWERTY (US), AZERTY (French), QWERTZ (German), Russian, Ukrainian, Korean, Japanese | QWERTY. The PC must be on the same Windows layout (Japanese works on any, and so does what [Type as text](#type-as-text) sends), see [Keyboard layouts](#azerty-and-qwertz). |
| Enable rumble | on, off | on. Gamepads and the headset controllers. |
| Enable forward/back mouse buttons | on, off | on |
| Check the PC before streaming (Host) | on, off | on. See [Check before a stream](#check-before-a-stream). |
| Optimize game settings (Host) | on, off | on. Lets the PC switch its display to the stream's resolution, if the host allows it. |
| Play audio on PC (Host) | on, off | off |
| Smart clipboard sync (experimental) (General) | on, off | off. Needs Apollo. |
| Flat window (General) | on, off | on. Off: streams stay in VR. See [Flat and VR](#flat-and-vr). |
| Start streams in (General) | Last used, VR, Flat | Last used. Shown with Flat window on. |
| Match rate in VR (General) | on, off | on. After a switch from Flat to VR, reconnects at the headset's faster rate if Refresh rate allows it (never with Custom). Only with a PC and app the headset has seen keep running after a disconnect. Shown with Flat window on. The cog's Screen tab has it too. |
| On start (General) | Nothing, Last PC's Desktop, An app | Nothing. See [Opening a stream by itself](#opening-a-stream-by-itself). |
| App to open on start (General) | the apps of your PCs | Shown with On start set to An app. |
| Check for updates (General) | on, off | on. See [Updates](#updates). |
| Controls card on the next stream (General) | on, off | off. Brings back the [first-run card](#the-first-run-card). |
| Back up settings (General) | Press | Saves this page's settings, the headset's `config.ini`, the look of each app, your bindings and your stream profiles to one file in Documents. Pairing keys and PCs aren't in it, so pair again on a new Frame. |
| Restore settings (General) | A backup in Documents | Saves your current settings to Documents first. It can't run during a stream. |
| Disconnect when the headset is off (General) | Never, 15 s, 30 s, 1 min, 2 min, 5 min (press to step) | 1 min. See [Ending a stream](#ending-a-stream). |
| Disconnect when idle (General) | Never, 10 min, 30 min, 60 min, 120 min (press to step) | Never. |
| Quick resume (UI) | on, off | off. Selecting a running app resumes it at once. |
| Enable full screen (UI) | on, off | Takes effect at the next start. |
| Language (Misc) | Automatic and 28 languages | Automatic. The flat window's own language. |
| Headset language (Misc) | Automatic, English and 19 more | Automatic. The headset's own menus, see [Language](#language). |
| What's New (Misc) | Press | See [What's New](#whats-new). |

### Headset settings on this page

These rows change the headset's own settings in `config.ini`, the same ones its cog menu and the file have. Only a row you change is written; a change takes effect at the next stream (the depth model and Room detail when the model or the room is loaded). Which of them a stream profile holds is listed under [Stream profiles](#stream-profiles). Where the cog has the same setting, the row has the cog's name. The 3D and picture rows of the Video settings are in the table above.

| Row (category) | Options | Default | `config.ini` |
| --- | --- | --- | --- |
| Virtual surround (Audio) | on, off | off. Works with Stereo as well as 5.1 and 7.1: stereo becomes two speakers in front of the screen, so turning your head moves the sound. | `[stream] virtual_surround` |
| Lightgun mode, Lightgun reload, Lightgun recoil (Gamepad) | Automatic, On, Off; on, off | Automatic, off, on. Reload and recoil are greyed with Lightgun mode Off. | `[vr] lightgun`, `lightgun_reload`, `lightgun_recoil` |
| Gyro from the headset, When the gyro is sent (Gamepad) | Off, Controller, Head; Always, While the thumb touches the right stick | Off, Always. The second is greyed with the gyro Off. | `[vr] pad_gyro`, `pad_gyro_ratchet` |
| Left stick dead zone, Right stick dead zone (Gamepad) | Same as above, 0 to 30 % | Same as above, which is Adjust analog stick dead zone. | `[vr] pad_deadzone_left`, `pad_deadzone_right` |
| Left trigger threshold, Right trigger threshold (Gamepad) | 0 to 90 % | 0 %. A trigger always starts at 13 %, so a lower value changes nothing. | `[vr] pad_trigger_left`, `pad_trigger_right` |
| Left stick response, Right stick response (Gamepad) | Linear, Precise, Fast | Linear | `[vr] pad_curve_left`, `pad_curve_right` |
| Gyro as mouse, Gyro mouse speed (Gamepad) | Off, On, While the left trigger is held; 10 to 400 % | Off, 100 %. See [Gyro as mouse](#gyro-as-mouse). The speed is greyed with it Off. | `[vr] gyro_mouse`, `gyro_mouse_speed` |
| Gamepad trackpad (Gamepad) | Gamepad, Mouse | Gamepad. See [A gamepad's trackpad as the PC's mouse](#a-gamepads-trackpad-as-the-pcs-mouse). | `[vr] pad_trackpad` |
| Gamepad mode shortcut (Gamepad) | Left View and left grip, Click both thumbsticks, Both triggers and both grips | Left View and left grip | `[vr] gamepad_toggle` |
| Grips in gamepad mode (Gamepad) | Bumpers (LB, RB), Nothing, Stick clicks (LS, RS) | Bumpers | `[vr] pad_grip` |
| Rumble on the headset controllers (Gamepad) | Stronger motor in both hands, Low motor left, high motor right | Stronger motor in both hands. Greyed with Enable rumble off. | `[vr] rumble_mix` |
| Rumble strength on the headset controllers (Gamepad) | 0 to 100 % | 100 %. Greyed with Enable rumble off. | `[vr] rumble_intensity` |
| Left rumble strength, Right rumble strength (Gamepad) | 0 to 100 % | 100 %. On top of the row above. Greyed with Enable rumble off. | `[vr] pad_rumble_left`, `pad_rumble_right` |
| Controllers start as (Gamepad) | Pointer, Gamepad | Pointer. See [Switching between the modes](#switching-between-the-modes). Greyed with Motion aim on. | `[vr] controllers_start` (`pointer`, `gamepad`) |
| Keyboard (Input) | Moonlight XR, Steam, Full Keyboard | Moonlight XR. The keyboard for typing to the PC; see [Steam's keyboard](#steams-keyboard) and [Full Keyboard](#full-keyboard). Full Keyboard can only be picked once it's installed. Greyed with the head or eyes pointing. | `[vr] keyboard` (`moonlight`, `steam`, `full_keyboard`) |
| Wrist glance (Input) | Off, On | Off. See [Wrist glance](#wrist-glance). | `[vr] wrist_glance` |
| Moonlight XR keyboard size (Input) | Compact, Full (tenkeyless) | Compact. You can type with both controllers at once on either. | `[vr] keyboard_layout` |
| Hold to lock Shift, Ctrl, Alt or Win (Input) | 200 to 1500 ms | 500 ms, on both keyboards | `[vr] keyboard_hold_ms` |
| Accents and symbols (Input) | Text, Compose key | Text. Compose key is for a Linux PC, see [Accented letters](#accented-letters). | `[vr] accent_keys` |
| Type as text (Input) | on, off | off. Sends letters instead of key positions, see [Type as text](#type-as-text). Greyed with Full Keyboard, with Accents and symbols on Compose key, and with the Korean or Japanese layout. | `[vr] type_text` |
| Controllers as a mouse (Input) | on, off | on | `[vr] pointer` |
| Ray (Input) | Off, Dot, Ray | Ray. Dot shows only where the ray lands; the cog's Ray row. | `[vr] show_ray`, `pointer_dot` |
| Pointer sleep (Input) | on, off | on. The pointer rests while the controller is still. | `[vr] pointer_sleep` |
| Click steadiness (Input) | Off, Normal, Steady | Normal | `[vr] click_steadiness` |
| Click sound (Input) | on, off | on | `[vr] click_sound` |
| Scroll speed (Input) | 50 to 300 % (press to step) | 100 %. The thumbstick's scroll in pointer mode. | `[vr] scroll_speed` |
| Stick mouse speed (Input) | 200 to 4000 px/s | 1200 px/s. For a thumbstick that moves the PC's mouse (`stick:mouse`, [Changing the buttons](#changing-the-buttons)), all the way over. | `[vr] stick_mouse_speed` |
| Mouse speed (Input) | 25 to 400 % | 100 %. Greyed unless Mouse mode is Relative. | `[vr] mouse_speed` |
| Mouse switching (Input) | on, off | on. Holding a mouse's middle button 3 s switches it to the free pointer; see [A mouse in the headset](#a-mouse-in-the-headset). | `[vr] mouse_switching` |
| Reverse mouse scrolling (Input) | on, off | off. A mouse's wheel, up and down and sideways, and a gamepad's trackpad with **Gamepad trackpad** on Mouse, scroll the other way. | `[vr] reverse_scroll_mouse` |
| Reverse thumbstick scrolling (Input) | on, off | off. The controllers' thumbsticks, and the scroll stick of [a gamepad that is the PC's mouse](#a-gamepad-as-the-pcs-mouse), scroll the other way. In Flat it's the thumbstick of the controller with the laser. Not in [Motion aim](#motion-aim), where the stick is bound to the mouse wheel. | `[vr] reverse_scroll_sticks` |
| Swap left and right mouse buttons (Input) | on, off | off. While you stream, a mouse's right button is the left click and its left button is the right click, in VR (the headset's menus too, with the [free pointer](#a-mouse-in-the-headset)) and in Flat. The laser, trackpads and gamepads keep theirs. | `[vr] swap_mouse_buttons` |
| PC Keys position (Input) | Panel, On wrist, Floating | Panel. On wrist puts the PC Keys sheet on a controller too; see [On your wrist](#pc-keys-on-your-wrist). Floating leaves it open; see [Beside the screen](#pc-keys-floating). | `[vr] pc_keys_position` (`panel`, `wrist`, `floating`) |
| PC Keys wrist (Input) | Left, Right | Left. Which wrist the sheet is on with On wrist. The other controller presses it. | `[vr] pc_keys_wrist` (`left`, `right`) |
| Motion aim, Motion aim speed (Input) | Off, On; 10 to 400 % | Off, 100 %. See [Motion aim](#motion-aim). The speed is greyed with it Off. | `[vr] motion_aim`, `motion_aim_speed` |
| Motion aim controller (Input) | Right, Left | Right. The controller that aims; see [Motion aim](#motion-aim). Greyed with Motion aim Off. | `[vr] motion_aim_hand` (`right`, `left`) |
| Motion aim vertical speed, acceleration, dead zone (Input) | 10 to 200 %; 0 to 200 %; 0 to 10 °/s | 100 %, 0 %, 1 °/s. See [Motion aim](#motion-aim). Greyed with it Off. | `[vr] motion_aim_vertical`, `motion_aim_accel`, `motion_aim_deadzone` |
| Pointing controller (Input) | Either, Right, Left | Either. See [Pointing controller](#pointing-controller). | `[vr] point_hand` (`either`, `right`, `left`) |
| Show controllers (Input) | Off, Frame, Gun, Your own model (press to step) | Off. See [Controllers](#controllers). | `[vr] controller_model` |
| Head aim, Aim sensitivity, Aim dead zone (Input) | on, off; 1 to 30 px/°; 0 to 20 °/s | off, 8, 2 | `[vr] head_aim`, `head_aim_sensitivity`, `head_aim_deadzone` |
| Look to point, Hand tracking (Input) | on, off | off, off. Look to point makes the eyes point while no controller is in use; the Accessibility tab shows whether eye tracking reaches the app. | `[vr] gaze`, `hand_tracking` |
| Head tracking to opentrack, opentrack address, opentrack port (Input) | on, off; address or name; 1 to 65535 | off, the streaming PC, 4242. See [opentrack](#head-tracking-for-pc-games-opentrack). | `[vr] opentrack`, `opentrack_host`, `opentrack_port` |
| Environment (UI) | Automatic, Passthrough, Black void, Home Theater, Grand Cinema, Synthwave | Automatic: the black void, or the passthrough with the Passthrough switch on | `[vr] environment` |
| Passthrough (UI) | on, off | off. Only Environment's Automatic reads it, so it is greyed with any other environment. | `[vr] passthrough` |
| Void colour, Background dim (UI) | #rrggbb; 0 to 100 % (press to step) | #000000, 0 %. The cog's Room tab has Background dim. | `[vr] void_color`, `background_dim` |
| Room detail (UI) | Low, Standard, High, Ultra | Standard | `[vr] env_res` |
| Lighter rooms under load (UI) | on, off | off. The cog's Room tab has it too. | `[vr] env_res_auto` |
| Screen light, Glow, Glow level, Glow spread (UI) | on, off; 0 to 100 %; 10 to 100 % | on, off, 50 %, 50 %. Glow level and Glow spread are greyed with the glow off. | `[display] screen_light`, `glow`, `glow_level`, `glow_spread` |
| Passthrough window (UI) | on, off | off. See [Passthrough window](#passthrough-window). The cog's Room tab has it too. Greyed when the environment is passthrough. | `[vr] passthrough_window` |
| Screen distance, Screen size, Screen curve (UI) | 20 to 800 cm; 80 to 800 cm wide; 0 to 100 % | 300 cm, 300 cm, 0 % | `[screen] distance_cm`, `width_cm`, `curve` |
| Crop left, Crop right, Crop top, Crop bottom (UI) | 0 to 25 % | 0 %. The screen takes the shape of what's left. | `[screen] crop_left`, `crop_right`, `crop_top`, `crop_bottom` |
| Edge fade (UI) | 0 to 100 % | 0 %, off | `[screen] edge_fade` |
| Rounded corners (UI) | 0 to 25 % | 0 %, off. In Split screen, each screen has its own. | `[screen] corner_radius` |
| Picture shape (UI) | As sent, 4:3, 16:10, 16:9, 21:9, 32:9 | As sent. For a picture the PC sends squeezed, such as an old 4:3 game stretched over a 16:9 screen: the picture is stretched back to this shape, in VR and in Flat. With SBS or Top-bottom 3D it's the shape each eye sees. The crop comes after it. | `[screen] shape` (`auto`, `4:3`, `16:10`, `16:9`, `21:9`, `32:9`) |
| (none) | 0 to 800 cm; WIDTHxHEIGHT | Written by the headset. `width_cm` is the picture's real width, which older versions read too. `size_cm` (and `back_size_cm`, and `size_cm` in each app's layout) keeps the Size beside it, for the picture `size_shape` names. If `width_cm` no longer agrees with it, because an older version saved the file or you changed the width, the width wins. The Size is held so the picture is never wider than 8 m or narrower than 80 cm, what `width_cm` holds, so every start shows the same screen. | `[screen] size_cm`, `back_size_cm`, `size_shape` |
| Zoom (UI) | 100 to 400 % (press to step) | 100 %. The zoom a stream starts at. | `[display] zoom` |
| Remember per app (UI) | on, off | on. An app without its own place starts from the rows above. | `[screen] per_app` |
| Look per app (UI) | on, off | off. What you change in the headset is kept for that app only. See [Look per app](#look-per-app). Greyed with Remember per app off. | `[screen] per_app_look` |
| Angular-size lock (UI) | on, off | on. The screen looks the same size when you push it away or pull it closer. | `[screen] angular_lock` |
| Head locked, Follow after turning (UI) | Off, On, Follow; 10 to 60° | Off, 25°. The cog's Head locked row; Follow after turning is greyed unless it is Follow. | `[display] head_locked`, `head_follow`, `follow_leash_deg` |
| Notices (UI) | All, Important, Off (press to step) | All | `[vr] notices` |
| Foveated rendering (UI) | On, Off | Off. The cog's Foveated rendering row; applies from the next stream. Until you pick one, the file keeps it commented out as `auto`, which is Off. | `[display] foveated` |
| Use all CPU cores (Video) | on, off | on. The cog's Use all CPU cores row; from the next stream. Shown only when SteamOS has left cores out. | `[display] cpu_all_cores` |
| 10-bit video, HDR (Advanced) | on, off | off. The cog's 10-bit video and HDR rows; from the next start of Moonlight XR. HDR is 10-bit too. | `[stream] ten_bit`, `hdr` |
| HDR brightness, Black level, HDR saturation (Advanced) | Auto or 80 to 480 nits; -50 to +50; 0 to 150 % | Auto, 0, 100 %. Shown with HDR on; at once. | `[stream] hdr_white`, `hdr_black`, `hdr_saturation` |
| (none) | true, false | Written when you answer **I Understand** to "Controllers in Passthrough?" or "Glow in Passthrough?", here or in the headset. | `[vr] passthrough_controllers_ok`, `passthrough_glow_ok` |

Left out on purpose: the `[debug]` keys, what the headset keeps by itself (the last PC and app, the cog's last tab, the zoom's centre, the hand hint), the screen's height, direction, tilt and rotation (set by grabbing the screen) and the place the bar's Bring here switch goes back to and each room's own brightness, glow, light and picture size (the cog's Room and Screen tabs, while you look at the room).

### Language

The headset's menus, keyboard and notices can be in English or in one of 19 other languages:
Czech, Danish, Dutch, Finnish, French, German, Italian, Japanese, Korean, Norwegian Bokmål, Polish,
Portuguese (Brazil), Russian, Simplified Chinese, Spanish, Swedish, Traditional Chinese, Turkish and
Ukrainian. Choose it with **Headset language** on the flat window's Settings page (at the end, under
the flat window's own Language), or with `[ui] language` in `config.ini`. **Automatic** follows the
system's language (`LC_ALL`, `LC_MESSAGES` or `LANG`) and is English when it has no translation.
The language is read when the app starts, so a change shows the next time you start a stream from
the flat window or start the app.

The translations are Moonlight XR's, so the words this client added (the PC Keys sheet, the PC and app
lists' own lines, the newer Display rows and most notices) are still English in every language.
Chinese, Japanese and Korean need the Noto Sans CJK fonts in the Frame's `/usr/share/fonts`; the app
does not bring them. Without them those languages show English, and the log says
`needs Noto Sans CJK`. The flat window has its own Language row, which does not change the headset's.

### Check before a stream

Just before a stream starts, the flat window asks the PC (serverinfo and the app list, about 2 seconds at most) what it would say about this stream, and shows what will go wrong as a message at the top of the "Starting ..." screen:

- Apollo does not let this headset launch apps, view streams, or use its gamepad, mouse or keyboard input (Apollo's **Clients** page, the permissions of this client). Apollo gives a client paired after the first one only List Apps and View Streams.
- Use virtual display is on, but the PC is not Apollo, cannot make a virtual display, or Apollo's virtual display driver is not ready.
- Smart clipboard sync is on with a PC that is not Apollo, or without Apollo's clipboard permissions.
- The PC is already running another app (maybe for another client).
- The resolution is not one the PC lists (GameStream PCs list them; Apollo and Sunshine do not), or Prefer HEVC is set and the PC has no HEVC.

The stream starts anyway. If it then fails, the error message repeats these under "Found before the stream started:". The last check is also shown at the bottom of the Stream profiles page, and `moonlight-launcher.log` has `MLXR_LAUNCHER_PREFLIGHT:` and one `MLXR_LAUNCHER_HINT:` line for each message. A PC that does not answer in time gives no message. Turn it off with **Check the PC before streaming** (Host Settings) or `MLXR_LAUNCHER_PREFLIGHT=0`.

The same question gives the app's UUID on Apollo. The flat window passes it to the VR client (`MLXR_APP_UUID`), which sends it with the launch request next to the app's number, as Artemis does, so Apollo finds the app by its UUID and knows when that app is already running.

### Performance monitor and Advanced settings

| Setting | Options | Default |
| --- | --- | --- |
| Stats | on, off | off. Same as Stats in the headset's Picture tab. In `config.ini`, `stats = hud` or `stats = lite` turns them on in that style (see Stats styles below). |
| Stats style | Full, Compact, Minimal, Graphs | Full. In `config.ini`: `[display] stats_style`. |
| Stats position | In front, Left wrist, Right wrist, Both wrists | In front. Same as the headset's Picture tab. In `config.ini`: `stats_position` (`front`, `left`, `right`, `both`). |
| Wrist side | Back, Inside | Back. Which side of your wrist the stats sit on. In `config.ini`: `stats_wrist_side` (`back`, `inside`). |
| Change codec settings | Automatic (Recommended), Prefer HEVC, Prefer H.264 | Automatic: AV1 when both the PC and the headset have it, else HEVC, else H.264. The headset has AV1 on SteamOS 0.5.10 or later; on older versions it streams HEVC or H.264. Force software decoding streams HEVC or H.264. Prefer H.264 is greyed while the Video resolution is wider than 4096. |
| Force full range video (experimental) | on, off | off. Hardware decoding only. |
| Force software decoding | on, off | off. Slow; for troubleshooting. |

The last line of the page says where the headset's own settings are saved (`~/.config/moonlight-xr/config.ini`).

## In the headset: the bar

The bar sits under the screen and shows its buttons only while the ray is over it (see [Controllers](#controllers) if you run with the ray off). From left to right:

| Button | What it does |
| --- | --- |
| Head aim | Only shown with Head locked on and outside a room. Your head moves the mouse. |
| Bring here | In the same place as Head aim, shown when Head aim is not: with the screen in the room (Head locked off) and outside a room. A switch between the Screen tab's **Desk** preset and where the screen was before. Pressed anywhere but at Desk, it remembers where the screen is (place, height, direction, tilt, size and curve) and puts it at Desk, exactly as the Screen tab's Desk cell does: 1.2 m away and 1.6 m wide, in the direction it already sat. Pressed at Desk, it puts the screen back exactly where it was. With nothing remembered (the first press ever, at Desk) it goes to the **Cinema** preset, as the Cinema cell does. It never follows your head or where you look. If you move or resize the screen while it is at Desk so that it is no longer the Desk preset, the next press remembers that new place and goes to Desk. The remembered place is kept in `config.ini` (`[screen] back_*`), so it survives a restart. No toast: the screen moving is the sign. |
| Gamepad / Pointer | Switches the controllers between pointer mode and gamepad mode. |
| Exit | Asks "Exit the stream?". **Quit App** quits the app on the PC and ends the stream. **Disconnect** ends the stream and leaves the app running on the PC (use **Resume in VR** or **Resume in Flat** in the app's menu to go back). **Switch to Flat** moves the stream to a flat window (see [Flat and VR](#flat-and-vr)); it is there when **Flat window** is on, and the four choices sit two by two: Quit App and Disconnect over Switch to Flat and Cancel. **Cancel** closes the question. |
| Environment | Opens the Rooms picker. |
| Move pill | Grab it to move the screen. See [Moving and sizing the screen](#moving-and-sizing-the-screen). |
| Cog | Opens the cog menu. |
| Keyboard | Opens or closes the headset keyboard. |
| Ray | Shows or hides the controller ray for this session only. The cog's Ray row is the saved one. |
| 3D | Only shown when the depth model is ready, or when the 3D source is SBS or Top-bottom. Turns 3D on or off. With the PC's own pair it reads **SBS** or **TB** while on. Hold it for half a second to pick Depth model, SBS, Top-bottom or Off. |
| Host | Opens the PC Keys sheet: Esc, Win, Alt+Enter and the other keys that are awkward to reach, plus your own macros. A button can open it too: `app:host` in `bindings.ini`. See [PC Keys](#pc-keys). |

### Finding the bar

The bar is not drawn all the time. Its buttons and the move pill appear only while the ray is over the strip under the picture, and they go again when it leaves. That keeps the picture clear, but it means you have to point at the strip before the bar is there.

- Point either controller just below the picture. The buttons appear, the one under the ray grows a little, and a press lands on it. The whole row counts as the bar, gaps and all, so the buttons stay up while the ray moves along it and the pointer stays with that controller even when the other one is pointing at the picture.
- With **Ray** on Off (no beam and no dot), a faint beam shows only while the controller points into that strip, so the bar can still be found. Anywhere else nothing extra is drawn. With a menu open the faint beam and the dot show, so the menu can still be aimed at.
- In gamepad mode the controllers are not pointers, so there is nothing to point at the bar with: switch back to pointer mode first (see [Switching between the modes](#switching-between-the-modes)).
- Most of the bar can also go on a controller button without the bar: `app:cog`, `app:keyboard`, `app:gamepad`, `app:host`, `app:3d` and `app:ray` in `bindings.ini` ([Changing the buttons](#changing-the-buttons)). Exit, Environment, Head aim, the bar's Bring here switch and the move pill have no binding. Four more actions are not on the bar: `app:recentre` turns the screen round to where you face, `app:bringhere` puts the screen where you look (the Screen tab's Bring here cell, not the bar's Desk switch), `app:passthrough` switches passthrough on and off ([Rooms and passthrough](#rooms-and-passthrough)), and `app:passwindow` does the same for the [passthrough window](#passthrough-window).

### The first-run card

The first time you stream after installing, a card appears over the middle of the picture and lists the controls: where the bar is, what opens the cog and the keyboard, the shortcut for gamepad mode (worded for your `gamepad_toggle`), the Host button, the keyboard chord that disconnects, and how a Bluetooth gamepad becomes the PC's mouse (worded for the gamepad you have used: Menu, Options or +).

It has no buttons. It goes by itself after 20 seconds, or the moment you open any menu, and it does not come back: `first_run_shown = true` is written to `config.ini` as it appears. Set it to `false` there, or switch on **Controls card on the next stream** on the flat window's Settings page, to see the card again.

## The cog menu

Tabs, the same everywhere: **Screen**, **Room**, **Picture**, **3D**, **Controls**, **Accessibility** (see [Accessibility](#accessibility)) and **About**. A press outside the menu closes it. Hold a **grip** anywhere on it to move it off what you're looking at ([Moving and sizing the screen](#moving-and-sizing-the-screen)). The cog opens on the tab you used last, and remembers it for the next session (`cog_tab` in `config.ini`; Room is kept there as `screen` and Controls as `display`).

### Screen

| Row | Range | Default |
| --- | --- | --- |
| Distance | 0.2 to 8 m | 3 m |
| Height | -2 to 2 m | 0 |
| Tilt | -40 to 40° | 0 |
| Rotate | -90 to 90° | 0 |
| Curve | 0 to 100 % | 0 |
| Size | 0.8 to 8 m wide | 3 m. The width of a 16:9 picture: a wider picture (21:9, 32:9) keeps that height and is wider, up to 8 m, a 4:3 one narrower. In a room that allows it, Size sets the room's screen size. `config.ini` keeps the real width in `width_cm`, with the Size beside it, so you can go back to an older version and forward again and the screen stays the same. |
| Preset | Desk, Couch, Cinema, Bring here | Desk is 1.2 m away and 1.6 m wide, Couch 2.5 m and 2.6 m, Cinema 4 m and 5 m. A preset sets only the distance and the width: the way the screen sits, its tilt, roll and curve stay as they were. **Bring here** puts the screen where you are looking, as far from you as it was and the same size. It does nothing in a room or with Head locked on. |
| Head locked | Off, On, Follow | Off. On: the screen is fixed to your head. Follow: the screen stays where it is until your head has turned more than the leash (25° by default, `follow_leash_deg`) away from it, in yaw or in pitch, then it eases after where you look over about half a second and stays there. See [Follow and comfort](#follow-and-comfort). |
| Remember per app | Off, On, Forget | On. Each PC and app keeps its own placement, head lock and 3D state, and gets them back the next time it streams. An app that has none starts from what is in force. **Forget** drops what is kept for the app now streaming, its look too. |
| Look per app | Off, On | Off. The picture, glow, room, seat, 3D and split you change are kept for that app only. See [Look per app](#look-per-app). Greyed with Remember per app off. |
| Angular-size lock | Off, On | On. Pushing or pulling the held screen with the thumbstick resizes it with its distance, so it keeps the same size in your view. Off, a pushed screen gets smaller as it goes away. |
| Match rate in VR | Off, On | On. The same as the launcher's row, see [General](#audio-gamepad-input-host-general-ui). |

In a room, only **Remember per app**, **Look per app**, **Match rate in VR** and **Size** work (Size not in Grand Cinema, whose screen has a fixed size). The other rows are greyed and read "set by the room".

**Reset** puts the screen back to the defaults.

#### Look per app

With this on, a change you make in the headset during a stream is saved for that app and nowhere else. It covers:

- Brightness, contrast, gamma and saturation
- Glow, Glow level and Glow spread, and the glow in each room
- The room (or passthrough, or the void) and the seat
- 3D source, Swap eyes, Depth model, the depth preset, Depth and Convergence
- Split screen: Off, Two, Three or Wide centre. Where its screens stand is the same for every app.

Anything you didn't change in that app follows your general settings, so an app you never touched looks like the rest. The app's own values win over a stream profile, and a profile wins over the general settings. A 3D tag in the app's name still picks the 3D source when the stream starts, over the app's own.

Crop, Edge fade, Rounded corners and Picture shape are only on the flat window's Settings page, so they are for every app. Picture shape can also be in a stream profile. To set one for a single app, add it to the app's `[screen.look.<hash>]` section in `config.ini`, for example `edge_fade = 20`.

Switch it off and every app uses the general settings again, with the depth **Remember per app** kept for it. The saved looks stay in `config.ini` for when you switch it back on. **Forget** drops the one of the app now streaming.

The Screen tab's Bring here also works from a controller button: bind `app:bringhere` in `bindings.ini` (see [Changing the buttons](#changing-the-buttons)). Desk, Couch and Cinema have no binding.

### Room

The Room tab is always there, in a room, in the void and in passthrough.

| Row | Range | Notes |
| --- | --- | --- |
| Background dim | 0 to 100 %, in steps of 5 | How far the surroundings are dimmed. In a room it turns the whole room down, its lighting and the light the picture throws on it too, to black at 100 %. In passthrough it lays a black layer of that strength over the cameras (100 % hides them). In the void it darkens the void's colour (`void_color`, below). 0 leaves all three alone. The picture itself is not dimmed. |
| Glow | Off, On | Off. Lights the space around the screen with the colours along the picture's edge, like an LED strip behind a TV. Each room has its own switch; the void and passthrough share one. In passthrough it is off until you answer **I Understand** to "Glow in Passthrough?". |
| Glow level | 0 to 100 % | 50 %. How bright the glow is. |
| Glow spread | 10 to 100 %, in steps of 5 | 50 %. How far the glow reaches. In a room it stays close to the picture. It needs the glow on. |
| Room brightness | 0 to 100 % | 20 % in Home Theater, 10 % in Grand Cinema, 30 % in Synthwave. Per room. Greyed "only in a room" outside one. |
| Screen light | Off, On | On. The screen lights the room. Shared by all rooms. Greyed "only in a room" outside one. |
| Light level | 0 to 100 % | 75 %. How much the screen lights the room. Per room. Greyed "only in a room" outside one. |
| Seat | Home Theater: Left, Middle, Right. Grand Cinema: Front, Back | Middle in Home Theater, Back in Grand Cinema. Where you sit. Per room. Synthwave has no seats. |
| Lighter rooms under load | Off, On | Off. Draws the room at three quarters of its width and height while the headset can't keep up, and full again once it can. The streamed picture keeps its resolution. Shared by all rooms. Greyed "only in a room" outside one. |
| Passthrough window | Off, On | Off. An opening onto the real room, so you can see your keyboard. See [Passthrough window](#passthrough-window). Greyed "passthrough is already on" in passthrough. |

**Reset** puts Background dim, Glow level and Glow spread back. With the passthrough window on, it also puts that low in front of you again, at the size it started with. It leaves the void's colour alone, which only the file has (or the launcher's Settings page: **Void colour**, under UI settings, next to **Background dim**; press a row to step it).

### Picture

| Row | Options | Default |
| --- | --- | --- |
| Brightness | -50 to 50 | |
| Contrast | 50 to 150 % | |
| Gamma | 0.50 to 2.00 | |
| Saturation | 0 to 200 % | |
| Sharpen | Off, Normal, Quality | Normal. With the screen curved or 3D on, it sharpens at the headset's own pixels, where it also crisps black text on white, and never rings past an edge. It sharpens brightness only and leaves colour as Off has it; text looks a little bolder, and light text on a dark background keeps more of its light than with Off. Quality is sharper still and holds back on black and white edges so white text on black does not shimmer. With a flat screen it sharpens the stream's pixels and leaves black on white alone. |
| Supersample | Off, Normal, Quality | Normal. Not used while the screen is curved or 3D is on. |
| Foveated rendering | Off, On | Off. On gives full detail in the middle of your view and less at the edges. Applies from the next stream. Valve's foveation is set up when the app starts, so if you change it here and then start a stream from the headset's own PC and app lists, the app restarts itself with that PC and app first. A stream from the flat window starts the app anyway. `MLXR_FDM_LAYER=0` in the environment still turns it off whatever the row says. |
| Stats | Off, Full, Compact, Minimal, Graphs | Off. See [Stats styles](#stats-styles-battery-and-the-slow-connection-badge). |
| Stats position | In front, Left wrist, Right wrist, Both wrists | In front. A wrist puts the stats on that controller. They show while you turn it to face you. |
| Notices | All, Important, Off | All. The small pop-ups that appear below the picture for about 2.5 seconds. Important leaves out "Display N Hz" and "3D on/off" and keeps mode changes (gamepad, head aim, hands) and messages such as errors. Off shows none. The flat window's Settings page has the same choice. |
| Start streams in | Last used, VR, Flat | Last used. Where a stream opens. From the next stream. See [Flat and VR](#flat-and-vr). |
| Flat window | Off, On | On. Off: streams stay in VR. From the next stream. |
| Split screen | Off, Two, Three, Wide centre | Off. See [Split screen](#split-screen). |
| Use all CPU cores | Off, On | On. SteamOS keeps apps on 5 of the Frame's 8 CPU cores; On adds the fast cores it left out (never the two slowest). Turn off if you notice stutter. Applies at once. Shown only when SteamOS has left cores out. `MLXR_CPU_AFFINITY=keep` or `all` in the environment overrides it. |
| 10-bit video | Off, On | Off. Asks the PC for 10-bit video (HEVC Main10, or AV1 10-bit when AV1 is used): smoother gradients and less banding. Works without HDR. The PC's encoder must do 10-bit. From the next start of Moonlight XR. Greyed and On while HDR is on. |
| HDR | Off, On | Off. Asks the PC for HDR and turns on 10-bit video; the headset's screen is SDR, so HDR is fitted to it, scene by scene. From the next start of Moonlight XR. |
| HDR brightness | Auto, 80 to 480 nits | Auto. How bright the PC's white looks (paper white, as in games): higher is brighter. Notches at 80, 100, 150, 200, 250, 300 and 400. Auto finds the level the PC draws its desktop and apps at (Windows' SDR content brightness) and shows it where 200 nits is. At once; greyed while HDR is off. |
| Black level | -50 to +50 | 0. Lifts or darkens the shadows; black stays black. Notches every 10. At once; greyed while HDR is off. |
| HDR saturation | 0 to 150 % | 100 %. How strong colours look. Notches every 25 %. At once; greyed while HDR is off. |

**Reset** puts Brightness, Contrast, Gamma and Saturation back.

### 3D

| Row | Notes |
| --- | --- |
| 3D | On or Off. Remembered between sessions. |
| 3D source | Depth model, SBS, Top-bottom. Where the 3D comes from: the depth model, or a pair the PC renders itself. Takes effect at once and is remembered. See [SBS 3D](#sbs-3d). |
| Depth model | ZipDepth Light, ZipDepth Full (the default) or EdgePad, the same choice as the Settings page's Depth model row. The model restarts with the new choice (the picture is flat for a moment) and it is remembered. |
| Preset | Comfort, Balanced, Strong. |
| Depth | How far apart the eyes' pictures are. The part of the track past the model's default is amber: depth there is harder on the eyes. |
| Convergence | Where the screen plane sits in depth. Default 50. With SBS or Top-bottom it moves the two halves apart (above 50, the picture goes behind the screen) or together (below 50, it comes out). |
| Edge | 0 to 100, in steps of 25. Default 0. How closely the depth keeps to the edges in the picture. See [Edges](#edges). |
| Depth detail | 0 to 200 %, in steps of 10. Default 100. The depth between things near each other. See [Edges](#edges). |
| Depth shape | 0 to 200 %, in steps of 10. Default 100. The depth of the picture as a whole. See [Edges](#edges). |
| Motion reset | 0 to 50 %, in steps of 5. Default 0, off. Stops fast edges leaving a trail of old depth. See [Edges](#edges). |
| Eye balance | -100 to 100, in steps of 10. Default 0, even. How the 3D's shift is shared by the two eyes: +100 puts it all in the left eye, -100 all in the right. See `[3d] eye_balance` under [Advanced: config.ini](#advanced-configini). |
| Steady depth | Off or On. See [Edges](#edges). |
| Swap eyes | Off or On. For an SBS or Top-bottom picture with the right eye first. Greyed "only with SBS or Top-bottom" with the depth model, whose 3D it never touches. |
| Reset | Back to the model's values. |

The tab is greyed when 3D cannot run. It shows why: 3D is off in settings, the depth model is not installed, or it did not load. The 3D source row stays live, so SBS and Top-bottom work without the depth model. With SBS or Top-bottom, only 3D, 3D source, Convergence and Swap eyes work; the other rows are greyed.

### Controls

| Row | Options | Default |
| --- | --- | --- |
| Mode | Pointer, Gamepad | Pointer, unless **Controllers start as** is on Gamepad ([Switching between the modes](#switching-between-the-modes)) or Motion aim is on. The row also shows the switch shortcut. |
| Mouse mode | Absolute, Relative | Absolute. See [Relative mouse](#relative-mouse). |
| Show controllers | Off, Frame, Gun | Off. Which controller is drawn in each hand; see [Controllers](#controllers). In passthrough it is greyed with "off in passthrough" until you answer **I Understand** to "Controllers in Passthrough?"; see [Rooms and passthrough](#rooms-and-passthrough). |
| Ray | Off, Dot, Ray | Ray. Dot shows only the dot where the ray lands. Off shows neither; the PC's own cursor is always in the video. Bar = this session, cog = saved: the choice here is kept for the next session, the bar's Ray button is not. A press shows at once, with the cog still open: while a menu is up, Ray is the beam and the dot, Dot the dot alone, and Off a faint beam with the dot, so the menu can still be aimed at. |
| Pointer sleep | Off, On | On. The pointer pauses while the controller is still. Greyed "set by the Gun" while the Gun's lightgun rules override it. |
| Click steadiness | Off, Normal, Steady | Normal. How still the PC's cursor is held around a click. Normal sends a click where you aimed before the trigger pull moved the controller, and holds the cursor for a double click. Steady also keeps the cursor still from the moment you touch the trigger until you aim a few pixels away. Off sends the aim as it is, for light gun games and fast clicking. Greyed "set by the Gun" while the Gun's lightgun rules override it. |
| Click sound | Off, On | On |
| Scroll speed | 50 to 300 % | 100 %. The thumbstick's scroll in pointer mode. |
| Mouse switching | Off, On | On. Hold a mouse's middle button for 3 seconds to switch it between the PC and a free pointer; see [A mouse in the headset](#a-mouse-in-the-headset). Off, the mouse is always the PC's and the middle button is an ordinary click. Takes effect at once. |
| PC Keys position | Panel, On wrist, Floating | Panel. On wrist puts the PC Keys sheet on your left controller too. It shows while you turn that wrist to face you; see [On your wrist](#pc-keys-on-your-wrist). Floating leaves the sheet open beside the screen; see [Beside the screen](#pc-keys-floating). In `config.ini`: `pc_keys_wrist` (`left`, `right`) picks the wrist. |
| Head aim | Off, On | Off. Needs Head locked (Screen tab); not in a room. |
| Aim sensitivity | 1 to 30 | 8. Greyed unless Head locked is on. |
| Aim dead zone | 0 to 20 | 2. Greyed unless Head locked is on. |
| Motion aim | Off, On | Off. See [Motion aim](#motion-aim). |
| Motion aim speed | 10 to 400 % | 100 %. |
| Keyboard | Moonlight XR, Steam, Full Keyboard | Moonlight XR. What the bar's Keyboard button opens; see [Steam's keyboard](#steams-keyboard) and [Full Keyboard](#full-keyboard). |
| Wrist glance | Off, On | Off. See [Wrist glance](#wrist-glance). |
| Pointing controller | Either, Right, Left | Either. See [Pointing controller](#pointing-controller). Takes effect when you close the menu. |

### About

The version, the log file, **Support simplysanatori on Ko-fi**, and **Report a Problem** and **Suggest a Feature** side by side, with **Send Saved Reports** under them while reports wait to be sent. The Ko-fi button opens a small sheet with two buttons. **Open page** shows this port's Ko-fi page in Steam's browser in the dashboard (the Frame runs `steam steam://openurl/https://ko-fi.com/sana748653`, or `xdg-open` when `steam` is not found). **Not now**, or a press anywhere off the buttons, closes the sheet and opens nothing. Upstream Moonlight XR's own Ko-fi is linked from the [README](../README.md#support). The report sheet has two tabs, **Report a Problem** and **Suggest a Feature** (see [Reports](#reports)). In a build that can send, **Save** keeps your note on the Frame in `~/Games/MoonlightXRNative/reports` and **Save and zip** does that and also makes the masked zip; in one that cannot, the one **Save** makes the zip in the background (the same zip as `bug-report.sh`), so it is made without leaving the headset. A notice shows where the zip is (`~/Games/MoonlightXRNative/reports/mlxr-report-<date>.zip`) and the log says so too. A note is not needed for the zip. Save and Save and zip send nothing: copy the zip off the Frame and open an issue on GitHub with it. Release builds also have **Send**. [Reporting a problem](#reporting-a-problem) lists what the zip holds and what is left out.

### Stats styles, battery and the slow connection badge

The Stats row on the Picture tab (Off, Full, Compact, Minimal, Graphs) turns the overlay on and picks its style. In `config.ini` that is `stats` (`true` or `false`) and `stats_style` (`[display]`): `full` is every line the session writes, with the video's codec, 10-bit and HDR, `hud` (Compact) is a few lines (latency with its parts, round trip, loss, bit rate, frame rate, and the compositor's frame times and dropped frames when SteamVR reports them), and `lite` (Minimal) is one line: `54 Mb/s | 11 ms | dec 3.1 | loss 0.2% | 90 fps` (speed, latency from the host's capture to the end of decoding, decode time, frames lost on the network, pictures drawn a second). `graphs` (Graphs) draws the frame time over the last 5 seconds, and GPU use, CPU use, GPU memory and temperature over the last 2 minutes. `stats = hud` in the file means stats on in the Compact style. While stats are on and a stream is up, `perf-<date>-<time>.csv` next to `vrtiming.log` gets a row every 5 seconds with the figures and the settings they were measured in (size, rate, bit rate, codec, display rate, 3D, room, sharpening), for comparing runs.

Full and Graphs also say when the stream's resolution doesn't suit the size of the screen, with one that would, for example "At this screen size, 1440p (2560x1440) is enough". It comes only when the two are far apart: more than about six pixels streamed for each one the headset shows, or fewer than half of one. Curve, crop, zoom, Split screen and SBS or Top-bottom 3D count. Graphs shows it in the line over its buttons when nothing else stands out. It never changes the resolution itself, and it goes by the size SteamVR gives each eye, so SteamVR's own resolution setting moves it. `moonlight.log` has the figure at the start of a stream and after the screen changes size.

#### Finding out why a game stuttered

Graphs keeps the last 5 minutes. With the stats in front and the controllers as a pointer, press the buttons under them with the trigger:

- **Pause** holds the graphs and **Live** lets them go on. The arrows step a second back or forward, or run while held. The figures, the time and the white line are the second you picked. The frame time then covers 2 minutes, from each second's average up to its worst frame.
- **Network** swaps the four small graphs for the round trip, its jitter, the frames lost and the frames received. **Headset** swaps them back.
- **History** lists the last eight streams of the same app on the same PC: date, length, mode and codec, average and 1% low frame rate, missed frames, loss and highest temperature.

The line over the buttons says what stands out in that second and the ones beside it, or in the last 5 seconds while the graphs run, and what to try. It goes by the numbers alone, so take it as a place to start. "Nothing stands out" means none of them was out of line.

On the wrist the graphs have the line but no buttons.

The list is in `~/.config/moonlight-xr/session-history.txt`, written once when a stream of 10 seconds or more ends. It holds no PC name, app name or address, and it is not in the report zip. `session_history = false` under `[display]` in `config.ini` stops it. Delete the file to clear it.

Over the cog the clock strip also shows the headset's battery (a cell, the percentage, a bolt while it charges; read every 30 seconds, nothing on a PC with no battery) and a **Slow connection** badge once the connection has been poor, or more than 1.5 % of frames lost, for 5 seconds on end. The badge goes when it has been fine for 5 seconds. The Compact line starts with `!` or says slow connection while it is up.

## Accessibility

For people who cannot use their hands, or can use them only a little. The cog's **Accessibility** tab, and the same rows under **Accessibility** on the flat window's Settings page, let the head or the eyes point and click. Nothing here turns on by itself: each setting changes only when its row is pressed, by you or by the person helping you.

**For the person setting it up.** With a controller in hand, open the cog (the bar's cog button), go to **Accessibility**, press **Head** (or **Eyes**) on the Pointer row, then a time on the **Dwell click** row (**0.9 s** is a good start; **0.6 s** once practised). From then on the controllers no longer point; the head (or the eyes) does. To get the controllers back, hold the **right Menu button and the right grip** together for half a second (see [Turning it off](#accessibility-off)). On the flat window's Settings page the rows are the same; they take effect at the next stream. The tab's rows:

| Row | Choices | What it does |
| --- | --- | --- |
| Pointer | Controller, Head, Eyes | What moves the pointer: a controller, your head or your eyes. **Eyes** is experimental (its cell says so): the eyes jitter and the dot lands near, not exactly on, where you look (see [Eyes](#accessibility-eyes)). It is always there, and dimmed only when SteamVR does not offer eye tracking to apps at all. `[vr] pointer_source` |
| Dwell click | Off, 0.6 s, 0.9 s, 1.2 s, 1.5 s | Hold the dot still this long to click. Greyed while a controller points. `[vr] head_dwell_ms` |
| Dwell click style | Simple, Radial menu | What a dwell on the picture does: **Simple** is a left click; **Radial menu** also offers a double click, a drag and a right click (see below). Simple by default. Greyed while a controller points. `[vr] assist_dwell_style` |
| Dot size | 50 % to 300 %, in steps of 25 % | How big the dot is when you point with your head or eyes; the dwell's circle grows with it. 100 % is the usual size. A slider with a tick at every step: drag it, or press its arrows for one step. Greyed while a controller points. `[vr] assist_dot_size` |
| Eye calibration | Start, Reset | Measures where your eyes point and corrects it, for **Eyes**, **Look to point** and the eyes' dwell (see [Eye calibration](#accessibility-eyecal)). Under its name: **Not calibrated**, **Calibrated: 0.9° average** (the error left after the correction) or why the last run failed. Without eye tracking the row shows the eye tracking line instead. `[vr] eye_calibration` |

Under the rows a line says whether eye tracking reaches the app and a few lines say how to use the tab and how to get the controllers back. At the bottom, the tab says in one sentence what the row under the pointer (or the dot) does. On the flat window the same sentence shows as a tip when the mouse rests on a row, or when a row has the keyboard's or a gamepad's focus (Game Mode).

**For the person using it.** A dot sits in the middle of your view; turn your head to move it. Hold it still on a button, a cell of the cog or a spot on the picture, and a circle in the dot's colour goes round and closes in on the dot: when it meets the dot, that is a click (the left mouse button on the picture). Move away before then and the circle fades. To click the same spot again, look away and back. A controller's trigger, if someone is holding one, clicks too. The dwell never clicks beside an open menu, so a look away cannot close it.

**The radial menu.** With **Dwell click style** on **Radial menu**, a small menu of three parts opens round the dot in the last quarter of a dwell on the picture. Keep still and it is a normal click; look left (double click), down (drag) or right (right click) and hold there for a quarter of a second; look well past the menu to cancel. Every click lands where the dwell started; after a drag the dot is hollow and a small mark shows where it began, and the next dwell anywhere drops it there. On the app's own menus a dwell is always a plain click.

<a id="accessibility-off"></a>**Turning it off.** Hold the **right Menu button and the right grip** together for half a second: the controllers point again, the headset says "Pointer: Controller", and the choice is saved (Pointer: Controller). It works whatever is on the screen, with the head or the eyes pointing (in pointer mode; in gamepad mode Menu is Start and the grip a bumper). Menu on its own still opens or closes the cog: it does so as you let go of it (or once you have held it on its own for half a second), since until then it may be the start of this shortcut; a press with the grip held does not open the cog. The shortcut cannot be changed in `bindings.ini`. Or open the cog's Accessibility tab and rest the dot on **Controller** (or press it with a trigger). Or set `pointer_source = controller` in `config.ini` (`~/.config/moonlight-xr/`), or **Pointer: Controller** on the flat window's Settings page.

<a id="accessibility-eyes"></a>**Eyes (experimental).** Eye tracking on the Frame jitters, by about a degree even while you look at one spot, and is not exact: the dot lands near where you look, not always on it. To make it usable the app steadies it: the dot holds still while your eyes rest within about a degree of it, and follows (a moment later than the head pointer would) once you look elsewhere; a dwell with the eyes allows the dot to wander 2 degrees instead of the head's 1. Big targets work best: a larger **Dot size** and the cog's cells rather than small text on the picture. If it is too unsteady for you, **Head** is the steadier pointer. With **Eyes** the dot follows your eyes while SteamVR gives eye gaze to the app, and your head while it does not: when the eyes are lost for more than 0.2 s (a long blink, the headset lifted) the head takes over, and the eyes take it back after 0.3 s. Whenever SteamVR offers eye tracking the app asks for it, so **Eyes** works without editing `config.ini`; the eyes only point when you choose **Eyes** (or turn on **Look to point**, `gaze = true`). The status line on the tab says what the app found:

- **Eye tracking: Available**: eye gaze reached the app this session.
- **Eye tracking: No gaze data**: SteamVR offers it and the app asked; nothing has come yet (put the headset on).
- **Eye tracking: Setup failed**: SteamVR refused the eye gaze input; `moonlight.log` says why.
- **Eye tracking: Not enabled in SteamVR**: SteamVR does not offer eye tracking to apps (SteamVR Settings > General > Eye Tracking is off), and the **Eyes** cell is dimmed.

<a id="accessibility-eyecal"></a>**Eye calibration.** Press **Start** on the **Eye calibration** row. The menu gives way to 12 dots on the picture, one at a time, in a 4 by 3 grid that reaches close to its edges and corners. Look at each dot until the next one appears: it shrinks while your eyes settle, then holds still for a moment while the app reads where they point. A dot your eyes could not hold still is shown once more, then skipped. The label in the middle shows how far you are ("3 / 12"); **B** or **Menu** cancels. Your head can move during it. At the end the menu comes back and the row says **Calibrated:** and the average error left. The correction needs 8 dots; it is not kept if it does not clearly improve on no correction, or if it would move your gaze too far, and the row says why (**Failed: Too few steady dots**, **Failed: No improvement**, **Failed: Correction too large**). A failed or cancelled run keeps the calibration you had. **Reset** removes it. It is saved in `config.ini` and applies to every use of the eyes. Calibrate again if you put the headset on differently.

On a Steam Frame, eye gaze reaches the app: the gaze probe (`mlxr-hello --gaze-probe`, see [docs/dev/accessibility.md](dev/accessibility.md)) received a gaze pose on every frame of its 20 seconds, following where the wearer looked. If it does not arrive for you (reported by others, not confirmed by Valve): wear the headset; in SteamVR Settings > General turn **Eye Tracking** on and **Track Dominant Eye Only** off (show advanced settings if they are hidden); then restart the app. `moonlight.log` says once a session whether eye gaze arrived and, if not, what SteamVR answered (`eye gaze: ...`).

Head-look (the head turning a first-person game's camera), Mouse mode and Back button as Guide are not accessibility settings and are not on this tab: they are on the flat window's Settings page under **Input settings** (Head turns the game's camera, Head camera speed, Mouse mode) and **Gamepad settings** (Back button as Guide), and in `config.ini`. Mouse mode is also on the cog's Controls tab.

## Controllers

The right Frame controller has A, B, X, Y and a menu button. The left one has a d-pad and a View button. Both have a trigger, a grip, a bumper and a thumbstick.

### Shortcuts

| Shortcut | What it does |
| --- | --- |
| Hold left View and left grip for half a second | Switches between pointer and gamepad mode, both ways. **Gamepad mode shortcut** in Settings can make it a click of both thumbsticks, or both triggers and both grips squeezed, instead; only the chosen one works. In pointer mode the bar's Gamepad / Pointer button and the cog's Controls tab **Mode** row switch too. |
| Hold left View and right Menu for a quarter of a second | Guide, the Xbox button (gamepad mode). |
| Hold right Menu and right grip for half a second | With **Pointer** on Head or Eyes (Accessibility tab): the controllers point again (pointer mode). |
| Hold right Menu, left View and both bumpers (Start+Select+L1+R1) | Disconnects; the game keeps running on the PC (gamepad mode, or the same buttons on a Bluetooth or USB gamepad). With the default **Grips in gamepad mode** the grips count as the bumpers. |
| Ctrl+Alt+Shift+Q on a keyboard connected to the Frame | Disconnects; the game keeps running on the PC. |
| Pinch thumb and index finger | With **Hand tracking** on (off by default): the trigger. Three quick pinches on one hand lock the hands out, so a stray pinch does not click; three more unlock them. |

Details: [Switching between the modes](#switching-between-the-modes), [Gamepad mode](#gamepad-mode), [Turning it off](#accessibility-off), [Ending a stream](#ending-a-stream), [Hand tracking](#hand-tracking).

### Pointer mode

This is the default. The ray from either controller is the mouse.

| Control | Action |
| --- | --- |
| Trigger | Left click. Hold to drag. On the move pill or a corner of the screen it grabs instead, as the grip does, and clicks nothing on the PC. |
| A, or d-pad down | Right click |
| B, or d-pad right | Middle click |
| Thumbstick click | Right click |
| Thumbstick | Scroll, while the ray is on the picture: up and down, and sideways. The scroll is smooth; `scroll_speed` in `config.ini` sets how fast. |
| Grip | Grab the move pill, a corner of the screen, the keyboard's bar, the stats window, the cog menu, the [passthrough window](#passthrough-window) or a floating PC Keys sheet |
| Left bumper, right bumper | Back and Forward (the mouse's side buttons, as in a web browser) |
| Y | Show or hide the keyboard |
| X | 3D on or off |
| d-pad up | Recentre: the screen comes round to where you face |
| Menu (right) | Open or close the cog menu, as you let go of it. Held with the right grip for half a second: the controllers point again after the head or eye pointer ([Accessibility](#accessibility-off)) |
| d-pad left, View | Nothing (View with the left grip is the mode switch) |

Every button can be changed in `bindings.ini`, for every app or for one app. See [Changing the buttons](#changing-the-buttons).

A click is sent at the point you aimed at before the trigger pull moved the controller. After a click the cursor waits for half a second while you keep aiming near it, so the second click of a double click lands on the first one. Move the ray away and the cursor follows at once. The Controls tab's **Click steadiness** row turns this off or makes it stronger.

### Pointing controller

For games played with mouse and keyboard where you aim at things on the screen. With **Pointing controller** on **Right** or **Left** (Controls tab, or the Settings page), only that controller has a ray and moves the PC's mouse, with the buttons it has in pointer mode. The other one presses keys:

| Control | Other controller on the left (Right points) | Other controller on the right (Left points) |
| --- | --- | --- |
| Thumbstick | W A S D | W A S D |
| Thumbstick click | Shift | Shift |
| Trigger | Right click | Right click |
| Grip | Space | Space |
| Bumper | Tab | Tab |
| D-pad, or Y / B / A / X | 1 (up), 2 (right), 3 (down), 4 (left) | Y is 1, B is 2, A is 3, X is 4 |
| View | Esc | |
| Menu | | Open or close the cog menu |

With **Left** pointing no button is Esc, as the right controller has no View; bind one if you need it.

**Changing them.** The `[onehand]` section of `bindings.ini`, or **Other controller** on the Controller bindings page. For the controller that doesn't point, each line below goes over the ones before it:

1. the defaults in the table;
2. your `[pointer]` lines for that controller;
3. your `[onehand]` lines;
4. an app's `pointer.` lines;
5. the same app's `onehand.` lines.

So a button you had already set keeps what you gave it, until an `[onehand]` line says otherwise. The pointing controller only ever takes `[pointer]` and the app's `pointer.` lines. A chord belongs to `[onehand]` when you write it there; chords under `[pointer]` work as before.

**Menus.** While the cog menu, the keyboard or another of the headset's panels is open, both controllers point and have their pointer-mode buttons. During play only the pointing controller reaches the bar; the right Menu button opens the cog either way. The mode switch and disconnect are where they were.

**One controller.** If either controller is off or not tracked, the one left points, as with Either. If the pointing one has not moved or been touched for 10 seconds, pull the other one's trigger and it takes the ray until the pointing one is picked up again; that pull does not click.

Keys are let go when a panel opens, the headset comes off, a controller loses tracking or turns off, or the mode or this setting changes. A thumbstick still held after that does nothing until you let it go. The setting does nothing in gamepad mode, in motion aim, with **Pointer** on Head or Eyes, with hand tracking or with the Steam Controller.

### Lightgun mode

With **Show controllers** set to **Gun**, the pointer becomes a light gun. The headset does this by itself (`lightgun = auto` in `config.ini`; `on` and `off` force it whatever the controller looks like). In lightgun mode:

- **Pointer sleep** is off, so the ray is always there between shots. The Pointer sleep row keeps showing what you chose and is used again when you leave lightgun mode.
- Clicks go to the PC exactly where the gun points this frame: the click smoothing of **Click steadiness** (the aim from before the trigger pull, the double-click wait and the hold) is off.
- The trigger takes hold of the move pill below the picture and of the keyboard's bar, and of nothing else: on the picture it always shoots, wherever the aim then goes. The grip grabs the pill, a corner, the keyboard's bar, the stats window, the cog menu, the [passthrough window](#passthrough-window) and a floating PC Keys sheet.
- A short, strong pulse runs through the controller on every shot (the recoil). `lightgun_recoil = false` turns it off.
- The dot where the gun points stays as the **Ray** row has it. Set Ray to Dot to keep the dot and hide the beam.
- Optional reload: with `lightgun_reload = true`, a trigger pull that starts off the picture (in the room or in the margin round the picture; also on the pill's row while a room holds the screen still) is a right click for as long as you hold the trigger. Many light gun games and emulators use a shot off the screen to reload, and a right click is the button they ask for. A pull that starts on the picture is a left click even if you swing off it.

The PC sees one mouse, so this is a single-player light gun; the host cursor is also drawn into the video by Sunshine and Apollo, which the Moonlight protocol cannot hide.

### Gamepad mode

The two controllers become one Xbox controller on the PC.

| Frame control | Xbox button |
| --- | --- |
| A, B, X, Y (right) | A, B, X, Y |
| Menu (right) | Start |
| View (left) | Back (Select) |
| d-pad (left) | d-pad |
| Left and right thumbsticks, stick clicks | Left and right sticks, LS, RS |
| Left and right triggers | LT, RT |
| Left and right bumpers | LB, RB |
| Left and right grips | LB, RB (change with `pad_grip`, see [below](#advanced-configini)) |
| Left View and right Menu, held together for a quarter of a second | Guide (the Xbox button) |

Start and Back reach the PC as you press them. If you keep both down for a quarter of a second they turn into Guide, which stays down while you hold them, and neither of them is sent after that until you let go of both. The Start and Back button presses of the first quarter of a second still reach the game. If you also press both bumpers (Start, Back, LB and RB is the disconnect chord) it is the disconnect chord and not Guide.

`back_as_guide = true` in `config.ini` (or **Back button as Guide** on the launcher's Settings page) makes the left View (Back) button the Guide button on its own, for games and Steam's Big Picture that want Guide often. The PC then gets no Back from it, except while Start is held: Start with View stays Start and Back, so the quarter-second Guide hold and the disconnect chord work as before. Pressing View first and Start after sends a short Guide before the chord; press Start first if that matters.

The stick dead zone is 7 % of the way out. Move the launcher's **Adjust analog stick deadzone** slider above 0 and the controllers use that value instead (1 to 20 %). Values below 0 are dead zone compensation, which only physical gamepads use.

The PC's rumble drives the controllers in gamepad mode. By default both controllers get the stronger of the PC's two motors, so a game that uses one motor is felt in both hands; the trigger motors (when the PC sends them) add to the controller on their side. `rumble_mix` and `rumble_intensity` in `config.ini` change this (see [below](#advanced-configini)). If you feel nothing, `moonlight.log` has `rumble: the host's first request` when the PC's first rumble arrives, and `rumble on the left controller ... runtime said` for what the headset's runtime did with it. No first-request line means the PC sent no rumble (check Enable Rumble in the launcher and the PC's gamepad type).

### Gyro in gamepad mode

The Frame controllers' gamepad has no gyro unless you ask for it. `pad_gyro` in `config.ini` (or **Gyro from the headset** on the launcher's Settings page) sends the turn of one of two things to the PC as the gyro of a gamepad, for gyro aiming in Steam Input:

- `controller`: the right controller's turn (the left controller's when the right one is not tracked), as it points.
- `head`: the turn of your head.
- `off` (the default): the gamepad is an Xbox pad with no motion, as before.

With it on, the gamepad tells the PC it is a PlayStation pad with a gyroscope and an accelerometer. The PC then makes a DualShock 4 for it, so games and Steam Input show PlayStation button names for the controllers. The setting is read when gamepad mode turns on (turn gamepad mode off and on after changing it); a physical gamepad's own motion is a separate thing and is never mixed with this one. Motion goes out only in gamepad mode, only when the PC asks for it, and only for the controllers' own gamepad. With a panel open the gyro is held still.

The gyro is in degrees per second about the controller's own axes, the way a DualShock 4's is: turning the controller right is a negative yaw. The accelerometer is gravity alone, the way a still controller or head tilted like this would read; it does not send the movement of your hand.

`pad_gyro_ratchet` picks when the motion is sent. `always` (the default) sends it all the time. `stick_touch` sends it only while the right thumb touches the right thumbstick, the usual Steam Input ratchet, so you can lift the thumb to reposition the controller. While the thumb is off, the PC is told the gyro is still. The touch is read on the Steam Frame controllers; with other controllers, with hand tracking, or if SteamVR refuses the touch binding, `stick_touch` behaves as `always`, and `moonlight.log` says so.

**On the PC**, this needs a host that emulates a DualShock 4 for a PlayStation pad: Apollo (or Sunshine) with ViGEmBus installed and the gamepad type left on Automatic (or set to DS4). Steam Input only sees native gyro from that DualShock 4, so on a host that always makes an Xbox 360 pad the gyro cannot arrive.

### Gyro as mouse

In gamepad mode, **Gyro as mouse** on the launcher's Settings page (`gyro_mouse` in `config.ini`) moves the PC's mouse when you turn the right controller. While the left trigger is held limits it to aiming. The game has to take a mouse and a gamepad at the same time.

- It starts once you've let go of every button, trigger and stick.
- With When the gyro is sent on While the thumb touches the right stick, lift the thumb to turn the controller back without moving the mouse.
- Gyro from the headset sends nothing while this is on.

### Motion aim

For shooters you play with a mouse and keyboard. Turning the right controller (or the left one) moves the PC's mouse, and the buttons and sticks press keys and mouse buttons. Turn on **Motion aim** in the cog's Controls tab or on the launcher's Settings page under Input settings (`motion_aim` in `config.ini`). It starts once you've let go of every button, trigger and stick.

| Control | Left | Right |
| --- | --- | --- |
| Trigger | Right click | Left click |
| Grip | Hold for finer aim | Hold to bring your hand back without moving the mouse |
| Stick | W, A, S, D | Up and down: mouse wheel |
| Stick click | Shift | F |
| Bumper | Tab | G |
| Face buttons | | A Space, B Ctrl, X R, Y E |
| D-pad | Up 1, right 2, down 3, left 4 | |
| View, Menu | View: Esc | Menu: the cog menu |

Change them in the `[motion]` section of `bindings.ini` or on the **Controller bindings** page ([Changing the buttons](#changing-the-buttons)).

- With **Motion aim controller** on **Left**, on the launcher's Settings page (`motion_aim_hand`), the left controller aims and the buttons change sides: the left trigger is left click, the right stick is W, A, S, D, and the d-pad and Y, B, A, X trade places. View and Menu stay where they are, and so does any button you've changed yourself. If you have the [PC Keys on your wrist](#pc-keys-on-your-wrist), set **PC Keys wrist** to Right, so looking at them doesn't turn the hand that aims.
- [Pointing controller](#pointing-controller) only counts in pointer mode, so Motion aim ignores it. If you're left-handed, set both to Left.
- **Motion aim speed** (`motion_aim_speed`) sets how far the mouse moves for the same turn. 100 % is 10 pixels a degree.
- **Motion aim vertical speed** (`motion_aim_vertical`) sets how much of that up and down gets. Lower it if your aim wanders up and down when you turn.
- **Motion aim acceleration** (`motion_aim_accel`) moves the mouse further on a fast turn. It starts at 30 degrees a second and is full from 240, where 100 % is twice as far. Finer aim has none.
- **Motion aim dead zone** (`motion_aim_deadzone`) is how fast the controller has to turn before the mouse moves, in degrees a second.
- With Motion aim on, the **Gamepad mode shortcut** (hold left View and left grip for half a second) switches between it and the pointer. For gamepad mode use the bar's button or the Controls tab's **Mode** row.
- A menu opening, the headset coming off, or the aiming controller losing tracking stops the mouse and lets go of every key. Let go of all the controls and it starts again.
- The ray is back while a menu is up, for the menus and the bar. It doesn't move the PC's mouse until you switch to the pointer.
- Head aim and head-look pause while you play with it.

### Head-look (experimental)

`head_look = true` in `config.ini` (or **Head turns the game's camera (first-person games)** on the launcher's Settings page, under Input settings) makes your head the mouse for first-person games, the way a game's look control works: turn your head right and the PC's mouse moves right, look up and it moves up. It is meant for games streamed in side by side 3D in a room, where the screen stays put and you look around inside the game. It only works in pointer mode, and only with the screen locked to your head (**Head locked**) or with a room up; a screen placed in the world without a room is left alone. The speed is `head_look_px_deg` (pixels a degree, 1 to 30, default 8; the launcher's **Head camera speed** row steps through it), and the dead zone is Head aim's (`head_aim_deadzone`, degrees a second: a slower drift sends nothing). It is 3DoF: only turning counts, not leaning. The ray keeps working on top: while head-look is on, moving the ray nudges the cursor by how far its point moves instead of placing it.

To turn back without turning the game, hold a **grip** (either one, as long as it is bound to nothing, which it is by default in pointer mode) and turn your head; let go and it carries on from there, like lifting a mouse off the desk. Any other control can be the pause too: bind it to `app:lookhold` in `bindings.ini`. A panel opening (cog, keyboard, PC Keys sheet) also pauses it. Head aim (the bar's button and the Controls tab's row) wins where both could act, so with the screen head locked and Head aim on, Head aim's speed is used; in a room Head aim cannot act and head-look takes over. `moonlight.log` says `head-look on`, `head-look paused while its hold is down` and how far it moved the mouse every few seconds.

### Relative mouse

`mouse_mode = relative` in `config.ini` (or **Mouse mode** on the cog's Controls tab, or on the launcher's Settings page under Input settings) sends how far the pointer moves on the picture instead of where it is, the way a real mouse does. Use it for games that capture the mouse and ignore its position: first-person games, and games whose cursor jumps or sticks to an edge with the default. Moving the ray across the picture moves the PC's mouse by the same number of stream pixels; the dot still shows where the ray lands, but the game's own cursor (if it draws one) goes its own way. With **Picture shape** set, it counts the pixels of the stretched picture, so the mouse goes as far up as across for the same movement of the ray. Taking the ray off the picture and back somewhere else does not throw the mouse. `absolute` (the default) puts the PC's cursor where the ray lands, Moonlight's remote desktop mouse, which is what desktops and menus want. Head aim and head-look already move the mouse this way while they are on.

**Mouse speed** (`mouse_speed`) sets how far the mouse goes for the same movement of the ray.

### Pointing with your head

`pointer_source = head` in `config.ini` (or **Pointer: Head** on the cog's [Accessibility](#accessibility) tab, or **Pointer** on the launcher's Settings page, under Accessibility) points with the middle of your view instead of a controller, for when holding a controller up is hard. A dot shows where you point (the beam would run out of your face, so there is none), smoothed so a still head holds it still; the PC's cursor follows it. Either controller's trigger clicks, on the picture and on the headset's own menus. With `head_dwell_ms` set (400 to 2000; 0, the default, is off), resting the dot on one spot for that long clicks it: a circle goes round and closes in on the dot while it counts (its size, and the dot's, is the Accessibility tab's **Dot size**), and moving it more than about a degree (two with the eyes) starts the count again. After a click, move the dot away and back to click again. Dwell never clicks the move pill, the corners or the keyboard's bar (a press there would grab them), and never lands beside an open menu (a press there would close it). Gamepad mode is unchanged. `pointer_source = gaze` is the Accessibility tab's **Eyes**: the same, with the dot following your eyes while SteamVR gives eye tracking to apps, and your head while it does not.

### Hand tracking

`hand_tracking = true` in `config.ini` (or **Hand tracking** on the launcher's Settings page, under Input settings; off by default) lets you point with your hands instead of the controllers. A hand's ray is the pointer, and a pinch of thumb and index finger is the trigger: a left click on the picture, a press on the bar and the menus.

**The triple pinch** locks the hands out, so a stray pinch does not click: pinch three times quickly on one hand (the third within 0.9 seconds of the first). The headset shows "Hands locked"; locked hands have no ray and send no clicks. The same triple pinch unlocks them ("Hands unlocked"). The first two pinches are ordinary clicks, the third is never sent to the PC. Controllers are never locked. The first time a hand points in a session, a sheet explains this; **Don't show this again** keeps it away.

### Wrist glance

With **Wrist glance** on (the cog's Controls tab, or the launcher's Settings page under Input settings), turn your palm or the inside of your wrist towards you and a small strip shows the time, the headset's battery and how long you've been playing this stream. Turn it away and it goes. It works with a controller in your hand, and with a bare hand when Hand tracking is on (hold the palm there for a moment).

The time played starts when the stream connects and keeps counting through a reconnect. A new stream starts from zero. With no stream the strip only has the time and battery.

It gives way to anything else on that wrist: the stats (Stats position) and the PC Keys sheet (On wrist). With the stats on both wrists there's no glance. It also stays away while a menu or the keyboard is open, while the PC Keys sheet is up, and for bare hands while they're locked. In gamepad mode and with Motion aim it's only on bare hands, since turning a controller is part of playing.

### Head tracking for PC games (opentrack)

Games with head tracking (flight and racing simulators that take TrackIR or FreeTrack) can follow your real head through [opentrack](https://github.com/opentrack/opentrack) on the PC. With `opentrack = true` in `config.ini` (or **Head tracking to opentrack** on the launcher's Settings page, under Input settings), the headset sends your head's position and turn to the PC every frame while a stream is running, as opentrack's "UDP over network" packet: x, y, z in centimetres, then yaw, pitch and roll in degrees. It goes to the PC you are streaming from unless `opentrack_host` names another address or name, on UDP port `opentrack_port` (4242, opentrack's own default). Sending never holds up a frame: a packet that cannot go out at once is dropped, and the next frame sends a newer one.

**On the PC:** install opentrack and start it. Under **Input** choose **UDP over network** and press the hammer button next to it: the port must be the same as `opentrack_port` (4242). Under **Output** choose what the game reads: **freetrack 2.0 Enhanced** for most TrackIR and FreeTrack games, or **Virtual joystick** for games that take a joystick. Press **Start**; the octopus in opentrack's window turns with your head once the stream is up. Let Windows Firewall allow opentrack on private networks when it asks (or allow UDP port 4242 in). Press opentrack's **Center** key (set one under Options, Shortcuts) while you look straight at the screen; opentrack then measures from there. Yaw is positive turning left, pitch positive looking up and roll positive tilting your head to the left; if a game turns the wrong way, tick **Invert** for that axis on opentrack's Output tab. The curves under **Mapping** set how far the game turns for each degree. `moonlight.log` says `opentrack: the head pose goes to <address>:4242 every frame` once the first packet is out, and how many went when the stream stops.

### Changing the buttons

`~/.config/moonlight-xr/bindings.ini` says what each control does. The first start writes it with every default as a line that starts with `#`, so it changes nothing until you take the `#` off a line and edit it. For example:

```ini
[pointer]
right.y = key:F                ; Y presses F on the PC
left.dpad_left = key:ctrl+shift+esc

[gamepad]
right.grip = key:R             ; the right grip presses R instead of RB

[app "Time Crisis 2"]          ; only while this app (its name in the app list) is streamed
pointer.right.trigger = mouse:left
```

An action is `key:` (a key, with `ctrl+`, `shift+`, `alt+`, `win+` in front), `mouse:left|right|middle|x1|x2`, `wheel:up|down|left|right`, `pad:` (a gamepad button, gamepad mode only), `stick:` (what a whole thumbstick does: `scroll`, `mouse`, `wasd`, `arrows`, `dpad`) or `app:keyboard|ray|recentre|cog|3d|gamepad|bringhere|host|zoomin|zoomout|zoomreset|lookhold|aimfine|passthrough|passwindow` (`zoomin`, `zoomout` and `zoomreset` are [Zoom and pan](#zoom-and-pan); `lookhold` pauses head-look while held; `aimfine` and `lookhold` are the grips of [Motion aim](#motion-aim); `passthrough` and `passwindow` are in [Rooms and passthrough](#rooms-and-passthrough)). **Stick mouse speed** on the flat window's Settings page (`stick_mouse_speed`) is how fast `stick:mouse` goes. A line that is not right is left out: `moonlight.log` says which line and why, and the headset shows "bindings.ini: N errors, see log". The mode switch shortcuts, the disconnect chord, the right Menu with the right grip (pointer mode's way back to the controllers) and the grips' grab over the move pill, the corners, the keyboard's bar, the stats window, the cog menu, the [passthrough window](#passthrough-window) and a floating PC Keys sheet cannot be changed. `[onehand]` is the controller that doesn't point ([Pointing controller](#pointing-controller)). The full list is in the file itself. The flat launcher's **Controller bindings** page edits the same file ([BINDINGS.md](BINDINGS.md)). The headset reads the file when a stream starts, so a change takes effect at the next stream start.

### Switching between the modes

- Hold the **left View button and the left grip** together for half a second (the default shortcut).
- Or, with the other two shortcuts, **click both thumbsticks**, or **squeeze both triggers and both grips**: press the second within 0.15 seconds of the first and hold them all for 0.3 seconds.
- Or, in pointer mode, select the Gamepad / Pointer button on the bar, or the **Mode** row in the Controls tab.

Only the shortcut you chose works; the other two do nothing. Choose it with **Gamepad mode shortcut** on the flat window's Settings page (Gamepad settings) or `gamepad_toggle` in `config.ini` (see [below](#advanced-configini)); the Controls tab's Mode row shows the one in use. A shortcut works both ways and cannot be rebound in `bindings.ini`.

The headset shows "Gamepad mode" or "Pointer mode". In gamepad mode the menus close.

With **Controllers start as** on Gamepad, on the flat window's Settings page (`controllers_start` in `config.ini`), every stream starts in gamepad mode. A [stream profile](#stream-profiles) has its own, so it can be one game. It switches when the picture is up, both controllers are on, every button is let go and no menu is open. The notice says how to get back to the pointer. With **Motion aim** on this does nothing: the headset starts in motion aim, and the shortcut switches between that and the pointer.

## Moving and sizing the screen

| What | How |
| --- | --- |
| Move the screen | Grip the move pill under the screen, or pull the trigger on it, and move your hand. Letting go of the button you took hold with lets go. |
| Push it away or pull it closer | While holding the pill, push the thumbstick of the hand holding it up (farther) or down (closer). A push on a slant counts, and most of the way to the rim is full speed: 1.5 m a second either way. 0.3 to 8 m. |
| Turn or tilt it | While holding it, push the other hand's thumbstick left or right to turn it, up or down to tilt it. |
| Resize | Grip a corner of the screen, or pull the trigger on it. The corner's handle reaches just under 2 cm into the picture, so the desktop's own corners (the Start button) still click. In a room this sets the room's screen size. |
| Curve | Screen tab, Curve. |
| Recentre | Press d-pad up in pointer mode (`app:recentre`), or use SteamVR's recentre. The screen turns to where you face and keeps its distance, size and curve. |
| Move the headset keyboard | Grip or trigger on the keyboard's bar. The thumbstick pushes and pulls it the same way. The other hand's thumbstick turns and tilts it. |
| Move the cog menu | Hold a grip anywhere on it and move your hand, with the triggers let go: a trigger only ever presses its rows and sliders. The thumbsticks push, resize, turn and tilt it like the keyboard. It opens there for the rest of the session, until a recentre puts it back over the cog button. Switching Head locked on or off puts it back too. |
| Move the stats window | Grip anywhere on it and drag. The other hand's thumbstick turns and tilts it. Past 8 m (in a large room) it moves faster and keeps its size in your view, and it can go back as far as it hung. Reset outside a room, a recentre, or a room coming up or going away puts it and a moved keyboard back by the screen. |
| Move or resize the passthrough window | Grip anywhere on it and drag. While holding it, the thumbstick moves it farther or closer (up, down) and makes it bigger or smaller (right, left). The other hand's thumbstick turns and tilts it. See [Passthrough window](#passthrough-window). |
| Reset | Screen tab, Reset. |

### Follow and comfort

Follow is a lazy head lock. A screen fixed to the head never leaves your view, which some people find tiring or queasy; a screen fixed in the world makes you turn all the way round to find it again. Follow sits between: look around inside the leash and the screen holds still, look further and it glides after you (a slerp over 0.6 s, slow at the start and the end) and stops. It keeps its distance from you, its size and its tilt, and it waits while a menu is open, while you hold the screen, in a room and in the launcher's lists.

If it makes you uneasy, make the leash larger (up to 60°) so it moves less often, or use Off or On. Sit still for the first try: a screen that moves while you turn your head is the most noticeable thing to get used to. Following is a world-locked mode, so Head aim (which needs Head locked) is off while it is.

## Split screen

One wide stream, such as 3440x1440 or 5120x1440, shown as separate screens you place yourself. The PC still sees one display. **Two** is a half each, **Three** a third each, **Wide centre** the middle half with a quarter on each side. The row is on the Picture tab and on the flat window's Settings page.

- Point under a screen for its bar. The bar and the corners work on that screen alone, and so do the Screen tab's Distance, Height, Tilt, Rotate, Curve and Size.
- The Screen tab's Reset puts the screens back as they start. A recentre turns them all together.
- Each choice keeps its own places. The single screen's place is not changed, and comes back when you turn Split screen off.
- With **Look per app** on, each app keeps its own choice. The places are the same for every app. See [Look per app](#look-per-app).
- The screens start flat. Until you move, turn or size one, their edges stay side by side whatever their curves. Only screens you have placed yourself can cover each other.
- With any of them curved, Supersample is not used.
- The screens have no glow and no edge fade. Preset and Bring here are for the single screen.
- The single screen shows while 3D is on, in a room, with Head locked on or Follow, while zoomed in, and in the flat window. The split comes back after.

In `config.ini` it is `[screen] split` (`off`, `two`, `three`, `wide-centre`), and the places are `split_two`, `split_three` and `split_wide`. Delete a place's line to start it over.

## Zoom and pan

Zoom shows a part of the picture filling the screen: 100 % is the whole picture, 200 % the middle quarter of it (half across, half down), 400 % a sixteenth. It is for a desktop with small text, a game's map or a corner of the screen you keep looking at. The steps are 100, 125, 150, 175, 200, 250, 300, 350 and 400 %.

There is no cog row for it. Bind it to a button in `bindings.ini` (see [Changing the buttons](#changing-the-buttons)):

```ini
[pointer]
right.y = app:zoomin           ; one step in, towards where the controller points
right.x = app:zoomout          ; one step out
left.dpad_left = app:zoomreset ; back to the whole picture
```

**Zoom in aims.** The point of the picture the controller is pointing at stays under it, so to look at a corner, point at the corner and press zoom in, a few times if you want. To move around inside the zoom, zoom out a step, point at the new place and zoom in again. If the controller is not pointing at the screen, the zoom goes about the middle of what you see. A part never goes past the picture's edge: pointing at the very edge and zooming puts the edge on the screen's edge.

**The pointer follows.** The PC's mouse lands where you point, in the picture as it is shown, so it clicks what you see. With a 3D film in SBS or Top-bottom the zoom is inside one eye's half: both eyes zoom into the same part and neither reads the other's half. The glow around the screen is made from the part you see, and the black bars of a letterboxed film are still found over the whole frame.

**It is remembered for each app**, with the screen's place (the Screen tab's Remember per app): zoom into a game's map, quit, start the game again and it is zoomed. An app you have not set one for starts with what is on. Forget on the Screen tab drops the remembered zoom with the rest of the layout. The flat launcher's Settings page has a **Zoom** row (press it to step) for the zoom a stream starts with, and `[display] zoom`, `zoom_x` and `zoom_y` in `config.ini` hold the zoom and where its middle is, in percent across and down the picture (0 the left or top edge, 100 the right or bottom edge).

## Rooms and passthrough

The Environment button opens the Rooms picker:

| Choice | What you see |
| --- | --- |
| Passthrough | The Frame's cameras around the screen |
| Black void | Black (the default) |
| Home Theater | A home cinema room |
| Grand Cinema | A large cinema. The screen size is fixed. |
| Synthwave | A neon landscape |

The choice is remembered. Inside a room the bar's move pill does nothing, and rows of the Screen tab that do nothing there are greyed "set by the room".

For a quick look at the real room, bind `app:passthrough` to a controller button ([Changing the buttons](#changing-the-buttons)). It has no button until you give it one. A press switches passthrough on, and the next press brings back the room or the void you were in. It works in pointer mode, gamepad mode and motion aim. It does not change your choice in the picker, so the app still starts with that.

In passthrough you can already see your controllers, so the controller models and the glow are off: drawing them over the cameras adds GPU load and can cause stutter, ghosting or glitches. On the Controls tab, **Show controllers** is greyed with "off in passthrough". Pressing it asks "Controllers in Passthrough?", and turning **Glow** on asks "Glow in Passthrough?". **I Understand** draws them in passthrough too and the headset remembers your answer (`passthrough_controllers_ok`, `passthrough_glow_ok` in `config.ini`); **Cancel** changes nothing. The void and the rooms are not affected. The Settings page in the flat window asks the same questions.

### Passthrough window

**Passthrough window** on the cog's Room tab opens a hole with soft edges in the void or the room, and through it you see the real world. Use it to see your keyboard without leaving the void. It starts 60 cm wide, low in front of you, where a keyboard would be. The flat window's Settings page has the switch too, and `app:passwindow` puts it on a controller button ([Changing the buttons](#changing-the-buttons)).

- In pointer mode, with the menu closed, hold either controller's **grip** on it to move it. The thumbstick of that hand moves it farther or closer (up, down) and makes it bigger or smaller (right, left), from 20 cm to 3 m wide. The other hand's thumbstick turns and tilts it. The trigger does nothing on it.
- It stays where you put it in the room, also with the screen locked to your head. A recentre brings it round with the screen, also while it is off. In one of the app's rooms `app:recentre` moves neither (the Room tab's Reset puts the window in front of you again), and SteamVR's recentre turns the whole room. The place and the size are kept for the next stream.
- The screen, the menus and the controllers are always in front of it. In a room, you see through the furniture where the window is.
- It works with a flat or curved screen, with 3D, with Split screen and with the glow. In passthrough the row is greyed, because you already see everything.
- While it is on, the headset's cameras run, as they do in passthrough. With a flat screen in the void the headset also draws one more layer.

In `config.ini` it is `[vr] passthrough_window`, and `passthrough_window_place` is where you left it. Delete that line to start it over.

## 3D

The headset turns the 2D stream into 3D with a depth model running on the Frame. It works with any game or video. It adds about 80 ms between the picture and its depth, so fast motion can show soft edges.

- Turn it on or off with the bar's 3D button, the 3D tab, or the 3D switch on the flat Settings page.
- Comfort, Balanced and Strong set the depth. Depth and Convergence fine-tune it.
- 3D is on by default and remembered.
- The default model is ZipDepth Full (fp16, on the GPU). `depth_source` in `config.ini` (and the Depth model rows) chooses `zipdepth` (ZipDepth Full), `zipdepth-light` (ZipDepth Light: a smaller depth map, less GPU work, coarser depth edges), `edgepad` (EdgePad) or `off`.
- EdgePad has slightly tighter depth edges than ZipDepth Full in most scenes and loses more of the faint ones. I estimate 3 to 20 % more GPU work. I only measured it on a desktop, not on the headset.
- The depth model runs on the GPU (ncnn's CPU path is kept as a fallback).

### Edges

Each eye sees a little more of what is behind a person or an object on one side: the left eye on the left, the right eye on the right. Earlier versions filled that sliver by stretching the person's own edge across it, which showed as a fuzzy, furry outline in one eye only, most of all on hair or a dark outline against a bright sky or page. That gap is now filled from the background beside it, so the edge is as sharp in both eyes. This is on by default; `MLXR_HOLE_FILL=0` brings back the old look.

These five are on the flat window's Settings page, in `config.ini` (`[3d]`) and on the headset's 3D tab (Edge, Depth detail, Depth shape, Motion reset, Steady depth; they change the picture right away, and are greyed while the 3D source is SBS or Top-bottom, since the PC then draws the pair). On the tab Edge steps by 25, Depth detail and Depth shape by 10 and Motion reset by 5.

| Setting | Key | Values | What it does |
| --- | --- | --- | --- |
| Edge Sharpness | `edge_sharpness` | 0 to 100 | 0. How closely the depth keeps to the edges in the picture. 0 is the soft edges the 3D always had. Higher keeps hair, outlines and thin text on their own depth instead of blending them into what is behind; too high can make edges look cut out or blocky on text. |
| Motion Reset | `motion_reset` | 0 to 50 (%) | 0, off. The depth is smoothed over time so it does not flicker, which leaves a short trail of the old depth behind something moving fast. With this set, where the picture changes by more than this percentage between two depth maps the smoothing starts again there, so fast edges leave no trail. About 10 suits fast games; too low brings back flicker. |
| Depth Detail | `depth_scale` | 0 to 200 (%) | 100. Moonlight XR's depth scale. The depth between things near each other, such as a face in front of a wall, scaled without moving the picture as a whole further in or out. |
| Depth Shape | `depth_global` | 0 to 200 (%) | 100. The depth of the picture as a whole, from the near ground to the far sky, scaled toward the screen plane. Lower is easier on the eyes; Depth Detail keeps things standing apart. |
| Steady depth | `steady_depth` | `true`, `false` | `false`. Moonlight XR's Stabilise depth. Smooths small flickers in the depth of things that stand still. A clear change in depth goes through at once. |

At their defaults all five leave the picture the same as previous versions.

### Heat

3D keeps the Frame's processor busy, and over a long session the headset can get hot enough to shut itself down. The app checks the headset's CPU and GPU temperatures every 5 seconds. At 95 °C with 3D on, the depth model makes fewer depth maps a second (half, then half again if it stays that hot) and goes back up once the headset is under 85 °C; your `depth_rate` setting is not changed. At 98 °C (two readings in a row) a notice says the headset is getting hot. It comes back every 2 minutes while the headset stays that hot. At 100 °C, 3D turns off and a notice says why. That is not saved as your choice: the next session starts with 3D as you left it, and the bar's 3D button turns it back on. SBS and Top-bottom have no depth model, so there the headset only warns you. If the temperatures cannot be read, nothing changes. These levels may be adjusted in a later version.

## SBS 3D

If the PC renders the 3D itself, the headset can show it instead of making its own. This is for 3D films, games with their own side-by-side (SBS) mode, and games run through ReShade's SuperDepth3D or a similar 3D shader. Each eye sees its own half of the stream. The depth model does not run, so there is no 80 ms depth lag and no soft edges, and the CPU is free.

This is "3D cinema", not PC VR: the picture stays on the screen in front of you and does not follow your head. For PC VR games, use Valve's Steam Link on its own, outside this app.

Turn it on:

1. On the cog's 3D tab, set **3D source** to **SBS** (left eye in the left half) or **Top-bottom** (left eye in the top half). The flat window's Settings page has the same row. The bar's 3D button then reads SBS or TB.
2. Make the PC send the pair (see below).
3. If the depth looks inside out, the PC's pair has the right eye first: turn **Swap eyes** on, on the 3D tab or the flat window's Settings page. If you had set `[debug] eye_swap = true` for this, set it back to `false`: the two undo each other.
4. **Convergence** moves the two halves apart or together. 50 is the pair as the PC drew it.

**For one app only.** Put a tag in the app's name on the PC (Sunshine or Apollo) and its streams start in 3D by themselves:

| Tag | What the PC sends |
| --- | --- |
| `[SBS]` | Side by side, full-size |
| `[HSBS]` | Side by side, half-size |
| `[TAB]` | Top-bottom, full-size |
| `[HTAB]` | Top-bottom, half-size |

For example `Trine 5 [HSBS]`. Your own 3D source isn't changed. If the app or its PC has a stream profile set to SBS or Top-bottom, that is used instead of the tag.

**When you forget.** Turn on **SBS 3D notice** on the flat window's Settings page, and a notice says so when the picture looks like SBS or Top-bottom 3D while it's shown as 2D. It comes once a stream and never changes the 3D source itself: hold the bar's 3D button and pick the source. If Full-size SBS isn't set for the pair, for example it's off and the film is 3840x1080, the notice sends you to the Settings page instead: turn on **3D**, set **3D source**, then **Full-size SBS**, and start the stream again. It looks only while 3D is off and the 3D source is the depth model, and not in a stream where a tag, a profile or you already picked the source. The picture has to move for a few seconds first, so a paused film or a still desktop never brings it up. A very dark film or very strong 3D can be missed.

With the 3D switched off, you see the PC's whole picture, both halves, and the pointer lands where you point on the PC's desktop. Use it to get at the desktop or a menu, then switch the 3D back on. The screen keeps its Size.

**Half-size or full-size.** A half-size pair squeezes both eyes into one normal frame, so each eye has half the width (SBS) or half the height (Top-bottom). The headset stretches each half back to 16:9. This is what most 3D films and ReShade use, and it needs no change on the PC. A full-size pair puts two whole pictures side by side, for example 3840x1080 for two 1920x1080 eyes. It is sharper, but the stream is twice as large. Turn on `[3d] sbs_full` (Full-size SBS on the Settings page) for it. The screen still shows a 16:9 picture. A full-size pair has the same shape as a Super Ultrawide (32:9) picture, and only the 3D source says which it is: with SBS and Full-size SBS on, a 32:9 stream is always shown as a pair, and a notice says so when it starts. For a 2D Super Ultrawide picture, set 3D source to Depth.

**The Apollo virtual display.** With Apollo, the PC can make a display of exactly the stream's size:

- Half-size (recommended): keep the stream at 1920x1080 (or 2560x1440). Turn on Use virtual display. Set the game or player to its SBS (or Top-bottom) mode, full screen.
- Full-size: set Aspect ratio to Super Ultrawide (32:9) and Video resolution to 1080p (3840x1080) in the flat window's Settings page and turn on Use virtual display. Apollo makes a 3840x1080 display. Set the game to render side by side across it, and turn on Full-size SBS.

Do not use 4K (3840x2160) full-size SBS for now. The headset decodes 4K, but a test on a home network could not carry a 4K stream at 150 Mbps: the picture stalled and lost frames. 3840x1080 is half of that and is the largest pair to try.

The mouse pointer lands on the left eye's half of the PC's desktop. The ambient glow is made from the left eye's half, and the black-bar detection is off in this mode, since the seam between the halves is not a letterbox. [Zoom](#zoom-and-pan) works inside each eye's half.

## Controllers

The cog's **Controls** tab has the controller rows together: **Mode**, **Mouse mode**, **Show controllers**, **Ray**, **Pointer sleep**, **Click steadiness**, **Click sound**, **Scroll speed**, **Mouse switching**, **PC Keys position**, the head aim rows, **Motion aim**, **Keyboard** and **Pointing controller**.

| Row | What it does |
| --- | --- |
| Show controllers | **Off** (the default) draws no controller in the headset. The other cells draw one in each hand: **Frame** is the Steam Frame controller itself (the installer converts SteamVR's own models on your Frame, so they match the real controllers and move with your buttons and sticks; Valve's models are never in the download; if the conversion failed no controller is drawn and `moonlight.log` says why), and **Gun** is a Glock 17 with a weapon light, held like a light gun: it is drawn at the ray, with the barrel pointing along it and the muzzle where the dot is, and its trigger moves as you pull yours (the model is by 8sianDude, CC BY 4.0; a `gun_left.model` and `gun_right.model` of your own in `~/.config/moonlight-xr/models/` are drawn instead, see [Custom controller models](CUSTOM_MODELS.md#the-gun-model)). Controllers are hidden in passthrough. The choice takes effect at once and is kept for the next session. |
| Mode | Pointer or Gamepad. A stream starts in pointer mode, unless **Controllers start as** is on Gamepad or Motion aim is on. |
| Ray | Off, Dot or Ray: how the pointer shows. |

**A model of your own.** `controller_model = custom` in `config.ini` (or the launcher's Settings page, under Input settings, **Show controllers**: press the row until it says Your own model) draws the model you put in `~/.config/moonlight-xr/models/`. The cog has no cell for it. If the files are missing or cannot be read, the Frame controllers are drawn and `moonlight.log` says why. How to make the files: [Custom controller models](CUSTOM_MODELS.md). Older config files that say `controller_model = true` or `false` still work (Frame and Off), and `generic`, the plain controller earlier versions had, reads as Frame.

**Bar = this session, cog = saved.** The bar's Ray, Gamepad / Pointer and Head aim buttons change this session only. The cog's Ray row and Show controllers are kept for the next session.

The bar is hidden until the ray is over it. With **Ray** set to **Off** (no beam and no dot), a faint beam shows only while the controller points into the bar's area under the screen, so you can still find the bar. Anywhere else nothing extra is drawn; with a panel open the faint beam and the dot show, so the panel can be aimed at.

## Keyboards, mice and gamepads

| Device | Notes |
| --- | --- |
| Headset keyboard | The bar's Keyboard button. **Compact** has letter, symbol and function sheets. **Full** is a tenkeyless layout. On both, tap a modifier (Shift, Ctrl, Alt, Win) for one key press, hold it half a second to lock it (a locked key turns blue; tap it again to let it go). On Compact, a locked Shift keeps the capitals on, and pressing Shift twice locks it too. Backspace, Space, Delete, the arrows, Home, End, Page Up and Page Down repeat while held. Hold a letter on Compact for its [accented forms](#accented-letters). The key at the right switches between the layouts. Under the keys, on both layouts, every sheet and every keyboard map, a row of media keys: previous, play/pause, next, mute, volume down and volume up. They press the PC's own media keys, so they change the PC's volume and the PC's player, not the stream's. Hide, the bar button or a press elsewhere closes it. |
| Bluetooth keyboard | Pair it in SteamOS. Keys go to the PC while the stream is in front. The app takes the keyboard for itself during the stream. |
| Bluetooth mouse | Same as the keyboard. While you use the mouse, the controller ray does not move the cursor. Hold the middle button for 3 seconds for the free pointer ([below](#a-mouse-in-the-headset)). |
| Bluetooth gamepad | Pair it in SteamOS. It shows up as a gamepad on the PC; once you use it the Frame controllers' gamepad steps aside ([below](#frame-controllers-and-a-gamepad-together)). The Steam Virtual Gamepad copy of the same pad is ignored. Hold Start for a second and it becomes the PC's mouse ([below](#a-gamepad-as-the-pcs-mouse)). Start+Select+L1+R1 disconnects. |

Gyro from Bluetooth pads reaches the PC as a DualSense-class pad. A pad with a gyroscope (a DualSense, DualShock 4 or Switch Pro pad, for example) tells the PC so when it arrives, and the PC asks for the motion data only when a game or Steam Input wants it. This needs Apollo or Sunshine with DS4 emulation on the PC (Apollo: ViGEmBus installed). The Frame controllers in gamepad mode are an Xbox pad and send no motion, unless you turn on `pad_gyro` ([Gyro in gamepad mode](#gyro-in-gamepad-mode)), and then only on their own gamepad. The same pad's battery level, touchpad (DualSense) and light bar colour are passed on too.

### A mouse in the headset

A USB or Bluetooth mouse moves the PC's cursor, as on a desk: it is pinned to the PC. Hold its middle button (the wheel click) for 3 seconds without moving it, and a ring fills where you look; then it is a free pointer. A notice says "Mouse: Free pointer. Hold middle click to pin it". The free pointer has its own ray and dot and reaches everything in the headset: on the picture its moves, buttons and wheel go to the PC; on the bar, the cog, the keyboard and the other panels the left button presses, and on the screen's bar and corners it grabs, moves and sizes the screen. A controller moved or pressed takes the pointer back; the mouse takes it again when it moves. Hold the middle button 3 seconds again to pin it ("Mouse: Pinned to the PC. Hold middle click to free it"). Every stream starts pinned.

To keep the mouse always pinned, turn **Mouse switching** off (the cog's Controls tab, or the flat window's Settings page under Input settings). The middle button is then an ordinary click with no wait. `config.ini`: `[vr] mouse_switching`.

### A gamepad as the PC's mouse

Hold **Start** on a Bluetooth or USB gamepad for a second and the gamepad becomes the PC's mouse, for the desktop, launchers and menus a game pad cannot reach. A notice in the headset says so. The game sees that gamepad at rest for as long as it is a mouse. Hold Start again for a second to give it back.

| Control | While it is a mouse |
| --- | --- |
| Left stick | Moves the pointer, slowly at first and faster the further you push |
| Right stick | Scrolls (up and down, or sideways, whichever way you lean) |
| A, B, X | Left, right and middle click |
| LB, RB | Back and forward (the mouse's side buttons) |
| Y | Show or hide the headset keyboard, or in Flat the flat window's |
| D-pad | The arrow keys |

In Flat the keyboard has the gamepad while it's open: the D-pad or the left stick moves over the keys and A presses. Y or B hides it, and the gamepad is a mouse again.

Everything the PC had down is let go when the mode ends, when the stream goes out of focus (the dashboard, taking the headset off) and when the stream ends; the gamepad is a gamepad again after any of them. `pad_mouse_chord` in `config.ini` (or **Gamepad as mouse** on the launcher's Settings page) picks the chord: Start held, Start and Back held, or off. `pad_mouse_scroll` picks the scrolling stick (the other one points). The notice follows the **Notices** setting and is left out when that is **Off**.

### A gamepad's trackpad as the PC's mouse

**Gamepad trackpad** on the flat window's Settings page picks what the trackpad of a DualSense, DualShock 4 or 2026 Steam Controller does. **Gamepad** (default) sends it to the PC as part of the gamepad. **Mouse** makes it work like a laptop's trackpad on the PC, and the PC gets no trackpad or trackpad click from that pad. It's `pad_trackpad` in `config.ini`.

| On the trackpad | On the PC |
| --- | --- |
| Move one finger | Moves the pointer |
| Tap | Left click |
| Tap with two fingers | Right click |
| Move two fingers | Scrolls, up, down and sideways |
| Tap, then hold a finger down and move | Drags |
| Press the pad in | Left click, or right click with two fingers on it |

On a Steam Controller the right pad is the mouse and the left pad stays the gamepad's. Each of its pads feels one finger, so it has no right click or scrolling, and it needs a system new enough to report its pads (SDL 3.4.10 or newer).

### Frame controllers and a gamepad together

With the Frame controllers in gamepad mode and a Bluetooth gamepad in use, the PC would see two gamepads. `pad_arbitration` (or **When a gamepad is connected** in the launcher) decides: **pointer** (default) takes the controllers' gamepad off the PC the moment the gamepad is first used, so they point again; turn gamepad mode off and on to bring it back. **also_gamepad** leaves both. **sleep** is pointer, and the controllers' pointer rests while the gamepad was used in the last 20 seconds.

### The gamepad card

While a Bluetooth or USB gamepad is in use, a small card hangs in your lap: 45 cm below your eyes and 35 cm ahead of you in the direction you are facing, leaning back so its face looks at you. It follows your heading, not your head's tilt, so it stays in your lap when you look up at the picture, and it turns with you when you turn.

The card is a flat drawing of the gamepad, picked from the type the pad announces: Xbox, PlayStation, Nintendo, Steam Controller, or a plain generic pad. Whatever you do on the real pad lights up on the drawing: buttons and d-pad, bumpers, a trigger (a bar fills as you pull), a thumbstick (its cap follows the stick, and the ring lights when it is pulled or clicked) and the touchpad (a dot where your finger is). A **Gyro** mark lights while motion data from the pad is reaching the PC, which is the quick way to see that gyro works. Use it to learn which button is which, or to see that a pad is working at all.

**Gamepad card in the headset** on the flat window's Settings page (pressing the row steps it), or `pad_card` in `config.ini`, decides when it shows (the cog has no row for it: its Controls tab has no room for it): `auto` (default) shows it when you use the gamepad and takes it away 4 seconds after the last input; `on` keeps it up for as long as the gamepad counts as in use (20 seconds after its last input); `off` never shows it. It is for physical gamepads only: the Frame controllers in gamepad mode do not get one.

<a id="accented-letters"></a>
### Accented letters

On the Compact keyboard, hold a letter for half a second. Its accented forms take the place of the number row, with the plain letter first. Slide to one and let go, or let go and press one. Backspace puts the row away. The letters are a c d e g i l n o r s t u y z, in capitals too.

Those letters are typed when you let go of the trigger, so that holding one doesn't type it first. The others are typed as you press. With Ctrl, Alt or Win on, every letter goes as you press.

The accented letters go to the PC as text, so they work on any Windows layout. Some games and sign-in screens ignore text sent this way. The Full keyboard has no accented forms: its keys stay down while you hold them, which games need.

On a Linux PC with Apollo or Vibepollo, most apps don't take that text. With Sunshine it depends on the app. **Accents and symbols** set to **Compose key** on the flat window's Settings page (`[vr] accent_keys = compose`) sends the accented letters and the symbols as key presses instead. Short text you paste, and accents from Steam's keyboard, go that way too.

- The PC has to be on the US layout, with Compose on Shift + Caps Lock. Omarchy comes that way. Elsewhere set the XKB option `compose:caps`.
- Leave it on Text for a Windows PC, or a Linux PC with no Compose key there: an accent would turn Caps Lock on.
- Ghostty, and GTK 4 apps on a PC without an input method such as fcitx5, may not take accents this way either.
- It works with the QWERTY keyboard layout only. The PC's clipboard still pastes as text.

<a id="azerty-and-qwertz"></a>
### Keyboard layouts

The headset keyboard can show French (AZERTY), German (QWERTZ), Russian, Ukrainian, Korean or [Japanese](#japanese-keyboard) letters. Pick it in the launcher's Settings page under Input settings ("Moonlight XR keyboard layout"), or set `[vr] keyboard_keymap` in `config.ini` to `qwerty` (the default), `azerty`, `qwertz`, `russian`, `ukrainian`, `korean` or `japanese`.

**The PC has to be on the matching Windows keyboard layout**, except for Japanese. The keys do not send letters. Like a real keyboard, each one sends the position of a key on a US keyboard, and Windows turns that position into a character with the layout the PC is set to. This is the same for a Bluetooth keyboard. With AZERTY picked and the PC on a US layout, the key labelled "a" types "q". Pick the layout here that is active on the PC (Windows: Settings, Time & language, Language & region, Typing, and the language bar). The keyboard cannot see the PC's layout, so it does not switch by itself. With [Type as text](#type-as-text) on, the PC's layout doesn't matter for the letters, digits and signs, except for the ones listed there.

- **AZERTY** matches Windows "French (France)". The number row shows `& é " ' ( - è _ ç à`, and the Shift sheet shows the digits. The Compact keyboard has `ù` on the symbols sheet and the letter `m` at the end of the bottom letter row. The `^` key of the Full keyboard is a dead key, as on a real French keyboard.
- **QWERTZ** matches Windows "German (Germany)". The Compact keyboard has `ä ö ü ß` and the capitals on the symbols sheet, and the brackets `[ ] { } \ |`, `<` and `>` on the Fn sheet. `^` and the acute accent are dead keys on the Full keyboard, as on a real German keyboard: press a letter after them, or space for the accent alone.
- **Russian** matches Windows "Russian". The Compact keyboard has the digits on the symbols sheet, because the letters need the number row.
- **Ukrainian** matches Windows "Ukrainian (Enhanced)". The older "Ukrainian" layout has other characters on the key left of 1. The digits are on the symbols sheet here too.
- **Korean** matches Windows "Korean" with the Microsoft IME, which puts the syllables together on the PC. The **한/영** key (beside Esc on Full, on the Fn sheet on Compact) switches between Hangul and English. The Korean letters need the Noto Sans CJK font on the headset. Without it the keys say the US letters, type the same, and the 한/영 key says **Han**.
- The Full keyboard grows the extra key that French and German keyboards have beside the left Shift (`<` and `>`), so the left Shift is shorter. For the characters on AltGr (`@`, `#`, `{`, `[`, `|`, `\`, `€`), tap the right Alt: Windows reads it as AltGr on these layouts. The Compact keyboard types those characters as text, which works on any layout.
- The report sheet's note field and **Send text to PC** always show the QWERTY keys in the headset, or the Japanese ones if you picked those.

<a id="type-as-text"></a>
### Type as text

**Type as text** on the flat window's Settings page (`[vr] type_text = true`) sends the letters, digits and signs themselves instead of key positions, so the PC can be on any keyboard layout. It's off by default. It works in VR, on the Compact and Full keyboards and with Steam's keyboard. A stream profile holds it, so one app can have it and the others not.

These still go as keys:

- Anything with Ctrl, Alt or Win on. Shortcuts go by the PC's layout.
- The AltGr characters (`@`, `{`, `\` and so on) on the Full keyboard's French and German layouts. The PC has to be on that layout for them. The Compact keyboard sends them as text.
- Space, Enter, Tab, Esc, Backspace, Delete, the arrows, the F keys and the media keys.
- Anything typed in gamepad mode, or in a game that takes the mouse: with **Mouse mode** on **Relative**, or with head aim or motion aim on. With Steam's keyboard, only the Mouse mode and Motion aim settings count.
- Anything on Moonlight XR's Korean layout, or on its Full keyboard with Japanese picked.
- Anything from Full Keyboard.
- Letters, digits and signs you type in Flat, on the Quick Menu's **Keyboard** or SteamVR's.

Leave it off when:

- The PC runs Linux. Most apps there don't take text from Apollo or Vibepollo, and with Sunshine it depends on the app.
- You type in a game or on the Windows sign-in screen. Many ignore text.
- You type Japanese, Chinese or Korean with the PC's own input method. It only takes keys.

A key you hold repeats. On the Full keyboard's French and German layouts, `^` and the other accents go on the letter you press next. With **Accents and symbols** on **Compose key** and the QWERTY layout, Type as text does nothing.

<a id="japanese-keyboard"></a>
### Japanese

There are two ways to type Japanese.

With the PC's own IME, stay on QWERTY and type romaji. The PC turns it into kana and kanji.

With **Japanese** picked, the Compact keyboard has the kana in the usual 50-sound order, from right to left, and the headset does the kanji. The PC needs no IME and can be on any Windows layout.

The finished text goes to the PC as text. Most apps on a Linux PC with Apollo or Vibepollo don't take that, so use the PC's IME there.

- **あ**, **ア**, **ABC**, **記号** and **Fn** on the left switch between hiragana, katakana, Latin letters, symbols and the F keys. The digits are in the top row.
- **゛**, **゜** and **小** change the kana you just typed: か to が, は to ぱ, や to ゃ. Press again to change it back.
- What you type shows on the line at the top of the keyboard. Nothing goes to the PC until you press Enter.
- **変換** converts it to kanji. Press it again for the next candidate, or press a candidate in the top row, which also moves on to the next part of the phrase. Press a part on the line to go to it. **短** and **長** make that part shorter or longer.
- Backspace or Esc goes back to the kana. Typing on sends what was converted and starts the next word.
- Closing the keyboard, changing its layout or taking the headset off drops what you haven't sent.
- With Ctrl, Alt or Win on, the letters go to the PC as keys.

It goes to the PC as text, which some games and sign-in screens ignore. Use romaji there.

The conversion uses Anthy from the headset's SteamOS. Without it the keyboard types kana only and there is no 変換 key. The keys need the Noto Sans CJK font on the headset, and are the QWERTY ones without it. The Full keyboard shows the US letters.

### Steam's keyboard

This is experimental. Set **Keyboard** to **Steam** (the cog's Controls tab, or the launcher's Settings page under Input settings) to type to the PC with Steam's own keyboard. If you use another keyboard in place of Steam's, that one opens. The bar's Keyboard button, the `app:keyboard` binding and Y in a gamepad's mouse mode open it.

- Accents, emoji and finished Japanese or Korean words go to the PC as text. Plain letters go as the keys of a US keyboard, unless [Type as text](#type-as-text) is on. Enter, Backspace, Tab, Esc and the arrows go as keys.
- While it's up, the controllers don't click or scroll on the PC, and the gamepad rests.
- Its check mark closes it. Y types a space there. Opening one of the app's menus closes it too.
- Send keys, **Send text to PC** and the report's note always use the Moonlight XR keyboard. So does typing with your head or eyes.
- If Steam's keyboard doesn't open, you get a notice the first time and the Moonlight XR keyboard opens. If it can't be used at all, the Keyboard row is greyed and says why, until you start the stream again.

### Full Keyboard

This is experimental, and it doesn't open every time. Set **Keyboard** to **Full Keyboard** to type to the PC with the [Full Keyboard](https://github.com/TaiKeid/steam-frame-full-keyboard) app. Install and start it first. The bar's Keyboard button, the `app:keyboard` binding and Y in a gamepad's mouse mode ask for it, and a second press closes it.

- Ctrl, Alt, Win and shortcuts reach the PC, as they do in the flat window.
- If it isn't installed, you get a notice and your choice stays as it was. If it's removed later, the Moonlight XR keyboard opens.
- Steam's dashboard shows for a moment while it opens.
- If it doesn't open, you get a notice the first time and the Moonlight XR keyboard opens.
- If Steam's own keyboard comes up in its place, you get a notice: check that Full Keyboard is running.
- The controllers keep working on the PC while it's up.
- If you close it with its own button, the next press of the Keyboard button opens it again.

<a id="host-keys-for-the-pc"></a>
## PC Keys

The **PC Keys** sheet is a grid of keys to send to the PC, for the ones a headset keyboard makes awkward to reach. Press a cell and it is sent once, and the sheet closes. Every key goes the way the headset keyboard's keys go.

| Cell | Sends | Handy for |
| --- | --- | --- |
| Esc | Esc | |
| Win | The Windows key | Start menu |
| Win+D | Win+D | Show the desktop |
| Alt+Enter | Alt+Enter | Full screen in many games |
| Ctrl+Alt+Tab | Ctrl+Alt+Tab | App switcher that stays up |
| Shift+Tab | Shift+Tab | Steam overlay |
| Win+G | Win+G | Xbox Game bar |
| Win+Shift+Left | Win+Shift+Left | Move a window to the other monitor |
| Ctrl+V | Ctrl+V | Paste |
| Ctrl+Shift+Esc | Ctrl+Shift+Esc | Task manager |
| Alt+F4 | Alt+F4 | Close the window. It asks first: **Send** or **Cancel**. |
| Send keys... | Whatever you type next | Opens the headset keyboard waiting for one combo. Tap the modifiers (Ctrl, Alt, Win, Shift), then the key: the whole combo goes once. Hide cancels. |

After those come your own macros. With more than eight, numbered buttons in the header turn their pages.

In the header, left of **Close**, **Clipboard, commands** opens a second page of the sheet (**Back** returns; **Close** is there too): the PC's clipboard and the commands the PC offers. Both need an Apollo PC; see [Clipboard and PC commands](#clipboard-and-pc-commands-apollo) for what to set up on it.

<a id="pc-keys-on-your-wrist"></a>
### On your wrist

Set **PC Keys position** to **On wrist** (the cog's Controls tab, or the flat window's Settings page under Input settings) and the sheet is on your left controller too. It shows while you turn that wrist to face you. Point at a cell with the other controller, pull the trigger and let it go on the same cell. The sheet stays up until you turn your wrist away, so it has no **Close**.

For the right wrist, set **PC Keys wrist** to **Right** in the flat window, or `pc_keys_wrist = right` under `[vr]` in `config.ini`. The left controller presses it then.

It works in pointer mode and in gamepad mode. In gamepad mode the pressing controller's ray shows only while it is on the sheet, and a trigger pulled there doesn't reach the game. **Send keys...** and **Send text to PC** open the headset keyboard, so in gamepad mode they switch to pointer mode first.

If the stats are on the same wrist, the sheet is on the other side of it. Stats on the other wrist hide while the sheet is up. The sheet doesn't show while a menu is open, or while your head or eyes are the pointer. The bar's **Host** button and `app:host` open the ordinary sheet.

<a id="pc-keys-floating"></a>
### Beside the screen

Set **PC Keys position** to **Floating** and the bar's **Host** button (or `app:host`) opens the sheet to the right of the screen, where it stays open after each key. In pointer mode, hold a **grip** on it to move it, like the stats window: the stick brings it closer or makes it bigger. It goes back beside the screen when the screen is recentred or reset, and in the next session. **Close** or the **Host** button puts it away.

A key goes when you let go of the trigger on the same cell. The rest of the screen works as usual, and the press never clicks anything on the PC. In gamepad mode either controller's ray shows while it is on the sheet, and its trigger doesn't reach the game. The sheet hides while a menu is open.

### Macros

To add one in the headset, open the sheet, then **Clipboard, commands**, then **Edit macros**:

- **Add** opens the headset keyboard. Press the keys (the modifiers, then the key), type a name and press Enter. With no name it is called by its keys. Hide cancels.
- Pick a macro, then **Rename**, **Move left**, **Move right** or **Remove**. Remove asks first.
- **Hold** on that page keeps the picked macro's keys down for as long as you press its cell, for push to talk. A macro with other steps in it, or one that asks first, can't be held.

A macro added this way is one combo. For more steps, edit the file. Comments and the other lines in it stay as they are.

Macros live in `macros.ini` next to `config.ini` (`~/.config/moonlight-xr/macros.ini`, or `$MLXR_CONFIG_DIR/macros.ini`). The PC Keys sheet reads it each time it opens, so you can edit it and open the sheet again without restarting. A line is `name = steps`. The steps are separated by spaces or commas:

| Step | Does |
| --- | --- |
| `ctrl+shift+esc` | Taps that key with those modifiers held. Names are the same as in `bindings.ini` (`key:` names): letters, digits, `F1` to `F24`, `esc`, `tab`, `enter`, `space`, arrows, `volumeup` and so on, or a Windows virtual key as `0x41`. Modifiers are `ctrl`, `shift`, `alt` and `win`. |
| `down:alt` and `up:alt` | Presses a key and leaves it down, and lets it go. For when the order matters, like holding Alt while tapping Tab twice. A macro that ends with something still down lets it go. |
| `wait:200` | Waits that many milliseconds (1 to 5000) before the next step. |
| `hold:v` or `hold:ctrl+m` | Keeps the key down for as long as you press the macro's cell. A macro of these can't have other steps or a `!`, and holds up to four keys besides the modifiers. |

A `!` in front of the first step makes the macro ask first, like Alt+F4 does. A line starting with `#` or `;` is a comment, and so is the end of a line after ` ;` or ` #`. `[macros]` as a section heading is allowed and not needed.

```ini
[macros]
Task manager = ctrl+shift+esc
Alt-Tab twice = down:alt, tab, tab, up:alt
Snip = win+shift+s
Mute mic = ctrl+alt+m
Push to talk = hold:v
Paste and send = ctrl+v, wait:150, enter
Lock PC = !win+l
```

A held macro says **Hold** under its name. Its keys go down as you pull the trigger, and the sheet stays open. The ray can leave the cell while you hold. The keys come up when you let go of the trigger, and also when the sheet closes or hides, the controller loses tracking or changes, you switch to or from gamepad mode, the SteamVR menu opens, the headset comes off, you leave VR or the stream drops. With **PC Keys position** on **Floating** or **On wrist** you can hold one while you play. Only one can be held at a time.

An app can have macros of its own, up to eight, on a page only it shows. While you stream it, open **Edit macros** and press **App** at the top, then **Add**. Once it has some, **App** is on the main page too and comes up first when you start that app. In the file they go under a line with the app's name, as in `bindings.ini`:

```ini
[app "Elden Ring"]
Map = g
Pouch = hold:e
```

A section runs until the next one, so macros for every app go above the first `[app]` line, or below a `[macros]` line. Changing an app's macros in the headset leaves the other sections and your comments as they are. An app with a `"` in its name can't have a page.

A line that is not right is left out, the rest still work, and `moonlight.log` names the first one and why. Up to 32 macros that every app shows and eight for each app, of 32 steps each.

### Clipboard and PC commands (Apollo)

Open the PC Keys sheet, then **Clipboard, commands**. The page has:

| Cell | Does |
| --- | --- |
| Paste from PC | Reads the PC's clipboard text and types it on the PC, as if you had typed it on the headset keyboard (line ends are the Enter key, tabs the Tab key). It types at most the first 4096 bytes. The toast says how many characters went. Use it where Ctrl+V does not work, such as a remote console, a game's chat box or a password box that blocks pasting. |
| Send text to PC | Closes the sheet and puts the Compact keyboard up as a text field of its own: what you type is kept on the keyboard (its space bar shows the end of it) and nothing goes to the PC. **Enter** sends the text to the PC's clipboard; **Hide** throws it away. On the PC, Ctrl+V pastes it. The text is one line. |
| One cell per command | The commands set up on the PC (up to eight). A press asks **Run** or **Cancel**, because a command can do anything the PC can: sleep, lock, change the audio device, start a script. The toast says it was sent. The PC does not answer, so a command that fails on the PC fails there. |

The toast says why when something cannot be done: "Not supported by this host" (the PC runs Sunshine or another host, not Apollo; the cells are dimmed and the page says so), "Not allowed for this client in Apollo" (the permission is off), "No server commands are set up in Apollo", or "The host sees no stream from this client". The clipboard works only while a stream is up.

On the PC, in Apollo:

- **Server commands.** Add them in Apollo's web UI settings (Configuration, General, Server Commands: a name, a command, and whether it runs elevated), or as `server_cmd` in its config file. The first one is number 0. The headset shows the names only.
- **Permissions.** Apollo gives each paired client its own permissions (the Clients page of its web UI). The Frame needs **Server Command** for the commands, **Clipboard Read** for Paste from PC and **Clipboard Set** for Send text to PC. The first client paired gets everything; a client paired later gets only View and List until you allow more. Apollo lists commands only to a client that has the Server Command permission, so with it off the page says the host has not allowed them.
- **Apollo 0.2.4 or newer** has the clipboard. Older ones answer "Not supported by this host".

The clipboard sync at the start and end of a stream (Smart clipboard sync on the Settings page) is separate. The flat window and the headset app pass the text between them in two files in `~/.config/moonlight-xr`, and those files are always encrypted (AES-256-GCM) with a key made fresh for each stream. The key is passed directly from the flat window to the headset app, never written to disk, and forgotten when the stream ends. Each file is deleted as soon as it's read, so nothing you copy or paste is stored in readable form. Between the Frame and the PC the text travels over Apollo's HTTPS connection. The PC Keys sheet's **Paste from PC** and **Send text to PC** keep the text in memory only, and wipe it after use.

## Flat and VR

A stream can show in VR or in a flat window, and switch between them while it runs, as often as you like. The stream is not dropped: the picture holds still for a moment while it moves, and the sound carries on.

| To | Do |
| --- | --- |
| Go to Flat | Bar, Exit, then **Switch to Flat**. |
| Go to VR | In the flat window, open the **Quick Menu** (Start+Select+L1+R1), then **Switch to VR**. |

The flat window is the stream only: no rooms, 3D or glow, and nothing drawn over the picture until you open the Quick Menu (or turn the stats on). In Game Mode SteamVR shows it in Steam's theater, and the screen gamescope gives the app is set to the stream's size while the stream is in Flat (1920x1080 again afterwards), so the picture is drawn pixel for pixel. You can resize it on a desktop: the picture keeps its shape.

### The Quick Menu

Press **Start+Select+L1+R1** on a controller: Moonlight's disconnect chord opens the menu in Flat, with **Disconnect** chosen, and the chord again while it is open disconnects at once. In VR the chord still disconnects at once. The PC sees the controller at rest while you hold the chord. In the menu the D-pad or the left stick moves, A chooses and B goes back, each as you let go of it. The keyboard's Up, Down, Enter and Esc and the mouse work too. B, Esc or a click outside the menu closes it. While it is open the picture dims and the controller and keys do not reach the PC.

| Row | Does |
| --- | --- |
| Disconnect | Ends the stream and leaves the app running on the PC. |
| Quit App | Quits the app on the PC and ends the stream. |
| Switch to VR | The stream goes back into the headset. |
| Keyboard | A PC keyboard over the lower part of the window (see below). |
| PC Keys | A page of keys to send to the PC: Esc, Win, Alt+Enter, Alt+F4, Alt+Tab, Win+D, Win+G, F11, Ctrl+Shift+Esc, Ctrl+Alt+Tab, Shift+Tab, Win+Shift+Left, Ctrl+V. **Back** returns. |
| Clipboard | Apollo only. **Paste from PC** types the PC's clipboard; **Send to PC** opens the keyboard to type text for the PC's clipboard (SteamVR's keyboard works too), Enter sends it, Esc gives up. As the headset's PC Keys sheet: see [Clipboard and PC commands](#clipboard-and-pc-commands-apollo). |
| Server Commands | Apollo only. The commands set up on the PC; each asks **Run** or **Back** first. |
| Stats | Off, Full, Compact or Minimal: the same setting as the cog's Stats row. A press (or left and right) changes it; the stats show in the window's top left corner. |

#### The keyboard

The headset's Full keyboard, with the letters **Moonlight XR keyboard layout** chose (the PC must be on the matching Windows layout). The picture stays where it is and shows through the keyboard, and the pointer over the picture is still the PC's. Point and click a key, or move with the D-pad or the left stick and press A. Every key goes to the PC as a real key press. Shift, Ctrl, Alt and Win light for the next key (hold one to keep it down, tap it again to let go); Caps toggles. **Hide** (or B) puts it away; Start+Select+L1+R1 opens the Quick Menu. With the laser pointing at the window (no grip), the right controller's **Y** shows or hides it too. So does **Y** on [a gamepad that is the PC's mouse](#a-gamepad-as-the-pcs-mouse).

### Mouse, controllers and keyboard in Flat

The mouse is always the PC's: the laser pointer over the picture is the PC's pointer (the window hides its own pointer there, as the PC draws one), and a mouse's middle button is an ordinary click (no free pointer, whatever **Mouse switching** says).

Hold the grip to make the Frame controllers a gamepad (SteamVR's own gamepad mode): it goes to the PC as an Xbox controller, as a Bluetooth gamepad does, with **Flip face buttons** as set. Let go of the grip and they are the laser pointer again. In VR the controllers are the headset's own, as before.

The Quick Menu's **Keyboard** is a PC keyboard of its own (above). SteamVR's keyboard types into the stream: plain letters, digits and signs go to the PC as the keys of a US keyboard, accents and emoji as text, and Enter, Backspace, Tab, Esc, the arrows, Home, End, Page Up, Page Down, Delete and the F keys as keys. A Bluetooth or USB keyboard works as in VR.

### Where a stream opens

**Start streams in** (the cog's Picture tab, and the flat window's Settings page): **Last used** (where the last stream was), **VR** or **Flat**. **Launch in VR** and **Launch in Flat** in an app's menu in the flat window open that one stream there, whatever the setting says.

A [stream profile](#stream-profiles) can have its own **Start streams in**, for an app you always want in Flat or in VR. It wins over the setting, and **Launch in VR** and **Launch in Flat** win over it. Such a stream doesn't change where **Last used** opens the next one, unless you switch between VR and Flat during it.

**Flat window** (same places) off keeps every stream in VR, as before 1.4.0: no Switch to Flat, no Launch in VR or Launch in Flat.

With **Last used**, or a profile that opens in Flat, if a stream in Flat did not end properly, the next one starts in VR once and says "Started in VR: the last Flat session didn't close properly". When a switch cannot be made, the stream stays where it was and says so ("Couldn't switch to Flat: staying in VR", "Couldn't switch to VR: staying in Flat").

## Ending a stream

| How | What happens on the PC |
| --- | --- |
| Bar, Exit, then Quit App | The app on the PC is quit. |
| Bar, Exit, then Disconnect | The stream ends. The game keeps running on the PC. Use **Resume in VR** or **Resume in Flat** in the app's menu to go back. |
| Quick Menu, then Quit App or Disconnect (a stream in Flat) | As Bar, Exit, then Quit App or Disconnect. |
| Start+Select+L1+R1 (gamepad mode, or a Bluetooth gamepad) | In VR: the stream ends. The game keeps running on the PC. Use **Resume in VR** or **Resume in Flat** in the app's menu to go back. In Flat it opens the Quick Menu with Disconnect chosen; press it again to disconnect. |
| Ctrl+Alt+Shift+Q on a Bluetooth keyboard | Same as Start+Select+L1+R1. |
| The PC ends the stream | The flat window comes back. |
| The network drops | The headset keeps the room and the screen where they were and tries the same app again, twice (after 2 seconds, then 5 seconds later), or for about a minute with **Reconnect for longer**. The flat window comes back if every try fails. |
| The headset stays off | After `doff_disconnect` seconds (60 by default) the stream ends. The game keeps running on the PC. |
| Nothing is touched for `idle_disconnect` minutes (off by default) | The stream ends. The game keeps running on the PC. |

"The game keeps running on the PC" holds unless the PC is set to end the app when you disconnect; see [PCs that end the app when you disconnect](#pcs-that-end-the-app-when-you-disconnect).

On the Frame controllers, Start is the right menu button, Select is the left View button, and L1 and R1 are the bumpers. Hold all four. With **Grips in gamepad mode** on Bumpers (the default) the grips count as L1 and R1 too; with Nothing or Stick clicks only the bumpers do.

### When the connection drops

If the stream ends because the link was lost (a Wi-Fi dropout, the USB cable pulled out, the PC not answering), the headset says "Connection lost, reconnecting (1/2)..." (the Notices setting decides whether you see it), keeps the room, the screen's place and the 3D state, and asks the PC to resume the app that was running. The first try comes 2 seconds after the drop and the second 5 seconds after the first one fails. When one works the picture comes back and nothing more is said. The tries choose the network link again, so a stream that was on Wi-Fi can come back on the USB cable.

**Reconnect for longer** (the Settings page, under Connection, off by default) is for a router or a PC that needs more time to come back. The headset then tries eight times over about a minute, first after one second, then with gaps that grow to 12 seconds, and the notice counts them ("Connection lost, reconnecting (3/8)..."). In Flat the notice stays up the whole time.

**Wake the PC while reconnecting** (off by default) is for a PC that went to sleep during the stream. When the first try gets no answer, the headset sends the PC one Wake-on-LAN packet and goes on trying. The PC has to be set up for Wake-on-LAN, and the packet only reaches a PC on the headset's own network. It works with Reconnect for longer only, because two tries are over before a PC wakes up.

To stop waiting, press Exit on the bar, hold Start+Select+L1+R1, or press Ctrl+Alt+Shift+Q on a Bluetooth keyboard. In Flat, open the Quick Menu and choose Disconnect. The app keeps running on the PC unless you choose Quit App.

If two tries fail, but the PC still answers and the same app is still running, the headset asks "Try again at a lower bitrate?". Try uses half the bitrate (never under 10 Mbps) until that stream ends, and nothing is saved. Close, or no answer for 20 seconds, ends the stream. With **Reconnect for longer**, only Close ends it: without an answer, or when Try fails, the headset goes on with the tries it has left. Answer with the ray, A and B, or a gamepad. It's asked once per stream. To turn it off, use Offer a lower bitrate on the Settings page, or `lower_bitrate_offer = false` in `config.ini` (`[stream]`).

It does not start the app a second time: if the app is no longer running on the PC (it was closed there, or the PC restarted), or the PC refuses the headset, it gives up at once. It also does not try when the PC ended the stream on purpose (you quit the app on the PC, or it exited). Pressing Exit or Disconnect while it is trying stops the tries. When the tries are over the flat window comes back, as before. `moonlight.log` has a line for each step, starting with `reconnect:`.

### PCs that end the app when you disconnect

Apollo and Vibepollo have a setting on each app, **Terminate on Pause**, that ends the app when the last client leaves. The PC does not tell the headset about it, so the headset finds out afterwards. It checks only after a disconnect it caused itself: a network switch, a dropped link, the headset-off and idle timers, and Disconnect (the bar, the chord, the keys). After a switch or a drop, the reconnect's resume tells it. After the timers and Disconnect, it asks the PC 15 seconds later while you stay in the headset's own PC and app lists, or looks when you start that app again before then. Quit App, an app that quit or crashed on the PC, and a check more than 2 minutes after the disconnect never count.

A PC takes a few seconds to end the app, so the app counts as still running only when it still runs 15 seconds after the disconnect: the PC says so, or the stream that resumed it is still up then. After a dropped link the PC can still hold the lost connection, which keeps the app whatever the setting, so a resume after a drop only ever counts the app as ended.

What it finds is kept for each PC and app in `host-apps.ini` next to `config.ini`. Each time the app was ended adds one; one time it was still running clears them. Deleting the file forgets everything.

A stream started from the flat window ends the headset app when it disconnects, so there only network switches and dropped links teach the headset, and the timers' notices show only for the moment before the flat window comes back. When the PC ended the app after a switch or a drop, the flat window's message says "The PC ended the app when the connection dropped. Start it again from the app list". Once the network switch holds for a PC, nothing in the flat window's streams clears it. To clear it, delete that PC's lines in `host-apps.ini`, or start the app once from the headset's own PC and app lists, press Disconnect and stay in the lists for 15 seconds.

| When | What you see |
| --- | --- |
| A network switch on a PC not yet seen keeping the app | "Switching to Steam Frame Wireless Adapter. A PC set to end the app on disconnect will close it" (the link it switches to) |
| A network switch on a PC seen ending the app twice | No switch. "Video keeps breaking up. Not switching networks: this PC would end the app", once in the stream |
| After a switch or a drop, the PC had ended the app | "The PC ended the app when the connection dropped. Start it again from the app list", and no further tries |
| The idle timer on a PC seen ending the app | "No input for 30 min: disconnecting. This PC may end the app", with your `idle_disconnect` minutes |
| The headset-off timer on a PC seen ending the app | "Headset off for 60 s: disconnecting. This PC may end the app", with your `doff_disconnect` seconds |

These notices are in English in every language.

### Taking the headset off

When the headset comes off, the sound mutes at once and everything held down on the PC is let go (keys of the headset keyboard, the controllers' mouse buttons, the Frame's gamepad). Put it back on and the sound returns and the stream carries on. If it stays off for `doff_disconnect` seconds (60 by default, in the `[stream]` section of `config.ini`, 0 means never) the stream is disconnected, leaving the game running on the PC, and the flat window comes back; **Resume in VR** in the app's menu goes back in. The Settings page has the same choice under **Disconnect when the headset is off**.

`idle_disconnect` (minutes, 0 by default which is off; **Disconnect when idle** on the Settings page) does the same when nothing has been pressed or moved for that long: the controllers' ray or buttons, the headset keyboard, a physical keyboard or mouse, or a gamepad. The clock starts over when the headset goes back on or the dashboard is closed. Opening the dashboard also mutes the sound, as it always did.

This uses the headset sensor through `XR_EXT_user_presence`. `moonlight.log` has `presence:` lines: `headset off`, `headset back on after N s`, and the disconnect. If the runtime does not offer the extension, the log says so and none of this happens.

### The SteamVR dashboard

Opening the SteamVR dashboard (or any system menu) takes the focus away from the VR client, and the stream carries on behind it:

- The stream is not paused. Video keeps arriving, and the game keeps running on the PC.
- The sound is muted, and everything held down on the PC is let go: keys, mouse buttons, and the gamepad, which goes to rest. A gamepad that was the PC's mouse is a gamepad again.
- Nothing from the controllers, the headset keyboard, a Bluetooth keyboard, mouse or gamepad reaches the PC until you close the dashboard. The idle timer (`idle_disconnect`) starts over when you do.

If you want the game to stop while you look away, the dashboard does not do it: use Disconnect, or the pause recipe in [Apollo on the PC: recipes](#apollo-on-the-pc-recipes).

## Setting up Apollo

Everything works with Sunshine. A few extras need [Apollo](https://github.com/ClassicOldSong/Apollo) on the PC: **Use virtual display** and **Resolution scale factor**; a refresh rate with decimals such as 59.94 (**Custom...**); **Smart clipboard sync**; the PC Keys sheet's **Paste from PC**, **Send text to PC** and server commands; starting an app by its UUID; the permission part of **Check the PC before streaming**.

On the PC, in Apollo's web UI:

- **Clients**: Apollo gives each paired client its own permissions. The first client paired gets all of them; one paired later gets only List Apps and View Streams. For the Frame, turn on **Launch Apps**, the input permissions (**Controller**, **Mouse**, **Keyboard**), **Clipboard Read** and **Clipboard Set** for the clipboard, and **Server Command** for server commands.
- **Virtual display**: Apollo on Windows with its virtual display driver installed. A **Display Mode Override** on the client's entry or **Always create virtual display** (Apollo 0.3.7 and later) change how it is made; see [Apollo on the PC: recipes](#apollo-on-the-pc-recipes).
- **Clipboard**: Apollo 0.2.4 or later, text only, while the Frame is streaming.
- **Server commands**: Configuration, General, Server Commands (a name, a command, and whether it runs elevated). Up to eight show on the PC Keys sheet; see [Clipboard and PC commands](#clipboard-and-pc-commands-apollo).

**Check the PC before streaming** (on by default) reads this client's permissions and the virtual display's state just before each stream and says what is missing.

With Sunshine everything else works the same: streaming, pairing, apps, every headset feature. The Apollo fields are sent and ignored, so there is no virtual display and no scale factor; the PC Keys sheet's PC page dims its cells and says "Not supported by this host"; and Check the PC before streaming says when a setting needs Apollo.

## Apollo on the PC: recipes

Apollo is the Sunshine fork this app is built against. Several of its options help a headset stream, and they live on the PC, in Apollo's web interface (`https://localhost:47990`), not in this app. The names below are Apollo 0.4's; if yours are different, look for the same words. These come from Apollo's documentation and from reading what this app sends. They have not all been measured on the Frame, and each recipe says what to look at in `moonlight.log` so you can tell for yourself.

### Pin the display mode

By default the virtual display is made at whatever resolution and rate the headset asks for ([Use virtual display](#video-settings) in the flat window). **Display Mode Override** takes that choice away from the client: in Apollo's web interface, on the client's entry, set a mode such as 2560x1440x90, and the display is made at that mode whatever the headset asks for.

- Keep the rate the same as the headset's. A 90 Hz override with the headset at 90 Hz is on the grid; a 144 Hz desktop feeding a 72 or 90 Hz headset hands it frames it has to drop or repeat.
- If you use **Always create virtual display** for this client (Apollo 0.3.7 and later), Windows remembers where the display sits for that client, so windows come back where you left them.
- Check: the Stats window's `Video ...` line shows the size and rate that actually arrived.

### Pause the PC while you are away, resume when you are back

Apollo can run commands when the last client disconnects and again when a client comes back: its global **Pause** and **Resume** commands (not the ones set on a single client): Pause runs when all clients have disconnected, Resume when one reconnects. Use them for the things you would do by hand when you take the headset off: mute the PC's speakers, pause the player, lock the screen, or suspend the game's process.

- They only run when the stream is disconnected, not when the app quits: **Exit, Disconnect**, the Start+Select+L1+R1 chord, the headset left off for `doff_disconnect` seconds, or `idle_disconnect`. **Quit app** ends the game, so there is nothing to pause. See [Ending a stream](#ending-a-stream).
- Leave **Terminate on Pause** off, or Pause ends the app and there is nothing to resume.
- Apollo gives the command the client's name and the stream's size and rate in `APOLLO_` environment variables, so one script can tell the headset from a phone. A command set on the client itself (rather than the global pair) has been reported not to run after a disconnect in some Apollo versions; if it does not fire, use the global pair.
- Opening the SteamVR dashboard does not disconnect the stream, so it does not run these. See [The SteamVR dashboard](#the-steamvr-dashboard).

### Double refresh rate: an A/B test

Apollo has a server option, **Double refresh rate**, that makes it capture at twice the stream's rate and send the newest frame. The idea is that each frame is younger when it is sent; the cost is that the frames land on a finer time grid, and the intervals between them can scatter more. Whether that is better on your PC and link is something to measure, not assume.

1. Stream for a few minutes with the option off. Pick something steady, like a game standing still or a looping scene. In `moonlight.log`, find a `host frames ... fps by their timestamps` line (one every few seconds with the latency line) and write down: the host fps, the counts in each interval bucket, the number on the 2.78 ms grid, and the `arrival jitter`. Note the Stats window's `Video` fps and `decode` time too.
2. Turn **Double refresh rate** on in Apollo and start the stream again (the option is read when a stream starts). Repeat the same scene for the same time.
3. Compare. With the option on, expect the intervals to scatter between neighbouring buckets instead of sitting in the stream's own, and expect the grid count to rise. It is better if the host fps stays at the stream's rate, the number of one-refresh repeats does not grow, and the arrival jitter stays about the same. If the host fps drops or the jitter grows, turn it off again.

Do the A and B on the same link, at the same bitrate, in the same scene. A different time of day on Wi-Fi can move the jitter by as much as the option does.

## Recommended PC settings

| Setting | Recommendation |
| --- | --- |
| Bitrate | 40 to 60 Mbps over the Steam Frame Wireless Adapter. Higher rates lost packets on that link in testing. On a strong Wi-Fi connection 80 Mbps at 1440p worked. The default is higher (98 Mbps at 1440p and 90 Hz), so lower it in Settings if you see lost packets. |
| Codec | Automatic or HEVC. HEVC recovers from lost packets without waiting for a full new frame. |
| Display refresh rate on the PC | The stream's rate or higher (90 Hz for a 90 Hz stream, 120 or 144 Hz for those). A 60 Hz desktop gives a 60 fps stream. |
| Apollo | Use virtual display. The virtual display is made at the stream's rate (90, 120 or 144 Hz), so it matches the stream. |
| Sunshine or Apollo encoder | The fastest preset of your encoder (for NVENC, the lowest P number). |
| FEC | Leave Sunshine's FEC Percentage at its default (20) or raise it a little on a weak link. |
| Bitrate above 150 Mbps | The headset asks for exactly the bitrate you set, up to 500 Mbps (the log's `stream bitrate:` line). Sunshine and Apollo receive the full figure and take part of it for error correction and audio: with the default FEC of 20 percent, a 300 Mbps stream is about 250 Mbps of video. If your Sunshine or Apollo has a **Maximum Bitrate** setting (`max_bitrate` in its configuration), it caps every stream: set it to 0 (no cap) or to at least what you set here. GeForce Experience caps every stream at 100 Mbps. Your PC's encoder and your network decide whether it keeps up; watch the loss figure in the Stats overlay. |

## Troubleshooting

| Problem | What to check |
| --- | --- |
| The picture freezes or drops to a few frames a second for a moment, the sound lags | Packets are lost in bursts. `moonlight.log` has one `video: burst at <time> for <N> ms: ...` line when such a burst ends: how many frames were lost on the network, how many whole frames were thrown away waiting for a repair (`dropped waiting for RFI / IDR`), how many full frames were asked for (`IDR requests sent`, `asked here`, `held back ... by rfi_idr_ms`) and whether the picture came back by the quick repair (`recovered by RFI`), by a full frame (`recovered by IDR`) or neither. During the burst the per-frame lines (`Waiting for RFI frame` and the like) are written once each and then only counted. Many bursts with `recovered by IDR` and several `IDR requests sent` each: try a larger `rfi_idr_ms`, a lower bitrate or another link. The 5 s line in the log adds `rx drop misc`: packets the headset's network interface or the system threw away before the app could read them (`drop`, `err`, `fifo` on the interface, `udp mem` and `csum`); they are not the network's losses. `own sockets` says how many of the receive-buffer drops were this app's. |
| Small text is blurry | SteamVR's render resolution for Moonlight XR: SteamVR Settings, Video, Per-application video settings, Moonlight XR for Frame, Render resolution set to 3408 x 3408 per eye, the highest SteamVR allows (the installer sets it; running `install.sh` again sets it back). `moonlight.log` says `curved picture: projection layer 3408x3408 per eye` when it is right. The Frame holds 90 Hz at that size for this app. |
| Judder or stutter | Turn on Stats (Picture tab). `Display 90 Hz, 90 fps` means the headset draws every frame. If `Video ... fps` is low, the PC is sending fewer frames: check the PC's display rate. If `idr requests` keeps rising, packets are being lost: lower the bitrate or try the other link. `vrtiming.log` shows SteamVR's dropped and reprojected frames. |
| Crackling sound | The stats line `audio ... underruns, ... lost` counts gaps. Lost packets are the network. On the adapter link, lower the bitrate. |
| Which link is in use | `moonlight.log` has `network path: using Wi-Fi (...)` or the adapter, when the stream starts. The line before it, `network path: chose ...`, gives both scores and what decided it (latency, failed probes or the last stream's losses), and `network path: history: ...` shows what the last stream on each link lost. The headset shows a notice when it falls back to the other link. |
| The stream switched links in the middle | `moonlight.log` has `network path: switching from X to Y after N ms of loss` and, just before it, the burst line ending in `network path switched from X to Y`. Then a `reconnect: try 1 of 2` (`1 of 8` with Reconnect for longer on) and a new `network path: using ...` for the new link. It happens only with Switch network when video keeps breaking up on, Network connection on Automatic and another link measured at the start. If it never switches in a bad spot, the log's choice lines show whether the other link answered at the start (an adapter with no station is not tried). Raise Video loss before switching if it moves on brief dropouts. |
| The USB cable is never used | `moonlight.log` has a line `network path: USB cable: ...`. `usb0 up, carrier on, 3 peer candidates` means the headset sees the cable and tried three addresses on it: if none answered, check on the PC that the new network adapter is up, set to Private, and that Apollo or Sunshine is allowed through the firewall. `usb0 down (no cable, or the PC end is not up)` means no PC is on the other end: try another cable (it must carry data) or another USB port. No `USB cable` line at all means the headset is not in developer mode, so it has no USB network. In a terminal on the headset, `mlxr-cli probe-paths --network usb` prints the same check and the result for each address, and starts no stream. |
| The adapter is never used | `moonlight.log` has a line `network path: Steam Frame Wireless Adapter: ...`. `present (...)` means the PC is connected to the headset's adapter network. `no adapter found (wlanap up, no station)` means the headset's adapter network is on but no PC has joined it: plug the Steam Frame Wireless Adapter into the PC and wait for it to connect. `no adapter found (wlanap down)` or `(wlanap missing)` means the headset's adapter network is off. In a terminal, `mlxr-cli adapter` prints the same check and does not start a stream. |
| Cannot reach the PC | `moonlight.log` has `host ... not reachable at ...` for each address tried. Check the PC is on and Sunshine or Apollo is running. |
| Something stopped working after a SteamOS or SteamVR update (for developers) | `python3 tools/probe/doctor.py` in the source tree (in a terminal on the headset, with the client closed, `mlxr-hello` built) compares what the headset's OpenXR runtime offers with the last known good probe and prints what changed, and checks Steam's debugging port (the flat window's return after a stream uses it). `--save` keeps the current probe as the new baseline. |
| The flat window does not come back after a stream | Open the app again from the Steam library. `moonlight-launcher.log` shows `Asked Steam to show the flat screen again`, the `flat window` lines (what the window did after the stream) and the `flat window in the headset` lines (what SteamVR shows about 12 seconds after the stream, ending in SHOWN, NOT SHOWN, not shown with the dashboard closed, or not known). |
| Grey icon in the SteamVR dock | Restart Steam once after the first install. |
| 3D tab greyed | The tab says why. If the depth model did not load, the log has the error. |
| Stream failed to start | The flat window shows the client's error, and under "Found before the stream started:" what the PC said just before (see [Check before a stream](#check-before-a-stream)). `moonlight-console.log` has the details. |
| The stream used other settings than the Settings page | The app or its PC has a stream profile. `moonlight-launcher.log` says `MLXR_LAUNCHER_PROFILE: using <name>`. See [Stream profiles](#stream-profiles). |

Logs are in `~/Games/MoonlightXRNative`. They are not masked. When you report freezes or stutter, say roughly when they happened: `moonlight.log`'s `video: burst at` lines carry the time, and the line written every 5 seconds has the round trip, the frames lost and dropped, `bursts N (longest N ms)`, `udp rcvbuf errors` and `rx drop misc` for those 5 seconds. To share them, use the zip from `bug-report.sh`. It holds the logs, your headset note, the settings you changed and a short version summary, all masked, and nothing else. It leaves out `hosts.ini`, keys and certificates. Look inside before you share it.

## Reporting a problem

Run `~/Games/MoonlightXRNative/app/bug-report.sh` after the problem happened. It writes a zip to `~/Games/MoonlightXRNative/reports` and lists every file in it. The zip holds only what is needed to debug:

- The app logs: `moonlight.log`, `moonlight.log.1`, `moonlight-console.log`, `moonlight-launcher.log` and `vrtiming.log`, the last 20000 lines of each.
- Your note from the headset, if you wrote one.
- `ray.csv`, the ray recorder's file (header and its last 20000 rows, numbers only), if `MLXR_RAY_DEBUG=1` made one.
- `config.ini`, with only the settings you changed. Numbers, on and off, and fixed choices stay. Any key that looks like an address, host, id, name, path, key, token or certificate is dropped.
- `VERSION` and `system.txt`: the SteamOS, SteamVR and Mesa (Turnip) versions, the kernel release and the display refresh rate.

Everything in the zip is masked. IPv4 and IPv6 addresses, MAC addresses, host names, `.local` names, host names in URLs, your user name, UUIDs, long hex ids, Steam ids, e-mail addresses, Wi-Fi names (including the Frame's own access point), serial numbers, certificates and keys are replaced. Home folders show as `~`. Timestamps and timings stay.

Left out completely: `hosts.ini`, pairing keys and certificates, the flat window's settings, the host name, environment variables and any network listing.

Have a look inside before you share it. Then attach the zip to an [issue](https://github.com/simplysanatori/moonlight-xr-steam-frame/issues). Say what you did, what you expected and what happened.

You can also write a note in the headset (cog, About, **Report a Problem**). In a build that cannot send, **Save** makes the same zip for you, with your note, and shows where it is. In a build that can, **Save** keeps the note on the Frame (the next `bug-report.sh` run includes it) and **Save and zip** makes the zip. Neither sends anything. See [About](#about), and [Reports](#reports) for **Send**.

## Reports

Release builds can send three kinds of report to the developer. Reports are sent only when you press **Send**, never in the background. The first **Send** shows one screen that says so, and what is masked, then never again. Under each text field: "Don't type names or addresses."

- **Report a Problem** (cog, About, **Report a Problem**). A note is needed. You can pick when it happened: **Stream**, **Menu** or **Start**. **Send** shares your note, the main settings (resolution, frame rate, refresh rate, bitrate, codec, glow, environment, passthrough and 3D), a five-line summary of the last minute of the stream (frame rate, missed frames, decode and total latency, bitrate, codec), the app, SteamOS, SteamVR and graphics driver versions, the last 2000 lines of `moonlight.log` and the last 600 of `vrtiming.log`.
- **Suggest a Feature** (cog, About, **Suggest a Feature**, beside it, or the second tab of the same sheet; also in the flat window, where you have a real keyboard: the light bulb beside Add PC on the PC screen, or Settings, Misc). One idea, 500 characters at most; the count is under the field. You can pick an area: **Streaming**, **Display**, **Controls**, **Audio**, **Launcher** or **Other**. **Send** shares only your words, the area, the app version and the SteamOS and SteamVR versions. No logs and no settings. **Save** keeps a zip of them in `~/Games/MoonlightXRNative/reports`.
- **Crash**. When Moonlight XR closed badly last time, the next start offers a report, with what happened and what to do now:

| Title | What it says |
| --- | --- |
| Moonlight XR Crashed | Something went wrong in Moonlight XR. |
| Moonlight XR Ran Out of Memory | The headset ran low on memory. Close other apps and try again. |
| Graphics Driver Stopped Responding | Start the stream again. If it repeats, lower the resolution. |
| SteamVR Stopped or Restarted | Moonlight XR closed with it. Start the stream again. |
| Video Decoder Stopped | Start the stream again. If it repeats, try another video codec. |
| Moonlight XR Stopped Responding | It was closed after it froze. |
| Moonlight XR Was Stopped | SteamOS or Steam closed it. |
| Moonlight XR Closed Unexpectedly | No cause was recorded. |
| Moonlight Crashed | The flat window closed. Your PCs and settings are kept. |

  A crash in VR is offered in the headset. A crash of the flat window, or of the VR client before it reached the headset, is offered in the flat window. It holds what Report a Problem holds, plus the signal and the stack as addresses, with each module's name and build ID. **Don't Send** is the default and drops it. **Save** keeps a masked zip. Crashes of the same kind fold into one offer ("Crashed 3 times since ..."). An offer is shown twice at most. After two **Don't Send** answers in a row, or with **Don't Ask Again** on (flat window, Settings, Misc), there is no offer, only a quiet dot on **Report a Problem**; pressing it opens the waiting report. A headset that powered off is not a crash and offers nothing.

  Not crashes, and never offered: the flat window says **Stream Ended** (the PC closed the stream or the network dropped), **PC Unreachable** (check that the PC is on and Apollo or Sunshine is running), or "The headset slept. Start the stream again." after the headset went to sleep during the stream.

**See What's Sent** shows the exact text before you send it, page by page, opening with three lines: what is sent, how many log lines, and where it goes. A copy is in `~/Games/MoonlightXRNative/reports/outgoing`. Everything is masked the way the bug report zip is (see [Reporting a problem](#reporting-a-problem)). Your PC's name and address, your user name, your home folder, MAC addresses and Wi-Fi names never leave the headset. Reports go to the project's Sentry over HTTPS, checked against the system's certificates. There is no account, no user id and no session tracking, and Sentry is told not to keep your IP address.

After **Send**, a notice says how it went:

- "Report sent. Thank you! Reference: 1a2b3c4d" (or "Suggestion sent..."). The reference is the start of the report's ID; the full IDs are in `~/Games/MoonlightXRNative/reports/sent.log`.
- "No connection", "Sentry did not answer" or "Too many reports right now": the report is kept, and **Send Saved Reports** on the About tab sends it when you press it. Up to 5 are kept, for 7 days.
- "Nothing was sent. The saved report can't be read.": the kept report's file is missing or empty, so it's dropped.
- "Report not accepted": it is saved as a zip for a GitHub issue instead.
- "Already sent": the same report went before (a second press sends nothing).

At most one report goes every 30 seconds, and 10 a day. A build you make yourself cannot send unless you give it a Sentry DSN (see [the developer note](dev/reports/sentry-reports.md)): "This build cannot send. Save makes a zip for a GitHub issue."

A crash waits in `~/.local/state/moonlight-xr` until you answer the offer, for 7 days at most.

## Advanced: config.ini

`~/.config/moonlight-xr/config.ini` holds the headset settings. The cog menu writes most of them. A few are only in the file:

| Section, key | Values | Default |
| --- | --- | --- |
| `[display] head_follow` | `true`, `false` | `false`. The Head locked row's Follow cell. Head locked wins when both are on. |
| `[display] follow_leash_deg` | 10 to 60 | 25. How far, in degrees of yaw or pitch, your head turns from a followed screen before it eases after you. |
| `[display] zoom` | 100 to 400 | 100. Zoom in percent: 100 the whole picture, 400 a quarter of it across and down. See [Zoom and pan](#zoom-and-pan). Kept for each PC and app with the layout. |
| `[display] zoom_x`, `zoom_y` | 0 to 100 | 50. Where the zoomed part is centred, in percent across and down the picture; held where the part still fits. |
| `[screen] per_app` | `true`, `false` | `true`. Remember the layout per PC and app. |
| `[screen] per_app_look` | `true`, `false` | `false`. Each PC and app also keeps its own look, in a `[screen.look.<hash>]` section with only the settings changed in that app. Needs `per_app`. Up to 32 are kept, the oldest dropped. |
| `[screen] angular_lock` | `true`, `false` | `true`. Pushing or pulling the held screen keeps its size in your view. |
| `[screen.<hash>]` | the `[screen]` keys, `head_locked`, `head_follow`, `stereo`, `separation`, `convergence`, `zoom`, `zoom_x`, `zoom_y` | One section for each remembered PC and app, named by a hash of their names. The program writes them (up to 32, the oldest dropped); delete a section to forget the app. |
| `[vr] gamepad_toggle` | `menu_grip` (left View + left grip), `sticks` (click both sticks), `triggers_grips` (both triggers and both grips) | `menu_grip` |
| `[vr] rumble_mix` | `both` (each controller gets the stronger of the PC's two motors), `split` (low frequency motor on the left, high frequency motor on the right) | `both` |
| `[vr] rumble_intensity` | 0 to 100 (%), the scale on the PC's rumble on the controllers | 100 |
| `[vr] pad_grip` | `bumpers` (the grips are LB and RB), `none` (the grips do nothing in gamepad mode), `stick_clicks` (the grips are LS and RS) | `bumpers` |
| `[vr] pad_mouse_chord` | `start_hold` (hold Start for a second), `start_back` (hold Start and Back), `off`. Turns a physical gamepad into the PC's mouse and back. | `start_hold` |
| `[vr] pad_mouse_scroll` | `right`, `left`, `none`. The stick that scrolls while a gamepad is a mouse; the other stick points. | `right` |
| `[vr] pad_arbitration` | `pointer` (a used gamepad takes the Frame controllers' gamepad off the PC), `also_gamepad` (both), `sleep` (pointer, and the controllers' pointer rests) | `pointer` |
| `[vr] first_run_shown` | `true`, `false` | `false`. Becomes `true` as the first-run controls card appears (once per install, on the first stream). Set it to `false` to see the card again. |
| `[vr] pad_card` | `auto`, `on`, `off` | `auto`. The gamepad card in your lap: `auto` shows it while a Bluetooth or USB gamepad is in use and takes it away 4 seconds after the last input, `on` keeps it up while the gamepad counts as in use, `off` never shows it. |
| `[vr] lightgun` | `auto` (the lightgun mode is on while Show controllers is Gun), `on`, `off`. See [Lightgun mode](#lightgun-mode). The launcher's Settings page has it too (**Lightgun mode**). | `auto` |
| `[vr] lightgun_reload` | `true`, `false`. In lightgun mode, a trigger pull that starts off the picture is a right click while it is held. | `false` |
| `[vr] lightgun_recoil` | `true`, `false`. In lightgun mode, a short strong pulse in the controller on every shot. | `true` |
| `[vr] pad_gyro` | `off`, `controller`, `head`. Sends the right controller's (or the head's) turn to the PC as the gyro of a PlayStation gamepad in gamepad mode. See [Gyro in gamepad mode](#gyro-in-gamepad-mode); the launcher has it too (**Gyro from the headset**). Read when gamepad mode turns on. | `off` |
| `[vr] pad_gyro_ratchet` | `always`, `stick_touch` (only while the right thumb touches the right thumbstick of a Steam Frame controller; the same as `always` where that touch is not read). | `always` |
| `[vr] head_look` | `true`, `false`. Experimental: your head's turn moves the PC's mouse in pointer mode with the screen head locked or a room up. See [Head-look](#head-look-experimental); the launcher has it too. | `false` |
| `[vr] head_look_px_deg` | 1 to 30. Head-look's mouse pixels for each degree the head turns. | 8 |
| `[vr] opentrack` | `true`, `false`. While streaming, the head pose goes to opentrack on the PC every frame. See [Head tracking for PC games](#head-tracking-for-pc-games-opentrack); the launcher has it too. | `false` |
| `[vr] opentrack_host` | An address or a name | Empty: the PC you are streaming from. |
| `[vr] opentrack_port` | 1 to 65535 | 4242, opentrack's UDP over network default. |
| `[vr] pointer_source` | `controller`, `head`, `gaze`. What points; `gaze` is the Accessibility tab's Eyes. The app asks SteamVR for eye tracking whenever it is offered, whatever this says. See [Accessibility](#accessibility). | `controller` |
| `[vr] head_dwell_ms` | 0, or 400 to 2000 | 0 (off). With `pointer_source = head` or `gaze`, resting the dot this long clicks. The Accessibility tab offers 600, 900, 1200 and 1500. |
| `[vr] assist_dot_size` | 50 to 300 (%) | 100. With `pointer_source = head` or `gaze`, the dot's size (and its dwell circle's) against the usual. The Accessibility tab's **Dot size** slider steps by 25. |
| `[vr] assist_dwell_style` | `simple`, `radial` | `simple`. With `pointer_source = head` or `gaze` and a dwell click, `radial` opens the radial menu near the end of a dwell on the picture (double click, drag, right click; see [Accessibility](#accessibility)). The Accessibility tab's **Dwell click style**. |
| `[vr] eye_calibration` | text | empty. The Accessibility tab's **Eye calibration** writes it: a version number, `a` (affine) or `q` (with a second-order term), the correction's numbers for the yaw and the pitch, then the average and largest error after and before, in degrees. **Reset** empties it. A value this version cannot read, or one that would move the gaze too far, is ignored. |
| `[vr] mouse_mode` | `absolute`, `relative`. Where the ray lands, or how far it moves. See [Relative mouse](#relative-mouse); the launcher has it too. | `absolute` |
| `[vr] back_as_guide` | `true`, `false`. Gamepad mode's View (Back) button is Guide, except with Start held. The launcher has it too. | `false` |
| `[vr] background_dim` | 0 to 100 (%) | 0. The Room tab's Background dim row. |
| `[vr] void_color` | `#rrggbb` (also `rrggbb`, `#rgb`) | `#000000`. The colour of the void environment, as you would type it on a web page. Anything that is not a colour is read as black. Black draws nothing, so the default costs nothing; any other colour is drawn behind everything as a solid layer. Dimmed by `background_dim`. |
| `[display] glow_spread` | 10 to 100 | 50. The Room tab's Glow spread row, in percent. |
| `[display] foveated` | `auto`, `on`, `off` | `auto`, which is `off`. The Picture tab's Foveated rendering row, from the next stream. `MLXR_FDM_LAYER=0` in the environment turns it off whatever this says. |
| `[display] cpu_all_cores` | `true`, `false` | `true`. The Picture tab's Use all CPU cores row: the cores SteamOS started the app on plus the fast ones it left out (each core's highest clock from `cpuinfo_max_freq`, else `cpu_capacity`; never the slowest cluster), or only those SteamOS started it on (the depth model keeps its own). Applied again at each switch between Flat and VR; `MLXR_CPU_FLAT=session` keeps Flat on SteamOS's cores whatever the row says (a trial). `MLXR_CPU_AFFINITY=keep` or `all` overrides it. |
| `[stream] ten_bit`, `hdr` | `true`, `false` | `false`. The Picture tab's 10-bit video and HDR rows. Read when the app starts. `MLXR_TEN_BIT=0`, `1` or `2` overrides both; `MLXR_HDR_PEAK=0` fits HDR to the PC's own figures instead of each scene's measured peak. |
| `[stream] hdr_white`, `hdr_black`, `hdr_saturation` | 0 or 80 to 480; -50 to 50; 0 to 150 | 0 (Auto), 0, 100. The Picture tab's HDR brightness (paper white in nits), Black level and HDR saturation. |
| `[vr] passthrough_controllers_ok`, `passthrough_glow_ok` | `true`, `false` | `false`. Written `true` by **I Understand** on "Controllers in Passthrough?" and "Glow in Passthrough?": Show controllers and the glow are then drawn in passthrough too. |
| `[display] picture_filter` | `true`, `false` | `true`. A curved or 3D screen is drawn smaller than the stream's pixels, and each of the headset's pixels then averages the stream under it, so small text keeps its strokes. `false` is the softer single read of before. The `MLXR_PICTURE_FILTER=0` or `1` launch option overrides it for a comparison. |
| `[display] chroma_from_luma` | `true`, `false` | `true`. The stream carries colour at half resolution. With this on, colour edges follow the sharp brightness edges, so red, blue and syntax-coloured text keeps its colour to the edge. `false` reads the colour plainly (softer coloured text). `MLXR_CHROMA_FROM_LUMA=0` or `1` overrides it. |
| `[display] session_history` | `true`, `false` | `true`. Keeps the last eight streams of each app for the graphs' History. See [Finding out why a game stuttered](#finding-out-why-a-game-stuttered). |
| `[3d] eye_balance` | -100 to 100 | 0. 3D Eye Balance: how the 3D's shift is shared by the two eyes. 0 shifts each eye by the same amount in opposite directions. +100 puts all of it in the left eye and leaves the right eye's picture as streamed, -100 the other way round, and in between the left eye takes (100 + n) / 2 percent of the total and the right eye (100 - n) / 2. The total difference between the eyes, so the depth you see, is the same at every setting. Useful with a dominant eye. The 3D tab's **Eye balance** row moves it in steps of 10 (greyed with SBS or Top-bottom); the launcher's Settings page has **3D eye balance**, which steps -100, -50, 0, 50, 100. |
| `[vr] scroll_speed` | 25 to 400 (%) | 100, which is 7.5 notches a second with the thumbstick pushed all the way. The flat window's Settings page has it too. |
| `[vr] reverse_scroll_mouse`, `reverse_scroll_sticks` | `true`, `false` | `false`. The flat window's **Reverse mouse scrolling** and **Reverse thumbstick scrolling**, in VR and in Flat. A button or stick bound to `wheel:up` or `wheel:down` in `bindings.ini` keeps its direction. |
| `[vr] swap_mouse_buttons` | `true`, `false` | `false`. The flat window's **Swap left and right mouse buttons**. |
| `[vr] click_steadiness` | `off`, `normal`, `steady` | `normal`. The Controls tab's Click steadiness row. |
| `[vr] keyboard_hold_ms` | 200 to 1500 | 500 |
| `[vr] accent_keys` | `text`, `compose` | `text`. How accented letters and symbols from the Compact keyboard reach the PC. See [Accented letters](#accented-letters). |
| `[vr] type_text` | `true`, `false` | `false`. The headset keyboards send letters to the PC as text, so its keyboard layout doesn't matter. Leave it off for a Linux PC. See [Type as text](#type-as-text). |
| `[ui] language` | `auto`, `en`, `cs`, `da`, `de`, `es`, `fi`, `fr`, `it`, `nb`, `nl`, `pl`, `pt-BR`, `sv`, `tr`, `ru`, `uk`, `ja`, `ko`, `zh-CN`, `zh-TW` | `auto`. The headset's language, read at start; see [Language](#language). |
| `[vr] keyboard_keymap` | `qwerty`, `azerty` (French), `qwertz` (German), `russian`, `ukrainian`, `korean`, `japanese`. What the headset keyboard's keys say. The PC must be on the matching Windows layout, except for `japanese` and what `type_text` sends. | `qwerty` |
| `[vr] depth_source` | `zipdepth` (ZipDepth Full), `zipdepth-light` (ZipDepth Light), `edgepad` (EdgePad), `off` | `zipdepth` (1.4.0's `zipdepth-int8` reads as `zipdepth-light`; `midas` is gone and a file that still says it gets `zipdepth`) |
| `[3d] stereo_source` | `depth`, `sbs`, `top-bottom` | `depth`. The 3D tab's 3D source row (Depth model, SBS, Top-bottom). See [SBS 3D](#sbs-3d). |
| `[3d] sbs_full` | `true`, `false` | `false`. The PC's pair has a full-size picture per eye (3840x1080 side by side, 1920x2160 top-bottom). |
| `[3d] swap_eyes` | `true`, `false` | `false`. The 3D tab's Swap eyes row, for an SBS or Top-bottom pair with the right eye first. |
| `[3d] pair_notice` | `true`, `false` | `false`. The SBS 3D notice row on the flat window's Settings page. |
| `[3d] ipd_aware` | `true`, `false` | `false`. The 3D's strength follows the IPD you set on the headset, and far things are never drawn further apart than your eyes. |
| `[vr] hand_tracking` | `true`, `false` | `false`. See [Hand tracking](#hand-tracking). |
| `[vr] gaze` | `true`, `false` | `false`. Needs eye tracking from SteamVR; see [Accessibility](#accessibility). |
| `[vr] pointer` | `true`, `false` | `true`. `false` turns the controllers' pointer off, so only the switch to gamepad mode is read. |
| `[vr] env_res` | `low`, `standard`, `high`, `ultra` | `standard`. How sharp the rooms are drawn: `low` is half the headset's recommended size, `ultra` the largest the runtime allows. Read when a room is built, so it applies from the next stream. |
| `[vr] env_res_auto` | `true`, `false` | `false`. The Room tab's Lighter rooms under load row. |
| `[vr] passthrough_window` | `true`, `false` | `false`. The Room tab's Passthrough window row. |
| `[vr] passthrough_window_place` | seven numbers | Written by the headset: where the passthrough window is (x, y and z in millimetres; yaw, tilt and rotate in tenths of a degree) and its width in millimetres, 200 to 3000. Empty is low in front of you. |
| `[debug] depth_rate` | 5 to 45 | 20. The most depth maps made per second in 3D. Lower saves the CPU; the picture still follows the video. |
| `[debug] depth_threads` | 1 to 4 | 2. CPU threads the depth model runs on. 3 makes each depth map a few milliseconds sooner (up to about 10) and uses another core. `MLXR_DEPTH_THREADS` overrides it. Read when the model starts. |
| `[3d] edge_sharpness`, `motion_reset`, `depth_scale`, `depth_global`, `steady_depth` | see [3D](#edges) | 0, 0, 100, 100, `false` |
| `[debug] depth_debug` | `true`, `false` | `false`. Shows the depth map in place of the picture. |
| `[debug] eye_swap` | `true`, `false` | `false`. Swaps the left and right eye of all 3D, the depth model's too, and turns Convergence round for a pair. For checking a wrong-way picture. For a pair with the right eye first use Swap eyes (`[3d] swap_eyes`). |
| `[stream] aspect` | `4:3`, `16:9`, `16:10`, `21:9`, `32:9` | `16:9`. The flat window's Aspect ratio. A preset resolution sets it to its own shape. |
| `[stream] resolution` | a preset's width x height (`2560x1440`, `3440x1440` ...), or `custom` | `2560x1440`. The flat window writes it with each change; the stream itself uses the size the flat window passes. Any other width x height reads as `custom` with that size. |
| `[stream] custom_width`, `custom_height` | 256 to 8192 | 2560 and 1440. The size used with `resolution = custom`. |
| `[stream] bitrate_kbps` | 0, or 500 to 500000 | 0, which follows the resolution and refresh rate. A bitrate the flat window passes for a stream overrides it. The flat window's Custom bitrate goes up to 500 Mbps, and so does this. |
| `[stream] bitrate_wifi` | 0, or 500 to 500000 | 0, which uses `bitrate_kbps` or the bitrate the flat window passes. The bitrate in kbps a stream starts with when it goes over Wi-Fi. See [Bitrate for each connection](#bitrate-for-each-connection). |
| `[stream] bitrate_adapter` | 0, or 500 to 500000 | 0. The same for the Steam Frame Wireless Adapter. |
| `[stream] bitrate_wired` | 0, or 500 to 500000 | 0. The same for a wired network. |
| `[stream] bitrate_usb` | 0, or 500 to 500000 | 0. The same for the USB cable. |
| `[stream] doff_disconnect` | 0 to 3600 (seconds) | 60. How long the headset can stay off before the stream is disconnected (the game keeps running on the PC). 0 never. |
| `[stream] idle_disconnect` | 0 to 1440 (minutes) | 0 (off). Disconnects the stream after this long with no input. |
| `[stream] rfi_idr_ms` | 0 to 5000 (ms) | 500. After lost video, the headset asks the PC for a full (IDR) frame at most once in this time. 0 no limit. The PC's own requests from the streaming library cannot be held back; the log counts them. The flat window's Settings page has the same choice under Connection. |
| `[stream] reconnect_longer` | `true`, `false` | `false`. With `true`, a lost connection is tried eight times over about a minute, not twice. See [When the connection drops](#when-the-connection-drops). The flat window's Settings page has the same switch under Connection. |
| `[stream] reconnect_wake` | `true`, `false` | `false`. With `true` and `reconnect_longer = true`, the PC gets a Wake-on-LAN packet once, after the first try it doesn't answer. |
| `[stream] failover` | `off`, `on` | `off`. With `on` and `network_path = auto`, a stream that keeps losing video on its link moves to another link that measured clearly better when the stream started. See [Switching links when video keeps breaking up](#switching-links-when-video-keeps-breaking-up). The flat window's Settings page has the same switch under Connection. |
| `[stream] failover_burst_ms` | 500 to 9000 (ms) | 3000. How much lost video within 10 seconds makes `failover` leave the link. |
| `[stream] virtual_surround` | `true`, `false` | `false`. Places the speakers around you in your headphones and keeps them with the screen as you turn your head: 5.1 and 7.1 all round you, stereo as two speakers in front of the screen, 30° either side. |
| `[debug] file_log` | `off`, `basic`, `verbose` | `basic` |

Close the app before you edit the file.

## Advanced: environment variables

These are for testing and debugging. Most users never need them. Put them in front of the command, or in the Steam shortcut's launch options as `VAR=value %command%`.

| Variable | Default | What it does |
| --- | --- | --- |
| `MLXR_NETWORK` | from the setting | `auto`, `home` (Wi-Fi), `adapter` or `usb` (USB cable). Overrides the Network connection setting. |
| `MLXR_VIDEO_PACING` | 2 | 2 low latency, 1 smooth, 0 always the newest frame. |
| `MLXR_VIDEO_PRIORITY` | `nice` | `off`, `nice` or `rt` for the video threads. |
| `MLXR_VIDEO_RFI` | 1 | 0 turns off reference frame invalidation (HEVC loss recovery). |
| `MLXR_VIDEO_RFI_IDR_MS` | 100 | The shortest time a recovery may take before a full frame is asked for. The wait grows to three round trips on a slow link, and while the link is still losing frames it lasts until the link has been clean that long. |
| `MLXR_VIDEO_RFI_IDR_MAX_MS` | 1000 | The longest that wait grows to: after it a full frame is asked for even if frames are still being lost. |
| `MLXR_VIDEO_IDR_MIN_MS` | 100 | After a decoder error, a full frame is asked for at most this often (0: no limit). |
| `MLXR_PACER_CUSHION` | 3 | Decoded frames held for pacing (2 or 3). |
| `MLXR_VIDEO_LATCH_MS` | 4 | 0 to 8 ms the pacer waits for a frame in decode. |
| `MLXR_AUDIO_JITTER` | | `lo,hi` in ms: the audio buffer's range. |
| `MLXR_GAMEPADS` | 1 | 0 ignores Bluetooth gamepads. |
| `MLXR_GAMEPAD_IGNORE` | | Gamepad GUIDs to ignore. |
| `MLXR_MOUSE` | 1 | 0 ignores Bluetooth mice. |
| `MLXR_MOUSE_IGNORE` | | Skip mice whose name contains this text. |
| `MLXR_MOUSE_PARK` | 1 | 0 lets the controller ray move the cursor while a mouse is in use. |
| `MLXR_STICK_RIGHT_CLICK` | 1 | 0 makes the thumbstick click switch the pointer on and off, as in Moonlight XR. |
| `MLXR_DOUBLE_CLICK_PX` | 24 | After a click, the cursor waits while the ray stays this many pixels from it, and a second click lands on the first. 0 turns it off. |
| `MLXR_DOUBLE_CLICK_MS` | 500 | How long that wait can last, from the first press. Match it to the PC's double-click speed. 0 turns it off. |
| `MLXR_PRESS_STABILISE` | 1 | 0 sends a click where the ray is at the moment of the press. |
| `MLXR_CLICK_HOLD_PX` | 0 | Hold the cursor still from the trigger touch until the aim moves this many pixels. |

The four click variables above override the Click steadiness row for their own part when they are set.
| `MLXR_DEPTH_CPUS` | `3-6` | The CPUs the depth model runs on: a range (`3-6`), a list (`3,5,7`), a mask (`0x78`) or `any` for no pinning. Unset, the Frame's four Cortex-A720 cores. |
| `MLXR_DEPTH_THREADS` | 2 | Threads for the depth model. Overrides `[debug] depth_threads`. |
| `MLXR_HOLE_FILL` | 1 | 0 fills the gaps beside edges in 3D by stretching the edge, as earlier versions did (the fuzzy outline in one eye). |
| `MLXR_FRAME_MODEL_GAIN` | 1 | Brightens the Steam Frame controller models (set at install). |
| `MLXR_CONFIG_DIR` | `~/.config/moonlight-xr` | Where settings and pairing live. |
| `MLXR_LOG_DIR` | `~/Games/MoonlightXRNative` | Where the logs go. |
| `MLXR_VRTIMING` | 1 | 0 stops the flat window from logging SteamVR's frame timing to `vrtiming.log`. |
| `MLXR_HANDOFF` | 1 | 0 makes the flat window stream flat, as stock Moonlight. |
| `MLXR_LAUNCHER_FLAT_CHECK` | 1 | 0 stops the flat window from checking, after a stream, that SteamVR shows it. |
| `MLXR_LAUNCHER_PREFLIGHT` | 1 | 0 stops the flat window from asking the PC before a stream (the check and the app's UUID). |
| `MLXR_LAUNCHER_UPDATE` | 1 | 0 stops the flat window's daily update check, whatever **Check for updates** says. |
| `MLXR_APP_UUID` | | Set by the flat window for the VR client: the app's UUID on Apollo, sent in the launch request as `appuuid`. Anything that is not a UUID is ignored. |
| `MLXR_LAUNCHER_SCALE` | 1.5 | How much larger the flat window is drawn in Game Mode (1.0 to 2.5). A `QT_SCALE_FACTOR` you set yourself is used when this is not set. |
| `MLXR_LAUNCHER_FADE_WINDOW` | 1 | In Game Mode the flat window fades to opacity 0 during a stream and stays mapped, so gamescope keeps a window for keyboard focus. 0 hides the window instead, which can crash gamescope on a volume key press. |
