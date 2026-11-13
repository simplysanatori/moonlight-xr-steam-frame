# Report tests (ctest names start with "report_"). GPLv3.
add_executable(report_test test_report.c)
target_link_libraries(report_test PRIVATE mlxr_report)
target_link_options(report_test PRIVATE LINKER:--build-id=sha1)
add_test(NAME report_test COMMAND report_test)
set_tests_properties(report_test PROPERTIES TIMEOUT 120)

# The native bug report zip against tools/bug-report.sh, file by file
add_test(NAME report_mask_parity COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_mask_parity.sh $<TARGET_FILE:mlxr-cli>)
set_tests_properties(report_mask_parity PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)

# tools/privacy-check.sh finds a Sentry DSN written into a file
add_test(NAME report_privacy_dsn COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_privacy_dsn.sh)
set_tests_properties(report_privacy_dsn PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
