# Moonlight XR Native - lane V test harness and ctest entries.
# Copyright (C) 2026 Moonlight XR Native contributors. GPLv3, see LICENSE.txt.
glsl_to_c(mlxr-decode-test DECODE_TEST_SPV nv12_to_rgba.comp p010_to_rgba.comp)
add_executable(mlxr-decode-test decode_test.c ${DECODE_TEST_SPV})
target_include_directories(mlxr-decode-test PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(mlxr-decode-test PRIVATE mlxr_video m)

# Test streams are generated (host ffmpeg, libx264/libx265) into the build
# tree by a fixture, never committed.
set(VSAMPLES ${CMAKE_CURRENT_BINARY_DIR}/samples)
add_test(NAME video_samples COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/gen_samples.sh ${VSAMPLES})
set_tests_properties(video_samples PROPERTIES FIXTURES_SETUP video_samples TIMEOUT 300)

# The decoder tests share one hardware decoder: run them one at a time.
function(video_test name)
  add_test(NAME ${name} COMMAND mlxr-decode-test ${ARGN})
  set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED video_samples RESOURCE_LOCK iris_decoder
    TIMEOUT 60 ENVIRONMENT "LD_LIBRARY_PATH=")
endfunction()

# 2 s 1080p60 clips: 120 frames, colour bars checked against a software decode.
video_test(video_decode_h264_1080 ${VSAMPLES}/t1080_h264.h264 --fps 120 --expect-frames 120
  --expect-source-changes 1 --check-ref ${VSAMPLES}/ref_t1080_h264_f30.ppm --check-frame 30)
video_test(video_decode_hevc_1080 ${VSAMPLES}/t1080_hevc.hevc --fps 120 --expect-frames 120
  --expect-source-changes 1 --check-ref ${VSAMPLES}/ref_t1080_hevc_f30.ppm --check-frame 30)
# One AU in must give one frame out without a second AU.
video_test(video_lockstep_hevc ${VSAMPLES}/t1080_hevc.hevc --fps 0 --expect-frames 120)
# 1080p -> 1440p -> 1080p, each segment starting with an IDR.
video_test(video_reschange_hevc ${VSAMPLES}/reschange_hevc.hevc --fps 120 --expect-frames 180)
# The colour check has teeth: against a hue-rotated reference it must fail.
video_test(video_colour_check_negative ${VSAMPLES}/t1080_hevc.hevc --fps 120
  --check-ref ${VSAMPLES}/ref_t1080_hevc_f30_hue.ppm --check-frame 30)
set_tests_properties(video_colour_check_negative PROPERTIES WILL_FAIL TRUE)
# IDR recovery: mlxr_vdec_reset() mid-stream, then the stream again from its IDR.
video_test(video_reset_hevc ${VSAMPLES}/t1080_hevc.hevc --fps 0 --reset-after 59 --expect-frames 120)
# Experimental Q08C (UBWC) CAPTURE imported with DRM_FORMAT_MOD_QCOM_COMPRESSED.
video_test(video_q08c_hevc_1080 ${VSAMPLES}/t1080_hevc.hevc --fps 120 --q08c --expect-frames 120
  --check-ref ${VSAMPLES}/ref_t1080_hevc_f30.ppm --check-frame 30)

# Native (lane hdr10): the Q10C layout, TP10 band descriptors and bands, no device
add_executable(test_ten_bit test_ten_bit.c)
target_link_libraries(test_ten_bit PRIVATE mlxr_video)
add_test(NAME video_ten_bit COMMAND test_ten_bit)

# Which codecs a stream offers: the probe's decision logic, no device or fixtures.
add_executable(test_codec_probe test_codec_probe.c)
target_link_libraries(test_codec_probe PRIVATE mlxr_video)
add_test(NAME video_codec_probe COMMAND test_codec_probe)

# The kernel refusing an ioctl while CAPTURE is set up ends in E_FATAL, so the session reconnects: a stand in device
add_executable(test_vdec_fail test_vdec_fail.c ${PROJECT_SOURCE_DIR}/video/v4l2_decoder.c)
target_include_directories(test_vdec_fail PRIVATE ${PROJECT_SOURCE_DIR}/video)
target_link_libraries(test_vdec_fail PRIVATE pthread)
target_link_options(test_vdec_fail PRIVATE -Wl,--wrap=ioctl,--wrap=open)
add_test(NAME video_vdec_fail COMMAND test_vdec_fail)

# AV1: the OBU splitter finds one access unit (temporal unit) per frame of a 10 frame 64x64 clip (no decoder needed).
add_test(NAME video_av1_split COMMAND mlxr-decode-test ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/av1_64x64_10f.obu --split-only)
set_tests_properties(video_av1_split PROPERTIES PASS_REGULAR_EXPRESSION "AV1, 10 access units")
