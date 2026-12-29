# Moonlight XR Native, tests/m4 (the in-headset UI): unit tests of the glue
# between the ported renderer core, lane U's panels, config.ini and the
# launcher, plus mlxr-ui-snapshot, which composes the UI's states into PNGs
# without a headset (target ui-snapshots, into build/ui-snapshots/). GPLv3.
set(M4_INCLUDES ${PROJECT_SOURCE_DIR}/tests/xrcore ${PROJECT_SOURCE_DIR}/ui/third_party)

add_library(m4_scene STATIC scene.c)
target_link_libraries(m4_scene PUBLIC mlxr_xrui)
target_include_directories(m4_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${M4_INCLUDES})

add_executable(mlxr-ui-snapshot ui_snapshot.c)
target_link_libraries(mlxr-ui-snapshot PRIVATE m4_scene)
mlxr_link_openxr(mlxr-ui-snapshot)
# M5: the rooms, the glow and the models join them (tests/m5, mlxr-world-snapshot)
add_custom_target(ui-snapshots COMMAND mlxr-ui-snapshot ${PROJECT_BINARY_DIR}/ui-snapshots
  COMMAND mlxr-world-snapshot ${PROJECT_BINARY_DIR}/ui-snapshots DEPENDS mlxr-ui-snapshot mlxr-world-snapshot)
add_test(NAME m4_snapshot_budget COMMAND mlxr-ui-snapshot ${CMAKE_CURRENT_BINARY_DIR}/snapshots)
# Native: the snapshots against the goldens in tests/ui/golden (shrunk 4x; a
# state fails past 0.1% of its pixels off by more than 16 levels, see
# snapshot_golden.py). MLXR_UPDATE_GOLDEN=1 rewrites the goldens instead.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME m4_snapshot_golden COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot_golden.py
           ${CMAKE_CURRENT_BINARY_DIR}/snapshots ${PROJECT_SOURCE_DIR}/tests/ui/golden)
  set_tests_properties(m4_snapshot_budget PROPERTIES FIXTURES_SETUP ui_snapshots)
  set_tests_properties(m4_snapshot_golden PROPERTIES FIXTURES_REQUIRED ui_snapshots SKIP_RETURN_CODE 77 TIMEOUT 600)
endif()

foreach(t prefs hits launcher budget vrkb panels_async kbbar stats replay hud place bindings cards lang langflat lightgun splash hostpc headinput access eyecal cogrows mouse cpucores steam statsview settle loweroffer split)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_${t}.c)
    add_executable(test_m4_${t} test_${t}.c)
    target_link_libraries(test_m4_${t} PRIVATE m4_scene mlxr_launcher mlxr_stream)
    target_compile_options(test_m4_${t} PRIVATE -Werror)
    mlxr_link_openxr(test_m4_${t})
    add_test(NAME m4_${t} COMMAND test_m4_${t})
  endif()
endforeach()

# Native (lane beam-order): the hover sweep's beam place with the held places off (the default since
# issue #5) and the pointer ahead of the hover layers, and 1.3.1's order with the held places
# (xr_layers.c pointerOrder)
if(TARGET test_m4_kbbar)
  add_test(NAME m4_kbbar_pointer_order COMMAND test_m4_kbbar hover)
  set_tests_properties(m4_kbbar_pointer_order PROPERTIES ENVIRONMENT "MLXR_HOLD_PLACES=0;MLXR_POINTER_ORDER=1")
  add_test(NAME m4_kbbar_order0_held COMMAND test_m4_kbbar hover)
  set_tests_properties(m4_kbbar_order0_held PROPERTIES ENVIRONMENT "MLXR_HOLD_PLACES=1;MLXR_POINTER_ORDER=0")
endif()

# Native (lane ray-glitch): the ray recorder's CSV replayed through the input
# code, a synthetic one made by data/make_ray_replay.py
# Native (lane hover-line): the same run with the quad settle off, where the overlay model must draw the
# line, and with the beam's own length left alone
if(TARGET test_m4_settle)
  add_test(NAME m4_settle_off COMMAND test_m4_settle)
  set_tests_properties(m4_settle_off PROPERTIES ENVIRONMENT MLXR_QUAD_SETTLE=0)
  add_test(NAME m4_settle_places COMMAND test_m4_settle)
  set_tests_properties(m4_settle_places PROPERTIES ENVIRONMENT MLXR_QUAD_SETTLE=2)
endif()

if(TARGET test_m4_replay)
  target_compile_definitions(test_m4_replay PRIVATE
    MLXR_REPLAY_CSV="${CMAKE_CURRENT_SOURCE_DIR}/data/ray-replay.csv")
  # Native (lane bar-glare): the ray along the bar while the other hand points
  # at the picture, data/make_bar_replay.py
  add_test(NAME m4_replay_bar COMMAND test_m4_replay ${CMAKE_CURRENT_SOURCE_DIR}/data/bar-replay.csv)
endif()

# Native: holds of the bar through the whole input code, with the same seam
add_executable(test_m4_grabpath test_grabpath.c)
target_link_libraries(test_m4_grabpath PRIVATE m4_scene mlxr_launcher mlxr_stream)
target_compile_options(test_m4_grabpath PRIVATE -Werror)
target_link_options(test_m4_grabpath PRIVATE -Wl,--allow-multiple-definition)
mlxr_link_openxr(test_m4_grabpath)
add_test(NAME m4_grabpath COMMAND test_m4_grabpath)

# Native (lane hover-line): what the beam goes through on its way to a button, with the same seam
add_executable(test_m4_beamline test_beamline.c)
target_link_libraries(test_m4_beamline PRIVATE m4_scene mlxr_launcher mlxr_stream)
target_compile_options(test_m4_beamline PRIVATE -Werror)
target_link_options(test_m4_beamline PRIVATE -Wl,--allow-multiple-definition)
mlxr_link_openxr(test_m4_beamline)
add_test(NAME m4_beamline COMMAND test_m4_beamline)

# Native (1.6.0): typing with both hands, and gamepad mode's tuning, with the same seam
foreach(t typing padtune wristkeys motionaim steamkb wristglance onehand)
  add_executable(test_m4_${t} test_${t}.c)
  target_link_libraries(test_m4_${t} PRIVATE m4_scene mlxr_launcher mlxr_stream)
  target_compile_options(test_m4_${t} PRIVATE -Werror)
  target_link_options(test_m4_${t} PRIVATE -Wl,--allow-multiple-definition)
  mlxr_link_openxr(test_m4_${t})
  add_test(NAME m4_${t} COMMAND test_m4_${t})
endforeach()
# Native (lane steamkb-160): the real helper too
set_tests_properties(m4_steamkb PROPERTIES ENVIRONMENT
  "MLXR_TEST_FRAME_TOOLS=$<TARGET_FILE:mlxr-frame-tools>;MLXR_TEST_OPENVR_LIB=$<TARGET_FILE:fake_openvr_kb>")

# Native (lane layer-gate): a 144 Hz session through the input code and xrBuildLayers, checked for
# degenerate layers, the 16 layer cap, and the beam's index and the count holding still.
# MLXR_GATE_STRICT=0 makes the beam index and ahead-count checks warnings; MLXR_GATE_CSV=<ray csv>
# replays a recorded session (tools/gate-from-ray-csv.sh).
add_executable(test_m4_layergate test_layergate.c)
target_link_libraries(test_m4_layergate PRIVATE m4_scene mlxr_launcher mlxr_stream)
target_compile_options(test_m4_layergate PRIVATE -Werror)
# the test's own xrSyncActions (no session to sync) wins over the static loader's
target_link_options(test_m4_layergate PRIVATE -Wl,--allow-multiple-definition)
mlxr_link_openxr(test_m4_layergate)
add_test(NAME m4_layer_gate COMMAND test_m4_layergate)
set_tests_properties(m4_layer_gate PROPERTIES TIMEOUT 600)
# Native (lane hover-line): the same with the quad settle on, which ships off
add_test(NAME m4_layer_gate_settle COMMAND test_m4_layergate)
set_tests_properties(m4_layer_gate_settle PROPERTIES TIMEOUT 600 ENVIRONMENT MLXR_QUAD_SETTLE=1)
# 1.3.1's pointer order (MLXR_POINTER_ORDER=0) shifts the beam behind the hover layers: the gate must
# catch it, so this test is expected to fail (a proof the gate sees the beam streak).
add_test(NAME m4_layer_gate_order0_expected_fail COMMAND test_m4_layergate)
set_tests_properties(m4_layer_gate_order0_expected_fail PROPERTIES TIMEOUT 600 WILL_FAIL TRUE
                     ENVIRONMENT MLXR_POINTER_ORDER=0)
