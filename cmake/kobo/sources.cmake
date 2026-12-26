# What a Kobo build compiles: source lists, compile options and definitions.
# cmake/targets/kobo.cmake includes this file for its SDK, and
# cmake/kobo/syntax.cmake includes it once for each SDK, so the syntax
# check reads the same lists as the build.
#
# Inputs: KOBALT_ROOT, KOBALT_QT_MAJOR (5 or 6), KOBALT_VERSION, KOBALT_ASSETS and
# kobalt_shared_definitions of cmake/shared-inputs.cmake.
#
# This file only sets variables, all named kobo_*. It defines no targets and
# no options, so it also runs in script mode (cmake -P).
set(kobo_directory "${KOBALT_ROOT}/src/hosts/kobo")
set(kobo_source "${KOBALT_ROOT}/src")

# A build system reruns CMake when a glob finds other files. Script mode has
# no build system and rejects the keyword.
set(kobo_glob_options CONFIGURE_DEPENDS)
if(CMAKE_SCRIPT_MODE_FILE)
    set(kobo_glob_options "")
endif()

# Shared application sources and headers. The scenario player is built only
# into evaluation packages.
file(GLOB_RECURSE kobo_shared_sources ${kobo_glob_options} "${kobo_source}/*.cpp" "${kobo_source}/*.h")
list(FILTER kobo_shared_sources EXCLUDE REGEX "/src/(engine/blaze|hosts)/")
file(GLOB_RECURSE engine_adapter ${kobo_glob_options} "${kobo_source}/engine/blaze/adapter/*.cpp" "${kobo_source}/engine/blaze/adapter/*.h")
list(APPEND kobo_shared_sources ${engine_adapter})
# Nickel embeds the Library and uses the file reader for local books.
list(APPEND kobo_shared_sources
    "${KOBALT_ROOT}/src/hosts/shared/start_screen.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/start_screen.h"
    "${KOBALT_ROOT}/src/hosts/shared/reader_lifecycle_controller.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/reader_lifecycle_controller.h"
    "${KOBALT_ROOT}/src/hosts/shared/canvas.h"
    "${KOBALT_ROOT}/src/hosts/shared/library_progress.h"
    "${KOBALT_ROOT}/src/hosts/shared/library_sleep_frame.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/library_sleep_frame.h")
# The adapters of this SDK's firmware.
file(GLOB kobo_adapter_sources ${kobo_glob_options}
    "${kobo_directory}/common/*.cpp" "${kobo_directory}/common/*.h"
    "${kobo_directory}/nickel-qt${KOBALT_QT_MAJOR}/*.cpp" "${kobo_directory}/nickel-qt${KOBALT_QT_MAJOR}/*.h"
    "${kobo_directory}/display/*.cpp")
if(KOBALT_QT_MAJOR EQUAL 5)
    file(GLOB kobo_wifi_idle_sources ${kobo_glob_options}
        "${kobo_directory}/nickel-fixes/wifi-idle/*.cpp"
        "${kobo_directory}/nickel-fixes/wifi-idle/*.h")
    list(APPEND kobo_adapter_sources ${kobo_wifi_idle_sources}
        "${kobo_directory}/nickel-fixes/wifi-idle/nickelfix/memory.cc"
        "${kobo_directory}/nickel-fixes/wifi-idle/nickelfix/kepub-reader/detour.cc")
endif()
set(kobo_c_sources "${kobo_directory}/common/install.c" "${kobo_directory}/common/startup_recovery.c")
# NickelHook's loader, linked into the mod library only.
set(kobo_hooks "${KOBALT_ROOT}/cmake/kobo/toolchains/nickelhook-qt6")
set(kobo_hook_sources "${kobo_hooks}/nh.c" "${kobo_hooks}/resources.c")
# An evaluation package (KOBALT_EVAL_PACKAGE) adds the scenario player and
# this definition.
set(kobo_eval_sources "${KOBALT_ROOT}/tools/scenario/player.cpp"
    "${KOBALT_ROOT}/tools/scenario/resources.cpp" "${KOBALT_ROOT}/tools/scenario/files.cpp"
    "${KOBALT_ROOT}/tools/scenario/sync_server.cpp")
set(kobo_eval_definitions KOBALT_SCENARIO_PLAYER)

# Options of the application objects and the mod library, on top of the
# warnings that the tests also use.
set(kobo_warning_options -Wall -Wextra -Werror)
set(kobo_code_options -Wno-missing-field-initializers -fvisibility=hidden)
if(KOBALT_QT_MAJOR EQUAL 5)
    set(kobo_system_font_directory "/usr/local/Trolltech/QtEmbedded-4.6.2-arm/lib/fonts")
else()
    set(kobo_system_font_directory "/usr/share/fonts")
endif()
set(kobo_definitions ${kobalt_shared_definitions} NH_VERSION="${KOBALT_VERSION}"
    KOBALT_CONFIG_DIR="/mnt/onboard/.adds/kobalt"
    KOBALT_SYSTEM_FONT_DIRECTORY="${kobo_system_font_directory}")
# The reader in a package. The updater and the adapter tests build without them.
set(kobo_package_definitions KOBALT_PACKAGE_READER KOBALT_RELEASE_MARKER)
# Set while the KOBALT_PAGE_ANIMATIONS option is on, which is its default.
set(kobo_animation_definitions KOBALT_PAGE_ANIMATIONS)

# A definition of one source. The build adds it while the
# KOBALT_VERBOSE_DIAGNOSTICS option is on, which is its default.
# cmake/shared-inputs.cmake has the definition of the annotation store.
set(kobo_diagnostics_source "${kobo_source}/support/diagnostics.cpp")
set(kobo_diagnostics_definitions KOBALT_VERBOSE_DIAGNOSTICS=1)

# The Kobo adapter tests (KOBALT_BUILD_TESTS). Pewter is the fake Nickel: the
# shared functions and those of this SDK's firmware.
set(kobo_pewter "${KOBALT_ROOT}/tests/pewter")
set(kobo_pewter_sources "${kobo_pewter}/pewter.cpp" "${kobo_pewter}/nickel.cpp")
set(kobo_pewter_sdk_sources "${kobo_pewter}/nickel_qt${KOBALT_QT_MAJOR}.cpp")
set(kobo_pewter_headers "${kobo_pewter}/pewter.h" "${kobo_pewter}/nickel.h")
# One program for each test source.
set(kobo_progress_test_sources "${kobo_pewter}/progress.cpp")
# The progress test uses the device build's view of the adapter headers.
set(kobo_progress_test_definitions KOBALT_READER_HARDWARE)
set(kobo_keyboard_test_sources "${kobo_pewter}/keyboard.cpp")
set(kobo_grayscale_test_sources "${kobo_pewter}/system_grayscale.cpp")
set(kobo_native_ui_test_sources "${kobo_pewter}/native_ui.cpp")
set(kobo_tile_cover_test_sources "${kobo_pewter}/tile_cover.cpp")
set(kobo_event_history_test_sources "${kobo_pewter}/event_history.cpp")
set(kobo_radios_test_sources "${kobo_pewter}/radios.cpp")
set(kobo_library_tab_test_sources "${kobo_pewter}/library_tab.cpp" "${KOBALT_ROOT}/tests/support/reader_inputs.cpp")
set(kobo_library_tab_test_definitions KOBALT_VERSION="${KOBALT_VERSION}" KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}")
set(kobo_core_loading_test_sources "${KOBALT_ROOT}/tests/integration/kobo/kobo_core_loading.cpp")
set(kobo_core_loading_module "${KOBALT_ROOT}/tests/integration/kobo/kobo_core_loading_module.c")
set(kobo_nickel_page_test_sources "${kobo_pewter}/nickel_page.cpp")
set(kobo_settings_screen_test_sources "${kobo_pewter}/settings_screen.cpp")
# Startup validation exists only in a package, so its test needs those definitions.
set(kobo_validation_test_sources "${kobo_pewter}/installation_validation.cpp")
set(kobo_custom_pins_test_sources "${KOBALT_ROOT}/tests/unit/storage/custom_pins.cpp")
set(kobo_custom_pins_test_definitions
    KOBALT_TEST_CUSTOM_PIN_SVG=\"${KOBALT_ROOT}/tests/fixtures/custom-pins/cat.svg\")
# The firmware's Qt can break shared containers in ways that native Qt does not.
set(kobo_save_wait_test_sources "${KOBALT_ROOT}/tests/unit/support/save_wait.cpp")
# Firmware 4's SQLite driver binds a QByteArray or a bool as text.
set(kobo_saved_words_test_sources "${KOBALT_ROOT}/tests/unit/storage/saved_words.cpp")
set(kobo_wifi_idle_test_sources "")
set(kobo_wifi_log_test_sources "")
set(kobo_display_format_test_sources "")
set(kobo_wifi_log_test_definitions KOBALT_WIFI_IDLE_DIAGNOSTICS KOBALT_CONFIG_DIR="/unused-wifi-log-test")
if(KOBALT_QT_MAJOR EQUAL 5)
    set(kobo_wifi_idle_test_sources "${kobo_pewter}/wifi_idle.cpp")
    set(kobo_wifi_log_test_sources "${kobo_pewter}/wifi_idle_log.cpp")
else()
    set(kobo_display_format_test_sources "${kobo_pewter}/display_format.cpp")
endif()
set(kobo_test_sources ${kobo_wifi_idle_test_sources} ${kobo_progress_test_sources} ${kobo_keyboard_test_sources}
    ${kobo_wifi_log_test_sources} ${kobo_display_format_test_sources} ${kobo_core_loading_test_sources}
    ${kobo_native_ui_test_sources} ${kobo_tile_cover_test_sources} ${kobo_event_history_test_sources}
    ${kobo_radios_test_sources} ${kobo_library_tab_test_sources} ${kobo_nickel_page_test_sources}
    ${kobo_settings_screen_test_sources} ${kobo_grayscale_test_sources}
    ${kobo_validation_test_sources} ${kobo_custom_pins_test_sources} ${kobo_save_wait_test_sources} ${kobo_saved_words_test_sources})
# The Qt5 refresh test fakes the display driver call itself. It compiles its
# own copy of two adapter sources and does not use pewter's Nickel.
set(kobo_sdk_test_sources "")
set(kobo_refresh_test_adapter_sources "")
if(KOBALT_QT_MAJOR EQUAL 5)
    set(kobo_sdk_test_sources "${kobo_pewter}/refresh_qt5.cpp")
    set(kobo_refresh_test_adapter_sources "${kobo_directory}/nickel-qt5/refresh.cpp"
        "${kobo_directory}/display/page_animation.cpp")
endif()
