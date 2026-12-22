# Depth model tests (ctest -R depth). They load the shipped models from
# assets/depth. GPLv3.
add_executable(test_depth test_depth.c scene.c)
target_compile_definitions(test_depth PRIVATE MLXR_DEPTH_ASSETS="${MLXR_DEPTH_ASSETS}")
target_compile_options(test_depth PRIVATE -O2 -Werror)
target_include_directories(test_depth PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
mlxr_link_depth(test_depth)
# No fence time limit (ncnn-fence-timeout.patch): a software Vulkan device
# (lavapipe, under qemu on the desktop) can take longer than the 2 s default
# for a submission
foreach(group spec order stable gpu arith norm motion steady scale engine stop)
  add_test(NAME depth_${group} COMMAND test_depth ${group})
  set_tests_properties(depth_${group} PROPERTIES LABELS depth TIMEOUT 300
                       ENVIRONMENT MLXR_NCNN_FENCE_TIMEOUT_MS=0)
endforeach()
# A GPU that stops answering, made with a 1 ms fence limit: the load gives up
# without freeing what the GPU may still use, and no engine starts after it
add_test(NAME depth_hang COMMAND test_depth hang)
set_tests_properties(depth_hang PROPERTIES LABELS depth TIMEOUT 300 SKIP_RETURN_CODE 77
                     ENVIRONMENT MLXR_NCNN_FENCE_TIMEOUT_MS=1)
