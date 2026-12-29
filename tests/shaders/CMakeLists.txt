# Headless Vulkan tests for mlxr_passes (no OpenXR). Each ctest entry runs
# one group of checks and fails on any miss; PPMs land in the build tree.
add_executable(mlxr-shader-test test_shaders.c vkh.c text_scene.c)
target_link_libraries(mlxr-shader-test PRIVATE mlxr_passes mlxr_xrcore mlxr_ui Vulkan::Vulkan m)   # mlxr_ui: lane hdr10, settings.h's HDR helpers
target_compile_options(mlxr-shader-test PRIVATE -Werror)
# The text clarity group's desktop: Noto Sans through stb_truetype (the UI's copy)
target_include_directories(mlxr-shader-test PRIVATE ${PROJECT_SOURCE_DIR}/ui/third_party)
target_compile_definitions(mlxr-shader-test PRIVATE
  MLXR_TEXT_FONT="${PROJECT_SOURCE_DIR}/assets/fonts/NotoSans-Regular.ttf")
set_source_files_properties(text_scene.c PROPERTIES COMPILE_OPTIONS "-w")
set(MLXR_SHADER_TEST_OUT ${CMAKE_CURRENT_BINARY_DIR}/out)
file(MAKE_DIRECTORY ${MLXR_SHADER_TEST_OUT})
foreach(t device grade nv12 nv12_range p010 sdr_white srgb warp_identity warp_step warp_fur warp_sbs warp_zoom sharpen upsample offset offset_balance downscale ambi
          backlight room room_dim model supersample panel text edge_fade corners)
  add_test(NAME shaders_${t} COMMAND mlxr-shader-test ${t} ${MLXR_SHADER_TEST_OUT})
  set_tests_properties(shaders_${t} PROPERTIES SKIP_RETURN_CODE 77)   # 77: no Vulkan driver or device
endforeach()

# Native (lane hdr10): a 10-bit clip (made by gen_clips10.sh with the host's FFmpeg) through the 10-bit video kind,
# against FFmpeg's own conversion (SDR) or the CPU maths (PQ, HLG)
add_executable(mlxr-clip10-test clip10_test.c vkh.c)
target_link_libraries(mlxr-clip10-test PRIVATE mlxr_passes PkgConfig::AV Vulkan::Vulkan m)
set(MLXR_CLIPS10 ${CMAKE_CURRENT_BINARY_DIR}/clips10)
add_test(NAME shaders_clips10 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/gen_clips10.sh ${MLXR_CLIPS10})
set_tests_properties(shaders_clips10 PROPERTIES FIXTURES_SETUP clips10 TIMEOUT 300 SKIP_RETURN_CODE 77)
foreach(c sdr709_hevc sdr2020_hevc pq_hevc hlg_hevc sdr709_av1)
  add_test(NAME shaders_clip10_${c} COMMAND mlxr-clip10-test ${MLXR_CLIPS10}/${c}.mkv 12 ${MLXR_SHADER_TEST_OUT})
  set_tests_properties(shaders_clip10_${c} PROPERTIES FIXTURES_REQUIRED clips10 SKIP_RETURN_CODE 77)
endforeach()
