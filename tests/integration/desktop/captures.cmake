# A full capture that completes is recorded for the validation guard.
# Captures filtered by KOBALT_GALLERY_SCENE or KOBALT_GALLERY_CASE are not.
add_custom_target(screenshots
    COMMAND "${CMAKE_COMMAND}" -DMODE=begin "-DRUN=gallery:${KOBALT_DESKTOP_PLATFORM}"
        -P "${KOBALT_ROOT}/platforms/validation-record.cmake"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${KOBALT_ROOT}/build/screenshot-books"
        "-DREFERENCES=${KOBALT_ROOT}/tests/fixtures/screenshot-books.json"
        -P "${KOBALT_ROOT}/platforms/desktop/prepare-screenshot-books.cmake"
    COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
        "-DTEST_ARGUMENTS=--screenshots;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=600"
        -P "${KOBALT_ROOT}/platforms/desktop/run-test.cmake"
    COMMAND "${CMAKE_COMMAND}" -DMODE=record "-DRUN=gallery:${KOBALT_DESKTOP_PLATFORM}"
        -P "${KOBALT_ROOT}/platforms/validation-record.cmake"
    DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
# Timings come from one process at a time; KOBALT_PERF_FILTER and
# KOBALT_PERF_REPETITIONS narrow or lengthen a run. macOS taskpolicy reduces
# scheduling variation. Linux --perf sets affinity before starting Qt.
set(perf_executable "$<TARGET_FILE:kobalt-desktop-tests>")
set(perf_arguments "--perf;${CMAKE_BINARY_DIR}/perf/perf.json")
if(APPLE)
    find_program(KOBALT_TASKPOLICY taskpolicy REQUIRED)
    set(perf_executable "${KOBALT_TASKPOLICY}")
    list(PREPEND perf_arguments -t 0 -l 0 "$<TARGET_FILE:kobalt-desktop-tests>")
endif()
# The large-book scenario opens a pinned Gutenberg edition, fetched once.
add_custom_target(perf
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${KOBALT_ROOT}/build/screenshot-books"
        "-DREFERENCES=${KOBALT_ROOT}/tests/fixtures/screenshot-books.json" -DNAMES=war-and-peace
        -P "${KOBALT_ROOT}/platforms/desktop/prepare-screenshot-books.cmake"
    COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=${perf_executable}"
        "-DTEST_ARGUMENTS=${perf_arguments}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=600"
        -P "${KOBALT_ROOT}/platforms/desktop/run-test.cmake"
    DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
add_custom_target(screenshots-light
    COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
        "-DTEST_ARGUMENTS=--screenshots;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}-light;--light"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=120"
        -P "${KOBALT_ROOT}/platforms/desktop/run-test.cmake"
    DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
add_custom_target(screenshot-gallery
    COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
        "-DTEST_ARGUMENTS=--gallery;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=30"
        -P "${KOBALT_ROOT}/platforms/desktop/run-test.cmake"
    DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
