set(host_dir "${KOBALT_ROOT}/src/hosts/desktop")
include("${KOBALT_ROOT}/cmake/build-config.cmake")
kobalt_build_config("${KOBALT_ROOT}" "" OFF)

if(NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The desktop app supports macOS and Linux.")
endif()

if(APPLE)
    set(KOBALT_DESKTOP_PLATFORM mac)
else()
    set(KOBALT_DESKTOP_PLATFORM linux)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(CTest)
option(KOBALT_DESKTOP_SENSORS "Build real sensor adapter and sensor integration checks" OFF)
set(qt_components Core Gui Widgets Network Sql)
if(KOBALT_DESKTOP_SENSORS)
    list(APPEND qt_components Sensors)
endif()
if(BUILD_TESTING)
    # The scenario player sends input through the window system, as real input arrives.
    list(APPEND qt_components Test GuiPrivate)
endif()
find_package(Qt6 6.11 REQUIRED COMPONENTS ${qt_components})
file(REAL_PATH "${Qt6_DIR}/.." qt_config_root)
foreach(component IN LISTS qt_components)
    file(REAL_PATH "${Qt6${component}_DIR}/.." component_root)
    if(NOT component_root STREQUAL qt_config_root)
        message(FATAL_ERROR "Mixed Qt SDK cache for ${component}. Configure a fresh output or clear cached Qt6 package paths with -UQt6* before selecting the SDK.")
    endif()
endforeach()
foreach(retired KOBALT_DEPENDENCIES KOBALT_ASSETS)
    unset(${retired} CACHE)
endforeach()

# The engine build reads KOBALT_SANITIZE before desktop instrumentation is added.
option(KOBALT_SANITIZE "Check desktop memory accesses and C++ object lifetimes" OFF)
include("${KOBALT_ROOT}/cmake/dependencies.cmake")
if(BUILD_TESTING)
    # Generated dependency inputs exist on the builder, not in the runtime
    # archive sent to CI test shards. Check them before producing that archive.
    get_filename_component(dependency_entry "${KOBALT_TEST_DEPENDENCIES}" DIRECTORY)
    foreach(library libunibreak/src fribidi/lib)
        file(STRINGS "${dependency_entry}/${library}/Makefile" flags REGEX "^CFLAGS = ")
        if(NOT flags MATCHES "(^| )-O[123sgz]( |$)")
            message(FATAL_ERROR "Autotools dependency has no optimization flag: ${library}: ${flags}")
        endif()
    endforeach()
endif()
option(KOBALT_COVERAGE "Collect Clang source coverage for desktop tests" OFF)
if(KOBALT_COVERAGE)
    if(NOT BUILD_TESTING OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "KOBALT_COVERAGE requires Clang and BUILD_TESTING")
    endif()
    set(profiles "${CMAKE_CURRENT_BINARY_DIR}/profiles")
    file(MAKE_DIRECTORY "${profiles}")
    add_compile_options("-fprofile-instr-generate=${profiles}/%m-%p.profraw" -fcoverage-mapping)
    add_link_options(-fprofile-instr-generate)
endif()
if(KOBALT_SANITIZE)
    # At -O0 GCC instruments a separate stack frame for inline helpers on each pixel.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options("$<$<CONFIG:Debug>:-O1>")
    endif()
    # Instrument the app and tests. Some external libraries build without RTTI.
    # x86 traps an integer division by zero, while arm64 returns 0, so check
    # it on every host and stop the test there.
    add_compile_options(-fsanitize=address,integer-divide-by-zero
                        -fno-sanitize-recover=integer-divide-by-zero -fno-omit-frame-pointer
                        "$<$<COMPILE_LANGUAGE:CXX>:-fsanitize=vptr>")
    add_link_options(-fsanitize=address,vptr,integer-divide-by-zero)
endif()
add_subdirectory("${KOBALT_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
add_library(kobalt-blaze INTERFACE)
target_link_libraries(kobalt-blaze INTERFACE
    "${CRENGINE_BUILD}/libcrengine.a" ${kobalt_engine_archives} z)
# The engine and Qt must keep separate FreeType glyph implementations.
if(APPLE)
    target_link_options(kobalt-blaze INTERFACE "LINKER:-force_load,${KOBALT_TEST_DEPENDENCIES}/lib/libfreetype.a")
else()
    # Keep private static dependencies out of the executable dynamic symbol table,
    # so Qt and its plugins resolve their own font and image library symbols.
    target_link_options(kobalt-blaze INTERFACE "LINKER:--exclude-libs,ALL")
endif()
add_subdirectory(tools/fonts)
if(KOBALT_FONT_TOOL_ONLY)
    return()
endif()
string(REGEX REPLACE "^v([0-9]+\\.[0-9]+(\\.[0-9]+)?).*$" "\\1" KOBALT_BUNDLE_VERSION "${KOBALT_VERSION}")

set(source "${KOBALT_ROOT}/src")
# The generated engine headers, the cache policy, the annotation storage
# default, kobalt_shared_definitions and kobalt_notice_resources.
include("${KOBALT_ROOT}/cmake/shared-inputs.cmake")
include("${KOBALT_ROOT}/cmake/source-info.cmake")
kobalt_desktop_build_info("${KOBALT_ROOT}")
kobalt_add_core_modules(Qt6)
add_dependencies(kobalt_support kobalt-build-info)

if(APPLE)
    foreach(module IN ITEMS kobalt_app kobalt_ui)
        target_precompile_headers(${module} PRIVATE <QWidget> <QLabel> <QPainter> <QJsonObject>)
    endforeach()
endif()

# Desktop tests and the application use the same headless archives and SDK.
add_library(kobalt-core INTERFACE)
target_include_directories(kobalt-core INTERFACE "${KOBALT_ROOT}" "${source}" "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(kobalt-core SYSTEM INTERFACE
    "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${KOBALT_TEST_DEPENDENCIES}/include" "${KOBALT_TEST_DEPENDENCIES}/include/harfbuzz"
    "${KOBALT_TEST_DEPENDENCIES}/include/freetype2" "${KOBALT_TEST_DEPENDENCIES}/include/fribidi"
    "${KOBALT_TEST_PNG_INCLUDE}")
# Each commit changes the nightly version. Only recompile sources that use it.
set(desktop_definitions ${kobalt_shared_definitions})
set_property(SOURCE "${host_dir}/main.cpp" "${host_dir}/window.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")
if(APPLE)
    list(APPEND desktop_definitions fdatasync=fsync)
endif()
if(KOBALT_DESKTOP_SENSORS)
    target_link_libraries(kobalt-core INTERFACE Qt6::Sensors)
else()
    list(APPEND desktop_definitions KOBALT_NO_SENSORS)
endif()
target_compile_definitions(kobalt-core INTERFACE ${desktop_definitions})
target_compile_definitions(kobalt_support PRIVATE ${desktop_definitions})
foreach(module IN LISTS kobalt_compiled_modules)
    target_compile_options(${module} PRIVATE -Wall -Wextra)
endforeach()
target_link_libraries(kobalt-core INTERFACE ${kobalt_modules} Qt6::Widgets Qt6::Network Qt6::Sql kobalt-blaze)
add_dependencies(kobalt_app kobalt-build-info)
add_library(kobalt-desktop OBJECT
    "${host_dir}/device_frame.cpp" "${host_dir}/refresh_simulation.cpp"
    "${host_dir}/window.cpp" "${host_dir}/services.cpp" "${host_dir}/simulated_radios.cpp" "${host_dir}/engine_monitor.cpp"
    "${KOBALT_ROOT}/src/hosts/shared/library_sleep_frame.cpp" "${KOBALT_ROOT}/src/hosts/shared/reader_lifecycle_controller.cpp" "${KOBALT_ROOT}/src/hosts/shared/start_screen.cpp"
    "${source}/platform/api/reader_orientation.cpp")
target_sources(kobalt-desktop INTERFACE ${kobalt_widget_objects})
target_link_libraries(kobalt-desktop PUBLIC kobalt-core)
target_compile_options(kobalt-desktop PRIVATE -Wall -Wextra)
# A build from a linked Git worktree is a variant named after the worktree's
# folder. A variant has its own name, bundle identifier and profile, so it can
# run beside other builds, and it opens no file types, so macOS does not offer
# every branch build for EPUB files. Set KOBALT_MAC_VARIANT to an empty string
# to build the regular app from a worktree.
set(default_variant "")
if(EXISTS "${KOBALT_ROOT}/.git")
    execute_process(COMMAND git rev-parse --path-format=absolute --git-dir --git-common-dir
        WORKING_DIRECTORY "${KOBALT_ROOT}" OUTPUT_VARIABLE git_dirs OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
    string(REPLACE "\n" ";" git_dirs "${git_dirs}")
    list(GET git_dirs 0 git_dir)
    list(GET git_dirs 1 git_common_dir)
    if(NOT git_dir STREQUAL git_common_dir)
        get_filename_component(default_variant "${KOBALT_ROOT}" NAME)
    endif()
endif()
if(APPLE)
    set(variant_option KOBALT_MAC_VARIANT)
else()
    set(variant_option KOBALT_LINUX_VARIANT)
endif()
set(${variant_option} "${default_variant}" CACHE STRING "Name of a side-by-side desktop development build; empty for the regular app")
set(desktop_variant "${${variant_option}}")
if(NOT desktop_variant MATCHES "^[A-Za-z0-9-]*$")
    message(FATAL_ERROR "${variant_option} may only hold letters, digits and hyphens.")
endif()
if(desktop_variant)
    set(KOBALT_BUNDLE_NAME "Kobalt (${desktop_variant})")
    set(KOBALT_BUNDLE_IDENTIFIER "com.nicoverbruggen.kobalt.desktop.variant.${desktop_variant}")
    set(KOBALT_PROFILE_NAME "Kobalt-${desktop_variant}")
    set(KOBALT_DOCUMENT_TYPES "")
else()
    set(KOBALT_BUNDLE_NAME "Kobalt")
    set(KOBALT_BUNDLE_IDENTIFIER "com.nicoverbruggen.kobalt.desktop")
    set(KOBALT_PROFILE_NAME "Kobalt")
    set(KOBALT_DOCUMENT_TYPES "<key>CFBundleDocumentTypes</key><array><dict>
        <key>CFBundleTypeName</key><string>EPUB book</string>
        <key>CFBundleTypeRole</key><string>Viewer</string>
        <key>LSHandlerRank</key><string>Alternate</string>
        <key>LSItemContentTypes</key><array><string>org.idpf.epub-container</string></array>
    </dict></array>")
endif()
message(STATUS "Desktop app: ${KOBALT_BUNDLE_NAME}, ${KOBALT_BUNDLE_IDENTIFIER}")
add_executable(Kobalt "${host_dir}/main.cpp" "${host_dir}/screen_route.cpp")
if(APPLE)
    set_target_properties(Kobalt PROPERTIES MACOSX_BUNDLE ON)
    set(runtime_asset_path "../Resources/assets")
else()
    set(runtime_asset_path "assets/runtime")
endif()
target_link_libraries(Kobalt PRIVATE kobalt-desktop kobalt-core)
# The profile folder under Application Support follows the application name.
target_compile_definitions(Kobalt PRIVATE KOBALT_PROFILE_NAME="${KOBALT_PROFILE_NAME}"
    KOBALT_RUNTIME_ASSET_PATH="${runtime_asset_path}"
    KOBALT_PREVIEW_BOOK="${KOBALT_ROOT}/tests/fixtures/trevelyans-type-tester.kepub.epub")
set_target_properties(Kobalt PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    MACOSX_BUNDLE_INFO_PLIST "${host_dir}/Info.plist.in")
set(resources "${KOBALT_ROOT}/assets")
qt_add_resources(kobalt-desktop desktop_artwork PREFIX "/desktop" BASE "${resources}" FILES "${resources}/kobalt-android.svg")
qt_add_resources(kobalt-desktop notices PREFIX "/kobalt" BASE "${kobalt_notice_base}" FILES ${kobalt_notice_resources})
if(APPLE)
    set(bundle_assets "${CMAKE_CURRENT_BINARY_DIR}/Kobalt.app/Contents/Resources/assets")
    add_custom_command(OUTPUT "${bundle_assets}/manifest.json"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${bundle_assets}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${KOBALT_ASSETS}" "${bundle_assets}"
        DEPENDS ${KOBALT_ASSET_INPUTS}
        VERBATIM)
    add_custom_target(kobalt-runtime-assets DEPENDS "${bundle_assets}/manifest.json")
    add_dependencies(Kobalt kobalt-runtime-assets)

    # The app icon uses the reader's own SVG library, so it needs no other image tools.
    add_executable(kobalt-icon "${host_dir}/icon.cpp")
    target_include_directories(kobalt-icon SYSTEM PRIVATE "${KOBALT_TEST_DEPENDENCIES}/include")
    target_link_libraries(kobalt-icon PRIVATE Qt6::Gui "${KOBALT_TEST_DEPENDENCIES}/lib/liblunasvg.a")
    set(app_iconset "${CMAKE_CURRENT_BINARY_DIR}/Kobalt.iconset")
    set(app_icon "${CMAKE_CURRENT_BINARY_DIR}/Kobalt.app/Contents/Resources/Kobalt.icns")
    add_custom_command(OUTPUT "${app_icon}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/Kobalt.app/Contents/Resources"
        COMMAND kobalt-icon "${resources}/kobalt-mac.svg" "${app_iconset}"
        COMMAND iconutil -c icns -o "${app_icon}" "${app_iconset}"
        DEPENDS kobalt-icon "${resources}/kobalt-mac.svg"
        VERBATIM)
    add_custom_target(kobalt-app-icon DEPENDS "${app_icon}")
    add_dependencies(Kobalt kobalt-app-icon)
endif()

# Explicit compatibility checks do not run during ordinary desktop builds.
add_custom_target(kobo-checks
    COMMAND "${CMAKE_COMMAND}" -E env "CMAKE_COMMAND=${CMAKE_COMMAND}" "KOBALT_CHECK_SOURCE_ROOT=${KOBALT_ROOT}"
        bash "${KOBALT_ROOT}/cmake/kobo/build.sh" qt5 --check
    COMMAND "${CMAKE_COMMAND}" -E env "CMAKE_COMMAND=${CMAKE_COMMAND}" "KOBALT_CHECK_SOURCE_ROOT=${KOBALT_ROOT}"
        bash "${KOBALT_ROOT}/cmake/kobo/build.sh" qt6 --check
    WORKING_DIRECTORY "${KOBALT_ROOT}" USES_TERMINAL VERBATIM)

# Compares two release-evaluation runs; see doc/release-evaluation.md.
add_executable(kobalt-eval-compare EXCLUDE_FROM_ALL "${KOBALT_ROOT}/tools/eval/compare.cpp")
target_link_libraries(kobalt-eval-compare PRIVATE Qt6::Gui)

if(BUILD_TESTING)
    include("${KOBALT_ROOT}/tests/CMakeLists.txt")
endif()

# Optional out-of-tree add-ons, such as extra checks kept in another
# repository. Each folder is added after the public targets, so it can link
# them and inherit their dependencies. Empty by default.
set(KOBALT_ADDON_DIRS "" CACHE STRING "Folders with a CMakeLists.txt to add after the public targets")
if(BUILD_TESTING)
    set(addon_index 0)
    foreach(addon IN LISTS KOBALT_ADDON_DIRS)
        if(NOT EXISTS "${addon}/CMakeLists.txt")
            message(FATAL_ERROR "KOBALT_ADDON_DIRS names a folder without CMakeLists.txt: ${addon}")
        endif()
        add_subdirectory("${addon}" "${CMAKE_CURRENT_BINARY_DIR}/addons/${addon_index}")
        math(EXPR addon_index "${addon_index} + 1")
    endforeach()
endif()
