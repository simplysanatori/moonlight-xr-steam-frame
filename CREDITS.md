# Credits and licences

Moonlight XR for Frame is licensed under the GNU General Public License v3 (`LICENSE.txt`).

Built by [simplysanatori](https://github.com/simplysanatori), who also made the Steam Frame fork of Moonlight XR that this client follows.

It is based on [Moonlight XR](https://github.com/Gilleece/moonlight-android-xr) by Sean Gilleece (GPLv3). The layout, comfort, depth, audio and interface modules come from there; this project ports them from Java/GLES to C/Vulkan and replaces the Android parts (decoder, input, windowing). The viewing rooms are his too (Copyright (c) 2026 Sean Gilleece / Woodford XR, CC BY 4.0), and so is the logo the app's icon and Steam art are made from.

Moonlight XR is itself a fork of [Moonlight for Android](https://github.com/moonlight-stream/moonlight-android), and Moonlight is the work of the Moonlight Game Streaming Project ([moonlight-stream](https://github.com/moonlight-stream)): Cameron Gutman, Diego Waxemberg, Aaron Neyer, Andrew Hennessy and the other contributors. The streaming protocol is [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c), and the way the client talks to Sunshine and Apollo follows [moonlight-qt](https://github.com/moonlight-stream/moonlight-qt) by Cameron Gutman and contributors. The flat launcher is moonlight-qt 6.1.0 with a few patches.

The headset's menus are translated with Moonlight XR's translations (`ui/ui_strings_i18n.inc`, made from its `strings.xml` files by `tools/ui/gen_strings.py`). In Moonlight XR's words, its French and Chinese were started by [moi952](https://github.com/moi952) and [TianQuanDiWen](https://github.com/TianQuanDiWen) and the rest of the VR side was translated in house; the strings it shares with Moonlight for Android (the PC and app lists) are the Moonlight translators' work on [Weblate](https://hosted.weblate.org/projects/moonlight/moonlight-android/).

Thanks as well to the Sunshine and Apollo projects, ClassicOldSong for Artemis, whose way of using Apollo this client follows, Khronos, the LiteRT/TensorFlow Lite team, Fabio Tosi (ZipDepth), Intel ISL (MiDaS), and Bill Gardner and Keith Martin of the MIT Media Lab (KEMAR).

Every third-party component and asset is listed below. The same table is in `assets/licenses/README.md`; the licence texts it names are in the repository and in the installed `assets/` directory.

The gun model: This work is based on "G17 Gen 5 Handgun + Olight - NSW Police Force" (https://sketchfab.com/3d-models/g17-gen-5-handgun-olight-nsw-police-force-0200c248eba14385ad2bee8d4dc4e586) by 8sianDude (https://sketchfab.com/haoliu95) licensed under CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/). Changed by this project (`tools/xr/make_gun.py`): the two spare magazines and the cartridges inside the inserted one left out; turned, scaled to a real G17's size and placed at the controller's aim pose; the textures baked into 16 flat colours (the light's lens made pale); the trigger made a separate moving part; converted to the MXFM model format; mirrored for the left hand. Its triangles are otherwise as made (29,150 of 73,200 kept, none simplified).

| Component | Used for | Licence | Source | Licence text |
| --- | --- | --- | --- | --- |
| **Code that was ported or followed** | | | | |
| Moonlight XR, Sean Gilleece | Origin of every module under `xr/`, `ui/`, `shaders/`, `audio/` and `depth/`: the layout, gate, glow, grade, pinch, head-aim, gamepad and key logic, the panels, the depth pipeline, virtual surround | GPLv3 | https://github.com/Gilleece/moonlight-android-xr | `LICENSE.txt` |
| Moonlight XR for the Steam Frame (simplysanatori) | Patched Android build of Moonlight XR that ran on the Frame through Lepton; the reference for how it behaves there | GPLv3 | https://github.com/simplysanatori/moonlight-xr-lepton | `LICENSE.txt` |
| moonlight-qt (Cameron Gutman and contributors) | The flat launcher is moonlight-qt 6.1.0 with patches (`launcher/patches/`); `backend/` follows its HTTP, pairing and launch behaviour line by line; `seed-from-moonlight-qt.sh` reads its settings file | GPLv3 | https://github.com/moonlight-stream/moonlight-qt | `LICENSE.txt` |
| Artemis (ClassicOldSong) | Followed, not built in: the flat Settings page's categories, row names and descriptions; Quick resume, gamepad as mouse and stream settings profiles; and the client side of Apollo's features (virtual display, scale factor, custom refresh rate, clipboard sync, server commands, launch by app UUID, per-client permissions), written after Artemis's requests to Apollo | GPLv3 | https://github.com/ClassicOldSong/moonlight-android | `LICENSE.txt` |
| moonlight-android (Cameron Gutman, Diego Waxemberg, Aaron Neyer, Andrew Hennessy and contributors) | The Moonlight base that Moonlight XR is built on | GPLv3 | https://github.com/moonlight-stream/moonlight-android | `LICENSE.txt` |
| Moonlight XR's translations (moi952, TianQuanDiWen, Moonlight XR, and Moonlight for Android's Weblate translators) | The headset UI in 19 languages (`ui/ui_strings_i18n.inc`, generated by `tools/ui/gen_strings.py` from `app/src/main/res/values-*/strings.xml`) | GPLv3 | https://github.com/Gilleece/moonlight-android-xr | `LICENSE.txt` |
| FramePlayerX (remotesojourner), a modified version of FramePlayer (yellkell) | Backlight glow (`shaders/glow_zones.frag`, `shaders/glow_spread.frag`, `shaders/backlight.frag`, constants in `xr/core/xr_glow.h`), changed. 10-bit video: the Q10C pictures read through TP10 descriptors (`video/q10c.c`, `video/q10c.h`, `video/q10c.comp`, the Q10C layout in `video/v4l2_decoder.c`) and HDR on the SDR screen (`shaders/hdr.glsl`: PQ, HLG, BT.2390 tone mapping, gamut compression), ported, changed | Apache-2.0 | https://github.com/remotesojourner/frameplayerx | `assets/licenses/openxr-sdk_LICENSE.txt` (the Apache-2.0 text), `assets/licenses/frameplayerx_NOTICE.txt` |
| Frametop (DeeJanuz), by way of Azahar for Frame (simplysanatori) | The free mouse pointer's cursor model (`input/mouse_pointer.h`, `input/mouse_pointer.cpp`), changed | MIT | https://github.com/Frametop/frametop | top of `input/mouse_pointer.h` and `input/mouse_pointer.cpp` |
| Frametop (DeeJanuz) | Followed, not copied: Flat's laser in the window (`xr/flat_laser_vr.cpp`): SteamVR's laser starts at the controller render model's "tip" component (read with GetComponentState), and ComputeOverlayIntersection's UVs count from the bottom left | MIT (no code taken) | https://github.com/Frametop/frametop | |
| Nightfall (tB0nE) | Two ideas only (a learned upsampling head for the depth model, smoothing depth over real time), implemented independently | GPLv3 (no code taken) | https://github.com/tB0nE/nightfall | |
| **Libraries built into the binaries** | | | | |
| moonlight-common-c | The streaming protocol (RTSP, RTP, input, control, FEC) | GPLv3 | https://github.com/moonlight-stream/moonlight-common-c | `assets/licenses/moonlight-common-c_LICENSE.txt` |
| enet (Lee Salzman), inside moonlight-common-c | Reliable UDP | MIT | https://github.com/lsalzman/enet | `assets/licenses/enet_LICENSE.txt` |
| nanors (Joseph Calderon), inside moonlight-common-c | Reed-Solomon forward error correction | MIT | https://github.com/sleepybishop/nanors | `assets/licenses/nanors_LICENSE.txt` |
| OpenVR SDK 2.15.6 (Valve), `third_party/openvr/openvr.h` | The OpenVR interfaces for Flat's laser in the window (where a controller's ray meets gamescope's panel); SteamVR's libopenvr_api.so is loaded at run time, not shipped | BSD-3-Clause | https://github.com/ValveSoftware/openvr (commit 0924064316de3effbcd1acf1e309182a2deb1c05) | `assets/licenses/openvr_LICENSE.txt` |
| Khronos OpenXR-SDK (release-1.1.63) | OpenXR loader (static) and headers | Apache-2.0 (headers also MIT) | https://github.com/KhronosGroup/OpenXR-SDK | `assets/licenses/openxr-sdk_LICENSE.txt` |
| JsonCpp, inside the OpenXR loader | Reads the OpenXR runtime manifest | MIT or public domain | https://github.com/open-source-parsers/jsoncpp | `assets/licenses/jsoncpp_LICENSE.txt` |
| stb_truetype, stb_image, stb_image_write (Sean Barrett) | Text rasterising, PNG/JPEG decoding, test PNG output; vendored in `ui/third_party/` | MIT or public domain | https://github.com/nothings/stb | end of each header |
| LiteRT / TensorFlow Lite 2.21.0 | Depth model runtime (static, built by `depth/tools/build-litert.sh`) | Apache-2.0 | https://github.com/tensorflow/tensorflow (tag v2.21.0) | `assets/depth/litert_LICENSE.txt` |
| XNNPACK, in LiteRT | CPU kernels | BSD-3-Clause | https://github.com/google/XNNPACK | `assets/depth/third_party_LICENSES.txt` |
| pthreadpool, in LiteRT | Thread pool | BSD-2-Clause | https://github.com/google/pthreadpool | `assets/depth/third_party_LICENSES.txt` |
| cpuinfo, in LiteRT | CPU feature detection | BSD-2-Clause | https://github.com/pytorch/cpuinfo | `assets/depth/third_party_LICENSES.txt` |
| FXdiv, in LiteRT | Integer division | MIT | https://github.com/Maratyszcza/FXdiv | `assets/depth/third_party_LICENSES.txt` |
| FP16, in LiteRT | Half-float conversion | MIT | https://github.com/Maratyszcza/FP16 | `assets/depth/third_party_LICENSES.txt` |
| KleidiAI, in LiteRT | Arm matrix kernels | Apache-2.0 | https://gitlab.arm.com/kleidi/kleidiai | `assets/depth/third_party_LICENSES.txt` |
| Abseil, in LiteRT | C++ utilities | Apache-2.0 | https://github.com/abseil/abseil-cpp | `assets/depth/third_party_LICENSES.txt` |
| ruy, in LiteRT | Matrix multiplication | Apache-2.0 | https://github.com/google/ruy | `assets/depth/third_party_LICENSES.txt` |
| gemmlowp, in LiteRT | Low-precision matrix multiplication | Apache-2.0 | https://github.com/google/gemmlowp | `assets/depth/third_party_LICENSES.txt` |
| FlatBuffers, in LiteRT | Model file format | Apache-2.0 | https://github.com/google/flatbuffers | `assets/depth/third_party_LICENSES.txt` |
| farmhash, in LiteRT | Hashing | MIT | https://github.com/google/farmhash | `assets/depth/third_party_LICENSES.txt` |
| fft2d (Takuya Ooura), in LiteRT | FFT | Permissive, own terms | http://www.kurims.kyoto-u.ac.jp/~ooura/fft.html | `assets/depth/third_party_LICENSES.txt` |
| Eigen, in LiteRT (MPL2-only build) | Linear algebra | MPL-2.0 | https://eigen.tuxfamily.org | `assets/depth/third_party_LICENSES.txt` |
| **Libraries shipped as shared libraries in `app/lib`** | | | | |
| FFmpeg 7.0.2 (libavcodec, libavformat, libavutil, libswscale) | Software decode fallback and test-file reading | LGPL-2.1+ (LGPL-only build, unmodified source) | https://ffmpeg.org | `assets/licenses/ffmpeg_COPYING.LGPLv2.1.txt`, `assets/licenses/ffmpeg_LICENSE.md` |
| libxml2 2.13.9 | Host answers | MIT | https://gitlab.gnome.org/GNOME/libxml2 | `assets/licenses/libxml2_Copyright.txt` |
| Qt 6.8.3 (Core, Gui, Network, DBus, OpenGL, Qml, Quick, Quick Controls, Svg, Wayland client, xcb), with its plugins in `app/plugins` and QML modules in `app/qml` | The flat launcher's window and pages | LGPL-3.0 (the Qt Company's open-source binaries, unmodified, from download.qt.io) | https://www.qt.io; source: https://download.qt.io/official_releases/qt/6.8/6.8.3/ | `assets/licenses/qt_LGPLv3.txt` and `LICENSE.txt` (the GPLv3 it builds on) |
| Third-party code inside Qt (HarfBuzz, PCRE2, libpng, libjpeg, double-conversion, md4c and others) | Text shaping, regular expressions, images | Permissive licences, listed in Qt's "Licenses Used in Qt" | https://doc.qt.io/qt-6.8/licenses-used-in-qt.html | `assets/licenses/harfbuzz_COPYING.txt`; the others in Qt's documentation |
| ICU 73 (libicuuc, libicui18n, libicudata), as Qt ships it | Unicode text handling for Qt | Unicode License v3 | https://icu.unicode.org | `assets/licenses/icu_LICENSE.txt` |
| SDL2_ttf 2.24.0 | Text in moonlight-qt's stream overlay (the launcher links it) | zlib | https://github.com/libsdl-org/SDL_ttf | `assets/licenses/sdl2_ttf_LICENSE.txt` |
| FreeType 2.13.2, inside SDL2_ttf (static, as SDL2_ttf vendors it) | Font rendering for SDL2_ttf | FreeType License (FTL) | https://freetype.org | `assets/licenses/freetype_FTL.txt` |
| **Libraries linked dynamically from SteamOS (not shipped)** | | | | |
| OpenSSL 3.2 | Pairing, TLS, stream encryption | Apache-2.0 | https://www.openssl.org | |
| libcurl | HTTP and HTTPS to the host | curl licence (MIT style) | https://curl.se | |
| Opus | Audio decode | BSD-3-Clause | https://opus-codec.org | |
| PulseAudio client library (served by PipeWire on SteamOS) | Audio output | LGPL-2.1+ | https://www.freedesktop.org/wiki/Software/PulseAudio/ | |
| Vulkan loader | Rendering | Apache-2.0 | https://github.com/KhronosGroup/Vulkan-Loader | |
| **Models and data** | | | | |
| ZipDepth (Fabio Tosi), converted to TensorFlow Lite by Moonlight XR | Default depth model (`zipdepth_512x288_fp16.tflite`, `zipdepth_256_int8dr.tflite`) | MIT | https://github.com/fabiotosi92/ZipDepth | `assets/depth/zipdepth_LICENSE.txt` |
| MiDaS v2.1 small (Intel ISL), converted to TensorFlow Lite by Moonlight XR | Alternative depth model (`midas_v21_small_256_fp16.tflite`) | MIT | https://github.com/isl-org/MiDaS | `assets/depth/midas_LICENSE.txt` |
| KEMAR HRTF measurements, Bill Gardner and Keith Martin, MIT Media Lab, 1994 | Virtual surround (37 elevation-0 files, unchanged) | Free to use, authors must be cited | https://sound.media.mit.edu/resources/KEMAR.html | `assets/hrtf/kemar/LICENSE.txt` |
| **Art and fonts** | | | | |
| Home Theater, Grand Cinema and Synthwave environments (`.room`, `.atlas`, `thumbs/`), Sean Gilleece / Woodford XR | Viewing rooms | CC BY 4.0 | https://github.com/Gilleece/moonlight-android-xr | `assets/licenses/CC-BY-4.0.txt` |
| Gun model (`assets/models/gun_right.model`, `gun_left.model`): "G17 Gen 5 Handgun + Olight - NSW Police Force" by 8sianDude (Sketchfab: haoliu95), changed (see above) | The Gun kind of Show controllers | CC BY 4.0 | https://sketchfab.com/3d-models/g17-gen-5-handgun-olight-nsw-police-force-0200c248eba14385ad2bee8d4dc4e586 | `assets/licenses/CC-BY-4.0.txt` |
| `assets/branding/`: Moonlight XR logo (`moonlight-xr-logo-transparent.png`), Sean Gilleece; the icon and the Steam images are made from it by `tools/branding/make-art.py` | App and window icon, Steam shortcut icon and library images | GPLv3 | https://github.com/Gilleece/moonlight-android-xr | `LICENSE.txt` |
| Noto Sans 2.013 (Regular, Medium), The Noto Project Authors | All interface text | SIL OFL 1.1 | https://github.com/notofonts/latin-greek-cyrillic | `assets/fonts/OFL.txt` |
| Noto Sans CJK, Adobe and Google (not shipped: read from the system's `/usr/share/fonts` when there) | Chinese, Japanese and Korean interface text | SIL OFL 1.1 | https://github.com/notofonts/noto-cjk | the system's copy |
| `settings_icon.png` | Settings button | Upstream states no separate licence; shipped under GPLv3 | https://github.com/Gilleece/moonlight-android-xr | |
| **Build-time tools (nothing from them ships)** | | | | |
| astc-encoder (Arm) | Compresses the room textures | Apache-2.0 | https://github.com/ARM-software/astc-encoder | |
| **Programs this one talks to (not shipped)** | | | | |
| Sunshine, Apollo | The streaming host | GPLv3 | https://github.com/LizardByte/Sunshine, https://github.com/ClassicOldSong/Apollo | |
| SteamVR (OpenXR runtime on the Frame) | Compositor and tracking | Valve, proprietary | | |

## How this was made

I had been using Moonlight to stream my PC to the Frame and wanted something like Virtual Desktop's VR environment for it, so I built a native version of Moonlight XR for the Frame. It started as a personal project for my own headset. It ended up good enough to share.

I started this project and used AI (Claude: Claude Code with the Fable 5.1 and Opus 5.5 models) to speed up development. I write, review and fix code by hand all the way through, keep the AI's work checked and reined in, and aim to keep the port as lightweight as possible. It is more than functional, and it is a starting point for anyone who wants Moonlight in a VR environment on the Frame.

It is heavily based on Moonlight XR by Gilleece. The rooms, the 2D to 3D depth mode, the menus and the virtual surround are ports of that work. The difference is that it runs natively on SteamOS instead of through Lepton. It is GPL, so take pieces for Moonlight XR or anything else.

Next steps are manual optimisation and possibly hand tracking, depending on how far the community efforts get. Developer notes are in docs/dev.
