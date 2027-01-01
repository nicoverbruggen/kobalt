add_executable(kobalt-android-library-tests "${KOBALT_ROOT}/tests/integration/android/library.cpp")
set_target_properties(kobalt-android-library-tests PROPERTIES AUTOMOC ON)
target_include_directories(kobalt-android-library-tests PRIVATE "${source}")
target_compile_definitions(kobalt-android-library-tests PRIVATE KOBALT_TEST_BOOK="${test_book}")
target_compile_options(kobalt-android-library-tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(kobalt-android-library-tests PRIVATE kobalt_library Qt6::Test)
add_dependencies(kobalt-tests kobalt-android-library-tests)
add_test(NAME platform.android-library COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-android-library-tests>"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(platform.android-library PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "platform;fast;sanitize" TIMEOUT 35)

add_executable(kobalt-startup-recovery-tests "${KOBALT_ROOT}/tests/integration/kobo/startup_recovery.c"
    "${KOBALT_ROOT}/src/hosts/kobo/common/startup_recovery.c")
set_target_properties(kobalt-startup-recovery-tests PROPERTIES AUTOMOC OFF)
target_include_directories(kobalt-startup-recovery-tests PRIVATE "${source}")
target_compile_options(kobalt-startup-recovery-tests PRIVATE -Wall -Wextra -Werror)
add_dependencies(kobalt-tests kobalt-startup-recovery-tests)
add_test(NAME platform.startup-recovery COMMAND kobalt-startup-recovery-tests)
set_tests_properties(platform.startup-recovery PROPERTIES LABELS "platform" TIMEOUT 30)
add_executable(kobalt-native-startup-wait-tests "${KOBALT_ROOT}/tests/integration/kobo/native_startup_wait.cpp")
set_target_properties(kobalt-native-startup-wait-tests PROPERTIES AUTOMOC OFF)
target_include_directories(kobalt-native-startup-wait-tests PRIVATE "${source}")
target_compile_options(kobalt-native-startup-wait-tests PRIVATE -Wall -Wextra -Werror)
add_dependencies(kobalt-tests kobalt-native-startup-wait-tests)
add_test(NAME platform.native-startup-wait COMMAND kobalt-native-startup-wait-tests)
set_tests_properties(platform.native-startup-wait PROPERTIES LABELS "platform" TIMEOUT 30)
add_test(NAME build.device-status COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
    "-DTEST_ARGUMENTS=-P;${KOBALT_ROOT}/tests/build/device_status.cmake"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(build.device-status PROPERTIES LABELS "build;fast" TIMEOUT 35)
add_test(NAME build.eval-device-outcomes COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
    "-DTEST_ARGUMENTS=-DCOMPARE=$<TARGET_FILE:kobalt-eval-compare>;-P;${KOBALT_ROOT}/tests/build/eval_device_outcomes.cmake"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(build.eval-device-outcomes PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "build;fast" TIMEOUT 35)
add_test(NAME build.eval-resource-gate COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
    "-DTEST_ARGUMENTS=-DCOMPARE=$<TARGET_FILE:kobalt-eval-compare>;-DCONFIG=${KOBALT_ROOT}/tools/eval/eval.json;-P;${KOBALT_ROOT}/tests/build/eval_resource_gate.cmake"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(build.eval-resource-gate PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "build;fast" TIMEOUT 35)
foreach(check IN ITEMS report workflow reading fixtures)
    add_test(NAME build.eval-${check} COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
        "-DTEST_ARGUMENTS=-P;${KOBALT_ROOT}/tests/build/eval_${check}.cmake"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
    set_tests_properties(build.eval-${check} PROPERTIES LABELS "build;fast" TIMEOUT 35)
endforeach()
