function(kobalt_regressions group)
    foreach(path IN LISTS ARGN)
        get_filename_component(check "${path}" NAME)
        string(REPLACE "_" "-" name "${check}")
        add_executable(kobalt-${name}-tests "${KOBALT_ROOT}/tests/unit/${path}.cpp")
        set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC OFF)
        target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/tests/support")
        target_compile_options(kobalt-${name}-tests PRIVATE -Wall -Wextra -Werror)
        # PlainArchive stands in for Nickel's archive in checks of the native resource path.
        if(check MATCHES "^(plain_archive|reading_book|bookmark_session|highlight_session|reader_session|chapter_parity)$")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/tests/support/plain_archive.cpp")
        endif()
        if(check STREQUAL "pocketbook_frontlight")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/frontlight.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}" "${KOBALT_ROOT}/tests/support/pocketbook")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Core ${CMAKE_DL_LIBS})
            set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
        endif()
        if(check STREQUAL "pocketbook_sleep_art")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/sleep_art.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Gui)
        endif()
        if(check STREQUAL "pocketbook_home_progress")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/home_progress.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Sql)
        endif()
        if(check STREQUAL "kindle_network")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kindle/network.cpp"
                "${KOBALT_ROOT}/src/hosts/kindle/properties.cpp")
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Network Qt6::Test)
        endif()
        if(check STREQUAL "pocketbook_network")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/network.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${KOBALT_ROOT}/tests/support/pocketbook")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Network)
        endif()
        if(check MATCHES "^pocketbook_(color_refresh|page_sweep)$")
            target_include_directories(kobalt-${name}-tests PRIVATE "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Gui)
        elseif(check STREQUAL "pocketbook_instance_lock")
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/pocketbook/instance_lock.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Network Qt6::Test)
        elseif(check STREQUAL "pocketbook_associations")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/associations.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Core)
        elseif(check STREQUAL "native_sync_network")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/native_sync_network.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/book_transfer_session.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_sync_network.h"
                "${KOBALT_ROOT}/src/hosts/kobo/common/window_presentation.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_wifi.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_wifi_power.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_wifi_power.h")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime kobalt-desktop kobalt-core Qt6::Widgets Qt6::Network)
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
        elseif(check STREQUAL "native_dialog_overlay")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/window_presentation.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core Qt6::Widgets Qt6::Test)
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
        elseif(check STREQUAL "native_progress")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/native_progress.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_progress.h")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Core)
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_READER_HARDWARE)
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
        elseif(check STREQUAL "battery_tracker")
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/kobo/common/battery_tracker.cpp"
                "${source}/hosts/kobo/common/battery_history.cpp")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Sql)
        elseif(check STREQUAL "native_lifecycle")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/native_lifecycle.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_battery.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/standby_input.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/startup_recovery.c"
                "${KOBALT_ROOT}/src/hosts/kobo/common/screensaver_compatibility.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_lifecycle.h")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Widgets Qt6::Sql Qt6::GuiPrivate)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_READER_HARDWARE
                KOBALT_CONFIG_DIR="/unused" KOBALT_SYSTEM_FONT_DIRECTORY="/unused")
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
        elseif(check STREQUAL "nickel_authorization")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/nickel-qt5/native_authorization.cpp"
                "${KOBALT_ROOT}/src/hosts/kobo/common/native_authorization.h")
            # The firmware 4 adapter uses Qt 5's meta type API, which Qt 6 deprecates.
            set_source_files_properties("${KOBALT_ROOT}/src/hosts/kobo/nickel-qt5/native_authorization.cpp"
                PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
            # Compile the adapter's test hooks, which reader hardware builds leave out.
            target_compile_options(kobalt-${name}-tests PRIVATE -UKOBALT_READER_HARDWARE)
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Sql)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
        elseif(check STREQUAL "providers")
            add_library(kobalt-provider-fixture MODULE "${KOBALT_ROOT}/tests/unit/hosts/kobo/provider_fixture.cpp")
            add_library(kobalt-provider-unrelated MODULE "${KOBALT_ROOT}/tests/unit/hosts/kobo/provider_fixture.cpp")
            target_compile_definitions(kobalt-provider-unrelated PRIVATE NO_REGISTRATION)
            foreach(module kobalt-provider-fixture kobalt-provider-unrelated)
                target_include_directories(${module} PRIVATE "${source}")
                add_dependencies(kobalt-${name}-tests ${module})
            endforeach()
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/tests/unit/publication")
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/kobo/common/provider_loader.cpp")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Network Qt6::Gui)
        elseif(check STREQUAL "nickel_book_menu")
            add_library(kobalt-document-fixture MODULE "${KOBALT_ROOT}/tests/unit/hosts/kobo/document_fixture.cpp")
            target_include_directories(kobalt-document-fixture PRIVATE "${source}")
            add_dependencies(kobalt-${name}-tests kobalt-document-fixture)
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/kobo/common/book_menu.cpp"
                "${source}/hosts/kobo/common/provider_loader.cpp")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Widgets Qt6::Sql)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
        elseif(check STREQUAL "nickel_font_scale")
            # The scale holds Kobalt's style roots, which the looks set up.
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core Qt6::Widgets)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
        elseif(check STREQUAL "touch_rotation")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/standby_input.cpp")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::GuiPrivate)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
        elseif(check STREQUAL "standby_input" OR check STREQUAL "standby_diagnostics")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/standby_input.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::GuiPrivate)
        elseif(check STREQUAL "pocketbook_ota")
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/shared/updates/ota.cpp" "${source}/hosts/shared/updates/transfer.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${source}")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt_publication ${kobalt_zlib})
        elseif(check STREQUAL "pocketbook_keys")
            target_include_directories(kobalt-${name}-tests PRIVATE "${source}" "${KOBALT_ROOT}/tests/support/pocketbook")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Core)
        elseif(check STREQUAL "pocketbook_orientation")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/pocketbook/orientation.cpp"
                "${source}/platform/api/reader_orientation.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}" "${KOBALT_ROOT}/tests/support/pocketbook")
            target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Gui Qt6::Sensors)
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
        elseif(check STREQUAL "preview_paint")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt_render)
        elseif(check STREQUAL "logical_word_counter")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt_model)
        elseif(check STREQUAL "qt_compat")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt_support)
        elseif(group STREQUAL "component" OR check STREQUAL "reader_orientation")
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core)
        else()
            target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime)
        endif()
        if(check STREQUAL "record_writer")
            # This target injects thread launch failures and clock changes.
            target_sources(kobalt-${name}-tests PRIVATE "${source}/storage/record_writer.cpp")
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_TEST_RECORD_WRITER)
        endif()
        if(check STREQUAL "android_assets")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/android/assets.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            set(fixture "${CMAKE_CURRENT_BINARY_DIR}/android-asset-fixture")
            file(MAKE_DIRECTORY "${fixture}/hyph")
            set(pattern "fixture patterns\n")
            string(SHA256 hash "${pattern}")
            string(LENGTH "${pattern}" size)
            file(WRITE "${fixture}/hyph/fixture.pattern" "${pattern}")
            # Simulate a package that omits the optional packed dictionary.
            string(SHA256 packed_hash "packed")
            file(WRITE "${fixture}/manifest.json" "{\"schema\":1,\"version\":\"${KOBALT_VERSION}\",\"files\":[{\"path\":\"hyph/fixture.pattern\",\"size\":${size},\"sha256\":\"${hash}\"},{\"path\":\"hyph/Dutch.khg\",\"size\":6,\"sha256\":\"${packed_hash}\"}]}")
            qt_add_resources(kobalt-${name}-tests android_asset_fixture PREFIX "/android-assets" BASE "${fixture}"
                FILES "${fixture}/manifest.json" "${fixture}/hyph/fixture.pattern")
        endif()
        # Text samples read their heading and paragraphs from the Styling sample.
        if(check STREQUAL "text_sample")
            qt_add_resources(kobalt-${name}-tests samples PREFIX "/kobalt" BASE "${kobalt_notice_base}"
                FILES ${kobalt_notice_samples})
        endif()
        target_compile_definitions(kobalt-${name}-tests PRIVATE
            KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}" KOBALT_FONT_DIRECTORY="${KOBALT_ASSETS}/fonts"
            KOBALT_INSTALLED_FONTS)
        if(check MATCHES "^(vertical_spacing|large_toc|ncx_time_estimates|links|search|chapter_parity|page_estimate|bookmark_session|document_cache|reading_book)$")
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}")
        endif()
        if(check MATCHES "^(search|reading_book|legacy_profiles|mixed_writing)$")
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_TEST_FIXTURES="${KOBALT_ROOT}/tests/fixtures")
        endif()
        if(check STREQUAL "custom_pins")
            target_compile_definitions(kobalt-${name}-tests PRIVATE
                KOBALT_TEST_CUSTOM_PIN_SVG="${KOBALT_ROOT}/tests/fixtures/custom-pins/cat.svg")
        endif()
        if(check MATCHES "^(svg_limits|svg_size)$")
            target_include_directories(kobalt-${name}-tests SYSTEM PRIVATE "${KOBALT_TEST_DEPENDENCIES}/include/lunasvg")
        endif()
        if(check STREQUAL "touch_rotation")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/nickel-qt5/touch_rotation.cpp")
        endif()
        if(check STREQUAL "crash_reports")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/crash_reports.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            # dladdr names the crashing test function only when it is exported.
            set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
        endif()
        if(check STREQUAL "validation_book")
            target_sources(kobalt-${name}-tests PRIVATE "${source}/hosts/kobo/common/validation_book.cpp")
            target_include_directories(kobalt-${name}-tests PRIVATE "${source}")
            qt_add_resources(kobalt-${name}-tests validation_book_resource PREFIX "/kobalt"
                BASE "${source}/hosts/kobo/resources" FILES "${source}/hosts/kobo/resources/validation-book")
        endif()
        if(check STREQUAL "reader")
            target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/common/engine_positions.cpp"
                "${KOBALT_ROOT}/src/hosts/pocketbook/positions.cpp")
            target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_TEST_FIXTURES="${KOBALT_ROOT}/tests/fixtures")
        endif()
        if(check MATCHES "^(reader|document_cache|page_estimate)$")
            target_compile_definitions(kobalt-${name}-tests PRIVATE
                KOBALT_TEST_VARIABLE_FONT_DIRECTORY="${KOBALT_ROOT}/tests/fixtures")
        endif()
        add_dependencies(kobalt-tests kobalt-${name}-tests)
        set(lane integration)
        if(group STREQUAL "model")
            set(lane fast)
            add_dependencies(kobalt-fast-tests kobalt-${name}-tests)
        endif()
        set(executable "$<TARGET_FILE:kobalt-${name}-tests>")
        set(arguments)
        if(group STREQUAL "session" OR check MATCHES "^(links|search|word_selection|reader|publisher_markup|local_reader|document_word_count|document_cache)$")
            set(arguments "--regression;$<TARGET_FILE:kobalt-${name}-tests>")
            set(executable "$<TARGET_FILE:kobalt-desktop-tests>")
        endif()
        if(check STREQUAL "providers")
            set(arguments "$<TARGET_FILE:kobalt-provider-fixture>;$<TARGET_FILE:kobalt-provider-unrelated>")
        endif()
        if(check STREQUAL "system_fonts")
            set(arguments "${KOBALT_ASSETS}/fonts/ebook-supplemental/NV_Bitter-Regular.ttf")
        endif()
        if(check STREQUAL "font_sources")
            set(arguments "${test_variable_font};${test_book};${CMAKE_BINARY_DIR}/bundled_font_data.inc")
        endif()
        if(check STREQUAL "nickel_book_menu")
            set(arguments "${test_book};$<TARGET_FILE:kobalt-document-fixture>")
        elseif(check STREQUAL "alternate_layout" OR check STREQUAL "pocketbook_home_progress" OR check STREQUAL "native_lifecycle" OR check STREQUAL "transfer_server")
            set(arguments "${test_book}")
        endif()
        set(test_timeout 120)
        # Synced profile writes and verbose log rotation can take more than
        # 30 seconds when other tests share the disk.
        if(lane STREQUAL "fast" AND NOT check MATCHES "^(annotation_database|diagnostics)$")
            set(test_timeout 30)
        endif()
        if(check STREQUAL "chapter_slices")
            # Each group needs its own process budget, including the stop-check sweep.
            kobalt_add_regression(${group}.${name} "${executable}" layout ${test_timeout} "${group};${lane}")
            kobalt_add_regression(${group}.${name}.turns "${executable}" turns ${test_timeout} "${group};${lane}")
            kobalt_add_regression(${group}.${name}.continuity "${executable}" continuity ${test_timeout} "${group};${lane}")
        elseif(check STREQUAL "mixed_writing")
            # Each page is an independent book. Give it its own process budget
            # and let CTest distribute the expensive tap grids across workers.
            foreach(folder book cases web-platform-tests)
                set(directory "${KOBALT_ROOT}/tests/fixtures/mixed-writing/${folder}")
                file(GLOB pages CONFIGURE_DEPENDS "${directory}/*.xhtml")
                if(NOT pages)
                    message(FATAL_ERROR "No mixed-writing pages in ${directory}")
                endif()
                foreach(page IN LISTS pages)
                    get_filename_component(stem "${page}" NAME_WLE)
                    kobalt_add_regression(${group}.${name}.${folder}.${stem} "${executable}"
                        "${page}" ${test_timeout} "${group};${lane}")
                endforeach()
            endforeach()
        else()
            kobalt_add_regression(${group}.${name} "${executable}" "${arguments}" ${test_timeout} "${group};${lane}")
        endif()
    endforeach()
endfunction()
kobalt_regressions(model
    assets/storage_assets
    hosts/android/android_assets hosts/android/android_light
    storage/profile_storage storage/legacy_profiles storage/record_writer
    support/main_thread
    storage/reading_history storage/bookmark_store storage/custom_pins storage/highlight_store
    storage/annotation_database
    reading/appearance_settings reading/text_presets reading/header_footer
    publication/resource_cache
    reading/reading_pace reading/reading_speed
    engine/engine_activity
    publication/local_resources publication/zip_resource
    support/diagnostics
    hosts/kobo/crash_reports
    dictionaries/dictionary_store
    render/image_damage
    engine/page_pixels
    model/logical_word_counter
    reading/brightness_gesture
    support/qt_compat
    render/page_refresh_regions render/preview_paint render/screen_refresh
    publication/plain_archive
    reading/reading_progress
    library/library library/transfer_server
    sync/kosync sync/sync_coordinator
    reading/annotation_draft reading/chapter_progress reading/style_sample_cache
    storage/preview_store
    support/save_wait
    storage/saved_words
    reading/reading_activity)
kobalt_regressions(model
    assets/font_axes
    hosts/kobo/touch_rotation)
if(KOBALT_DESKTOP_SENSORS)
    kobalt_regressions(platform
    hosts/pocketbook/pocketbook_orientation)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # PocketBook uses abstract sockets with Linux peer credentials.
    kobalt_regressions(platform hosts/pocketbook/pocketbook_instance_lock)
endif()
kobalt_regressions(platform
    hosts/kindle/kindle_network
    hosts/pocketbook/pocketbook_associations hosts/pocketbook/pocketbook_color_refresh
    hosts/pocketbook/pocketbook_frontlight hosts/pocketbook/pocketbook_home_progress
    hosts/pocketbook/pocketbook_keys hosts/pocketbook/pocketbook_network
    hosts/pocketbook/pocketbook_ota hosts/pocketbook/pocketbook_page_sweep
    hosts/pocketbook/pocketbook_sleep_art
    platform/reader_orientation
    assets/font_sources assets/system_fonts
    hosts/kobo/nickel_dictionary_selection hosts/kobo/nickel_reading_pace_cache hosts/kobo/nickel_save_trace
    hosts/kobo/nickel_account hosts/kobo/nickel_authorization hosts/kobo/nickel_session_calls
    hosts/kobo/providers hosts/kobo/nickel_session_volume hosts/kobo/nickel_book_menu hosts/kobo/nickel_font_scale
    hosts/kobo/native_progress hosts/kobo/native_sync_network hosts/kobo/native_dialog_overlay
    hosts/kobo/native_lifecycle hosts/kobo/standby_input hosts/kobo/standby_diagnostics hosts/kobo/battery_tracker
    hosts/kobo/usb_removal hosts/kobo/page_transition_native hosts/kobo/page_animation)
kobalt_regressions(engine
    engine/epub_compatibility engine/large_toc engine/ncx_time_estimates engine/vertical_spacing
    engine/source_index engine/location_round_trip engine/engine_contract engine/text_sample
    publication/page_estimate
    engine/layout_interrupt engine/spine_window engine/chapter_slices engine/chapter_parity
    engine/fast_surfaces engine/fast_shaping engine/columns engine/advanced_text engine/ruled_lines engine/tight_lines engine/paragraph_spacing
    engine/beautifier engine/alignment engine/indentation engine/page_layout engine/vertical_writing engine/mixed_writing
    engine/mathml engine/line_breaking engine/css_class_index engine/compiled_hyphenation
    engine/fallback_styles engine/svg_limits engine/svg_size engine/image_proportions engine/figure_layout
    engine/whitespace engine/links engine/search engine/word_selection engine/reader engine/publisher_markup
    engine/local_reader engine/document_word_count engine/document_cache engine/large_book_storage
    engine/image_decode_cache engine/spine_item_rows engine/alternate_layout)
kobalt_regressions(component
    ui/ui ui/controls/text_field app/about/acknowledgments app/reader/settings/kosync_ui)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
    # Keep the firmware pointer check wherever Linux implements it. A shared
    # build directory can move between kernels, so probe again on configure.
    include(CheckCXXSourceRuns)
    unset(KOBALT_NO_PROCESS_VM_READV CACHE)
    check_cxx_source_runs([=[
        #include <cerrno>
        #include <sys/syscall.h>
        #include <unistd.h>
        int main() {
            long n = syscall(SYS_process_vm_readv, getpid(), nullptr, 0UL, nullptr, 0UL, 0UL);
            return n == -1 && errno == ENOSYS ? 0 : 1;
        }
    ]=] KOBALT_NO_PROCESS_VM_READV)
    if(KOBALT_NO_PROCESS_VM_READV STREQUAL "1")
        # Only the fake display owns both buffers and can safely copy directly.
        target_compile_options(kobalt-page-animation-tests PRIVATE -UKOBALT_READER_HARDWARE)
    endif()
endif()
target_sources(kobalt-page-animation-tests PRIVATE "${KOBALT_ROOT}/src/hosts/kobo/display/page_animation.cpp")
target_include_directories(kobalt-page-animation-tests PRIVATE "${KOBALT_ROOT}" "${source}")
foreach(target kobalt-reader-ui-tests kobalt-reader-lifecycle-tests kobalt-ui-tests
        kobalt-kosync-ui-tests kobalt-text-field-tests kobalt-acknowledgments-tests)
    target_link_libraries(${target} PRIVATE kobalt-reader-inputs)
endforeach()
target_sources(kobalt-ui-tests PRIVATE
    "${KOBALT_ROOT}/tests/unit/app/reader/light/light_gesture_controller.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/buttons/back_button.cpp"
    "${KOBALT_ROOT}/tests/unit/app/library/library_view.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/activity/activity_books.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/controllers/overlay_manager.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/dictionaries/dictionary_layout.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/dictionaries/dictionary_panel.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/light/light_swipe_notice.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/navigation/chapter_contents.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/navigation/chapter_graph.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/navigation/link_panel.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/panels/choice_screen.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/panels/reading_card.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/settings/controls/font_button.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/settings/pages/dictionaries_page.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/settings/settings_panel.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/window/dismissed_content.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/window/opening.cpp"
    "${KOBALT_ROOT}/tests/unit/app/reader/window/opening_fonts.cpp"
    "${KOBALT_ROOT}/tests/unit/hosts/kobo/browser_handoff.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/buttons/button.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/buttons/caption_button.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/buttons/caption_dropdown.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/buttons/step_button.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/icons.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/indicators/battery_indicator.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/labels/interface_label.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/labels/sample_label.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/labels/whole_line_label.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/options/check_box_paint.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/options/described_option.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/page_scrubber.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/paged_text.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/paging.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/panel.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/sliders/setting_slider.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/controls/text.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/dialogs/action_menu.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/dialogs/modal_input.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/dialogs/modal_overlay.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/dialogs/popup_card.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/style/font_preview.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/style/fonts.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/style/private_text.cpp"
    "${KOBALT_ROOT}/tests/unit/ui/style/widget_theme.cpp")
target_link_libraries(kobalt-ui-tests PRIVATE Qt6::GuiPrivate)
target_link_libraries(kobalt-kosync-ui-tests PRIVATE Qt6::Test)
target_link_libraries(kobalt-text-field-tests PRIVATE Qt6::Test)
kobalt_regressions(session
    reading/reading_book reading/bookmark_session reading/highlight_session reading/reader_session
    hosts/kobo/validation_book)
kobalt_regressions(resource
    publication/image_policy publication/resource_provider)
kobalt_regressions(corpus
    engine/multilingual)
foreach(check location-round-trip page-estimate chapter-parity fast-surfaces reader-session)
    target_compile_definitions(kobalt-${check}-tests PRIVATE
        KOBALT_TEST_FIXTURES="${KOBALT_ROOT}/tests/fixtures")
endforeach()
target_compile_definitions(kobalt-figure-layout-tests PRIVATE
    KOBALT_TEST_FIGURE_BOOK="${KOBALT_ROOT}/tests/fixtures/figure-caption.epub")
target_compile_definitions(kobalt-publisher-markup-tests PRIVATE
    KOBALT_TEST_HYPHENATION_CORPUS="${KOBALT_ROOT}/tests/fixtures/hyphenation/ushyphex.tex")
target_compile_definitions(kobalt-multilingual-tests PRIVATE
    KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}" KOBALT_TEST_CORPUS="${KOBALT_ROOT}/tests/fixtures/public-domain")
