set(kobo_build_dir "${KOBALT_ROOT}/cmake/kobo")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
option(KOBALT_BUILD_TESTS "Build the Kobo adapter tests" OFF)
# The native SDK sets a launcher to enable Kobo flags in the compiler
# wrapper. Keep that environment in front of the CI compiler cache.
if("$ENV{KOBALT_PLATFORM_CCACHE}" STREQUAL "1" AND "$ENV{KOBALT_BUILD_BACKEND}" STREQUAL "native")
    foreach(lang C CXX)
        if(CMAKE_${lang}_COMPILER_LAUNCHER MATCHES "^env;KOBUILD_")
            list(APPEND CMAKE_${lang}_COMPILER_LAUNCHER "$ENV{CMAKE_${lang}_COMPILER_LAUNCHER}")
        endif()
    endforeach()
endif()
set(kobo_ota_required OFF)
if(PROJECT_IS_TOP_LEVEL)
    include("${KOBALT_ROOT}/cmake/build-config.cmake")
    kobalt_build_config("${KOBALT_ROOT}" KOBALT_UPDATE_API_URL OFF)
    if(KOBALT_BUILD_ORIGIN STREQUAL "official")
        set(kobo_ota_required ON)
        if(NOT KOBALT_BUILD_TESTS AND KOBALT_BUILD_OTA_URL STREQUAL "")
            message(FATAL_ERROR "Set KOBALT_UPDATE_API_URL to the official HTTPS OTA URL before packaging this build.")
        endif()
    endif()
endif()
foreach(retired KOBALT_DEPENDENCIES KOBALT_ASSETS)
    unset(${retired} CACHE)
endforeach()
set(KOBALT_QT_MAJOR "6" CACHE STRING "Kobo Qt ABI: 5 or 6")
if(NOT KOBALT_QT_MAJOR MATCHES "^[56]$")
    message(FATAL_ERROR "KOBALT_QT_MAJOR must be 5 or 6")
endif()
find_package(Qt${KOBALT_QT_MAJOR} REQUIRED COMPONENTS Core Gui Widgets Network Sensors Sql DBus)
if(KOBALT_QT_MAJOR EQUAL 5)
    add_library(Qt5::GuiPrivate INTERFACE IMPORTED)
    set_target_properties(Qt5::GuiPrivate PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${Qt5Gui_PRIVATE_INCLUDE_DIRS};${Qt5Core_PRIVATE_INCLUDE_DIRS}"
        INTERFACE_LINK_LIBRARIES Qt5::Gui)
endif()

include("${KOBALT_ROOT}/cmake/dependencies.cmake")
add_subdirectory("${KOBALT_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
set(source "${KOBALT_ROOT}/src")

# The generated engine headers, the cache policy, the annotation storage
# default, kobalt_shared_definitions and kobalt_notice_resources.
include("${KOBALT_ROOT}/cmake/shared-inputs.cmake")
set(KOBALT_COMMIT "" CACHE STRING "Source commit, passed by the container launcher")
option(KOBALT_COMMIT_MODIFIED "Source has uncommitted changes" OFF)
configure_file("${source}/support/build_info.h.in" build_info.h @ONLY)

# The source lists, compile options and definitions, which the syntax check
# also reads. They use kobalt_shared_definitions.
include("${kobo_build_dir}/sources.cmake")
kobalt_add_core_modules(Qt${KOBALT_QT_MAJOR})
# Keep the syntax lanes on the complete list. Only the product splits out these modules.
list(FILTER kobo_shared_sources EXCLUDE REGEX "${kobalt_module_sources}")
list(REMOVE_ITEM kobo_adapter_sources "${kobo_directory}/common/loopback.cpp" "${kobo_directory}/common/native_image.cpp")
set(hooks "${kobo_hooks}")
# Keep the nightly version on the hooks, the host files that read it and
# users of reader_environment.h. Other objects survive a new build number.
list(FILTER kobo_definitions EXCLUDE REGEX "^NH_VERSION=")
set_property(SOURCE ${kobo_hook_sources} APPEND PROPERTY COMPILE_DEFINITIONS NH_VERSION="${KOBALT_VERSION}")
set_property(SOURCE
    "${kobo_directory}/common/crash_reports.cpp"
    "${kobo_directory}/common/kobalt_settings.cpp"
    "${kobo_directory}/common/home_sleep_screen.cpp"
    "${kobo_directory}/common/native_lifecycle.cpp"
    "${kobo_directory}/common/reader_coordinator.cpp"
    "${kobo_directory}/common/reader_opening.cpp"
    "${kobo_directory}/common/reader_scenarios.cpp"
    "${kobo_directory}/common/reader_update.cpp"
    "${kobo_directory}/common/reader_handoff.cpp"
    "${kobo_directory}/nickel-qt${KOBALT_QT_MAJOR}/reader_controller.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")
configure_file("${hooks}/nhplugin.h" nhplugin.h COPYONLY)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nhplugin.json" CONTENT "{\"Keys\":[\"nh.kobalt\"]}\n" @ONLY)
set(embedded "#include <resources.h>\n")
foreach(name doc uninstall)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${kobo_directory}/resources/${name}")
    file(READ "${kobo_directory}/resources/${name}" bytes HEX)
    string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
    string(APPEND embedded "static const unsigned char resource_${name}[] = {${bytes}};\n")
endforeach()
string(APPEND embedded "static const struct nh_resource nh_embedded_resources[] = {\n")
foreach(name doc uninstall)
    set(resource_name "${name}")
    if(name STREQUAL "uninstall")
        set(resource_name "releases/uninstall")
    endif()
    string(APPEND embedded "{\"${resource_name}\", resource_${name}, sizeof(resource_${name})},\n")
endforeach()
string(APPEND embedded "{NULL, NULL, 0}};\n")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/embedded_resources.h" CONTENT "${embedded}" @ONLY)

# The application objects are compiled once. The mod library links them, and
# so do the Kobo adapter tests (KOBALT_BUILD_TESTS). NickelHook's loader stays
# in the mod library only.
set(kobo_targets kobalt-code kobalt-hooks kobalt)
if(DEFINED ENV{KOBALT_NATIVE_UPDATE_TEST_SERVER})
    set(KOBALT_UPDATE_TEST_SERVER "$ENV{KOBALT_NATIVE_UPDATE_TEST_SERVER}")
endif()
add_subdirectory("${kobo_directory}/update" update)
add_library(kobalt-bootstrap MODULE "${kobo_directory}/update/bootstrap.cpp" "${CMAKE_CURRENT_BINARY_DIR}/nhplugin.h")
set_target_properties(kobalt-bootstrap PROPERTIES OUTPUT_NAME kobalt)
target_include_directories(kobalt-bootstrap PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(kobalt-bootstrap PRIVATE ${kobo_definitions})
target_link_libraries(kobalt-bootstrap PRIVATE kobalt-update Qt${KOBALT_QT_MAJOR}::Gui)
add_library(kobalt-code OBJECT ${kobo_shared_sources} ${kobo_adapter_sources} ${kobo_c_sources})
add_library(kobalt-hooks STATIC ${kobo_hook_sources})
set_target_properties(kobalt-hooks PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
add_library(kobalt MODULE ${kobalt_widget_objects} "${CMAKE_CURRENT_BINARY_DIR}/nhplugin.h")
option(KOBALT_WIFI_IDLE_DIAGNOSTICS "Record physical Wi-Fi state for an A/B test" OFF)
option(KOBALT_WIFI_IDLE_FIX "Apply the verified firmware 4 idle correction" ON)
option(KOBALT_PAGE_ANIMATIONS "Enable page animations on compatible display backends" ON)
foreach(target IN LISTS kobo_targets)
    target_include_directories(${target} PRIVATE "${hooks}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_include_directories(${target} SYSTEM PRIVATE "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
        "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi")
endforeach()
foreach(target IN LISTS kobo_targets kobalt_compiled_modules)
    target_compile_options(${target} PRIVATE ${kobo_warning_options} ${kobo_code_options})
    if(target IN_LIST kobo_targets)
        target_compile_options(${target} PRIVATE "-iquote${KOBALT_ROOT}" "-iquote${source}")
    endif()
    if(KOBALT_QT_MAJOR EQUAL 5)
        if(KOBALT_WIFI_IDLE_DIAGNOSTICS)
            target_compile_definitions(${target} PRIVATE KOBALT_WIFI_IDLE_DIAGNOSTICS)
        endif()
    endif()
    target_compile_definitions(${target} PRIVATE ${kobo_definitions}
        $<$<BOOL:${KOBALT_PAGE_ANIMATIONS}>:${kobo_animation_definitions}>)
endforeach()

set_target_properties(kobalt PROPERTIES PREFIX "" OUTPUT_NAME kobalt)
target_compile_definitions(kobalt PRIVATE KOBALT_RELEASE_MARKER)
target_compile_definitions(kobalt-code PRIVATE ${kobo_package_definitions})
target_compile_definitions(kobalt_support PRIVATE ${kobo_package_definitions})

if(KOBALT_QT_MAJOR EQUAL 5 AND NOT KOBALT_WIFI_IDLE_FIX)
    set_property(SOURCE
        "${kobo_directory}/nickel-qt5/hooks.cpp"
        "${kobo_directory}/nickel-fixes/wifi-idle/wifi_idle.cpp"
        "${kobo_directory}/nickel-fixes/wifi-idle/wifi_idle_log.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_WIFI_IDLE_FIX_DISABLED)
endif()

kobalt_prepare_reader_engine(reader-engine engine)
add_dependencies(kobalt reader-engine)
if(TARGET kobalt-local-engine)
    add_dependencies(reader-engine kobalt-local-engine)
    add_dependencies(kobalt-code kobalt-local-engine)
    add_dependencies(kobalt kobalt-local-engine)
endif()
set(qt_libraries Qt${KOBALT_QT_MAJOR}::Widgets Qt${KOBALT_QT_MAJOR}::GuiPrivate
    Qt${KOBALT_QT_MAJOR}::Network Qt${KOBALT_QT_MAJOR}::Sensors Qt${KOBALT_QT_MAJOR}::Sql Qt${KOBALT_QT_MAJOR}::DBus)
# Publication provides the reader's hidden ZIP implementation. The updater
# must follow it but precede Qt to keep Qt Network in its original load order.
# The bootstrap still links the updater separately.
set(kobalt_libraries ${kobalt_modules} kobalt-update ${qt_libraries} "${engine}" ${kobalt_engine_archives} z dl pthread)
target_link_libraries(kobalt-code PRIVATE ${qt_libraries} ${kobalt_modules})

# NickelHook calls the reader from its ELF constructor. Link it after the
# C++ modules so their globals exist when the reader starts diagnostics.
# Both the loader and the embedded resources register through constructors.
target_link_libraries(kobalt PRIVATE kobalt-code ${kobalt_libraries}
    -Wl,--whole-archive kobalt-hooks -Wl,--no-whole-archive)
# An evaluation package adds the scenario player, its scenario file, the test
# books and the diagnostics switch. Release packages never contain them.
option(KOBALT_VERBOSE_DIAGNOSTICS "Enable verbose diagnostics without a profile marker" ON)
if("$ENV{KOBALT_NATIVE_KOBO_DIAGNOSTICS}" STREQUAL "OFF")
    set(KOBALT_VERBOSE_DIAGNOSTICS OFF)
endif()
if(KOBALT_VERBOSE_DIAGNOSTICS)
    set_property(SOURCE "${kobo_diagnostics_source}" TARGET_DIRECTORY kobalt_support APPEND PROPERTY
        COMPILE_DEFINITIONS ${kobo_diagnostics_definitions})
    set(package_suffix "-diagnostic")
endif()
option(KOBALT_BENCHMARK_API "Enable the in-memory battery benchmark API" OFF)
if(KOBALT_BENCHMARK_API)
    target_compile_definitions(kobalt-code PRIVATE KOBALT_BENCHMARK_API)
    target_compile_definitions(kobalt_support PRIVATE KOBALT_BENCHMARK_API)
    target_compile_definitions(kobalt PRIVATE KOBALT_BENCHMARK_API)
endif()
option(KOBALT_EVAL_PACKAGE "Build the evaluation package" OFF)
if("$ENV{KOBALT_NATIVE_EVAL}" STREQUAL "ON")
    set(KOBALT_EVAL_PACKAGE ON)
endif()
if(KOBALT_EVAL_PACKAGE)
    target_sources(kobalt-code PRIVATE ${kobo_eval_sources})
    target_compile_definitions(kobalt-code PRIVATE ${kobo_eval_definitions})
    target_compile_definitions(kobalt_app PRIVATE ${kobo_eval_definitions})
    target_compile_definitions(kobalt_support PRIVATE ${kobo_eval_definitions})
    target_compile_definitions(kobalt_storage PRIVATE ${kobo_eval_definitions})
    target_compile_definitions(kobalt PRIVATE ${kobo_eval_definitions})
    set(package_suffix "-eval")
    set(kobo_eval_inputs "${KOBALT_ROOT}/tools/eval/scenarios.json"
        "${KOBALT_ROOT}/tests/fixtures/kobalt-benchmark.kepub.epub"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.dict"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.ifo"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.idx")
endif()
target_link_options(kobalt PRIVATE -Wl,--no-undefined)
target_link_options(kobalt PRIVATE
    "LINKER:--whole-archive,${prefix}/lib/libfreetype.a,--no-whole-archive"
    "LINKER:--exclude-libs,libavif.a:libaom.a:libjxl_dec.a:libjxl_cms.a:libhwy.a"
    "LINKER:--exclude-libs,libharfbuzz.a:libjpeg.a:libwebpdecoder.a:libwebpdemux.a:libbrotlidec.a:libbrotlicommon.a:liblunasvg.a:libutf8proc.a:libfribidi.a:libunibreak.a:libfreetype.a:libmd4c-html.a:libmd4c.a")

set(qrc "<RCC><qresource prefix=\"/kobalt\">")
foreach(path IN LISTS kobalt_notice_resources)
    file(RELATIVE_PATH alias "${kobalt_notice_base}" "${path}")
    string(APPEND qrc "<file alias=\"${alias}\">${path}</file>")
endforeach()
string(APPEND qrc "<file alias=\"validation-book\">${kobo_directory}/resources/validation-book</file></qresource></RCC>")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/notices.qrc" CONTENT "${qrc}" @ONLY)
if(KOBALT_QT_MAJOR EQUAL 5)
    qt5_add_resources(compiled_resources "${CMAKE_CURRENT_BINARY_DIR}/notices.qrc")
else()
    qt6_add_resources(compiled_resources "${CMAKE_CURRENT_BINARY_DIR}/notices.qrc")
endif()
target_sources(kobalt PRIVATE ${compiled_resources})
set(package_file "${CMAKE_CURRENT_BINARY_DIR}/Kobalt-nickel-qt${KOBALT_QT_MAJOR}${package_suffix}.zip")
add_custom_command(OUTPUT "${package_file}"
    COMMAND "${CMAKE_COMMAND}" "-DLIBRARY=$<TARGET_FILE:kobalt-bootstrap>" "-DSTRIP=${CMAKE_STRIP}" "-DPAYLOAD=$<TARGET_FILE:kobalt>"
        "-DBUILD_NUMBER=${KOBALT_BUILD_NUMBER}" "-DASSETS=${KOBALT_ASSETS}" "-DQT_MAJOR=${KOBALT_QT_MAJOR}" "-DOUTPUT=${package_file}"
        "-DEVAL=${KOBALT_EVAL_PACKAGE}" "-DROOT=${KOBALT_ROOT}"
        "-DCOMMIT=${KOBALT_COMMIT}" "-DMODIFIED=${KOBALT_COMMIT_MODIFIED}"
        "-DOTA_REQUIRED=${kobo_ota_required}" "-DOTA_CONFIGURED=${kobo_update_configured}"
        -P "${kobo_build_dir}/package.cmake"
    DEPENDS kobalt-bootstrap ${kobo_targets} ${KOBALT_ASSET_INPUTS} "${kobo_build_dir}/package.cmake"
        "${KOBALT_ROOT}/cmake/check-evaluation.cmake" ${kobo_eval_inputs} VERBATIM)
add_custom_target(package DEPENDS "${package_file}")

# CMake can select the Qt 5 SDK's x86-only nm on an ARM build host.
find_program(KOBALT_KOBO_NM NAMES arm-linux-gnueabihf-nm NO_CMAKE_FIND_ROOT_PATH)
if(NOT KOBALT_KOBO_NM)
    set(KOBALT_KOBO_NM "${CMAKE_NM}")
endif()
add_custom_target(check-package
    COMMAND bash "${kobo_build_dir}/check-package.sh" "${package_file}" "qt${KOBALT_QT_MAJOR}" "${KOBALT_KOBO_NM}"
    DEPENDS package VERBATIM)

# The Kobo adapter tests build with this SDK and run under qemu-arm against its
# Qt libraries. `bash cmake/kobo/build.sh qt5 --check` builds and runs them.
if(KOBALT_BUILD_TESTS)
    enable_testing()
    find_program(KOBALT_QEMU qemu-arm REQUIRED)
    # The tests load the firmware's Qt libraries with the image's cross C
    # library. The image's qemu-arm crashes in firmware 4's glibc 2.19 loader.
    get_target_property(qt_core Qt${KOBALT_QT_MAJOR}::Core LOCATION)
    get_filename_component(qt_libraries_directory "${qt_core}" DIRECTORY)
    set(CMAKE_CROSSCOMPILING_EMULATOR "${KOBALT_QEMU};-L;/usr/arm-linux-gnueabihf;-E;LD_LIBRARY_PATH=${qt_libraries_directory}:/usr/lib/arm-linux-gnueabihf")
    get_target_property(sqlite_plugin Qt${KOBALT_QT_MAJOR}::QSQLiteDriverPlugin LOCATION)
    get_filename_component(plugin_directory "${sqlite_plugin}" DIRECTORY)
    get_filename_component(plugin_directory "${plugin_directory}" DIRECTORY)
    set(test_environment "QT_PLUGIN_PATH=${plugin_directory}" KOBALT_STRICT_MAIN_THREAD=1
        QT_QPA_PLATFORM=offscreen)
    if(KOBALT_QT_MAJOR EQUAL 5)
        list(APPEND test_environment "QT_QPA_FONTDIR=${KOBALT_ROOT}/assets/fonts")
    endif()

    # The tests link the same application objects as the mod library. The
    # archive gives each test only the objects it uses.
    add_library(kobalt-test-code STATIC ${kobalt_widget_objects} $<TARGET_OBJECTS:kobalt-code>)
    target_link_libraries(kobalt-test-code PUBLIC kobalt-update)
    if(KOBALT_EVAL_PACKAGE)
        # Tests receive ReaderHostServices by value. The scenario player adds a sleep override to it.
        target_compile_definitions(kobalt-test-code INTERFACE ${kobo_eval_definitions})
    endif()
    # Pewter, the fake Nickel: the shared functions and those of this SDK's
    # firmware. Nothing calls them directly; the adapter finds them with dlsym,
    # as it finds Nickel's. An object library keeps every one of them linked.
    add_library(pewter OBJECT ${kobo_pewter_sources} ${kobo_pewter_sdk_sources} ${kobo_pewter_headers})
    set_target_properties(pewter PROPERTIES AUTOMOC ON)
    target_compile_options(pewter PRIVATE ${kobo_warning_options})
    target_link_libraries(pewter PUBLIC Qt${KOBALT_QT_MAJOR}::Core Qt${KOBALT_QT_MAJOR}::Sql)
    add_executable(kobalt-pewter-tests ${kobo_progress_test_sources})
    set_target_properties(kobalt-pewter-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    target_include_directories(kobalt-pewter-tests PRIVATE "${KOBALT_ROOT}" "${source}"
        "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(kobalt-pewter-tests PRIVATE ${kobo_progress_test_definitions})
    target_compile_options(kobalt-pewter-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-pewter-tests PRIVATE pewter kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.progress COMMAND kobalt-pewter-tests)
    add_executable(kobalt-tile-cover-tests ${kobo_tile_cover_test_sources})
    set_target_properties(kobalt-tile-cover-tests PROPERTIES ENABLE_EXPORTS ON)
    target_include_directories(kobalt-tile-cover-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-tile-cover-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-tile-cover-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.tile-cover COMMAND kobalt-tile-cover-tests)
    set_tests_properties(pewter.tile-cover PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)
    add_executable(kobalt-event-history-tests ${kobo_event_history_test_sources})
    set_target_properties(kobalt-event-history-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    target_include_directories(kobalt-event-history-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-event-history-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-event-history-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.event-history COMMAND kobalt-event-history-tests)
    set_tests_properties(pewter.event-history PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)
    add_executable(kobalt-radios-tests ${kobo_radios_test_sources})
    # Only the firmware 6 fakes need moc. Qt 5.2's moc cannot read Kobalt's headers.
    if(KOBALT_QT_MAJOR EQUAL 6)
        set_target_properties(kobalt-radios-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
    else()
        set_target_properties(kobalt-radios-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    endif()
    target_include_directories(kobalt-radios-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-radios-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-radios-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.radios COMMAND kobalt-radios-tests)
    set_tests_properties(pewter.radios PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    add_executable(kobalt-library-tab-tests ${kobo_library_tab_test_sources})
    target_compile_definitions(kobalt-library-tab-tests PRIVATE ${kobo_library_tab_test_definitions})
    set_target_properties(kobalt-library-tab-tests PROPERTIES ENABLE_EXPORTS ON)
    target_include_directories(kobalt-library-tab-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-library-tab-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-library-tab-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.library-tab COMMAND kobalt-library-tab-tests
        "${KOBALT_ROOT}/tests/fixtures")
    set_tests_properties(pewter.library-tab PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment};QT_QPA_FONTDIR=${KOBALT_ASSETS}/fonts" TIMEOUT 180)
    add_executable(kobalt-nickel-page-tests ${kobo_nickel_page_test_sources})
    set_target_properties(kobalt-nickel-page-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    target_include_directories(kobalt-nickel-page-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-nickel-page-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-nickel-page-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.nickel-page COMMAND kobalt-nickel-page-tests)
    set_tests_properties(pewter.nickel-page PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    add_executable(kobalt-settings-screen-tests ${kobo_settings_screen_test_sources})
    set_target_properties(kobalt-settings-screen-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
    target_include_directories(kobalt-settings-screen-tests PRIVATE "${KOBALT_ROOT}" "${source}"
        "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_options(kobalt-settings-screen-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-settings-screen-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.settings-screen COMMAND kobalt-settings-screen-tests)
    set_tests_properties(pewter.settings-screen PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    set(tests kobalt-pewter-tests kobalt-tile-cover-tests kobalt-event-history-tests
        kobalt-radios-tests kobalt-library-tab-tests kobalt-nickel-page-tests kobalt-settings-screen-tests)
    if(KOBALT_QT_MAJOR EQUAL 6)
        add_executable(kobalt-display-format-tests ${kobo_display_format_test_sources})
        set_target_properties(kobalt-display-format-tests PROPERTIES AUTOMOC OFF)
        target_include_directories(kobalt-display-format-tests PRIVATE "${source}")
        target_compile_options(kobalt-display-format-tests PRIVATE ${kobo_warning_options})
        target_link_libraries(kobalt-display-format-tests PRIVATE Qt6::Gui)
        add_test(NAME pewter.display-format COMMAND kobalt-display-format-tests)
        set_tests_properties(pewter.display-format PROPERTIES LABELS "pewter;kobo;qt6"
            ENVIRONMENT "${test_environment}" TIMEOUT 30)
        list(APPEND tests kobalt-display-format-tests)
    endif()
    add_executable(kobalt-grayscale-tests ${kobo_grayscale_test_sources})
    set_target_properties(kobalt-grayscale-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-grayscale-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_compile_options(kobalt-grayscale-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-grayscale-tests PRIVATE kobalt-test-code kobalt-hooks ${kobalt_libraries})
    add_test(NAME pewter.system-grayscale COMMAND kobalt-grayscale-tests)
    set_tests_properties(pewter.system-grayscale PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 30)
    list(APPEND tests kobalt-grayscale-tests)
    add_executable(kobalt-validation-tests ${kobo_validation_test_sources})
    set_target_properties(kobalt-validation-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    target_compile_definitions(kobalt-validation-tests PRIVATE ${kobo_definitions}
        ${kobo_package_definitions} KOBALT_VERSION="${KOBALT_VERSION}")
    target_include_directories(kobalt-validation-tests PRIVATE "${KOBALT_ROOT}" "${source}"
        "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_options(kobalt-validation-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-validation-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.installation-validation COMMAND kobalt-validation-tests "${KOBALT_ASSETS}")
    set_tests_properties(pewter.installation-validation PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)
    list(APPEND tests kobalt-validation-tests)
    add_executable(kobalt-custom-pins-tests ${kobo_custom_pins_test_sources})
    set_target_properties(kobalt-custom-pins-tests PROPERTIES AUTOMOC OFF)
    target_compile_definitions(kobalt-custom-pins-tests PRIVATE ${kobo_custom_pins_test_definitions})
    target_include_directories(kobalt-custom-pins-tests PRIVATE "${source}" "${KOBALT_ROOT}/tests/support")
    target_compile_options(kobalt-custom-pins-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-custom-pins-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME model.custom-pins COMMAND kobalt-custom-pins-tests)
    set_tests_properties(model.custom-pins PROPERTIES LABELS "annotations;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)
    list(APPEND tests kobalt-custom-pins-tests)
    add_executable(kobalt-save-wait-tests ${kobo_save_wait_test_sources})
    set_target_properties(kobalt-save-wait-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-save-wait-tests PRIVATE "${source}" "${KOBALT_ROOT}/tests/support")
    target_compile_options(kobalt-save-wait-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-save-wait-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME model.save-wait COMMAND kobalt-save-wait-tests)
    set_tests_properties(model.save-wait PROPERTIES LABELS "storage;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    list(APPEND tests kobalt-save-wait-tests)
    add_executable(kobalt-saved-words-tests ${kobo_saved_words_test_sources})
    set_target_properties(kobalt-saved-words-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-saved-words-tests PRIVATE "${source}")
    target_compile_options(kobalt-saved-words-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-saved-words-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME model.saved-words COMMAND kobalt-saved-words-tests)
    set_tests_properties(model.saved-words PROPERTIES LABELS "dictionary;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    list(APPEND tests kobalt-saved-words-tests)
    set_tests_properties(pewter.progress PROPERTIES LABELS "pewter;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)

    if(KOBALT_QT_MAJOR EQUAL 5)
        add_executable(kobalt-wifi-idle-tests "${KOBALT_ROOT}/tests/pewter/wifi_idle.cpp")
        set_target_properties(kobalt-wifi-idle-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
        target_include_directories(kobalt-wifi-idle-tests PRIVATE "${KOBALT_ROOT}" "${source}")
        target_compile_options(kobalt-wifi-idle-tests PRIVATE ${kobo_warning_options})
        target_link_libraries(kobalt-wifi-idle-tests PRIVATE kobalt-test-code ${kobalt_libraries})
        add_test(NAME pewter.wifi-idle COMMAND kobalt-wifi-idle-tests)
        set_tests_properties(pewter.wifi-idle PROPERTIES LABELS "pewter;kobo;qt5"
            ENVIRONMENT "${test_environment}" TIMEOUT 120)
        list(APPEND tests kobalt-wifi-idle-tests)
        add_executable(kobalt-wifi-idle-log-tests
            ${kobo_wifi_log_test_sources}
            "${kobo_directory}/nickel-fixes/wifi-idle/wifi_idle_log.cpp")
        set_target_properties(kobalt-wifi-idle-log-tests PROPERTIES AUTOMOC OFF)
        target_include_directories(kobalt-wifi-idle-log-tests PRIVATE
            "${KOBALT_ROOT}" "${source}" "${CMAKE_CURRENT_BINARY_DIR}")
        target_compile_definitions(kobalt-wifi-idle-log-tests PRIVATE ${kobo_wifi_log_test_definitions})
        target_compile_options(kobalt-wifi-idle-log-tests PRIVATE ${kobo_warning_options})
        target_link_libraries(kobalt-wifi-idle-log-tests PRIVATE Qt5::Core ${CMAKE_DL_LIBS})
        add_test(NAME pewter.wifi-idle-log COMMAND kobalt-wifi-idle-log-tests)
        set_tests_properties(pewter.wifi-idle-log PROPERTIES LABELS "pewter;kobo;qt5"
            ENVIRONMENT "${test_environment}" TIMEOUT 120)
        list(APPEND tests kobalt-wifi-idle-log-tests)
    endif()

    # The Qt5 refresh check fakes the display driver call itself and does not
    # use pewter's Nickel.
    if(KOBALT_QT_MAJOR EQUAL 5)
        add_executable(kobalt-qt5-refresh-tests ${kobo_sdk_test_sources}
            ${kobo_refresh_test_adapter_sources})
        target_include_directories(kobalt-qt5-refresh-tests PRIVATE "${KOBALT_ROOT}" "${source}"
            "${KOBALT_ROOT}/tests/support")
        target_compile_definitions(kobalt-qt5-refresh-tests PRIVATE ${kobo_animation_definitions})
        target_compile_options(kobalt-qt5-refresh-tests PRIVATE ${kobo_warning_options})
        target_link_libraries(kobalt-qt5-refresh-tests PRIVATE Qt5::Widgets ${CMAKE_DL_LIBS} pthread)
        add_test(NAME pewter.qt5-refresh COMMAND kobalt-qt5-refresh-tests)
        set_tests_properties(pewter.qt5-refresh PROPERTIES LABELS "pewter;display;qt5"
            ENVIRONMENT "${test_environment};QT_QPA_FONTDIR=${KOBALT_ASSETS}/fonts" TIMEOUT 120)
        list(APPEND tests kobalt-qt5-refresh-tests)
    endif()
    add_executable(kobalt-native-keyboard-tests ${kobo_keyboard_test_sources})
    set_target_properties(kobalt-native-keyboard-tests PROPERTIES ENABLE_EXPORTS ON)
    target_include_directories(kobalt-native-keyboard-tests PRIVATE "${KOBALT_ROOT}" "${source}"
        "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(kobalt-native-keyboard-tests PRIVATE kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.keyboard COMMAND kobalt-native-keyboard-tests)
    set_tests_properties(pewter.keyboard PROPERTIES LABELS "pewter;keyboard;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment};QT_QPA_FONTDIR=${KOBALT_ASSETS}/fonts" TIMEOUT 120)
    list(APPEND tests kobalt-native-keyboard-tests)
    add_executable(kobalt-native-ui-tests ${kobo_native_ui_test_sources})
    set_target_properties(kobalt-native-ui-tests PROPERTIES AUTOMOC OFF ENABLE_EXPORTS ON)
    target_link_options(kobalt-native-ui-tests PRIVATE "LINKER:--wrap=dlsym")
    target_include_directories(kobalt-native-ui-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_link_libraries(kobalt-native-ui-tests PRIVATE pewter kobalt-test-code ${kobalt_libraries})
    add_test(NAME pewter.native-ui COMMAND kobalt-native-ui-tests)
    set_tests_properties(pewter.native-ui PROPERTIES LABELS "pewter;sleep;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 120)
    list(APPEND tests kobalt-native-ui-tests)
    # The bootstrap's core loading must not change which `NickelHook` a later mod reads.
    foreach(module core mod)
        add_library(kobalt-core-loading-${module} MODULE ${kobo_core_loading_module})
        target_compile_definitions(kobalt-core-loading-${module} PRIVATE
            MODULE_DESCRIPTOR=$<IF:$<STREQUAL:${module},core>,1,2>)
    endforeach()
    add_executable(kobalt-core-loading-tests ${kobo_core_loading_test_sources})
    set_target_properties(kobalt-core-loading-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-core-loading-tests PRIVATE "${source}")
    target_compile_options(kobalt-core-loading-tests PRIVATE ${kobo_warning_options})
    target_link_libraries(kobalt-core-loading-tests PRIVATE Qt${KOBALT_QT_MAJOR}::Core dl)
    add_test(NAME pewter.core-loading COMMAND kobalt-core-loading-tests
        $<TARGET_FILE:kobalt-core-loading-core> $<TARGET_FILE:kobalt-core-loading-mod>)
    set_tests_properties(pewter.core-loading PROPERTIES LABELS "pewter;kobo;qt${KOBALT_QT_MAJOR}"
        ENVIRONMENT "${test_environment}" TIMEOUT 60)
    list(APPEND tests kobalt-core-loading-tests kobalt-core-loading-core kobalt-core-loading-mod)
    add_custom_target(kobo-tests DEPENDS kobalt ${tests})
endif()
