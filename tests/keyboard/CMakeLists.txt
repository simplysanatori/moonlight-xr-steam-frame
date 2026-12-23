# Moonlight XR Native, tests/keyboard: the Full keyboard (layout, modifier
# rules, auto-repeat, Caps, hit tests, layout switch persisted), the gamepad
# disconnect chord, launcher_disconnect, and mlxr-kb-snapshot (target
# kb-snapshots, run with ui-snapshots) for the panel's states. GPLv3.
set(KB_INCLUDES ${PROJECT_SOURCE_DIR}/tests/xrcore ${PROJECT_SOURCE_DIR}/ui/third_party ${PROJECT_SOURCE_DIR}/tests/m4)

add_executable(test_kb_layout test_kb_layout.c)
target_link_libraries(test_kb_layout PRIVATE mlxr_xrcore m)
target_include_directories(test_kb_layout PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_layout PRIVATE -Werror)
add_test(NAME keyboard_layout COMMAND test_kb_layout)

# The key maps (config.ini keyboard_keymap): the host's layouts against both keyboards
add_executable(test_kb_keymap test_kb_keymap.c)
target_link_libraries(test_kb_keymap PRIVATE mlxr_ui mlxr_stream mlxr_xrcore m)
target_include_directories(test_kb_keymap PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_keymap PRIVATE -Werror)
add_test(NAME keyboard_keymap COMMAND test_kb_keymap)

add_executable(test_kb_rules test_kb_rules.c)
target_link_libraries(test_kb_rules PRIVATE mlxr_stream mlxr_xrcore m)
target_include_directories(test_kb_rules PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_rules PRIVATE -Werror)
add_test(NAME keyboard_rules COMMAND test_kb_rules)

# Accented letters and repeating keys on the Compact keyboard (xr_kbhold.h)
add_executable(test_kb_hold test_kb_hold.c)
target_link_libraries(test_kb_hold PRIVATE mlxr_ui mlxr_xrcore m)
target_include_directories(test_kb_hold PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_hold PRIVATE -Werror)
add_test(NAME keyboard_hold COMMAND test_kb_hold)

# The Japanese layout (xr_kana.h), its conversion on a library made up for the tests, and
# on the real one where MLXR_TEST_ANTHY says where a libanthy.so.0 is
add_executable(test_kb_kana test_kb_kana.c)
target_link_libraries(test_kb_kana PRIVATE mlxr_ui mlxr_xrcore m)
target_include_directories(test_kb_kana PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_kana PRIVATE -Werror)
add_test(NAME keyboard_kana COMMAND test_kb_kana)

add_library(mlxr_fake_anthy MODULE fake_anthy.c)
add_executable(test_kb_kanaconv test_kb_kanaconv.c)
target_link_libraries(test_kb_kanaconv PRIVATE mlxr_ui mlxr_xrcore m ${CMAKE_DL_LIBS})
target_include_directories(test_kb_kanaconv PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_kanaconv PRIVATE -Werror)
add_dependencies(test_kb_kanaconv mlxr_fake_anthy)
add_test(NAME keyboard_kanaconv COMMAND test_kb_kanaconv $<TARGET_FILE:mlxr_fake_anthy> ${CMAKE_CURRENT_BINARY_DIR}/kana-home)
set(MLXR_TEST_ANTHY "" CACHE FILEPATH "libanthy.so.0 for the keyboard_kanareal tests")
if(MLXR_TEST_ANTHY)
  add_test(NAME keyboard_kanareal COMMAND test_kb_kanaconv ${MLXR_TEST_ANTHY} ${CMAKE_CURRENT_BINARY_DIR}/kana-home-real real)
  add_test(NAME keyboard_kanareal_learned COMMAND test_kb_kanaconv ${MLXR_TEST_ANTHY} ${CMAKE_CURRENT_BINARY_DIR}/kana-home-learned learned)
endif()

add_executable(test_kb_kanainput test_kb_kanainput.c)
target_link_libraries(test_kb_kanainput PRIVATE m4_scene)
target_include_directories(test_kb_kanainput PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_kanainput PRIVATE -Werror)
target_compile_definitions(test_kb_kanainput PRIVATE KB_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
mlxr_link_openxr(test_kb_kanainput)
add_dependencies(test_kb_kanainput mlxr_fake_anthy)
add_test(NAME keyboard_kanainput COMMAND test_kb_kanainput $<TARGET_FILE:mlxr_fake_anthy>)

add_executable(test_kb_input test_kb_input.c)
target_link_libraries(test_kb_input PRIVATE m4_scene)
target_include_directories(test_kb_input PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_input PRIVATE -Werror)
target_compile_definitions(test_kb_input PRIVATE KB_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
mlxr_link_openxr(test_kb_input)
add_test(NAME keyboard_input COMMAND test_kb_input)

add_executable(test_kb_chord test_kb_chord.c)
target_link_libraries(test_kb_chord PRIVATE m4_scene)
target_include_directories(test_kb_chord PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_chord PRIVATE -Werror)
mlxr_link_openxr(test_kb_chord)
add_test(NAME keyboard_chord COMMAND test_kb_chord)

add_executable(test_kb_launcher test_kb_launcher.c)
target_link_libraries(test_kb_launcher PRIVATE mlxr_launcher)
target_include_directories(test_kb_launcher PRIVATE ${KB_INCLUDES})
target_compile_options(test_kb_launcher PRIVATE -Werror)
add_test(NAME keyboard_launcher COMMAND test_kb_launcher)

add_executable(mlxr-kb-snapshot kb_snapshot.c)
target_link_libraries(mlxr-kb-snapshot PRIVATE m4_scene)
target_include_directories(mlxr-kb-snapshot PRIVATE ${KB_INCLUDES})
mlxr_link_openxr(mlxr-kb-snapshot)
add_custom_target(kb-snapshots COMMAND mlxr-kb-snapshot ${PROJECT_BINARY_DIR}/ui-snapshots DEPENDS mlxr-kb-snapshot)
# `ninja ui-snapshots` writes these too, into the same folder
cmake_language(DEFER DIRECTORY ${PROJECT_SOURCE_DIR} CALL add_dependencies ui-snapshots kb-snapshots)
