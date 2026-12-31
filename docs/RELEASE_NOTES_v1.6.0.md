# Moonlight XR for Frame 1.6.0

Split screens, a passthrough window, and a much better keyboard.

### Added

- **Split screen:** Two, Three or Wide centre, for ultrawide streams. It works in the void and in passthrough, not in a room.
- **Passthrough window:** see your keyboard from the void or a room.
- **Test Stream** in a PC's menu finds stream settings for your network.
- **Keyboard:** Moonlight XR, Steam (experimental) or Full Keyboard (experimental). Hold a letter for its accents.
- **Keyboard layouts:** Russian, Ukrainian, Korean and Japanese.
- **Type as text**, for when the PC's keyboard layout doesn't match.
- **PC Keys:** Panel, On wrist or Floating. Up to 32 macros, with Hold for push to talk and macros for one app.
- **Motion aim** (gyro) for shooters: Right or Left controller.
- **Controllers start as:** Pointer or Gamepad.
- **Gamepad:** dead zone, trigger threshold, stick response and rumble for each hand.
- **Gyro as mouse** and **Gamepad trackpad** as a mouse.
- **Look per app:** each app keeps its own picture, room and 3D.
- **Depth model:** EdgePad.
- **3D button:** hold it to pick Depth model, SBS, Top-bottom or Off.
- **SBS 3D notice**, and 3D from an app's name with `[SBS]` or `[TAB]`.
- **Picture shape:** As sent, 4:3, 16:10, 16:9, 21:9 or 32:9.
- **Crop**, **Edge fade** and **Rounded corners**.
- **Seat:** Left, Middle or Right in the Home Theater, Front or Back in the Grand Cinema.
- **Graphs** in Stats.
- **Reconnect for longer** and **Wake the PC while reconnecting**.
- **Favourites**, **recent apps**, and **View All Apps** for a PC that's asleep.
- **Back up settings** and **Restore settings**.
- **Reverse scrolling** and **Swap left and right mouse buttons**.

### Changed

- **App menu:** Launch in VR and Launch in Flat, in place of Launch Game.
- You can type with both hands, and held keys repeat.
- Double clicks are easier to land on a big screen.
- The room, the glow and the 3D use less of the headset when they have nothing to do.
- SBS and Top-bottom 3D stay on when the headset gets hot.

### Fixed

- Streams started in Flat ran at 90 instead of your refresh rate.
- Installing an update set the headset's refresh rate back to 90 Hz.
- Moonlight's window could stay invisible after a stream if you'd opened Steam's overlay in VR.
- Keys and mouse buttons could stay held on the PC after the headset came off.
- The sound didn't come back after the headset's sound service restarted.
- In the room grid, a long line could be drawn between two rooms.
- Force full range video lost the darkest and brightest shades.
- In Split screen, resizing a screen also resized the stats window.

### Known issues

- Full Keyboard doesn't open every time. The Moonlight XR keyboard opens instead.
- Media keys do nothing on Linux. In Windows, turn off Always Send Scancodes if they type a letter.
- Fast-moving edges can smear a little in 3D.

### Reporting a problem

In the headset, open the cog, then About, **Report a Problem**. In the flat window, use **Report a Problem** in Settings.
