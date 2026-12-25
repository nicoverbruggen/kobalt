# Included by the desktop project so executables and CTest keep the same build directory.

include("${CMAKE_CURRENT_LIST_DIR}/build/checks.cmake")

find_program(KOBALT_TEST_ZIP zip REQUIRED)
set(test_book "${KOBALT_ROOT}/tests/fixtures/trevelyans-type-tester.kepub.epub")
file(SHA256 "${test_book}" test_book_hash)
if(NOT test_book_hash STREQUAL "1050bc7af6a6b19267319c8b56965ca7cbf63abedfa8079ab5c4eacbb6c407ac")
    message(FATAL_ERROR "Type Tester fixture does not match the pinned v1.2 copy with the chapter-heading CSS fix")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_book}")
set(test_variable_font "${KOBALT_ROOT}/tests/fixtures/AmstelvarAlpha-VF.ttf")
file(SHA256 "${test_variable_font}" test_font_hash)
if(NOT test_font_hash STREQUAL "8064db0a8d839ae41296252291acb8e4deffab64dddfb55485b0180420568626")
    message(FATAL_ERROR "Variable-font fixture does not match its pinned source")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_variable_font}")
set_property(SOURCE
    "${KOBALT_ROOT}/src/hosts/android/assets.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/crash_reports.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/home_sleep_screen.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_lifecycle.cpp"
    "${KOBALT_ROOT}/tests/integration/desktop/main.cpp"
    "${KOBALT_ROOT}/tests/integration/sleep/kobo_power_screen.cpp" "${KOBALT_ROOT}/tests/integration/sleep/kobo_shutdown.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/ui.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/text_field.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/window/opening_fonts.cpp"
    "${KOBALT_ROOT}/tests/unit/hosts/kobo/native_lifecycle.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")

include("${CMAKE_CURRENT_LIST_DIR}/integration/desktop/tests.cmake")

add_library(kobalt-reader-inputs OBJECT "${KOBALT_ROOT}/tests/support/reader_inputs.cpp")
set_target_properties(kobalt-reader-inputs PROPERTIES AUTOMOC OFF)
target_compile_options(kobalt-reader-inputs PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(kobalt-reader-inputs PRIVATE
    KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}" KOBALT_VERSION="${KOBALT_VERSION}")
target_link_libraries(kobalt-reader-inputs PRIVATE kobalt-core)
# Archive the existing objects so each individual check links only the
# production objects it uses, without compiling another implementation.
add_library(kobalt-regression-runtime STATIC "${KOBALT_ROOT}/src/hosts/kobo/common/standby_diagnostics.cpp")
set_target_properties(kobalt-regression-runtime PROPERTIES AUTOMOC OFF)
target_link_libraries(kobalt-regression-runtime PUBLIC kobalt-core PRIVATE kobalt-reader-inputs)
add_custom_target(kobalt-tests DEPENDS kobalt-desktop-tests kobalt-eval-compare)

include("${CMAKE_CURRENT_LIST_DIR}/integration/platform.cmake")

add_custom_target(kobalt-fast-tests DEPENDS kobalt-desktop-tests kobalt-eval-compare kobalt-android-library-tests)

include("${CMAKE_CURRENT_LIST_DIR}/integration/lifecycle/tests.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/integration/sleep.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/integration/reader_ui/tests.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/regressions.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/integration/kindle/tests.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/areas.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/integration/desktop/captures.cmake")
