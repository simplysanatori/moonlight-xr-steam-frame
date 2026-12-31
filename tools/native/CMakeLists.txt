# Moonlight XR for Frame: the native helpers (tools/native). GPLv3.
#
# mlxr-frame-tools replaces the Python helpers older releases shipped (steam_cef.py, dock_icon.py,
# seed_moonlight_qt.py, vrtiming.py, frame-controller-models.py): Steam shortcut and art through
# Steam's CEF debugging port, the SteamVR dock icon, the Moonlight Qt import, the SteamVR frame timing
# log and the Steam Frame controller models. Plain C++17 on libc and libdl (stb_image, vendored in
# ui/third_party, decodes the textures); no Qt, no Python.
#
# It builds as part of the top-level project and by itself on any host (the unit tests run there):
#   cmake -S tools/native -B /tmp/mlxr-native && cmake --build /tmp/mlxr-native && ctest --test-dir /tmp/mlxr-native
cmake_minimum_required(VERSION 3.16)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(MlxrNativeTools CXX)
  enable_testing()
  set(MLXR_NATIVE_TOOLS_STANDALONE ON)
  if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
  endif()
endif()

set(PROJECT_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
# the converter's maths must round as Python's did: no fused multiply-add
add_library(mlxr_native_tools STATIC json.cpp util.cpp cef.cpp dockicon.cpp seedqt.cpp vrtiming.cpp framemodels.cpp screen.cpp steamctl.cpp steamkb.cpp kbbutton.cpp)
target_compile_features(mlxr_native_tools PUBLIC cxx_std_17)
target_compile_options(mlxr_native_tools PRIVATE -Wall -Wextra -Wno-unused-parameter -ffp-contract=off)
target_link_libraries(mlxr_native_tools PUBLIC ${CMAKE_DL_LIBS})
target_include_directories(mlxr_native_tools PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# steam-controller: Valve's openvr.h, and the samples it sends as the client reads them
target_include_directories(mlxr_native_tools PRIVATE ${PROJECT_ROOT}/third_party/openvr ${PROJECT_ROOT}/xr/core)

add_executable(mlxr-frame-tools main.cpp)
target_link_libraries(mlxr-frame-tools PRIVATE mlxr_native_tools)
if(COMMAND mlxr_shipped_binary)
  mlxr_shipped_binary(mlxr-frame-tools)
endif()

# Unit tests (parsers, appid and JSON building, websocket framing, a fake Steam CEF endpoint, a fake
# libopenvr_api for vrtiming) and the command line tests
add_executable(test_native_tools tests/test_native_tools.cpp)
target_link_libraries(test_native_tools PRIVATE mlxr_native_tools)
add_library(fake_openvr SHARED tests/fake_openvr.cpp)
set_target_properties(fake_openvr PROPERTIES OUTPUT_NAME fake_openvr PREFIX "lib")
add_library(fake_openvr_input SHARED tests/fake_openvr_input.cpp)
target_include_directories(fake_openvr_input PRIVATE ${PROJECT_ROOT}/third_party/openvr)
target_include_directories(test_native_tools PRIVATE ${PROJECT_ROOT}/xr/core)
add_library(fake_openvr_kb SHARED tests/fake_openvr_kb.cpp)
target_include_directories(fake_openvr_kb PRIVATE ${PROJECT_ROOT}/third_party/openvr)
add_test(NAME native_tools_unit
  COMMAND test_native_tools $<TARGET_FILE:mlxr-frame-tools> $<TARGET_FILE:fake_openvr> ${PROJECT_ROOT}/assets/branding
    $<TARGET_FILE:fake_openvr_input> $<TARGET_FILE:fake_openvr_kb>)
set_tests_properties(native_tools_unit PROPERTIES TIMEOUT 300)
