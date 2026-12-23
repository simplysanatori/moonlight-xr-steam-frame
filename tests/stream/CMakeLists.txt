add_executable(test_evkbd test_evkbd.c)
target_link_libraries(test_evkbd PRIVATE mlxr_stream mlxr_xr)
add_test(NAME stream_evkbd COMMAND test_evkbd)
# Lane av-latency: video frame pacing policy
add_executable(test_pacer test_pacer.c)
target_link_libraries(test_pacer PRIVATE mlxr_stream)
add_test(NAME stream_pacer COMMAND test_pacer)
# Lane perf: the RFI watchdog
add_executable(test_rfi_watch test_rfi_watch.c)
target_link_libraries(test_rfi_watch PRIVATE mlxr_stream)
add_test(NAME stream_rfi_watch COMMAND test_rfi_watch)
# Lane perf: the host frame cadence
add_executable(test_cadence test_cadence.c)
target_link_libraries(test_cadence PRIVATE mlxr_stream)
add_test(NAME stream_cadence COMMAND test_cadence)
# Lane au-scatter: every entry of a decode unit to the hardware decoder
add_executable(test_au_gather test_au_gather.c)
target_link_libraries(test_au_gather PRIVATE mlxr_stream)
add_test(NAME stream_au_gather COMMAND test_au_gather)
# Lane wave0-commonc: the common-c log lines session.c and rfi_watch.c parse still exist
add_executable(test_commonc_log test_commonc_log.c)
target_compile_definitions(test_commonc_log PRIVATE
  COMMONC_SRC_DIR="${PROJECT_SOURCE_DIR}/third_party/moonlight-common-c/src")
add_test(NAME stream_commonc_log COMMAND test_commonc_log)
# Lane wave3-session: auto-reconnect policy and its retry loop, driven by a fake session
add_executable(test_reconnect test_reconnect.c)
target_link_libraries(test_reconnect PRIVATE mlxr_stream)
add_test(NAME stream_reconnect COMMAND test_reconnect)
# Lane deploy-res-fix: the rate limit on common-c's "Unrecoverable frame" log lines
add_executable(test_log_throttle test_log_throttle.c)
target_link_libraries(test_log_throttle PRIVATE mlxr_stream)
add_test(NAME stream_log_throttle COMMAND test_log_throttle)
# Lane wave4-apollo: the text a clipboard is typed through, and Apollo's server command packet
add_executable(test_vrkb_text test_vrkb_text.c)
target_link_libraries(test_vrkb_text PRIVATE mlxr_stream)
add_test(NAME stream_vrkb_text COMMAND test_vrkb_text)
# Lane hosttext-160: accented letters and symbols as keys, through a real XKB keymap where libxkbcommon is
add_executable(test_vrkb_compose test_vrkb_compose.c)
target_link_libraries(test_vrkb_compose PRIVATE mlxr_stream mlxr_xrcore m)
find_package(PkgConfig QUIET)
pkg_check_modules(TEST_XKB QUIET IMPORTED_TARGET xkbcommon)
if(TEST_XKB_FOUND)
  target_link_libraries(test_vrkb_compose PRIVATE PkgConfig::TEST_XKB)
  target_compile_definitions(test_vrkb_compose PRIVATE MLXR_TEST_XKB=1)
endif()
add_test(NAME stream_vrkb_compose COMMAND test_vrkb_compose)
add_executable(test_servercmd test_servercmd.c)
# stream_exec_server_cmd lives in session.c, which logs through xr/xr_log.c and starts the pad bridge
# (xr/xr_pad_bridge.c): link mlxr_xr as test_evkbd does
target_link_libraries(test_servercmd PRIVATE mlxr_stream mlxr_xr)
target_compile_definitions(test_servercmd PRIVATE
  SERVERCMD_INC="${PROJECT_SOURCE_DIR}/stream/commonc_servercmd.inc")
add_test(NAME stream_servercmd COMMAND test_servercmd)
# Artemis/Apollo microphone passthrough packet framing & AES-128-CBC encryption
add_executable(test_mic_stream test_mic_stream.c)
target_link_libraries(test_mic_stream PRIVATE mlxr_stream OpenSSL::Crypto)
target_include_directories(test_mic_stream PRIVATE ${CMAKE_SOURCE_DIR}/stream)
add_test(NAME stream_mic_stream COMMAND test_mic_stream)
# The mic part of the patched RTSP handshake (stream/CMakeLists.txt) against a fake host on 127.0.0.1,
# and the mic send path: needs common-c's internal headers, as common-c itself is built
add_executable(test_mic_rtsp test_mic_rtsp.c)
target_link_libraries(test_mic_rtsp PRIVATE mlxr_stream OpenSSL::Crypto pthread)
target_include_directories(test_mic_rtsp PRIVATE ${PROJECT_SOURCE_DIR}/third_party/moonlight-common-c/enet/include)
target_compile_definitions(test_mic_rtsp PRIVATE HAS_SOCKLEN_T)
add_test(NAME stream_mic_rtsp COMMAND test_mic_rtsp)
set_tests_properties(stream_mic_rtsp PROPERTIES TIMEOUT 120)
# Lane wave1-failover: the failover loop against a fake session
add_executable(test_failover test_failover.c)
target_link_libraries(test_failover PRIVATE mlxr_stream)
add_test(NAME stream_failover COMMAND test_failover)
# 1.3.4: hosts that end the app when their last client leaves: what a resume found, the failover's hold, the file
add_executable(test_host_app test_host_app.c)
target_link_libraries(test_host_app PRIVATE mlxr_stream)
add_test(NAME stream_host_app COMMAND test_host_app)
# Lane av1: the formats a stream offers (the whole codec x flag x decoder matrix) and the decoder a format opens
add_executable(test_av1_offer test_av1_offer.c)
target_link_libraries(test_av1_offer PRIVATE mlxr_stream mlxr_xr)
target_include_directories(test_av1_offer PRIVATE ${CMAKE_SOURCE_DIR}/stream)
add_test(NAME stream_av1_offer COMMAND test_av1_offer)
# Native (lane hdr10): when 10-bit is asked for and the formats it adds
add_executable(test_ten_bit_offer test_ten_bit_offer.c)
target_link_libraries(test_ten_bit_offer PRIVATE mlxr_stream mlxr_xr)
target_include_directories(test_ten_bit_offer PRIVATE ${CMAKE_SOURCE_DIR}/stream)
add_test(NAME stream_ten_bit_offer COMMAND test_ten_bit_offer)
# Lane av1: an AV1 file in the file source ends cleanly (no crash from a missing filter) where no decoder exists
add_executable(test_file_source_av1 test_file_source_av1.c)
target_link_libraries(test_file_source_av1 PRIVATE mlxr_stream mlxr_xr)
target_include_directories(test_file_source_av1 PRIVATE ${CMAKE_SOURCE_DIR}/stream)
add_test(NAME stream_file_source_av1 COMMAND test_file_source_av1 ${CMAKE_SOURCE_DIR}/tests/video/fixtures/av1_64x64_10f.mp4
  ${CMAKE_SOURCE_DIR}/tests/video/fixtures/h264_64x64_10f.mp4)
# Lane streaming-160: the lower bitrate offer after a failed reconnect series
add_executable(test_lower_rate test_lower_rate.c)
target_link_libraries(test_lower_rate PRIVATE mlxr_stream)
add_test(NAME stream_lower_rate COMMAND test_lower_rate)
# Lane streamtest-160: the stream test's plan, measuring and ranking
add_executable(test_stream_test test_stream_test.c)
target_link_libraries(test_stream_test PRIVATE mlxr_stream mlxr_xr)
add_test(NAME stream_stream_test COMMAND test_stream_test)
add_executable(test_rtp_count test_rtp_count.c)
add_test(NAME stream_rtp_count COMMAND test_rtp_count)
# ... and the whole of moonlight-xr --stream-test against a made-up PC on 127.0.0.1 (app/stream_test_run.h)
add_executable(test_stream_test_run test_stream_test_run.c ${CMAKE_SOURCE_DIR}/tests/backend/fake_host.c)
target_link_libraries(test_stream_test_run PRIVATE mlxr_backend PkgConfig::AV enet pthread)
target_include_directories(test_stream_test_run PRIVATE ${CMAKE_SOURCE_DIR}/backend)
add_test(NAME stream_stream_test_run COMMAND test_stream_test_run $<TARGET_FILE:moonlight-xr>
  ${CMAKE_SOURCE_DIR}/tests/video/fixtures/h264_64x64_10f.mp4)
set_tests_properties(stream_stream_test_run PROPERTIES TIMEOUT 240)
