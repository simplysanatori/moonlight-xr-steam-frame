# In-app reports: the crash handler, the masking (tools/bug-report.sh's rules in C), the bug report zip,
# and Crash, Report a Problem and Suggest a Feature sent to Sentry on a press. GPLv3.
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(MLXR_REPORT_CURL REQUIRED IMPORTED_TARGET libcurl)

# The Sentry DSN: read at configure time from a file (build.sh gets it with tools/sentry-dsn.sh from
# $MLXR_SENTRY_DSN or ~/.config/moonlight-xr-dev/sentry-dsn into a mode-600 temporary file it deletes
# after), so the value is never in the repository, the cache or the configure output; it lands only in
# the generated header (mode 600) and the binaries. No file: Save only, no Send.
set(MLXR_SENTRY_DSN_FILE "" CACHE FILEPATH "A file holding the Sentry DSN for Send (tools/sentry-dsn.sh --file)")
set(MLXR_SENTRY_ENVIRONMENT "release" CACHE STRING "The environment the reports name in Sentry")
option(MLXR_REPORT_TEST_HOOKS "Test hooks such as a forced crash (never in a release)" OFF)
set(_mlxr_dsn_h ${CMAKE_CURRENT_BINARY_DIR}/generated/mlxr_sentry_dsn.h)
if(MLXR_SENTRY_DSN_FILE AND EXISTS "${MLXR_SENTRY_DSN_FILE}")
  file(STRINGS "${MLXR_SENTRY_DSN_FILE}" _mlxr_dsn LIMIT_COUNT 1)
  if(NOT _mlxr_dsn MATCHES "^https://[A-Za-z0-9]+@[A-Za-z0-9.:-]+/([A-Za-z0-9._/-]*/)?[0-9]+$")
    message(FATAL_ERROR "MLXR_SENTRY_DSN_FILE does not hold an https Sentry DSN (its value is not printed)")
  endif()
  set(MLXR_SENTRY_DSN_VALUE "${_mlxr_dsn}")
  configure_file(mlxr_sentry_dsn.h.in ${_mlxr_dsn_h} @ONLY FILE_PERMISSIONS OWNER_READ OWNER_WRITE)
  unset(MLXR_SENTRY_DSN_VALUE)
  unset(_mlxr_dsn)
  message(STATUS "Reports: Send is in (a DSN was given)")
elseif(MLXR_SENTRY_DSN_FILE AND EXISTS ${_mlxr_dsn_h})
  # build.sh deleted its temporary file: a configure that ninja starts later keeps the header
  message(STATUS "Reports: the DSN file is gone; keeping the header configured before")
else()
  set(MLXR_SENTRY_DSN_VALUE "")
  configure_file(mlxr_sentry_dsn.h.in ${_mlxr_dsn_h} @ONLY)
  unset(MLXR_SENTRY_DSN_VALUE)
  message(STATUS "Reports: Save only (no DSN)")
endif()
# the release version beside the build's binaries, as app/VERSION is beside the installed ones
configure_file(${PROJECT_SOURCE_DIR}/VERSION ${PROJECT_BINARY_DIR}/VERSION COPYONLY)

add_library(mlxr_report STATIC mask.c collect.c crash.c elfid.c sentry.c report.c outbox.c report_cli.c)
target_include_directories(mlxr_report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
                                       PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(mlxr_report PUBLIC PkgConfig::MLXR_REPORT_CURL Threads::Threads)
target_compile_definitions(mlxr_report PRIVATE MLXR_VERSION="${MLXR_VERSION}"
                                               MLXR_SENTRY_ENVIRONMENT="${MLXR_SENTRY_ENVIRONMENT}")
if(MLXR_REPORT_TEST_HOOKS)
  target_compile_definitions(mlxr_report PUBLIC MLXR_REPORT_TEST_HOOKS=1)
endif()
set_target_properties(mlxr_report PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)

if(EXISTS ${PROJECT_SOURCE_DIR}/tests/report/CMakeLists.txt)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/report ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()
