# Moonlight XR for Frame, tests/branding: the launcher's desktop file name matches the dock icon files
# (tools/native dock-icon, tested in tools/native). GPLv3.
add_test(NAME branding_launcher_desktop_name COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_launcher_desktop_name.sh)
