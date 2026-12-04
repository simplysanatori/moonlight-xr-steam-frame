# Moonlight XR for Frame 1.4.0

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
