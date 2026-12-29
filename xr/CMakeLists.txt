# Moonlight XR Native: XR side. core/ = pure modules ported from Moonlight XR
# (lane X); the rest is the renderer core ported from upstream's xr-renderer
# (xr_ui, xr_input, xr_layers, xr_display, xr_log, parts of xr_assets) around a
# native Vulkan session host (xr_session). GPLv3.
add_subdirectory(core)

# The renderer core without the session: everything the tests and the
# snapshot tool reach without a headset
add_library(mlxr_xrui STATIC
  xr_log.c xr_result.c xr_ui.c xr_input.c xr_layers.c xr_display.c
  xr_room.c xr_model.c xr_ambilight.c xr_world.c
  xr_assets.c xr_panels.c xr_prefs.c xr_vk.c xr_pad_bridge.c xr_bugzip.c xr_metrics.c xr_place.c
  xr_splash.c xr_assist.c xr_auxbutton.c)
target_sources(mlxr_xrui PRIVATE xr_keyboard.c xr_depth.c xr_host.c xr_padcard.c xr_kofi.c)
target_sources(mlxr_xrui PRIVATE xr_zoom.c)
target_sources(mlxr_xrui PRIVATE xr_split.c)   # native (lane screens-160)
target_sources(mlxr_xrui PRIVATE xr_passwin.c)   # native (lane pass-160)
target_sources(mlxr_xrui PRIVATE xr_fit.c)   # native (lane detect-160)
target_sources(mlxr_xrui PRIVATE xr_wristglance.c)   # native (lane wristglance-160)
target_sources(mlxr_xrui PRIVATE xr_dwellmenu.c)   # native (lane radial-dwell)
# Native (lane sentry-reports): the report sheet's Crash, Report a Problem and Suggest a Feature (report/)
target_sources(mlxr_xrui PRIVATE xr_report.c)
target_link_libraries(mlxr_xrui PUBLIC mlxr_report)
target_sources(mlxr_xrui PRIVATE xr_mouse.c)   # native (lane laser-mouse)
target_link_libraries(mlxr_xrui PUBLIC mlxr_mouse_ray)
target_sources(mlxr_xrui PRIVATE xr_steam.c xr_steamtrack.c)   # native (lane steam-controller)
target_sources(mlxr_xrui PRIVATE xr_steamkb.c)   # native (lane steamkb-160)
# M6: xr_depth.c reads depth/depth_engine.h's types only; the engine itself
# comes in through mlxr_xrdepth below
target_include_directories(mlxr_xrui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/depth)
target_link_libraries(mlxr_xrui PUBLIC openxr_loader OpenXR::headers Vulkan::Vulkan mlxr_xrcore mlxr_ui mlxr_input mlxr_input_core
  mlxr_rooms mlxr_passes pthread m)
# Native (lane wave4-headinput, PLAN 4.5): the head pose sender to opentrack (backend/opentrack.c)
target_link_libraries(mlxr_xrui PUBLIC mlxr_backend)
# Native (lane hdr10): xr_vk.c asks video/q10c.c and vk_import.c whether the device can show 10-bit video
target_link_libraries(mlxr_xrui PUBLIC mlxr_video)
target_compile_definitions(mlxr_xrui PRIVATE MLXR_ASSETS_DIR="${MLXR_ASSETS_DIR}")

add_library(mlxr_xr STATIC xr_session.c flat_window.c flat_mode.c)
target_include_directories(mlxr_xr PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mlxr_xr PUBLIC mlxr_xrui PkgConfig::AV mlxr_video mlxr_passes mlxr_audio mlxr_input_sdl)
# flat_mode.c loads libX11 at run time (gamescope's mode for the flat window)
target_link_libraries(mlxr_xr PUBLIC ${CMAKE_DL_LIBS})

# M6: the depth model behind the 3D, when lane D's ncnn build is there
# (depth/CMakeLists.txt skips mlxr_depth otherwise and the 3D stays off)
if(TARGET mlxr_depth)
  add_library(mlxr_xrdepth STATIC xr_depth_engine.c)
  target_link_libraries(mlxr_xrdepth PUBLIC mlxr_xrui mlxr_depth)
  target_link_libraries(mlxr_xr PUBLIC mlxr_xrdepth)
  target_compile_definitions(mlxr_xr PRIVATE MLXR_HAVE_DEPTH=1)
endif()

# M6: the 3D pipeline, headless (tests/m6)
if(EXISTS ${PROJECT_SOURCE_DIR}/tests/m6/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/m6 ${CMAKE_CURRENT_BINARY_DIR}/tests_m6)
endif()

if(EXISTS ${PROJECT_SOURCE_DIR}/tests/keyboard/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/keyboard ${CMAKE_CURRENT_BINARY_DIR}/tests_keyboard)
endif()

# M5: the room, the glow, the models and the click, headless (tests/m5)
if(EXISTS ${PROJECT_SOURCE_DIR}/tests/m5/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/m5 ${CMAKE_CURRENT_BINARY_DIR}/tests_m5)
endif()

# the About tab shows the release version (top-level VERSION)
set_property(SOURCE xr_panels.c APPEND PROPERTY COMPILE_DEFINITIONS MLXR_VERSION="${MLXR_VERSION}")

# Native (1.4.0, lane flat-laser): the window's laser worked out by the client. flat_laser.c: the rules (no OpenVR,
# no SDL); flat_laser_vr.cpp: SteamVR's libopenvr_api loaded at run time; flat_laser_run.c: the two for flat_window.c
add_library(mlxr_flatlaser STATIC flat_laser.c flat_click.c flat_padkb.c)
target_include_directories(mlxr_flatlaser PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mlxr_flatlaser PUBLIC m)
add_library(mlxr_flatlaser_vr STATIC flat_laser_vr.cpp)
target_include_directories(mlxr_flatlaser_vr PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${PROJECT_SOURCE_DIR}/third_party/openvr)
target_link_libraries(mlxr_flatlaser_vr PUBLIC ${CMAKE_DL_LIBS})
set_target_properties(mlxr_flatlaser_vr PROPERTIES CXX_STANDARD 17 POSITION_INDEPENDENT_CODE ON)
target_sources(mlxr_xr PRIVATE flat_laser_run.c)
target_link_libraries(mlxr_xr PUBLIC mlxr_flatlaser mlxr_flatlaser_vr)
if(EXISTS ${PROJECT_SOURCE_DIR}/tests/flatlaser/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/flatlaser ${CMAKE_CURRENT_BINARY_DIR}/tests_flatlaser)
endif()
