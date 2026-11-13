# Moonlight XR Native, tests/frame-models: the Steam Frame controller model converter (mlxr-frame-tools
# frame-models, tools/native) on a made-up pair of SteamVR render models, and on the real ones when this
# machine has SteamVR. Plain python3 only writes the made-up models and reads the result back. GPLv3.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME frame_models_converter
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/test_converter.py $<TARGET_FILE:mlxr-frame-tools>)
  set_tests_properties(frame_models_converter PROPERTIES TIMEOUT 300)
endif()
