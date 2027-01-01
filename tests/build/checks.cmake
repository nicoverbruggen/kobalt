add_test(NAME build.nativeParity COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/native-parity-test"
    -P "${KOBALT_ROOT}/tests/build/test-native-parity.cmake")
set_tests_properties(build.nativeParity PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.koboSyntaxTargets COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
    -P "${KOBALT_ROOT}/tests/build/test-kobo-syntax-targets.cmake")
set_tests_properties(build.koboSyntaxTargets PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.validationRecord COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
    -P "${KOBALT_ROOT}/tests/build/test-validation-record.cmake")
set_tests_properties(build.validationRecord PROPERTIES LABELS "fast;build" TIMEOUT 60
    ENVIRONMENT "KOBALT_TEST_CAPTURE_DIR=${CMAKE_CURRENT_BINARY_DIR}/validation-captures")
add_test(NAME build.cachePolicy COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cache-policy-test"
    "-DPOLICY_FILE=${KOBALT_ROOT}/cmake/cache-policy.cmake"
    -P "${KOBALT_ROOT}/tests/build/test-cache-policy.cmake")
set_tests_properties(build.cachePolicy PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.dependencyCache COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/dependency-cache-test"
    "-DCACHE_SCRIPT=${KOBALT_ROOT}/dependencies/cache.cmake" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    -P "${KOBALT_ROOT}/tests/build/test-dependency-cache.cmake")
set_tests_properties(build.dependencyCache PROPERTIES LABELS "fast;build" TIMEOUT 60)
add_test(NAME build.icons COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/tests/build/icons-test.cmake")
set_tests_properties(build.icons PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.strings COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/tests/build/strings-test.cmake")
set_tests_properties(build.strings PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.sourceChecks COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/tools/checks/source-checks-test.cmake")
set_tests_properties(build.sourceChecks PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.screenshotBooks COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/screenshot-book-test"
    "-DPREPARE_SCRIPT=${KOBALT_ROOT}/cmake/desktop/prepare-screenshot-books.cmake"
    -P "${KOBALT_ROOT}/tests/build/test-screenshot-books.cmake")
set_tests_properties(build.screenshotBooks PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.loadLock COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/load-lock-test"
    "-DLOAD_LOCK=${KOBALT_ROOT}/cmake/load-lock.cmake"
    -P "${KOBALT_ROOT}/tests/build/test-load-lock.cmake")
set_tests_properties(build.loadLock PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.deviceValidation COMMAND "${CMAKE_COMMAND}"
    -P "${KOBALT_ROOT}/tests/build/device_validation.cmake")
set_tests_properties(build.deviceValidation PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.androidEvaluation COMMAND "${CMAKE_COMMAND}"
    -P "${KOBALT_ROOT}/tests/build/android_evaluation.cmake")
set_tests_properties(build.androidEvaluation PROPERTIES LABELS "fast;build;android;evaluation" TIMEOUT 30)
add_test(NAME build.evaluationContent COMMAND "${CMAKE_COMMAND}"
    -P "${KOBALT_ROOT}/tests/build/evaluation_content.cmake")
set_tests_properties(build.evaluationContent PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.cleanup COMMAND "${CMAKE_COMMAND}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cleanup-test"
    "-DCLEANUP=${KOBALT_ROOT}/cmake/cleanup.cmake"
    -P "${KOBALT_ROOT}/tests/build/test-cleanup.cmake")
set_tests_properties(build.cleanup PROPERTIES LABELS "fast;build" TIMEOUT 30)
add_test(NAME build.pocketbookPackage COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/tests/build/test-pocketbook-package.cmake")
set_tests_properties(build.pocketbookPackage PROPERTIES LABELS "fast;build" TIMEOUT 30)
