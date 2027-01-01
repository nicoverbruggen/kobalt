# The Kindle window runs here with the desktop reader. The host's power, light and
# network commands stay off under KOBALT_KINDLE_NATIVE_TESTING.
set(kindle_host "${KOBALT_ROOT}/src/hosts/kindle")
add_executable(kobalt-kindle-window-tests
    "${KOBALT_ROOT}/tests/integration/kindle/window_test.cpp"
    "${kindle_host}/device.cpp" "${kindle_host}/device.h" "${kindle_host}/network.cpp"
    "${kindle_host}/properties.cpp" "${kindle_host}/properties.h" "${kindle_host}/services.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/updates/ota.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/updates/updates.cpp"
    "${kindle_host}/window.cpp" "${kindle_host}/window.h")
set_target_properties(kobalt-kindle-window-tests PROPERTIES AUTOMOC ON)
target_link_libraries(kobalt-kindle-window-tests PRIVATE kobalt-desktop kobalt-core kobalt-reader-inputs
    Qt6::Test Qt6::GuiPrivate)
target_include_directories(kobalt-kindle-window-tests PRIVATE "${KOBALT_ROOT}/tests")
target_compile_options(kobalt-kindle-window-tests PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(kobalt-kindle-window-tests PRIVATE KOBALT_KINDLE_NATIVE_TESTING
    KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}")
add_dependencies(kobalt-tests kobalt-kindle-window-tests)
foreach(check bookFolders finishedBookStartsAgain sleepDuringOpening sleepAndUsbExit updateFromSettings updateSuccess)
    kobalt_add_regression(lifecycle.kindle.${check} "$<TARGET_FILE:kobalt-kindle-window-tests>"
        "${check}" 120 "lifecycle;integration")
endforeach()
