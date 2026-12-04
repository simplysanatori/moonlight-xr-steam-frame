# Depth lane: the depth model on ncnn (Vulkan on the GPU, its CPU path as
# the fallback), its thread and hand-off, and mlxr-depth-bench. GPLv3.
#
# ncnn is built outside the repo by depth/tools/build-ncnn.sh into a
# staging directory (libncnn.a plus the glslang static libs it needs for
# its Vulkan shaders); without it the depth targets are skipped with a
# message so the rest of the tree still builds.
set(MLXR_NCNN_DIR "$ENV{HOME}/Games/MoonlightXRNative/third-party-build/ncnn/dist"
    CACHE PATH "ncnn staging from depth/tools/build-ncnn.sh")
set(MLXR_DEPTH_ASSETS ${PROJECT_SOURCE_DIR}/assets/depth)

if(NOT EXISTS ${MLXR_NCNN_DIR}/lib/libncnn.a)
  message(STATUS "depth: no ncnn at ${MLXR_NCNN_DIR} (run depth/tools/build-ncnn.sh); depth targets skipped")
  return()
endif()

find_package(Threads REQUIRED)
add_library(mlxr_ncnn STATIC IMPORTED GLOBAL)
set_target_properties(mlxr_ncnn PROPERTIES
  IMPORTED_LOCATION ${MLXR_NCNN_DIR}/lib/libncnn.a
  INTERFACE_INCLUDE_DIRECTORIES ${MLXR_NCNN_DIR}/include)
# ncnn's Vulkan backend compiles its shaders at run time through glslang,
# which the static build carries as these two archives
add_library(mlxr_glslang STATIC IMPORTED GLOBAL)
set_target_properties(mlxr_glslang PROPERTIES
  IMPORTED_LOCATION ${MLXR_NCNN_DIR}/lib/libglslang.a)
add_library(mlxr_spirv STATIC IMPORTED GLOBAL)
set_target_properties(mlxr_spirv PROPERTIES
  IMPORTED_LOCATION ${MLXR_NCNN_DIR}/lib/libSPIRV.a)

# The depth library: the ncnn backend is C++, the engine and the hand-off C.
# Anything linking it links C++ statically (the archives are C++), as
# mlxr_link_openxr does for the loader: use mlxr_link_depth().
add_library(mlxr_depth STATIC ncnn_backend.cpp depth_engine.c)
target_include_directories(mlxr_depth PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# xr/core's pure modules (xr_depthmap.c, xr_rate.c: the filtering and the
# rate governor the engine calls), as in the LiteRT build
target_link_libraries(mlxr_depth PUBLIC mlxr_ncnn mlxr_glslang mlxr_spirv mlxr_xrcore
                    Threads::Threads m)
set_target_properties(mlxr_depth PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON
                                            CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(mlxr_depth PRIVATE -O2 -Werror)

function(mlxr_link_depth target)
  target_link_libraries(${target} PRIVATE mlxr_depth)
  target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
  set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)
endfunction()

add_executable(mlxr-depth-bench depth_bench.c)
target_compile_definitions(mlxr-depth-bench PRIVATE MLXR_DEPTH_ASSETS="${MLXR_DEPTH_ASSETS}")
target_compile_options(mlxr-depth-bench PRIVATE -O2 -Werror)
mlxr_link_depth(mlxr-depth-bench)

if(EXISTS ${PROJECT_SOURCE_DIR}/tests/depth/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/depth ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()