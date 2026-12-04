# Native (1.4.0, lane flat-laser): the window laser's rules (xr/flat_laser.c), and its OpenVR side with the rules
# together (xr/flat_laser_vr.cpp, xr/flat_laser_run.c) against a stand-in libopenvr_api.so built from the same
# openvr.h. GPLv3.
add_executable(test_flatlaser test_flat_laser.c)
target_link_libraries(test_flatlaser PRIVATE mlxr_flatlaser m)
target_include_directories(test_flatlaser PRIVATE ${PROJECT_SOURCE_DIR}/tests/xrcore)
target_compile_options(test_flatlaser PRIVATE -Werror)
add_test(NAME flatlaser COMMAND test_flatlaser)

add_library(fake_openvr_laser SHARED fake_openvr_laser.cpp)
target_include_directories(fake_openvr_laser PRIVATE ${PROJECT_SOURCE_DIR}/third_party/openvr)
set_target_properties(fake_openvr_laser PROPERTIES PREFIX "" OUTPUT_NAME "fake_libopenvr_api_laser" CXX_STANDARD 17)

add_executable(test_flatlaser_vr test_flat_laser_vr.c ${PROJECT_SOURCE_DIR}/xr/flat_laser_run.c)
target_link_libraries(test_flatlaser_vr PRIVATE mlxr_flatlaser mlxr_flatlaser_vr ${CMAKE_DL_LIBS} m pthread)
target_include_directories(test_flatlaser_vr PRIVATE ${PROJECT_SOURCE_DIR}/tests/xrcore)
target_compile_definitions(test_flatlaser_vr PRIVATE FAKE_OPENVR_SO="$<TARGET_FILE:fake_openvr_laser>")
target_compile_options(test_flatlaser_vr PRIVATE -Werror)
set_target_properties(test_flatlaser_vr PROPERTIES LINKER_LANGUAGE CXX)
add_dependencies(test_flatlaser_vr fake_openvr_laser)
add_test(NAME flatlaser_vr COMMAND test_flatlaser_vr)
add_test(NAME flatlaser_vr_thread COMMAND test_flatlaser_vr thread)
add_test(NAME flatlaser_vr_off COMMAND test_flatlaser_vr off)
set_tests_properties(flatlaser_vr_off PROPERTIES ENVIRONMENT "MLXR_FLAT_LASER=0")

# Native (1.4.0, lane flat-click): Flat's click assist (xr/flat_click.c)
add_executable(test_flatclick test_flat_click.c)
target_link_libraries(test_flatclick PRIVATE mlxr_flatlaser m)
target_include_directories(test_flatclick PRIVATE ${PROJECT_SOURCE_DIR}/tests/xrcore)
target_compile_options(test_flatclick PRIVATE -Werror)
add_test(NAME flatclick COMMAND test_flatclick)

# Native (1.4.0, lane flat-click): the pad's keyboard button in SteamVR's laser mode (xr/flat_padkb.c)
add_executable(test_flatpadkb test_flat_padkb.c)
target_link_libraries(test_flatpadkb PRIVATE mlxr_flatlaser)
target_include_directories(test_flatpadkb PRIVATE ${PROJECT_SOURCE_DIR}/tests/xrcore)
target_compile_options(test_flatpadkb PRIVATE -Werror)
add_test(NAME flatpadkb COMMAND test_flatpadkb)
