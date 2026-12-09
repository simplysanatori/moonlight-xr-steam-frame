# Moonlight XR for Frame 1.5.0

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

### Reporting a problem

In the headset, open the cog, then About, **Report a Problem**. In the flat window, use **Report a Problem** in Settings.
