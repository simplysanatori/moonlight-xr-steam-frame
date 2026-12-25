# Changelog

## 1.6.0 (December 2026)

Split screens, a stream test that finds settings for you, a much better keyboard, and motion aim.

### Added

- **Split screen:** Two, Three or Wide centre. Shows an ultrawide stream as separate screens you can place on their own. Each screen has its own Curve.
- **Test Stream** in a PC's menu: tries settings for about 90 seconds, then offers Lowest Latency, Balanced and Best Picture.
- **Motion aim:** the right controller's turn moves the PC's mouse and the buttons press keys.
- **Pointing controller:** Either, Right or Left. The other controller presses keys.
- **Keyboard:** hold a letter for its accents. Russian, Ukrainian, Korean and Japanese layouts. Japanese converts to kanji in the headset.
- **Keyboard:** Moonlight XR, Steam or Full Keyboard.
- **Accents and symbols:** Text or Compose key, for Linux PCs.
- **PC Keys position:** Panel, On wrist or Floating. **PC Keys wrist:** Left or Right.
- **PC Keys macros:** up to 32, and you can add, rename, move and remove them in the headset.
- **Graphs** in Stats: frame time, GPU, CPU, GPU memory, temperature and network. Pause to look back up to five minutes, with a line on what caused a stutter.
- **Stats position:** In front, Left wrist, Right wrist or Both wrists.
- **Wrist glance:** the time, battery and time played.
- **Look per app:** each app keeps its own picture, room and 3D settings.
- **Favourites and recent apps** come first in the app list.
- **View All Apps** for a PC that's asleep. Picking one wakes the PC and starts it.
- **What's New** page.
- **3D button:** hold it to pick Depth model, SBS, Top-bottom or Off.
- **3D from the app's name:** add `[SBS]`, `[HSBS]`, `[TAB]` or `[HTAB]` to an app's name on the PC and it starts in 3D.
- **Depth model:** EdgePad.
- **Steady depth** and **Swap eyes** in the 3D tab.
- **Offer a lower bitrate** when a dropped stream can't reconnect.
- **Seat** in the Room tab: Left, Middle or Right in the Home Theater, Front or Back in the Grand Cinema.
- **Lighter rooms under load** in the Room tab.
- **Crop** for each edge of the picture, **Edge fade** and **Rounded corners**.
- **Gamepad:** dead zone, trigger threshold, stick response and rumble strength for each hand.
- **Gyro as mouse:** Off, On or While the left trigger is held.
- **Gamepad trackpad:** Gamepad or Mouse.
- **Mouse speed** for Relative mouse mode.
- **Back up settings** and **Restore settings**.

### Changed

- You can type with both hands on the Moonlight XR keyboard, and held keys repeat.
- Press Shift twice for caps lock on the Compact keyboard.
- Turning 3D off on an SBS or Top-bottom stream shows the whole PC picture.
- Stats show the codec, 10-bit and HDR.
- The stats log (`perf-*.csv`) has frame times, CPU, GPU, memory, power and temperatures.
- Double clicks are easier to land on a big screen.
- When the headset gets too hot, SBS and Top-bottom 3D stay on. They don't use the depth model.

### Fixed

- In the room grid, pointing between two rooms could draw a long line.
- The bar's hidden buttons could catch the ray while the keyboard was open.
- With two controllers pointing, a panel could switch between them.
- Keys and mouse buttons could stay held on the PC after the headset came off.

### Known issues

- Hovering an icon can draw a line across your view.
- Media keys do nothing on a Linux PC. On a Windows PC with Apollo, Vibepollo or Sunshine they can type a letter instead. If they do, turn off Always Send Scancodes on the PC.
- Accents need **Accents and symbols** set to Compose key on most Linux PCs.

## 1.5.0 (December 2026)

Sharper 3D on the headset's GPU, and microphone support.

### Added

- **Microphone:** the headset's mic goes to your PC, on PCs that support it (for now, the [Apollo microphone build](https://github.com/logabell/Vibepollo)). Sunshine, Apollo and Vibepollo don't have it yet. Turn it off in Settings, Audio.
- **10-bit 3D:** 3D keeps the full 10-bit picture.
- **ZipDepth Light is back:** a smaller depth map with less lag, for anyone who'd rather trade some edge detail for speed. Pick it in the 3D tab or the Depth model setting.

### Changed

- **3D runs on the headset's GPU** with ncnn, thanks to @AdamNiederer ([#9](https://github.com/simplysanatori/moonlight-xr-steam-frame/pull/9)). The full ZipDepth model now runs at 20 depth maps a second, so edges are cleaner and there are fewer holes.
- **Heat:** when the headset gets hot, 3D makes fewer depth maps a second without a notice. The notice now only comes at 98 °C.
- **Bigger settings panel** in the headset, so the tabs aren't cramped.
- **HDR with Sharpen** is smoother.
- You can grab the screen, keyboard and stats handles from behind.
- MiDaS is gone. ZipDepth is the only depth model.

### Fixed

- A GPU hang in 3D no longer freezes the app.
- The flat window's laser mouse lines up again after the window changes size.
- If the app crashed while it had the Wireless Adapter hotspot paused, the hotspot stayed off until the headset restarted. It now comes back.
- The hotspot now comes back even when the headset is slow to answer at the end of a stream.
- A hotspot name or password with some special characters could come back cut short. The hotspot now stays on instead.
- Match rate in VR no longer reconnects on PCs that might close the game.

### Known issues

- Fast-moving edges can smear a little in 3D.

## 1.4.0 (December 2026)

Flat to VR now available (even mid-stream!), 10-bit video and HDR, AV1, [Full Keyboard](https://github.com/TaiKeid/steam-frame-full-keyboard) support (in the flat window), and crash reports.

### Added

- **Flat and VR:** the app now supports switching a running stream between VR and Steam's flat theatre window. Select **Switch to Flat** from the bar's Exit button, and **Switch to VR** from the flat window's Quick Menu. Ultrawide and other aspect ratios keep their shape, even in Flat (see Known issues).
- **Quick Menu** in the flat window: press Start, Select, L1 and R1 together. It has Disconnect, Quit App, Switch to VR, Keyboard, PC Keys, Picture and Stats.
- **On-screen keyboard** in the flat window. Press Y while pointing at the window to show or hide it.
- **10-bit video** and **HDR** (Picture tab and Settings page). HDR is fitted to the headset's screen, with **HDR brightness** (Auto or a slider), **Black level** and **HDR saturation**. 10-bit needs a PC that offers HEVC Main10 (on Sunshine, Apollo and Vibepollo: HEVC mode 3).
- **AV1:** Automatic uses AV1 when the PC and the headset both have it (SteamOS 0.5.10 or later). Thanks to @AdamNiederer ([#8](https://github.com/simplysanatori/moonlight-xr-steam-frame/pull/8)).
- **[Full Keyboard](https://github.com/TaiKeid/steam-frame-full-keyboard) support.**
- **Pause Wireless Adapter hotspot** (on by default): turns off the Frame's Wireless Adapter hotspot while you stream over home Wi-Fi with nothing connected to it, and turns it back on after. With the hotspot on, the Frame's radio shares time between two networks, which causes lag.
- **Match rate in VR** (on by default): after switching from Flat to VR, the stream reconnects at the headset's faster refresh rate. A PC app set to end on disconnect will close.
- **Use all CPU cores** (on by default): uses the Frame's fast cores when SteamOS limits the app.
- **Laser mouse in the headset**, from [Frametop](https://github.com/Frametop/frametop): hold a mouse's middle button for 3 seconds to use it on the headset's menus. Hold it again to give it back to the PC.
- **Report a Problem** and **Suggest a Feature** (About tab and Settings page). If the app crashes, it offers to send a report next time it starts.

### Changed

- The exit prompt has four buttons: Quit App, Disconnect, Switch to Flat and Cancel.

### Fixed

- The Moonlight window could freeze after a stream.
- An empty leftover settings lock could stop the Moonlight window from starting.

### Known issues

- In the flat window, Steam's theatre window is limited to 1920×1080 until a SteamOS update raises it. 16:9 streams aren't affected, but other aspect ratios are scaled down to fit. For example, an ultrawide 3440×1440 stream shows at 1920×804. It's still sized correctly and text stays legible, especially with Sharpen on.
- Full Keyboard doesn't work in VR. In the flat window, it only works while the SteamVR dashboard is closed.
- Full Keyboard needs one laser click on the flat window first before it works.
- HDR needs a PC that sends HDR (for example, Windows with HDR on). Linux PCs usually send SDR only.
- 2D to 3D lowers your frame rate in rooms if frame timings can't be kept for your refresh rate. For example, at 144 Hz, 144 fps drops to about 72 fps.
- Media keys on the headset's keyboard may not work on some Linux distros.

### Reporting a problem

In the headset, open the cog, then About, **Report a Problem**. In the flat window, use **Report a Problem** in Settings.

## 1.3.4 (November 2026)

I rearranged the headset menu, added a new glow and a Foveated rendering setting, and made passthrough lighter on the GPU.

### Added

- **Foveated rendering:** a switch on the Picture tab and the Settings page. It's off by default.
- **Turning, tilting and resizing what you hold:** while you hold the screen, the keyboard or the stats, use the other hand's thumbstick to turn and tilt it. The holding hand's thumbstick pushes or pulls it, and left or right resizes it.
- **Glow spread** (Room tab and Settings page): how far the glow reaches.
- **Mouse mode** and **Scroll speed** are now in the headset, on the Controls tab.
- The Full and Compact stats windows show the GPU's clock speed, and say when the headset slows itself down for heat.

### Changed

- **The headset menu** has seven tabs, the same everywhere: Screen, Room, Picture, 3D, Controls, Accessibility and About. The glow and lighting are on Room, and the pointer and controller settings are on Controls. Settings that do nothing in a room are greyed.
- **Size** (Screen tab) now resizes the screen in rooms too, except in Grand Cinema.
- **Stats** is a single setting now: Off, Full, Compact or Minimal.
- **Glow** is now a backlight, like an LED strip behind a TV (#7, thanks LiamShinkso). It replaces Glow edge, and it works in the void, rooms and passthrough. It's off by default in every room.
- **Passthrough:** controllers and glow are off in passthrough. Turning either on asks first, because drawing them over the cameras can cause stutter or glitches.
- With the **Gun**, the trigger now grabs the bar below the screen and the keyboard's bar.

### Fixed

- In Gamepad mode with Look to point on, looking at the bar made its icons show, but you couldn't press them.
- On a curved screen, the stats, settings, keyboard and other panels now stay in front of the curve.
- In a room, the stats window jumped to a huge size when you pushed or pulled it, and couldn't be put back.
- The keyboard's click sound skipped presses when you typed fast.

### Known issues

- With the glow on, bright text and icons can ghost when you turn your head quickly, especially at 144 Hz.
- 2D to 3D lowers your frame rate in rooms if frame timings can't be kept for your refresh rate. For example, at 144 Hz, 144 fps drops to about 72 fps.
- Media keys on the headset's keyboard may not work on some Linux distros.
- At 144 Hz with passthrough and a 3440x1440 stream, passthrough can flash black occasionally (#5). A lower stream resolution, such as 2560x1080, helps.

### Reporting a problem

In the headset, open the cog, then About, Report a Problem, and press **Save and zip**. Attach the zip to a GitHub issue. It hides your PC's name and addresses, and makes debugging much faster.

## 1.3.3 (November 2026)

I added an Aspect ratio setting and a heat guard, made 3D much lighter on the CPU and rooms lighter on the GPU, and fixed the refresh rate and the screen and panels around rooms.

### Added

- **Aspect ratio** (Settings page): 4:3, 16:9, 16:10, 21:9 and 32:9. Video resolution lists real monitor sizes for each, such as 3440x1440 for 21:9.
- With Full-size SBS on, a 32:9 stream is shown as a 3D pair, with a notice. For a 2D 32:9 picture, set 3D source to Depth.
- **Heat guard:** the stats now show the headset's CPU and GPU temperatures. If it gets hot, a notice tells you what to turn off. With 3D on, it eases off the depth model, then turns 3D off before the headset overheats.
- **Depth model** on the headset's 3D tab: ZipDepth Light or ZipDepth Full.

### Changed

- **Size** (Screen tab) is now the width of a 16:9 picture, so a wider picture keeps the same height, up to 8 m wide. You can go back to 1.3.2 and forward again and the screen stays as it was.
- 2D to 3D now uses **ZipDepth Light** by default, which uses about 60% less CPU. **ZipDepth Full** has finer depth edges and is still in the Depth model setting, after a warning.
- Rooms use less GPU. With the room's glow off they comfortably hit 120 fps, and they're now much closer to 144.
- In a room, the Display tab's **Glow** is now the same switch as the Room tab's Glow, so the two always match.

### Fixed

- 3D could overheat the headset within minutes and make it shut down (#6, thanks Liberato116). ZipDepth Light uses much less CPU, and the heat guard warns you and eases off 3D as the headset heats up.
- Leaving a room after resizing the screen or moving the stats window or keyboard there didn't keep them right. Your screen size now persists, and the stats window and keyboard go back to the screen.
- When you picked a new refresh rate, a stream could stay at the old frame rate (for example 90 fps on a 144 Hz headset), which judders. The stream now starts at the headset's real refresh rate, and if the two stop matching, a notice tells you to start the stream again.
- Long notices in the headset are no longer cut off.

### Known issues

- Confirmed: with the glow on, bright text and icons can ghost when you turn your head quickly, especially at 144 Hz.
- 2D to 3D halves your frame rate (your refresh rate stays the same). For example, at 144 Hz, 144 fps drops to 72 fps.
- Confirmed (#5, thanks Liberato116): at 144 Hz with passthrough and a 3440x1440 stream (or, less often, other high-resolution streams), passthrough can flash black occasionally. A lower stream resolution, such as 2560x1080, helps.
  - This comes from GPU load at high resolutions.

### Reporting a problem

In the headset, open the cog, then About, Report a problem, and press **Save and zip**. Attach the zip to a GitHub issue. It hides your PC's name and addresses, and makes debugging much faster.

## 1.3.2 (November 2026)

A quick fix for the pointer's beam flashing up through the screen, the known issue in 1.3.1.

### Fixed

- The pointer's beam no longer flashes up through the screen for one frame as it moves onto or off something, worst on the keyboard. SteamVR keeps track of each thing the app draws by its place in a list. When a hover ring under the pointer disappeared, the beam moved up a place and SteamVR could draw it wrong for a frame. The app now draws the pointer ahead of the hover rings, so the beam is always in place.
- My earlier quick fix in 1.2.0 added invisible stand-ins, which increased the overhead and caused the stutter seen in #5. This fix doesn't need them, so the picture holds steady when you move your head, even at higher refresh rates like 144 Hz.

## 1.3.1 (November 2026)

A quick fix for tearing and stutter when you turn your head in 1.2.0 and 1.3.0, worst at 144 Hz and high stream resolutions (#5, thanks Liberato116).

1.2.0 tried to stop the pointer's beam flashing up through the screen as it moved onto or off something. It was worst on the keyboard and never happened in gamepad mode. To stop it, the app sent SteamVR a stack of invisible stand-ins for the bar's buttons whenever they were hidden, and that stack made SteamVR miss frames. I've removed them, and the picture holds steady at 144 Hz again with a 1440p ultrawide stream (SteamVR at 144 Hz and its highest resolution).

### Known issue - regression

- The pointer's beam can flash up through the screen for one frame as it moves onto or off something, worst on the keyboard. It's back because the stand-ins are gone. I plan to fix it properly in a future release.

## 1.3.0 (November 2026)

I made the Glow edge borderless, encrypted the clipboard sync, and fixed a picture that froze after a decoder error.

### Changed

- **Glow edge** (Picture tab) now makes the screen borderless, after Lobs1994's fork of Moonlight XR. The picture's edge fades out, and the glow behind it carries the edge colours outward at the picture's brightness. There's no seam between the picture and the glow. It used to paint a blurred band over the border, which smeared the edge and went dark at a low glow level.
  - **Soft** fades the outer 4 % and keeps the glow close.
  - **Wide** fades the outer 8 % and spreads the glow across most of the view.

### Security

- Smart clipboard sync no longer leaves clipboard text readable on the Frame. It used to pass it in two plain text files, and the PC's clipboard stayed in one after the stream. Both files are now encrypted with a key made fresh for each stream. The key is never written to disk and is wiped when the stream ends. Each file is deleted as soon as it's read. The old plain text files are deleted the next time either app starts.

### Fixed

- If the video decoder failed, the picture froze for the rest of the stream while sound and input carried on. The stream now reconnects with a fresh decoder. A decoder that keeps failing no longer keeps a CPU core busy.
- Leaving or reconnecting a stream could, rarely, crash the app.
- A bug report could keep a saved PC's name in some lines, and an owner's name in a Bluetooth device's name ("Sam's Keyboard"). Both are masked now.
- `install.sh` failed when its folder's path had a space in it.

## 1.2.0 (November 2026)

In 1.2.0 I added an eye calibration for the Eyes pointer, fixed the white streak that flashed across the view while pointing at the keyboard, made the trigger grab the screen's move pill and corners, fixed stats that read 0 during a stream, and tidied the text in the headset and the flat window.

### Added

- Eye calibration, on the cog's Accessibility tab. Press **Start** and look at each of 12 dots on the picture in turn. The app compares where your eyes point with where each dot is, and corrects the gaze from then on, for the Eyes pointer, Look to point and the dwell click. Your head can move during it, and **B** or **Menu** cancels. The row then shows the average error left, such as "Calibrated: 0.9° average". A run that doesn't clearly help, or would move the gaze too far, isn't kept, and the row says why. **Reset** removes the calibration. It's saved in `config.ini` (`[vr] eye_calibration`).

### Fixed

- A large white streak, like a reflected ray, flashed through the middle of the view while the ray moved over the keyboard. The ring round the key under the ray came and went at every gap between keys, and that shifted the beam in SteamVR's list of layers. Everything that appears with the ray (the key ring, the bar and its buttons, the corner handles, the grid's rings) now keeps its place in that list, so the beam never moves. As a safeguard, a beam that would reach your eyes is cut short in front of them.
- The stats window's "decoded, dropped, decode" row read 0 for the whole stream; it showed the software decoder's numbers, and streams on the Frame use the hardware decoder. It shows the hardware decoder's now.
- The audio row read "0ch 0 ms buffered" when the PC sent no sound. It now says "Audio: No stream from PC".
- The HUD and Lite stats wrote 0.0 for the host's encode time when the PC sends none with its frames, and for decode when nothing was timed. Those now read n/a, and the latency shows a "+" when a part is missing.

### Changed

- The trigger now grabs the move pill under the screen and the resize corners, the same as the grip, as windows do in the Steam Frame's dashboard. Pressing on a handle sends no click to the PC. A click or drag that starts on the picture is still a click or drag.
- The corners' grab area reaches less than 2 cm into the picture (it was 5.6 cm), so the desktop's own corners, such as the Start button, still click.
- The text in the headset and in the flat window is shorter and plainer, and uses Moonlight's terms, such as "Disconnected (idle): App still running on PC", "No PCs found. Is Sunshine or Apollo running?" and "Eye tracking: Not enabled in SteamVR".

## 1.1.2 (November 2026)

### Fixed

- The flat launcher (the Moonlight window with your PCs, apps and Settings) closed as soon as it started on SteamOS build 20261020 (`libSDL2_ttf-2.0.so.0: cannot open shared object file`). That update removed SDL2_ttf and moved the system's Qt from 6.8 to 6.10, and the launcher used both. It now carries its own Qt 6.8 and SDL2_ttf in `app/`, so the same download works on SteamOS from before and after that update, and a later one cannot break it this way.

## 1.1.1 (October 2026)

### Fixed

- The app closed as soon as it started on SteamOS versions with FFmpeg 8, such as the Steam Frame OS Preview (`error while loading shared libraries: libavcodec.so.61`). It used the system's FFmpeg 7 and libxml2; it now carries its own FFmpeg 7.0.2 and libxml2 2.13.9 in `app/lib`, so a SteamOS update cannot break it this way.
- The 1.1.0 download had no flat launcher (the Moonlight window with your PCs, apps and Settings), so the app opened the VR client directly. 1.1.1 includes it again.

## 1.1.0 (October 2026)

1.1.0 is the largest update so far. Every controller button can now be changed in `bindings.ini`, and there is a Gun model with lightgun mode, gyro from the headset, Bluetooth and USB gamepad passthrough, and a Host sheet of hard-to-reach keys and macros. The picture gets sharper small text, a 3D source for side-by-side and top-bottom pairs, screen presets, zoom and a remembered place for each app. Streams reconnect by themselves, start at a bitrate for each connection (up to 500 Mbps), can run over a USB cable, and use VPN only when the PC isn't on the local network. A new Accessibility tab (early) lets the head or the eyes (experimental) point and click, with a dwell click and a radial menu. The flat window gets a searchable, tidied Settings page, a controller bindings editor, stream profiles and a check of the PC before each stream.

### Streaming

- Each connection can start at its own bitrate: **Bitrate over Wi-Fi**, **Bitrate over the Steam Frame Wireless Adapter**, **Bitrate over a wired network** and **Bitrate over the USB cable** under Connection. **Same as above** (the default) uses the Video bitrate.
- Every bitrate row goes up to 500 Mbps, with no Unlock bitrate switch: **Video bitrate**, **Custom bitrate**, the four connection rows and `config.ini`, whatever an older configuration says. A stream used to stop at 150 Mbps unless that hidden Moonlight option was on.
- The Settings page's **Video bitrate** slider is under Connection, right above the per-connection rows, and moves in 5 Mbps steps with left and right (0.5 Mbps when dragged).
- The connection rows open a list with a **Custom...** entry (0.5 to 500 Mbps), and every bitrate row shows its figure in Mbps. The log says the bitrate a stream asks for and where it came from.
- A dropped connection reconnects by itself: the headset keeps the room, the screen's place and the 3D, and asks the PC to resume the same app twice (after 2 and 5 seconds) before the flat window comes back.
- Taking the headset off mutes the sound and lets go of every key and button held on the PC. After 60 seconds off, the stream disconnects and the game keeps running on the PC (`[stream] doff_disconnect`, 0 for never).
- **Disconnect when idle** ends the stream after a set time with no input; the game keeps running (off by default).
- After lost video the headset waits for the PC's quick repair as long as the link needs before it asks for a full frame, so a bad moment on Wi-Fi does not turn into a longer freeze.
- **Full-frame requests after lost video** limits how often the headset asks the PC for a full frame (500 ms by default).
- **Virtual surround** keeps the 5.1 and 7.1 speakers in place as you turn your head, and with Stereo the two channels become speakers in front of the screen that stay put too. It has a switch on the Settings page (off by default).
- The sound mutes while the SteamVR dashboard is open, and everything held down on the PC is let go.
- The Moonlight XR logo with "Connecting to *PC name*..." shows while a stream starts, and "Reconnecting..." while it reconnects.

### Network

- A USB data cable between the headset and the PC is a third connection: **USB cable** under Network connection, and Automatic tries it too. It needs the headset in developer mode.
- **Use VPN only when the PC isn't on the local network** (on by default, under Connection): on the same network as the PC, the headset always streams over the PC's local IP address. If the PC also has a VPN address, such as Tailscale, the headset uses it only when the PC does not answer on the local network. The local address is remembered once found, a local port forward (127.0.0.1) counts as a VPN address, and a stream never switches from the local network to a VPN by itself.
- **Switch network when video keeps breaking up** moves a stream that keeps losing video to another link that measured clearly better when it started; **Video loss before switching** sets how much loss that takes. Off by default, and only with Network connection on Automatic.
- `moonlight.log` tells video lost on the network apart from Wi-Fi power saving and packets dropped inside the headset, with a summary of each burst of loss, for bug reports.

### The picture

- **Sharper small text** averages the stream under each of the headset's pixels on a curved or 3D screen, so small text is sharper (on by default).
- **Sharper coloured text** keeps red, blue and syntax-coloured text in colour to its edge on a curved or 3D screen (on by default).
- **Sharpen** on a curved or 3D screen now works at the headset's own pixels, crisps black text on white and never rings past an edge.
- **Sharpen** now defaults to **Normal** and sharpens brightness only, so colour stays exactly as with Off.
- **Sharpen**'s **Quality** holds back on black-and-white edges, so white text on black shimmers about as little as with Normal.
- Zoom and pan: bind `app:zoomin`, `app:zoomout` and `app:zoomreset` to show a part of the picture filling the screen, from 100 to 400 %. Zoom in aims at where the controller points, and the zoom is kept for each app.
- The Settings page's **Zoom** row sets the zoom a stream starts with.
- The Screen tab's **Preset** row: **Desk** (1.2 m away, 1.6 m wide), **Couch** (2.5 m, 2.6 m) and **Cinema** (4 m, 5 m).
- The Screen tab's **Bring here** puts the screen where you look, as far away and as large as it was (also `app:bringhere` in `bindings.ini`).
- **Remember per app** keeps the screen's place, the head lock, the 3D state and the zoom for each PC and app (on by default; **Forget** drops what is kept for the app now streaming).
- **Follow**, a third choice of the Head locked row: the screen stays put until your head turns more than 25° away, then glides after you (**Follow after turning**, 10 to 60°).
- **Angular-size lock**: pushing or pulling the held screen with the thumbstick keeps its size in your view (on by default).
- The Picture tab's **Background** (Settings page: **Background dim**) dims the room, the passthrough or the void from 0 to 100 % (0 by default).
- The Picture tab's **Glow edge** fades the picture's edge into the glow, **Soft** or **Wide** (off by default).
- **Void colour** on the Settings page (`[vr] void_color`) sets the colour of the black void.

### 3D

- **3D source** shows a side-by-side or top-bottom pair the PC renders itself (3D films, games with an SBS mode, ReShade's SuperDepth3D) instead of the depth model, with no depth lag. The bar's 3D button reads SBS or TB.
- **Full-size SBS** is for a PC pair with a full picture per eye (off by default).
- The sliver each eye sees behind a person or an object is filled from the background, so outlines are as sharp in both eyes (on by default).
- **Edge** on the 3D tab (Settings page: **3D edge**) keeps hair, outlines and thin text on their own depth instead of blending them into what is behind.
- **Motion reset** (Settings page: **3D motion reset**) restarts the depth smoothing where the picture changes fast, so moving edges leave no trail.
- **Depth detail** (Settings page: **3D depth detail**) scales the depth between things near each other without moving the whole picture in or out.
- **Depth shape** (Settings page: **3D depth shape**) scales the depth of the picture as a whole toward the screen.
- **Eye balance** (Settings page: **3D eye balance**) shares the 3D shift between the two eyes, or puts all of it in one.
- At their defaults the five new 3D rows leave the picture as before.

### Controllers and input

- New pointer-mode buttons: X turns 3D on or off, Y shows or hides the headset keyboard, the right Menu button opens the cog, d-pad up turns the screen round to where you face, and the bumpers are Back and Forward. D-pad left stays free.
- `bindings.ini` changes what each controller button does, in pointer and gamepad mode, for every app or for one app, and a change applies at the next stream.
- The flat window's **Controller bindings** page edits `bindings.ini`.
- **Show controllers** on the Display tab chooses what is drawn in each hand: **Off** (the default), **Frame** or **Gun**.
- The **Gun** is a G17 Gen 5 with a weapon light, held like a light gun with the muzzle on the dot and a trigger that moves with yours (model by 8sianDude, CC BY 4.0; see CREDITS.md). A `gun_left.model` and `gun_right.model` pair of your own in the models folder replaces it.
- **Your own model** (Settings page's **Show controllers**, or `controller_model = custom`) draws a controller model you made yourself from `~/.config/moonlight-xr/models/`; [CUSTOM_MODELS.md](CUSTOM_MODELS.md) explains how to convert one.
- Lightgun mode: with Show controllers on Gun, clicks land exactly where the gun points and each shot gives a recoil pulse (**Lightgun recoil**, on by default).
- **Lightgun reload** makes a trigger pull that starts off the picture a right click, for games that reload with a shot off the screen (off by default).
- **Gyro from the headset** sends the right controller's or your head's turn to the PC as the gyro of a PlayStation gamepad in gamepad mode, for gyro aiming in Steam Input (off by default). **When the gyro is sent** can limit it to while your thumb touches the right stick.
- Bluetooth gamepads pass their gyro, accelerometer, battery, touchpad and light bar to the PC (needs DS4 emulation on the PC).
- **Gamepad as mouse**: hold Start on a Bluetooth or USB gamepad for a second and it becomes the PC's mouse; hold it again to give it back.
- **When a gamepad is connected**: a Bluetooth gamepad in use takes the Frame controllers' gamepad off the PC, so the controllers point again.
- **Flip face buttons** now applies to Bluetooth and USB gamepads too.
- In gamepad mode, left View and right Menu held together for a quarter of a second is the Guide button.
- **Back button as Guide** makes View the Guide button on its own (off by default).
- **Grips in gamepad mode**: the grips can be the bumpers (the default), the stick clicks or nothing.
- **Adjust analog stick dead zone** now applies to the Frame controllers too.
- Rumble reaches both hands by default, the trigger motors included.
- **Rumble strength on the headset controllers** turns the controllers' rumble down.
- **Click steadiness** (Off, Normal, Steady) holds the cursor still around a click so double clicks land on the same spot.
- Thumbstick scrolling is smooth, with **Scroll speed** on the Settings page (`scroll_speed` in `config.ini`) for its speed.
- **Mouse mode** Relative sends how far the pointer moves instead of where it is, for games that capture the mouse (Absolute by default).
- **Head turns the game's camera (first-person games)** (head-look, experimental): with the screen head locked or in a room, your head's turn moves the PC's mouse for first-person games; hold a grip to turn back without turning the game (off by default).
- **Head tracking to opentrack** sends your head's position and turn to opentrack on the PC, for simulators that take TrackIR or FreeTrack (off by default).
- **Accessibility** (early): a new tab in the cog and a matching section on the Settings page, for pointing and clicking with the head or the eyes. Nothing turns on by itself.
- **Pointer** (Controller, Head, Eyes) chooses what moves the pointer. **Eyes** is experimental: the eyes jitter and land only near where you look, so the dot is held still while they rest and a dwell tolerates a wider wander; the head takes over while the eyes are lost.
- Whenever SteamVR offers eye tracking, the app asks for it, so **Eyes** works from the tab without editing `config.ini`. On a Steam Frame, eye gaze reaches the app; the tab says whether gaze is arriving, and Eyes is dimmed only when SteamVR does not offer eye tracking at all.
- **Dwell click** (Off, 0.6 to 1.5 s) clicks when the dot rests on a spot. It shows as a circle in the dot's colour that goes round and closes in on the dot, and fades if you move away before it clicks.
- **Dwell click style** (Simple by default) adds a **Radial menu**: near the end of a dwell on the picture, keep still for a click, look left for a double click, down to drag (the next dwell drops it) or right for a right click; look well away to cancel. Every click lands where the dwell started.
- **Dot size** (50 to 300 %) scales the head and eye pointer's dot and its dwell ring.
- A line at the bottom of the tab says what the row under the pointer does. The flat window shows the same sentence as a tip on hover or gamepad focus.
- Holding the right Menu button and the right grip for half a second makes the controllers point again (and saves it). Menu alone still opens the cog, as you let go of it.
- A gamepad card hangs in your lap while a Bluetooth or USB gamepad is in use and lights up what you press on it (**Gamepad card in the headset**: Automatic, On, Off).

### The bar and menus

- **Bring here**, outermost on the bar's left (screen in the world, outside a room), switches the screen between the Screen tab's Desk preset and the place it had before, exactly as you left it (Cinema when nothing is remembered). It does not follow your head, and the place it goes back to is kept across restarts.
- A **Host** button on the bar opens the Host sheet (also `app:host` in `bindings.ini`).
- Exit on the bar asks **Quit app**, **Disconnect** (the game keeps running on the PC) or **Cancel**.
- The cog opens on the tab you used last.
- The Display tab has the controller rows together: **Mode**, **Show controllers**, **Ray**, **Pointer sleep**, **Click steadiness** and **Click sound**.
- **Notices** (All, Important, Off) chooses which pop-ups appear under the picture.
- The cog's **Ray** row (Off, Dot, Ray) is kept for the next session and shows at once with the cog open.
- With the ray off, a faint beam still shows over the bar so you can find it.
- Stats has two shorter styles, **HUD** and **Lite** (**Stats style** on the Settings page, `stats_style`). The HUD also shows the compositor's frame times and dropped frames when SteamVR reports them.
- With Stats on, `perf-<date>-<time>.csv` next to `vrtiming.log` gets a row of figures every 5 seconds, for comparing runs.
- The clock strip shows the headset's battery.
- A **Slow connection** badge shows in the clock strip while frames are being lost.
- A card lists the controls the first time you stream after installing (**Controls card on the next stream** shows it again).
- The headset's menus, keyboard and notices can be in 19 languages besides English (**Headset language**). Chinese, Japanese and Korean need the Noto Sans CJK fonts on the Frame.
- The report sheet has **Save and zip**, which runs `bug-report.sh` and shows where the zip is.

### Keyboard and host

- The **Host** sheet sends keys that are awkward to reach in one press (Esc, Win, Win+D, Alt+Enter, Ctrl+Alt+Tab, Ctrl+Shift+Esc, Alt+F4 after asking, and more), and **Send keys...** for any combo.
- Up to eight macros of your own from `macros.ini` show on the Host sheet.
- With an Apollo PC, the Host sheet's **Clipboard, commands** page has **Paste from PC** (types the PC's clipboard), **Send text to PC** (puts what you type on the PC's clipboard) and the server commands set up in Apollo.
- The headset keyboards have AZERTY (French) and QWERTZ (German) layouts (**Headset keyboard layout**), with dead keys on the Full keyboard.
- A row of media keys under both keyboards: previous, play/pause, next, mute, volume down and up, for the PC's own player and volume.
- The Compact keyboard's Shift, Ctrl, Alt and Win work like the Full keyboard's: tap for one key, hold half a second to lock (**Hold to lock Shift, Ctrl, Alt or Win** sets the time).

### The flat window

- Stream settings profiles: save the page's settings under a name and use them for a PC or for one app (**Profiles**, or **Stream settings profile...** in an app's menu).
- Before a stream starts, the flat window asks the PC what will go wrong (Apollo permissions, the virtual display, another app already running) and says so (**Check the PC before streaming**, on by default).
- The Settings page has a **Search settings** field and a button for each category.
- The Settings page has rows for the headset settings that were only in `config.ini` or the cog menu: the picture, the pointer, the keyboard, gamepad mode, the environment and the screen.
- The flat window checks once a day whether a newer release is out on GitHub and then shows an update button that opens its release page. Nothing is downloaded or sent; **Check for updates** in Settings turns it off.
- **On start** in Settings opens the last PC's Desktop, or an app you choose, as soon as the PC is online, and wakes the PC first.
- **Help** opens the readme in Steam's browser in Game Mode, as the Ko-fi page does.
- Apollo apps are started by their UUID as well as their number, as Artemis does, so Apollo knows when that app is already running.
- In the flat window, the right thumbstick scrolls the page smoothly (faster the further it is pushed), and the left stick and the d-pad move from item to item, including through a long list in a dialog.

### Install

- `install.sh --desktop-shortcut` adds a second Steam shortcut, **Desktop in VR**, that goes straight to the PC's Desktop.
- The release is also written as a `.zip` with the same files and modes as the `.tar.gz`, for the community installers Frametanium and FrameDrop.
- `install.sh` keeps a log in `~/Games/MoonlightXRNative/install.log` and never waits for input; when Steam is not running it installs the files, says that the Steam shortcut was skipped and exits 0.

### Changed

- The Settings page is tidied up. Rows that were filed under Performance Monitor or Gamepad move to where they belong (Scroll speed to Input; 3D eye balance to the 3D rows; Notices, Zoom, Background dim, Glow edge and Void colour to UI; the two disconnect rows and the controls card to General), the 3D switch, 3D source and depth model come before the rows they grey out, and a row that depends on another is greyed with the reason while that one is off. Head-look is **Head turns the game's camera (first-person games)** under Input, next to Mouse mode, and Back button as Guide is under Gamepad.
- Settings page names follow the headset's cog where it has the same setting (**Sharpen**, **Supersample**, **Screen size**, **Remember per app**, **Angular-size lock**, **Head aim**, **Pointer sleep**, **Notices**, **Stats**, **3D depth**, **3D convergence** and more), in sentence case. **Head locked** (Off, On, Follow) and **Ray** (Off, Dot, Ray) are one row each, as in the cog, and Render Mode is the **3D** switch. Custom resolution is the **Custom...** entry of Video resolution. The rows that could never be used on the Frame are gone (HDR, Unlock all possible frame rates, the AV1 codec choice). Apollo-only rows say "Needs Apollo".
- The Display tab's Controller model row (Off, On) is now **Show controllers** (Off, Frame, Gun). When SteamVR's Frame models could not be converted, no controller is drawn instead of a plain one.
- The About tab's Ko-fi button reads **Support simplysanatori on Ko-fi** and its sheet opens this port's page in Steam's browser; the QR code is gone.

### Fixed

- The installer now sets SteamVR's render resolution for the shortcut to 3408 x 3408 per eye, the highest SteamVR allows on the Frame, for the sharpest text. It used to set 2160, which left small text blurry; run `install.sh` again, or set it in SteamVR's per-application video settings.
- A white beam no longer runs across the picture when you move the ray along the bar with the other controller pointing at the picture: the whole bar row now belongs to the hand on it.
- The ray and the controller model no longer flicker or jump when tracking drops for a moment: the last aim is held for up to 300 ms.
- The controller bindings are offered to SteamVR under both names it gives the Frame controllers, the older one and the one SteamVR uses since 2.15.1.
- A dwell click no longer repeats on the same spot or cell every dwell time, a dwell on an open menu no longer clicks the picture behind it, and the headset's menus redraw on their own when only the hover changes.

### Known issues

- While the flat window is docked in the SteamVR dashboard, the right thumbstick does not scroll it, because the dashboard keeps that input. Undock the window (grab it with the grip) and scrolling works.

## 1.0.1 (October 2026)

### Fixed

- Pressing a volume button on the headset during a stream crashed SteamOS and rebooted the Frame. The launcher hid its window for the stream, which left the compositor with nothing to give keyboard focus to when the volume key arrived. The window now stays open but invisible. `MLXR_LAUNCHER_FADE_WINDOW=0` restores the old behaviour.

## 1.0.0 (October 2026)

The first release of Moonlight XR for Frame, a native game-streaming client for the Valve Steam Frame. It streams from a PC running Sunshine or Apollo into SteamVR.

### Streaming

- Hardware H.264 and HEVC decoding on the Frame's video decoder, up to 2560x1440.
- Refresh rates of 72, 90, 120 and 144 Hz. "Match headset" follows the rate SteamVR runs at, and picking a rate sets SteamVR's per-app rate before the stream starts.
- Frame pacing with a small queue, so an uneven network does not turn into repeated frames.
- Reference frame invalidation, so a lost frame is repaired without waiting for a full new one.
- Surround sound (5.1 and 7.1) rendered for headphones, and an audio buffer that grows only when the network needs it.

### Network

- Streams over Wi-Fi or over the Steam Frame Wireless Adapter. The "Network connection" setting offers Automatic, Wi-Fi and Steam Frame Wireless Adapter.
- Automatic probes both links before each stream and picks the better one, from round-trip time, jitter, failed probes and the losses seen on that link last time.

### The picture

- A flat or curved screen in a black void, in passthrough, or in one of three rooms: Home Theater, Grand Cinema and Synthwave.
- 3D from a 2D stream with a depth model (ZipDepth or MiDaS), with strength and convergence controls.
- Supersampling and sharpening options, glow around the picture, and a movable screen: grab the bar under it and push or pull it with the thumbstick.
- One eye texture per eye for every layer, sized within SteamVR's limits.

### Controls

- Pointer mode: the controller ray is the mouse, the trigger clicks, a thumbstick click right-clicks, and double clicks land on the first click's spot.
- Gamepad mode: the Frame controllers act as an Xbox gamepad. Hold a grip and press Menu or View to switch modes.
- An in-headset keyboard with a compact and a full layout, Hacker's-Keyboard-style modifiers and key repeat. It has its own move bar, so it can be placed anywhere or laid flat.
- Bluetooth keyboards, mice and gamepads connected to the Frame reach the PC, with rumble for gamepads.
- Disconnect without closing the game on the PC: Start+Select+L1+R1 on a gamepad, or Ctrl+Alt+Shift+Q on a keyboard. Exit on the bar ends the game.
- Steam Frame controller models drawn from Valve's own files, matte, with the trigger, grips, sticks and buttons moving as you press them.

### The flat window

- Moonlight's own window for the PC list, pairing and app list, with a Settings page in the style of Artemis: connection, video, 3D, audio, gamepads and Apollo options.
- Apollo features: a virtual display made for the headset, a resolution scale factor, a custom refresh rate and clipboard sync in both directions.
- A Steam shortcut with library art and a dock icon, created by the installer.

### In the headset

- A stats window you can grab and move, with the stream, decoder, network and frame timing.
- A Report a problem sheet that saves your note on the Frame.
- bug-report.sh gathers the logs, your note, the version and a filtered copy of the settings into one zip, with addresses, host names, ids, serial numbers, Wi-Fi names, keys and certificates masked or left out.
