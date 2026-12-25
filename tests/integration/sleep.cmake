add_executable(kobalt-shutdown-tests "${KOBALT_ROOT}/tests/integration/sleep/kobo_shutdown.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/startup_recovery.c"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_lifecycle.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/standby_input.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/screensaver_compatibility.cpp")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(kobalt-screensaver-loader-tests "${KOBALT_ROOT}/tests/integration/sleep/screensaver_loader.cpp"
        "${KOBALT_ROOT}/src/hosts/kobo/common/screensaver_compatibility.cpp")
    target_include_directories(kobalt-screensaver-loader-tests PRIVATE "${KOBALT_ROOT}" "${KOBALT_ROOT}/src")
    target_link_libraries(kobalt-screensaver-loader-tests PRIVATE Qt6::Core ${CMAKE_DL_LIBS})
    target_link_options(kobalt-screensaver-loader-tests PRIVATE "-Wl,--wrap=dl_iterate_phdr,--wrap=dlopen")
    target_compile_options(kobalt-screensaver-loader-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-screensaver-loader-tests)
    add_test(NAME platform.screensaver-loader COMMAND kobalt-screensaver-loader-tests)
    set_tests_properties(platform.screensaver-loader PROPERTIES LABELS "platform" TIMEOUT 30)
endif()
add_library(kobalt-screensaver-fixture SHARED "${KOBALT_ROOT}/tests/support/screensaver_fixture.cpp")
add_library(kobalt-sleep-only-fixture SHARED "${KOBALT_ROOT}/tests/support/sleep_only_fixture.cpp")
add_library(kobalt-power-forwarder SHARED "${KOBALT_ROOT}/tests/support/power_forwarder.cpp")
target_include_directories(kobalt-power-forwarder PRIVATE "${KOBALT_ROOT}")
target_include_directories(kobalt-sleep-only-fixture PRIVATE "${KOBALT_ROOT}")
target_include_directories(kobalt-screensaver-fixture PRIVATE "${KOBALT_ROOT}")
target_compile_definitions(kobalt-shutdown-tests PRIVATE
    KOBALT_POWER_FORWARDER="$<TARGET_FILE:kobalt-power-forwarder>"
    KOBALT_SLEEP_ONLY_FIXTURE="$<TARGET_FILE:kobalt-sleep-only-fixture>"
    KOBALT_SCREENSAVER_FIXTURE="$<TARGET_FILE:kobalt-screensaver-fixture>" KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}")
add_dependencies(kobalt-shutdown-tests kobalt-screensaver-fixture kobalt-sleep-only-fixture kobalt-power-forwarder)
set_target_properties(kobalt-shutdown-tests PROPERTIES ENABLE_EXPORTS ON)
target_compile_definitions(kobalt-shutdown-tests PRIVATE KOBALT_CONFIG_DIR="." KOBALT_SYSTEM_FONT_DIRECTORY="")
target_include_directories(kobalt-shutdown-tests PRIVATE "${KOBALT_ROOT}/tests")
target_link_libraries(kobalt-shutdown-tests PRIVATE kobalt-desktop kobalt-regression-runtime Qt6::Test Qt6::GuiPrivate)
target_compile_options(kobalt-shutdown-tests PRIVATE -Wall -Wextra -Werror)
add_dependencies(kobalt-tests kobalt-shutdown-tests)
add_test(NAME platform.shutdown COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-shutdown-tests>"
    "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.shutdown PROPERTIES ENVIRONMENT "${headless_environment}"
    ENVIRONMENT_MODIFICATION "KOBALT_TEST_SLEEP_ONLY=unset:"
    LABELS "platform;integration" TIMEOUT 125)
add_test(NAME platform.shutdown-sleep-only COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-shutdown-tests>"
    "-DTEST_ARGUMENTS=screensaverChain" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.shutdown-sleep-only PROPERTIES
    ENVIRONMENT "${headless_environment};KOBALT_TEST_SLEEP_ONLY=1"
    LABELS "platform;integration" TIMEOUT 35)
add_executable(kobalt-sleep-persistence-tests "${KOBALT_ROOT}/tests/integration/sleep/sleep_persistence.cpp"
    "${source}/storage/sleep_snapshot.cpp"
    "${source}/support/main_thread.cpp"
    "${source}/support/diagnostics.cpp")
add_dependencies(kobalt-sleep-persistence-tests kobalt-build-info)
target_include_directories(kobalt-sleep-persistence-tests PRIVATE "${source}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(kobalt-sleep-persistence-tests PRIVATE kobalt_render)
target_compile_options(kobalt-sleep-persistence-tests PRIVATE -Wall -Wextra -Werror)
if(APPLE)
    target_compile_definitions(kobalt-sleep-persistence-tests PRIVATE fdatasync=fsync)
endif()
add_dependencies(kobalt-tests kobalt-sleep-persistence-tests)
add_test(NAME platform.sleep-persistence COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-sleep-persistence-tests>"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.sleep-persistence PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "platform;integration" TIMEOUT 35)
add_executable(kobalt-scenario-sleep-tests "${KOBALT_ROOT}/tests/integration/sleep/scenario_sleep.cpp"
    "${KOBALT_ROOT}/tools/scenario/player.cpp" "${KOBALT_ROOT}/tools/scenario/resources.cpp"
    "${KOBALT_ROOT}/tools/scenario/sync_server.cpp")
target_include_directories(kobalt-scenario-sleep-tests PRIVATE "${KOBALT_ROOT}" "${source}")
target_link_libraries(kobalt-scenario-sleep-tests PRIVATE Qt6::Widgets Qt6::GuiPrivate Qt6::Network)
target_compile_options(kobalt-scenario-sleep-tests PRIVATE -Wall -Wextra -Werror)
add_dependencies(kobalt-tests kobalt-scenario-sleep-tests)
add_test(NAME platform.scenario-sleep COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-scenario-sleep-tests>"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.scenario-sleep PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "platform;integration" TIMEOUT 35)
add_executable(kobalt-power-screen-tests "${KOBALT_ROOT}/tests/integration/sleep/kobo_power_screen.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/home_sleep_screen.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/kobalt_logo.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/window_presentation.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp")
set_target_properties(kobalt-power-screen-tests PROPERTIES ENABLE_EXPORTS ON)
target_compile_definitions(kobalt-power-screen-tests PRIVATE KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}"
    KOBALT_CONFIG_DIR="." KOBALT_SYSTEM_FONT_DIRECTORY="")
target_include_directories(kobalt-power-screen-tests PRIVATE "${KOBALT_ROOT}/tests")
target_link_libraries(kobalt-power-screen-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
target_compile_options(kobalt-power-screen-tests PRIVATE -Wall -Wextra -Werror)
add_dependencies(kobalt-tests kobalt-power-screen-tests)
add_test(NAME platform.kobo-power-screen COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-power-screen-tests>"
    "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.kobo-power-screen PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "platform;integration" TIMEOUT 125)
