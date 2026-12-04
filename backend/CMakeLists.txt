# Backend lane: C port of moonlight-qt's app/backend (HTTP/HTTPS, pairing,
# identity, serverinfo). Uses SteamOS-shipped libcurl and OpenSSL, and libxml2 (bundled in releases:
# MLXR_BUNDLED_LIBS_DIR in the top-level CMakeLists.txt). GPLv3.
find_package(PkgConfig REQUIRED)
pkg_check_modules(MLXR_CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(MLXR_SSL REQUIRED IMPORTED_TARGET openssl)
pkg_check_modules(MLXR_XML2 REQUIRED IMPORTED_TARGET libxml-2.0)
find_package(Threads REQUIRED)

add_library(mlxr_backend STATIC
  util.c xml.c crypto.c identity.c computer.c hostcmd.c nvhttp.c pairing.c store.c netpath.c netpath_sys.c nethistory.c netdiag.c hotspot.c failover.c
  opentrack.c)
target_include_directories(mlxr_backend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mlxr_backend PUBLIC PkgConfig::MLXR_CURL PkgConfig::MLXR_SSL PkgConfig::MLXR_XML2 Threads::Threads m)   # m: netpath.c ceil()
set_target_properties(mlxr_backend PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Optional glue that fills moonlight-common-c's SERVER_INFORMATION / STREAM_CONFIGURATION.
set(MLXR_BACKEND_HAVE_LL OFF)
if(TARGET moonlight-common-c)
  set(MLXR_BACKEND_HAVE_LL ON)
  add_library(mlxr_backend_ll STATIC limelight_glue.c)
  target_include_directories(mlxr_backend_ll PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/moonlight-common-c/src)
  target_link_libraries(mlxr_backend_ll PUBLIC mlxr_backend moonlight-common-c)
endif()

add_executable(mlxr-cli cli.c)
target_link_libraries(mlxr-cli PRIVATE mlxr_backend mlxr_report)
if(MLXR_BACKEND_HAVE_LL)
  target_link_libraries(mlxr-cli PRIVATE mlxr_backend_ll)
  target_compile_definitions(mlxr-cli PRIVATE MLXR_HAVE_LIMELIGHT)
endif()
mlxr_shipped_binary(mlxr-cli)

if(EXISTS ${PROJECT_SOURCE_DIR}/tests/backend/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/backend ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()
