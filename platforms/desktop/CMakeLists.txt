cmake_minimum_required(VERSION 3.22)
project(Kobalt LANGUAGES C CXX)
get_filename_component(KOBALT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include(../build-config.cmake)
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

include("${KOBALT_ROOT}/dependencies/cache.cmake")
kobalt_dependencies()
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
option(KOBALT_SANITIZE "Check desktop memory accesses and C++ object lifetimes" OFF)
include("${KOBALT_ROOT}/dependencies/local-engine.cmake")
# The engine build reads KOBALT_SANITIZE and adds the same address and division checks.
kobalt_local_engine()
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

file(READ "${KOBALT_ASSETS}/manifest.json" assets)
string(JSON KOBALT_VERSION GET "${assets}" version)
string(JSON count LENGTH "${assets}" files)
math(EXPR last "${count} - 1")
foreach(index RANGE ${last})
    string(JSON name GET "${assets}" files ${index} path)
    if(IS_ABSOLUTE "${name}" OR name MATCHES "(^|/)\\.\\.(/|$)")
        message(FATAL_ERROR "Invalid asset path: ${name}")
    endif()
    string(JSON expected GET "${assets}" files ${index} sha256)
    file(SHA256 "${KOBALT_ASSETS}/${name}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Prepared runtime asset changed: ${name}")
    endif()
endforeach()
string(REGEX REPLACE "^v([0-9]+\\.[0-9]+(\\.[0-9]+)?).*$" "\\1" KOBALT_BUNDLE_VERSION "${KOBALT_VERSION}")

set(source "${KOBALT_ROOT}/src")
# The generated engine headers, the cache policy, the annotation storage
# default, kobalt_shared_definitions and kobalt_notice_resources.
include("${KOBALT_ROOT}/platforms/shared-inputs.cmake")
include("${KOBALT_ROOT}/platforms/source-info.cmake")
kobalt_desktop_build_info("${KOBALT_ROOT}")

# Keep portable objects separate so UI edits do not relink standalone checks.
file(GLOB_RECURSE shared CONFIGURE_DEPENDS
    "${source}/dictionaries/*.cpp" "${source}/engine/*.cpp"
    "${source}/library/*.cpp" "${source}/render/*.cpp"
    "${source}/reading/*.cpp" "${source}/storage/*.cpp" "${source}/sync/*.cpp")
# The rendering library has its own target and compiler options.
list(FILTER shared EXCLUDE REGEX "/src/engine/blaze/")
file(GLOB_RECURSE engine_adapter CONFIGURE_DEPENDS "${source}/engine/blaze/adapter/*.cpp")
list(APPEND shared ${engine_adapter})
add_library(kobalt-core OBJECT ${shared} display.cpp ../standalone/native_image.cpp
    "${source}/platform/qt/export_file.cpp"
    "${source}/platform/posix/diagnostics.cpp"
    "${source}/assets/assets.cpp" "${source}/assets/bundled_fonts.cpp" "${source}/assets/font_catalog.cpp"
    "${source}/assets/system_fonts.cpp"
    "${source}/support/diagnostics.cpp" "${source}/support/main_thread.cpp"
    "${source}/publication/publication.cpp" "${source}/publication/zip_resource.cpp"
    "${source}/publication/zip_resource_file.cpp"
    "${source}/publication/resource_cache.cpp" "${source}/publication/local_resources.cpp"
    "${source}/publication/image_policy.cpp"
    "${source}/publication/native_resources.cpp" "${source}/publication/resource_server.cpp"
    "${source}/publication/page_estimate.cpp")
add_dependencies(kobalt-core kobalt-build-info)
target_include_directories(kobalt-core PUBLIC "${KOBALT_ROOT}" "${source}" "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(kobalt-core SYSTEM PUBLIC
    "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${KOBALT_TEST_DEPENDENCIES}/include" "${KOBALT_TEST_DEPENDENCIES}/include/harfbuzz"
    "${KOBALT_TEST_DEPENDENCIES}/include/freetype2" "${KOBALT_TEST_DEPENDENCIES}/include/fribidi"
    "${KOBALT_TEST_PNG_INCLUDE}")
# Each commit changes the nightly version. Only recompile sources that use it.
set(desktop_definitions ${kobalt_shared_definitions})
list(FILTER desktop_definitions EXCLUDE REGEX "^KOBALT_VERSION=")
target_compile_definitions(kobalt-core PUBLIC ${desktop_definitions})
set_property(SOURCE main.cpp window.cpp
    "${source}/app/about/about_page.cpp" "${source}/app/reader/window/reader_debug.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")
# The standalone sleep persistence test also compiles diagnostics without a version.
set_property(SOURCE "${source}/support/diagnostics.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
    "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,kobalt-core>:KOBALT_VERSION=\"${KOBALT_VERSION}\">")
if(APPLE)
    target_compile_definitions(kobalt-core PUBLIC fdatasync=fsync)
endif()
if(KOBALT_DESKTOP_SENSORS)
    target_link_libraries(kobalt-core PUBLIC Qt6::Sensors)
else()
    target_compile_definitions(kobalt-core PUBLIC KOBALT_NO_SENSORS)
endif()
target_compile_options(kobalt-core PRIVATE -Wall -Wextra)
if(TARGET kobalt-local-engine)
    add_dependencies(kobalt-core kobalt-local-engine)
endif()
target_link_libraries(kobalt-core PUBLIC Qt6::Widgets Qt6::Network Qt6::Sql
    "${CRENGINE_BUILD}/libcrengine.a"
    "${KOBALT_TEST_DEPENDENCIES}/lib/libharfbuzz.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libxxhash.a"
    "${KOBALT_TEST_DEPENDENCIES}/lib/libutf8proc.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libjpeg.a"
    "${KOBALT_TEST_DEPENDENCIES}/lib/liblunasvg.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libfreetype.a"
    "${KOBALT_TEST_DEPENDENCIES}/lib/libbrotlidec.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libbrotlicommon.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libwebpdemux.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libwebpdecoder.a"
    "${KOBALT_TEST_DEPENDENCIES}/lib/libfribidi.a" "${KOBALT_TEST_DEPENDENCIES}/lib/libunibreak.a"
    "${KOBALT_TEST_PNG}" z)
# The engine and Qt must keep separate FreeType glyph implementations.
if(APPLE)
    target_link_options(kobalt-core INTERFACE "LINKER:-force_load,${KOBALT_TEST_DEPENDENCIES}/lib/libfreetype.a")
else()
    # Keep private static dependencies out of the executable dynamic symbol table,
    # so Qt and its plugins resolve their own font and image library symbols.
    target_link_options(kobalt-core INTERFACE "LINKER:--exclude-libs,ALL")
endif()
file(GLOB_RECURSE app_sources CONFIGURE_DEPENDS "${source}/app/*.cpp" "${source}/ui/*.cpp")
add_library(kobalt-desktop OBJECT ${app_sources}
    window.cpp services.cpp simulated_radios.cpp engine_monitor.cpp
    ../standalone/library_sleep_frame.cpp ../standalone/reader.cpp ../standalone/start_screen.cpp
    "${source}/platform/api/reader_orientation.cpp")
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
add_executable(Kobalt main.cpp screen_route.cpp)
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
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in")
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
    add_executable(kobalt-icon icon.cpp)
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
        bash "${KOBALT_ROOT}/platforms/kobo/build.sh" qt5 --check
    COMMAND "${CMAKE_COMMAND}" -E env "CMAKE_COMMAND=${CMAKE_COMMAND}" "KOBALT_CHECK_SOURCE_ROOT=${KOBALT_ROOT}"
        bash "${KOBALT_ROOT}/platforms/kobo/build.sh" qt6 --check
    WORKING_DIRECTORY "${KOBALT_ROOT}" USES_TERMINAL VERBATIM)

# Compares two release-evaluation runs; see doc/release-evaluation.md.
add_executable(kobalt-eval-compare EXCLUDE_FROM_ALL "${KOBALT_ROOT}/platforms/eval/compare.cpp")
target_link_libraries(kobalt-eval-compare PRIVATE Qt6::Gui)

if(BUILD_TESTING)
    add_test(NAME build.validationRecord COMMAND "${CMAKE_COMMAND}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${KOBALT_ROOT}/platforms/test-validation-record.cmake")
    set_tests_properties(build.validationRecord PROPERTIES LABELS "fast;build" TIMEOUT 60)
    add_test(NAME build.cachePolicy COMMAND "${CMAKE_COMMAND}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cache-policy-test"
        "-DPOLICY_FILE=${KOBALT_ROOT}/platforms/cache-policy.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test-cache-policy.cmake")
    set_tests_properties(build.cachePolicy PROPERTIES LABELS "fast;build" TIMEOUT 30)
    add_test(NAME build.dependencyCache COMMAND "${CMAKE_COMMAND}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/dependency-cache-test"
        "-DCACHE_SCRIPT=${KOBALT_ROOT}/dependencies/cache.cmake" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test-dependency-cache.cmake")
    set_tests_properties(build.dependencyCache PROPERTIES LABELS "fast;build" TIMEOUT 60)
    add_test(NAME build.strings COMMAND "${CMAKE_COMMAND}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/platforms/strings-test.cmake")
    set_tests_properties(build.strings PROPERTIES LABELS "fast;build" TIMEOUT 30)
    add_test(NAME build.sourceChecks COMMAND "${CMAKE_COMMAND}"
        "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/platforms/checks/source-checks-test.cmake")
    set_tests_properties(build.sourceChecks PROPERTIES LABELS "fast;build" TIMEOUT 30)
    add_test(NAME build.screenshotBooks COMMAND "${CMAKE_COMMAND}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/screenshot-book-test"
        "-DPREPARE_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/prepare-screenshot-books.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test-screenshot-books.cmake")
    set_tests_properties(build.screenshotBooks PROPERTIES LABELS "fast;build" TIMEOUT 30)
    add_test(NAME build.loadLock COMMAND "${CMAKE_COMMAND}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/load-lock-test"
        "-DLOAD_LOCK=${KOBALT_ROOT}/platforms/load-lock.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test-load-lock.cmake")
    set_tests_properties(build.loadLock PROPERTIES LABELS "fast;build" TIMEOUT 30)
    add_test(NAME build.cleanup COMMAND "${CMAKE_COMMAND}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cleanup-test"
        "-DCLEANUP=${KOBALT_ROOT}/platforms/cleanup.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test-cleanup.cmake")
    set_tests_properties(build.cleanup PROPERTIES LABELS "fast;build" TIMEOUT 30)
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
    # The Kobo tests also use the version through reader_environment.h.
    set_property(SOURCE
        "${KOBALT_ROOT}/platforms/android/assets.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/crash_reports.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/home_sleep_screen.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/native_lifecycle.cpp"
        "${KOBALT_ROOT}/tests/desktop.cpp" "${KOBALT_ROOT}/tests/model/ui.cpp"
        "${KOBALT_ROOT}/tests/kobo_power_screen.cpp" "${KOBALT_ROOT}/tests/kobo_shutdown.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")
    # The hostile-host gallery holds Kobo's Large Print scale out as Kobo does.
    add_executable(kobalt-desktop-tests "${KOBALT_ROOT}/tests/desktop.cpp" "${source}/scenario/player.cpp"
        "${source}/scenario/resources.cpp" "${source}/scenario/files.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp")
    qt_add_resources(kobalt-desktop-tests "screenshot-gallery" PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES "${CMAKE_CURRENT_SOURCE_DIR}/screenshot-gallery.html")
    target_link_libraries(kobalt-desktop-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
    target_compile_definitions(kobalt-desktop-tests PRIVATE
        KOBALT_ACTIVITY_CALENDAR_COLORS=$<BOOL:${KOBALT_ACTIVITY_CALENDAR_COLORS}>
        KOBALT_TEST_SANITIZED=$<BOOL:${KOBALT_SANITIZE}>
        KOBALT_TEST_ASSETS="${KOBALT_ASSETS}" KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}" KOBALT_TEST_BOOK="${test_book}"
        KOBALT_TEST_CORPUS="${KOBALT_ROOT}/tests/fixtures/public-domain"
        KOBALT_SCREENSHOT_BOOKS="${KOBALT_ROOT}/build/screenshot-books"
        KOBALT_SCREENSHOT_REFERENCES="${KOBALT_ROOT}/tests/fixtures/screenshot-books.json"
        KOBALT_SOURCE_ROOT="${KOBALT_ROOT}" KOBALT_SCENARIOS="${KOBALT_ROOT}/platforms/eval/scenarios.json"
        KOBALT_TEST_VARIABLE_FONT="${test_variable_font}" KOBALT_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-tmp")
    set(headless_environment "QT_QPA_PLATFORM=minimal:enable_fonts:freetype" "QT_STYLE_OVERRIDE=Fusion" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/test-tmp")
    foreach(check illustratedNavigation printedPageNavigation viewportTransition viewportChanges imageViewer pageAnimationCompatibility pageAnimationDarkMode lightGestureFeedback lightGestureUnavailable lightDarkModeShortcut settingsDisableWarmthSwipes lightGestureFeedbackPersistence lightSwipeLimits annotationDefaultView galleryWorkerFailure galleryIntegrity sameProcessReadersDoNotRecoverEachOther standaloneReopensParsedBook openingProgressStages standaloneOpeningPassageFollowsRequest standaloneHistorySourceKeys verticalJustification startup settingsKeepIndependentMargins settingsKeepPendingLibrarySort libraryOnboarding libraryAbout reading restartFinishedBooks errors formattingWarning memoryLimitWarning diagnostics storageDiagnostics scenarioCacheRemoval scenarioResultFile timingEvents features stylesheet bookmarks pinnedBookmarks customPinnedBookmarks resourceFolders bookmarkMerge annotations annotationImmediatelySaveHighlight annotationModeFeedback annotationSelection annotationNotes quickAnnotations coordinateProbeSerialization annotationGripMenus annotationPageEndMenu annotationCrossPageDrag selectionCrossPageDrag annotationCrossPageOverlap annotationOverlap touchCursor touchCursorOutsideReader links inpageFootnotes footnoteHitTargets footnoteHighlightShapes footnoteRevealTarget revealedLinkPress linkDiscoveryStrip directLinkFeedback tappableLinks bookmarkCornerLinks
            settingsTextPreviewPages settingsTextSizeDialog settingsDisplayOnePage settingsModesRow settingsModesFeedback settingsModesRotation settingsZenLayoutsKept directOpeningWaitsForPaint softwarePageAnimations annotationSectionBoundary themeChanges settingsLazyPages settingsPlainChecks settingsSectionCaptions hybridCountsPages hybridColumnPairs hybridSearchPages hybridNavigateHandoff hybridReopensCounted hybridFooterAfterMarginReflow engineMonitor engineMonitorSlowdown engineMonitorReading fastLocateText fastKosyncChoice fastConsecutiveChapterJumps fastFirstNavigateJump backgroundStyleSamplesYieldToReader fastSavedLists fastBookEnd fastProgressSurfaces settingsRendering percentageFormat headerFooterSizes menuBookProgress headerFooterProgressTop headerFooterTicksHybrid headerFooterTicksNested headerFooterTicksMainText headerFooterChapterOpening headerFooterChapterMode headerFooterBookStatus menuCountsPagesWithoutTurn headerFooterChapterCountsWithoutMenu headerFooterCountsWithoutTurn headerFooterSheetHidesWithLayout batteryPercentageOnly headerFooterDismissal settings settingsOpeningCover settingsSleepPrivacy sleepRandomStatusSelection settingsStandby settingsAutomaticOpening settingsAndroidBrightness settingsZenPage settingsFeatures settingsDebugMode settingsFeatureLists settingsZenMode settingsStylingSamples settingsCloseFonts settingsRestorePresets settingsRestoreBook settingsRestoreBookLast settingsPausedPresetCaption themeApplyProgress settingsTextPresetTileCrop settingsTextPresetGallery settingsQuickTextPreset settingsTextPresetLatestChoice settingsTextPresetName settingsTextPresetLandscape settingChangesLogged publisherFontDefault fontPagingClearsCaptions interfaceFontSizeLimit kfFontVariants advancedText globalLayout columns fullWidthPanels dictionarySafeArea dictionaryReadingCards dictionaryRedraw dictionaryAppearance dictionaryEditing dictionaryVerticalJapaneseLookup dictionaryNestedLookup searchScopeAfterNavigation dictionaryBookSearch dictionaryBookSearchUnicode savedWords savedWordsLayout savedWordsRotation dictionaryDismissal standbyWaitsForQueuedWrites opticalSize phoneFrame bookmarkRibbonSafeArea desktopProfileReset desktopControls deviceZoom openingFollowsPreviewScale liveTextSize liveTextSizeRepeated liveTextSizeDeferred liveTextSizeKeepsTextTabFont liveTextSizeDropped liveTextSizeRestoreDefaults liveTextSizeReplayedState liveTextSizeOneFrame liveTextSizeSleepBeforeRebuild liveTextSizeCancelled liveTextSizeRows liveTextSizeStripsFit liveTextSizeLegacyOption readerWindowFlags preparedReaderPanels preparedPanelsOpen preparedPanelsAfterTextSize abandonedReload deviceEmulation refreshPreview navigation swipeChoices pageSwipes menuGesture menuGestureTapZones buttonMapping buttonMappingActions buttonMappingFollowsRotation buttonMappingUnavailable largeToc chapterGroups contentsReturn mainTextBoundaries mainTextChapterAnchors mainTextSplitChapterEnd mainTextHybridRanges graphMode activity activityVisibility defaultIconTheme androidColorSchemes zenToolbarIconStyle prototypeThemeKeys activityCalendarDisplay activityCopyNavigation activityAuthorCaption activityChartLabels activityDelete settingsChoicePopupDismissal largeInterfaceScale largeInterfaceScaleLongExit bookmarkReturn booxMenuDismissalRefresh booxRetirementFrame annotationTwoFingerTapConsumesWholeSequence annotationRightClickRejectsChords library libraryTextInheritance libraryGridRows libraryHold libraryScanningCaption libraryAtStart)
        set(lane fast)
        if(check MATCHES "^(directOpeningWaitsForPaint|preparedReaderPanels|preparedPanelsOpen|preparedPanelsAfterTextSize|fastLocateText|fastKosyncChoice|hybridCountsPages|hybridColumnPairs|hybridSearchPages|hybridNavigateHandoff|hybridReopensCounted|hybridFooterAfterMarginReflow|fastSavedLists|fastBookEnd|fastProgressSurfaces|settingsRendering|settingsQuickTextPreset|headerFooterChapterMode|headerFooterTicksHybrid|headerFooterBookStatus|menuCountsPagesWithoutTurn|headerFooterChapterCountsWithoutMenu|headerFooterCountsWithoutTurn|themeChanges|settingsSectionCaptions|settingsOpeningCover|settingsStylingSamples|settingsTextPresetGallery|settingsTextPresetName|settingsTextPresetLandscape|imageViewer|deviceEmulation|refreshPreview|pageAnimationCompatibility|pageAnimationDarkMode|lightGestureFeedback|lightGestureUnavailable|lightDarkModeShortcut|lightGestureFeedbackPersistence|lightSwipeLimits|annotationDefaultView|sameProcessReadersDoNotRecoverEachOther|standaloneReopensParsedBook|standaloneOpeningPassageFollowsRequest|standaloneHistorySourceKeys|verticalJustification|features|diagnostics|stylesheet|bookmarks|pinnedBookmarks|customPinnedBookmarks|resourceFolders|bookmarkMerge|annotations|annotationImmediatelySaveHighlight|annotationModeFeedback|annotationSelection|annotationNotes|quickAnnotations|coordinateProbeSerialization|annotationGripMenus|annotationPageEndMenu|annotationCrossPageDrag|softwarePageAnimations|annotationSectionBoundary|selectionCrossPageDrag|annotationCrossPageOverlap|annotationOverlap|touchCursor|touchCursorOutsideReader|links|inpageFootnotes|tappableLinks|bookmarkCornerLinks|headerFooterSizes|menuBookProgress|percentageFormat|batteryPercentageOnly|headerFooterDismissal|settings|settingsSleepPrivacy|publisherFontDefault|fontPagingClearsCaptions|advancedText|globalLayout|columns|fullWidthPanels|dictionarySafeArea|dictionaryRedraw|dictionaryAppearance|dictionaryEditing|dictionaryVerticalJapaneseLookup|dictionaryNestedLookup|dictionaryBookSearch|dictionaryBookSearchUnicode|savedWords(Layout|Rotation)?|dictionaryDismissal|opticalSize|bookmarkRibbonSafeArea|desktopControls|navigation|swipeChoices|pageSwipes|menuGesture|menuGestureTapZones|buttonMapping|buttonMappingActions|buttonMappingFollowsRotation|buttonMappingUnavailable|largeToc|chapterGroups|mainTextBoundaries|mainTextChapterAnchors|mainTextSplitChapterEnd|mainTextHybridRanges|graphMode|settingsChoicePopupDismissal|largeInterfaceScale|largeInterfaceScaleLongExit|bookmarkReturn|booxMenuDismissalRefresh|booxRetirementFrame|library|libraryTextInheritance|libraryGridRows|libraryHold|libraryScanningCaption|libraryAtStart)$")
            set(lane integration)
        endif()
        set(test_timeout 30)
        if(lane STREQUAL "integration")
            # Allow the full viewport/theme matrix, selected at test runtime.
            set(test_timeout 300)
        elseif(KOBALT_SANITIZE AND check STREQUAL "reading")
            # Instrumented rendering can exceed the normal deadline.
            set(test_timeout 300)
        endif()
        math(EXPR ctest_timeout "${test_timeout} + 5")
        set(modes default)
        if(check MATCHES "^(settingsTextPresetLatestChoice|advancedText|globalLayout|columns|publisherFontDefault|opticalSize)$")
            list(APPEND modes fast hybrid)
        elseif(check MATCHES "^(contentsReturn|customPinnedBookmarks|features|links|pinnedBookmarks|reading)$")
            list(APPEND modes hybrid)
        endif()
        foreach(mode IN LISTS modes)
            set(name desktop.${check})
            set(environment "${headless_environment}")
            if(NOT mode STREQUAL "default")
                string(APPEND name ".${mode}")
                if(mode STREQUAL "hybrid")
                    list(APPEND environment "KOBALT_CHAPTER_MODE=2")
                else()
                    list(APPEND environment "KOBALT_CHAPTER_MODE=1")
                endif()
            endif()
            add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}"
                "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=${check}"
                "-DTEST_TIMEOUT=${test_timeout}"
                "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
            set_tests_properties(${name} PROPERTIES ENVIRONMENT "${environment}"
                LABELS "desktop;${lane}" TIMEOUT ${ctest_timeout})
        endforeach()
    endforeach()
    add_test(NAME desktop.primaryViews COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--light-tests"
        "-DTEST_TIMEOUT=300" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(desktop.primaryViews PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;light" TIMEOUT 305)
    add_test(NAME desktop.syncChoiceView COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--screen-tests;syncChoiceView"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(desktop.syncChoiceView PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;fast" TIMEOUT 35)
    add_test(NAME desktop.kosyncChoice COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--screen-tests;kosyncChoice"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(desktop.kosyncChoice PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;integration" TIMEOUT 125)
    # The device checks of the scenario file, through the same player that
    # runs them on a Kobo. A failed check fails the test.
    add_test(NAME desktop.deviceChecks COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
        "-DTEST_ARGUMENTS=--perf;${CMAKE_CURRENT_BINARY_DIR}/test-tmp/device-checks.json"
        "-DTEST_TIMEOUT=300" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(desktop.deviceChecks PROPERTIES
        ENVIRONMENT "${headless_environment};KOBALT_PERF_FILTER=check.;KOBALT_PERF_REPETITIONS=5"
        LABELS "desktop;integration" TIMEOUT 305)
    foreach(check startup reading errors storageDiagnostics galleryIntegrity galleryWorkerFailure)
        set_property(TEST desktop.${check} APPEND PROPERTY LABELS light)
    endforeach()
    foreach(profile 300-light 300-dark 0-light 0-dark)
        add_test(NAME desktop.wordSelection.${profile} COMMAND "${CMAKE_COMMAND}"
            "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=wordSelection:${profile}"
            "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
        set_tests_properties(desktop.wordSelection.${profile} PROPERTIES ENVIRONMENT "${headless_environment}"
            LABELS "desktop;integration" TIMEOUT 125)
    endforeach()
    add_test(NAME desktop.libraryPageButtons COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=libraryPageButtons"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(desktop.libraryPageButtons PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;integration" TIMEOUT 125)
    foreach(view dictionary dictionary-choices footnote settings settings-fonts reading-fonts stats fields chapters
            bookmarks search acknowledgments license downloaded-dictionaries blocked-modal)
        add_test(NAME desktop.hardwarePageButtons.${view} COMMAND "${CMAKE_COMMAND}"
            "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=hardwarePageButtons:${view}"
            "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
        set_tests_properties(desktop.hardwarePageButtons.${view} PROPERTIES ENVIRONMENT "${headless_environment}"
            LABELS "desktop;integration" TIMEOUT 125)
    endforeach()
    add_library(kobalt-reader-inputs OBJECT "${KOBALT_ROOT}/tests/support/reader_inputs.cpp")
    set_target_properties(kobalt-reader-inputs PROPERTIES AUTOMOC OFF)
    target_compile_options(kobalt-reader-inputs PRIVATE -Wall -Wextra -Werror)
    target_compile_definitions(kobalt-reader-inputs PRIVATE
        KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}" KOBALT_VERSION="${KOBALT_VERSION}")
    target_link_libraries(kobalt-reader-inputs PRIVATE kobalt-core)
    # Archive the existing objects so each standalone check links only the
    # production objects it uses, without compiling another implementation.
    add_library(kobalt-regression-runtime STATIC "${KOBALT_ROOT}/platforms/kobo/common/standby_diagnostics.cpp")
    set_target_properties(kobalt-regression-runtime PROPERTIES AUTOMOC OFF)
    target_link_libraries(kobalt-regression-runtime PUBLIC kobalt-core PRIVATE kobalt-reader-inputs)
    add_custom_target(kobalt-tests DEPENDS kobalt-desktop-tests kobalt-eval-compare)
    add_executable(kobalt-startup-recovery-tests "${KOBALT_ROOT}/tests/startup_recovery.c"
        "${KOBALT_ROOT}/platforms/kobo/common/startup_recovery.c")
    set_target_properties(kobalt-startup-recovery-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-startup-recovery-tests PRIVATE "${KOBALT_ROOT}")
    target_compile_options(kobalt-startup-recovery-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-startup-recovery-tests)
    add_test(NAME platform.startup-recovery COMMAND kobalt-startup-recovery-tests)
    set_tests_properties(platform.startup-recovery PROPERTIES LABELS "platform" TIMEOUT 30)
    add_executable(kobalt-native-startup-wait-tests "${KOBALT_ROOT}/tests/native_startup_wait.cpp")
    set_target_properties(kobalt-native-startup-wait-tests PROPERTIES AUTOMOC OFF)
    target_include_directories(kobalt-native-startup-wait-tests PRIVATE "${KOBALT_ROOT}")
    target_compile_options(kobalt-native-startup-wait-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-native-startup-wait-tests)
    add_test(NAME platform.native-startup-wait COMMAND kobalt-native-startup-wait-tests)
    set_tests_properties(platform.native-startup-wait PROPERTIES LABELS "platform" TIMEOUT 30)
    add_test(NAME build.eval-device-outcomes COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
        "-DTEST_ARGUMENTS=-DCOMPARE=$<TARGET_FILE:kobalt-eval-compare>;-P;${KOBALT_ROOT}/tests/eval_device_outcomes.cmake"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(build.eval-device-outcomes PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "build;fast" TIMEOUT 35)
    add_test(NAME build.eval-resource-gate COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=${CMAKE_COMMAND}"
        "-DTEST_ARGUMENTS=-DCOMPARE=$<TARGET_FILE:kobalt-eval-compare>;-DCONFIG=${KOBALT_ROOT}/platforms/eval/eval.json;-P;${KOBALT_ROOT}/tests/eval_resource_gate.cmake"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(build.eval-resource-gate PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "build;fast" TIMEOUT 35)
    add_custom_target(kobalt-fast-tests DEPENDS kobalt-desktop-tests kobalt-eval-compare)
    add_executable(kobalt-reader-lifecycle-tests "${KOBALT_ROOT}/tests/reader_lifecycle.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/sync_exclusion.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/engine_positions.cpp")
    target_link_libraries(kobalt-reader-lifecycle-tests PRIVATE kobalt-desktop kobalt-core kobalt-reader-inputs
        Qt6::Test Qt6::GuiPrivate)
    target_include_directories(kobalt-reader-lifecycle-tests PRIVATE "${KOBALT_ROOT}/tests")
    target_compile_options(kobalt-reader-lifecycle-tests PRIVATE -Wall -Wextra -Werror)
    target_compile_definitions(kobalt-reader-lifecycle-tests PRIVATE
        KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}" KOBALT_TEST_BOOK="${test_book}"
        KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}"
        KOBALT_FONT_DIRECTORY="${KOBALT_ASSETS}/fonts" KOBALT_INSTALLED_FONTS)
    add_dependencies(kobalt-tests kobalt-reader-lifecycle-tests)
    function(kobalt_add_regression name executable arguments timeout labels)
        set(names "${name}")
        if(name MATCHES "^session[.]"
            OR name MATCHES "^engine[.](document-word-count|large-toc|links|search|source-index|word-selection)$"
            OR name MATCHES "^lifecycle[.](readingTimeStatsVisibility|readingTimeStatus)$"
            OR name STREQUAL "lifecycle.lightReplacesDefaultMenu"
            OR name STREQUAL "lifecycle.annotationFramesKeepFirstPaintComplete"
            OR name MATCHES "^lifecycle[.](pageButtonsAfterTouchUseDeliveryTime|pageFrameDuringHold|pageImageDuringHold|pageGestureBurstIgnoresRapidTurns|pageTurnTimingIgnoresNoopNavigation)$"
            OR name MATCHES "^lifecycle[.](closeWithPendingBookmark|sleepDuringTurnResumesReadingClock|pageTurnsResumeWhenReaderIsShownAfterSleep)$"
            OR name MATCHES "^lifecycle[.](readerUsesSelectedSleepScreen|sleepPrivateBookOverridesEveryDesign)$"
            OR name MATCHES "^lifecycle[.](finishChoiceSurvivesSleepAndRequiresActiveReader|finishPromptPersistence|progressPercentagesAgree)$"
            OR name MATCHES "^lifecycle[.](turnSkipsHiddenControls|uneditedPanelTransitions)$"
            OR name STREQUAL "lifecycle.nativeProgressWaitsForSleep"
            OR name STREQUAL "lifecycle.remoteKeyActivityRequiresActiveReading")
            list(APPEND names "${name}.hybrid")
        endif()
        math(EXPR ctest_timeout "${timeout} + 5")
        foreach(test IN LISTS names)
            add_test(NAME ${test} COMMAND "${CMAKE_COMMAND}"
                "-DTEST_EXECUTABLE=${executable}" "-DTEST_ARGUMENTS=${arguments}"
                "-DTEST_TIMEOUT=${timeout}" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
            set_tests_properties(${test} PROPERTIES ENVIRONMENT "${headless_environment}"
                LABELS "${labels}" TIMEOUT ${ctest_timeout})
            if(test MATCHES "[.]hybrid$")
                set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT KOBALT_CHAPTER_MODE=2)
            endif()
        endforeach()
    endfunction()
    foreach(check teardownRemovesApplicationFilter settingsTeardownReleasesConfirmation settingsStandaloneModeAsksBeforeRestart settingsChoiceSheetReusesRows settingsFontSheetReusesRows interfaceFontSections settingsChoiceFitsAfterResize appearancePreviewInterruptsEstimate appearanceTeardownStopsPanelCallbacks shutdownFinalSaveTimesOut
            backgroundWriteFailureRetriesWithoutCountingPause backgroundCheckpointStopsBeforeOtherCallbacks chargingCableReadingTime standaloneReadingHistory menuOverIllustration navigationDismissalWaitsForPanel uneditedPanelTransitions lightReplacesDefaultMenu appearanceApplyOnNavigation appearanceRelayoutPreservesPassage
            overflowClosesCurrentPanel appearanceSettingsRetainsDraft appearanceWriteFailureRetainsDraft
            appearanceSleepRetainsDraft appearanceFailedPreviewDismisses appearanceApplyFailureCanExit
            appearanceCloseDuringPreview appearanceSleepDuringFirstEdit appearanceDragsDuringPreview
            sleepDuringTurnResumesReadingClock pageTurnsResumeWhenReaderIsShownAfterSleep readerAsPageOfAnotherWindow sleepFinishesHighlightSave clockUpdatesOnlyReadingStrips clockStopsWhileReaderIsHidden preloadedBookOpensWithFreshHost closeWithPendingBookmark
            progressExitDuringSync slowCloseSave sleepCancelsPendingExit sleepOpeningSaveFailure preSleepCloseAcknowledgedAfterWake retryFailedSaveAfterWake hybridTurnPreparationDuringExit layoutTimeEndsWhenWholeBookIsReady closeWaitsForLocalSave closeRetriesRequiredNativeSaves closeRetriesBusyDatabase quitAfterFailedLocalSaveRetry closeWritesPositionBeforeNativeTime sleepWritesPositionBeforeNativeTime revokedNativeDrainRetainsLocalSave
            pageTurnTimingIgnoresNoopNavigation pageButtonsAfterTouchUseDeliveryTime pageFrameDuringHold pageImageDuringHold pageGestureBurstIgnoresRapidTurns exitThroughReaderAndReopen closeGuardUsesTapTime staleSearchReplyIgnored searchScopesAndPagination searchSurvivesReflow
            searchHighlightClearsOnReflow
            settingsOrientationHandoff exactRotationLock rotationRoundTripKeepsReadingResponsive sleepRequestFreezesOrientationBeforeHandoff closePublishesHeldOrientationBeforeBackgroundPaint
            closeRestoresOrientationBeforeBackgroundPaint rotationOwnership readerUsesSelectedSleepScreen
            closedReaderDoesNotSaveSleepScreen usbDoesNotSaveSleepScreen sleepScreenFollowsDecimalPercentages usbSavesBeforeReleaseWithinDeadline persistedSleepScreenRejectsStaleAndDamagedFrames
            homeSleepScreenUsesSelectedBook nativeOpeningStatus
            sleepPocketBookKeepsFirmwareArtwork sleepScreenUpdatesWhilePluggedIn sleepWidgetsKeepTimeAcrossSessionTimeout sleepWidgetsUseLocalDay sleepWidgetsUseSavedDay sleepPowerOffWithoutCoverKeepsDesign sleepRandomStatusUntilWake sleepCustomPowerOffUsesItsOwnLook sleepCustomPowerOffRedrawsItsWallpaper sleepCustomEditorShowsTheCover activityCoverReplacement sleepKobaltFolderStaysOutOfNickelLibrary sleepPrivateBookOverridesEveryDesign sleepPrivateBookRetainsNeutralFrameWhenHandoffFails sleepPrivatePreviewsHideBookPixels sleepPrivateBookCloseSavesAnonymousDesign sleepScreenDimsOnlyItsOwnedPage sleepTilesRepaintOnlyTheirArea sleepDesignsRepaintOnlyTheirStatus sleepPillOmitsUnknownProgress sleepMetadataStaysInsideItsLayout sleepTitlesRenderVietnamese sleepLetterPreservesLiteralPlaceholders sleepBackdropsUsePortrait sleepHandoffKeepsPortraitDirection sleepRefreshUsesDisplayedContent sleepClassifiesReaderOverlay
            sleepSnapshotMatchesTheDisplayedPage
            sleepSnapshotReplacesEachClockWithoutChangingTheReadingPage sleepTimeLeftUsesHoursAboveTwoHours sleepTimeLeftApproximate timeRemainingFormatShared
            sleepScreenDefaultsMigrateOnce sleepPngOverlaysUseEitherFolder sleepNativePreviewFollowsSettings sleepSettingsShowWhereToAddPngs sleepGalleryCancelsInterruptedPresses sleepGreetingEditor sleepOverlayUsesTheDimmedPage sleepCoverFitsWithoutCroppingOrDimming
            sleepCoverDecodingIsBoundedAndHonorsSourceCancellation wifiStatus readingTimeStatsVisibility readingTimeStatus cursorArrowsReachReaderEditors remoteKeyActivityRequiresActiveReading
            textPresetsWithoutOpeningWait preparedSettings settingsPageBindings settingsBindingBuildsAnotherPage closeWithoutWaitingForHost finishChoiceSurvivesSleepAndRequiresActiveReader finishPromptPersistence progressPercentagesAgree kosyncAccountGating kosyncSignInValidation kosyncOpening kosyncAutoApplyForward kosyncNetwork kosyncBackgroundWifi kosyncWifiRelease kosyncMoments minuteClock clockRestsWithoutConsumers clockAsksPaceForTimeLeft liveBatteryIndicators headerFooterSlotOptions turnSkipsHiddenControls idleTimers readerStandbySetting wifiPowerSaver wifiPowerSaverAtSleep kosyncManualToolbar kosyncManualConnection kosyncDialogResume kosyncInvalidPosition kosyncFailure kosyncMissingProgress kosyncMetadata kosyncPasswordSleep kosyncSleepSavesSyncTime kosyncPause kosyncFinal nativeProgressWaitsForSleep appearanceRetryCooldown closeWithUnusableSettings automaticUpdateOnOpen recoveryNoticeAfterFirstPage benchmarkNoticeAfterRun benchmarkChapterNavigation activityBatchesAndLowBattery shutdownFinalSave developmentOptions developmentStateReports annotationExportHandoff annotationExportOwnerDestruction
            progressChoiceKeepAndGo progressChoiceWaitsForSettings progressChoiceWaitsForBookmarks
            finishedSyncWithoutPositionKeepsLocalReading
            progressChoiceForOlderAlert progressChoiceUnavailablePosition progressStackBookmarkOnClose progressOpeningPreservesUnresolvedBookmark
            appearanceOpeningDoesNotRepaintToolbar annotationFramesKeepFirstPaintComplete annotationListResolvesPagesOnDemand)
        if(NOT KOBALT_DESKTOP_SENSORS AND check MATCHES "^(settingsOrientationHandoff|exactRotationLock|rotationRoundTripKeepsReadingResponsive|sleepRequestFreezesOrientationBeforeHandoff|closePublishesHeldOrientationBeforeBackgroundPaint)$")
            continue()
        endif()
        kobalt_add_regression(lifecycle.${check} "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
            "${check}" 120 "lifecycle;integration")
    endforeach()

    add_executable(kobalt-shutdown-tests "${KOBALT_ROOT}/tests/kobo_shutdown.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/startup_recovery.c"
        "${KOBALT_ROOT}/platforms/kobo/common/native_lifecycle.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/standby_input.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/screensaver_compatibility.cpp")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(kobalt-screensaver-loader-tests "${KOBALT_ROOT}/tests/screensaver_loader.cpp"
            "${KOBALT_ROOT}/platforms/kobo/common/screensaver_compatibility.cpp")
        target_include_directories(kobalt-screensaver-loader-tests PRIVATE "${KOBALT_ROOT}" "${KOBALT_ROOT}/src")
        target_link_libraries(kobalt-screensaver-loader-tests PRIVATE Qt6::Core ${CMAKE_DL_LIBS})
        target_link_options(kobalt-screensaver-loader-tests PRIVATE "-Wl,--wrap=dl_iterate_phdr,--wrap=dlopen")
        target_compile_options(kobalt-screensaver-loader-tests PRIVATE -Wall -Wextra -Werror)
        add_dependencies(kobalt-tests kobalt-screensaver-loader-tests)
        add_test(NAME platform.screensaver-loader COMMAND kobalt-screensaver-loader-tests)
        set_tests_properties(platform.screensaver-loader PROPERTIES LABELS "platform" TIMEOUT 30)
    endif()
    add_library(kobalt-screensaver-fixture SHARED "${KOBALT_ROOT}/tests/support/screensaver_fixture.cpp")
    target_include_directories(kobalt-screensaver-fixture PRIVATE "${KOBALT_ROOT}")
    target_compile_definitions(kobalt-shutdown-tests PRIVATE
        KOBALT_SCREENSAVER_FIXTURE="$<TARGET_FILE:kobalt-screensaver-fixture>" KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}")
    add_dependencies(kobalt-shutdown-tests kobalt-screensaver-fixture)
    set_target_properties(kobalt-shutdown-tests PROPERTIES ENABLE_EXPORTS ON)
    target_compile_definitions(kobalt-shutdown-tests PRIVATE KOBALT_CONFIG_DIR="." KOBALT_SYSTEM_FONT_DIRECTORY="")
    target_link_libraries(kobalt-shutdown-tests PRIVATE kobalt-desktop kobalt-regression-runtime Qt6::Test Qt6::GuiPrivate)
    target_compile_options(kobalt-shutdown-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-shutdown-tests)
    add_test(NAME platform.shutdown COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-shutdown-tests>"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(platform.shutdown PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "platform;integration" TIMEOUT 125)
    add_executable(kobalt-sleep-persistence-tests "${KOBALT_ROOT}/tests/sleep_persistence.cpp"
        "${source}/storage/sleep_snapshot.cpp" "${source}/support/main_thread.cpp"
        "${source}/support/diagnostics.cpp")
    target_include_directories(kobalt-sleep-persistence-tests PRIVATE "${source}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(kobalt-sleep-persistence-tests PRIVATE Qt6::Core Qt6::Gui)
    target_compile_options(kobalt-sleep-persistence-tests PRIVATE -Wall -Wextra -Werror)
    if(APPLE)
        target_compile_definitions(kobalt-sleep-persistence-tests PRIVATE fdatasync=fsync)
    endif()
    add_dependencies(kobalt-tests kobalt-sleep-persistence-tests)
    add_test(NAME platform.sleep-persistence COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-sleep-persistence-tests>"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(platform.sleep-persistence PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "platform;integration" TIMEOUT 35)
    add_executable(kobalt-scenario-sleep-tests "${KOBALT_ROOT}/tests/scenario_sleep.cpp"
        "${source}/scenario/player.cpp" "${source}/scenario/resources.cpp")
    target_include_directories(kobalt-scenario-sleep-tests PRIVATE "${source}")
    target_link_libraries(kobalt-scenario-sleep-tests PRIVATE Qt6::Widgets Qt6::GuiPrivate Qt6::Network)
    target_compile_options(kobalt-scenario-sleep-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-scenario-sleep-tests)
    add_test(NAME platform.scenario-sleep COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-scenario-sleep-tests>"
        "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(platform.scenario-sleep PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "platform;integration" TIMEOUT 35)
    add_executable(kobalt-power-screen-tests "${KOBALT_ROOT}/tests/kobo_power_screen.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/home_sleep_screen.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/kobalt_logo.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/window_presentation.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp")
    set_target_properties(kobalt-power-screen-tests PROPERTIES ENABLE_EXPORTS ON)
    target_compile_definitions(kobalt-power-screen-tests PRIVATE KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}"
        KOBALT_CONFIG_DIR="." KOBALT_SYSTEM_FONT_DIRECTORY="")
    target_link_libraries(kobalt-power-screen-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
    target_compile_options(kobalt-power-screen-tests PRIVATE -Wall -Wextra -Werror)
    add_dependencies(kobalt-tests kobalt-power-screen-tests)
    add_test(NAME platform.kobo-power-screen COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-power-screen-tests>"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
    set_tests_properties(platform.kobo-power-screen PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "platform;integration" TIMEOUT 125)
    # The Kobo update window and firmware 4's touch input are checked here too.
    add_executable(kobalt-reader-ui-tests "${KOBALT_ROOT}/tests/reader_ui.cpp"
        "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp"
        "${KOBALT_ROOT}/platforms/kobo/nickel-qt5/touch_input.cpp")
    # The firmware 4 adapter uses Qt 5's touch point API, which Qt 6 deprecates.
    set_source_files_properties("${KOBALT_ROOT}/platforms/kobo/nickel-qt5/touch_input.cpp"
        PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
    target_link_libraries(kobalt-reader-ui-tests PRIVATE kobalt-desktop kobalt-core kobalt-reader-inputs
        Qt6::Test Qt6::GuiPrivate)
    target_compile_options(kobalt-reader-ui-tests PRIVATE -Wall -Wextra -Werror)
    target_compile_definitions(kobalt-reader-ui-tests PRIVATE KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}")
    add_dependencies(kobalt-tests kobalt-reader-ui-tests)
    foreach(check widgetKeyboardEntry widgetKeyboardAccents widgetKeyboardLayouts widgetKeyboardCase widgetKeyboardLifetime
            pagedListSwipes pagedChapterGroups pagedSwipesRespectControls pagedFontSwipesKeepHolds
            pageTurnTapFilter pageTurnFilterSeparatesInputClocks holdSourceTime holdInvalidatedTarget holdInvalidationStopsTimer holdTimerDoesNotRepeatOnRelease fontHoldCancellation fontSelectionDoesNotToggle
            holdCallbackCanDeleteReader canvasPreservesTouchTime cancelledCanvasTouchRestoresSlider
            canvasCancellationCanDeleteTarget
            canvasCancellationKeepsReentrantGesture
            canvasReleaseCanDeleteWidgets
            canvasInputRespectsModalBarrier
            modalClosesOnBackdropOnly
            choiceSheetListFillsCard
            modalFitsCompletedContentsOnShow
            connectedModalFooter
            modalListDividers
            libraryActionButtons
            libraryPressKeepsBookIdentity
            libraryAbout libraryUpdateSettings updateWindowTakesTouch updateWindowKeepsLargePrintOut
            libraryFolderPicker
            libraryScanCaption
            libraryThemeSurface
            libraryCanvasFollowsViewport
            booxAppCanvases
            booxLibraryHandoff
            libraryOnboardingLayout
            libraryListFillsPage
            regularIconWeight
            annotationModeNotice
            continuationHintClears
            pageTurnFrames
            listPressFeedback
            optionAndSwatchPressFeedback
            annotationSwatchLabelsFit
            marksSortingAndAnnotationRows
            noteEditorPassageLines
            annotationDetailsOnlyLoadVisiblePage
            hidingSelectionMenuKeepsDamageCompact
            keyboardDamageStaysApartFromEditor
            delayedProgressPaintsAfterTheEventLoop
            progressPaintsOnlyChangedPixels
            openingProgressPaintsAfterTheEventLoop
            openingProgressStepsPaintAtOnce
            openingLogoLayout
            openingMessages
            openingHandoffLayout
            openingFirstPaintCallback
            openingLogoSplash
            openingCoverFirstFrame
            pagePaintsPaperAroundBody
            readingStripChangesLeaveBodyUnpainted
            landscapeStatsReturnKeepsDestination landscapeStatsReturnFitsTabLabels
            navigationPressKeepsDamageInItsTab
            navigationRefreshKeepsOverlayAndPanelPolicies
            paletteSwitchKeepsSheetColors
            chapterPageSurvivesLongTitles
            batteryTextAlignment
            annotationPaintPreservesText
            annotationDamageBatchesLogicalUpdate
            annotationFrameDamageJoinsRawDamage
            annotationContourKeepsParagraphGaps annotationHandlesDragAndCancel
            connectionsBusyState)
        add_test(NAME ui.${check} COMMAND "${CMAKE_COMMAND}"
            "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-reader-ui-tests>" "-DTEST_ARGUMENTS=${check}"
            "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake")
        set_tests_properties(ui.${check} PROPERTIES ENVIRONMENT "${headless_environment}"
            LABELS "ui;integration" TIMEOUT 125)
    endforeach()
    function(kobalt_regressions group)
        foreach(check IN LISTS ARGN)
            string(REPLACE "_" "-" name "${check}")
            add_executable(kobalt-${name}-tests "${KOBALT_ROOT}/tests/model/${check}.cpp")
            set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC OFF)
            target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/tests/support")
            target_compile_options(kobalt-${name}-tests PRIVATE -Wall -Wextra -Werror)
            # PlainArchive stands in for Nickel's archive in checks of the native resource path.
            if(check MATCHES "^(plain_archive|reading_book|bookmark_session|highlight_session|reader_session|chapter_parity)$")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/tests/support/plain_archive.cpp")
            endif()
            if(check STREQUAL "pocketbook_frontlight")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/frontlight.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}" "${KOBALT_ROOT}/tests/support/pocketbook")
                target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Core ${CMAKE_DL_LIBS})
                set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
            endif()
            if(check STREQUAL "pocketbook_color_refresh")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Gui)
            endif()
            if(check STREQUAL "pocketbook_sleep_art")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/sleep_art.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Gui)
            endif()
            if(check STREQUAL "pocketbook_home_progress")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/home_progress.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Sql)
            endif()
            if(check STREQUAL "kindle_network")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kindle/network.cpp"
                    "${KOBALT_ROOT}/platforms/kindle/properties.cpp")
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Network Qt6::Test)
            endif()
            if(check STREQUAL "pocketbook_network")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/network.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${KOBALT_ROOT}/tests/support/pocketbook")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Network)
            endif()
            if(check STREQUAL "pocketbook_associations")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/associations.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Core)
            elseif(check STREQUAL "native_sync_network")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/native_sync_network.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_sync_network.h"
                    "${KOBALT_ROOT}/platforms/kobo/common/window_presentation.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_wifi.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_wifi_power.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_wifi_power.h")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime kobalt-desktop kobalt-core Qt6::Widgets Qt6::Network)
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
            elseif(check STREQUAL "native_dialog_overlay")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/window_presentation.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core Qt6::Widgets Qt6::Test)
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
            elseif(check STREQUAL "native_progress")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/native_progress.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_progress.h")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
                target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Core)
                target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_READER_HARDWARE)
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
            elseif(check STREQUAL "native_lifecycle")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/native_lifecycle.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/standby_input.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/startup_recovery.c"
                    "${KOBALT_ROOT}/platforms/kobo/common/screensaver_compatibility.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_lifecycle.h")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Widgets Qt6::Sql Qt6::GuiPrivate)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_compile_definitions(kobalt-${name}-tests PRIVATE KOBALT_READER_HARDWARE
                    KOBALT_CONFIG_DIR="/unused" KOBALT_SYSTEM_FONT_DIRECTORY="/unused")
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
            elseif(check STREQUAL "nickel_authorization")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/nickel-qt5/native_authorization.cpp"
                    "${KOBALT_ROOT}/platforms/kobo/common/native_authorization.h")
                # The firmware 4 adapter uses Qt 5's meta type API, which Qt 6 deprecates.
                set_source_files_properties("${KOBALT_ROOT}/platforms/kobo/nickel-qt5/native_authorization.cpp"
                    PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
                # Compile the adapter's test hooks, which reader hardware builds leave out.
                target_compile_options(kobalt-${name}-tests PRIVATE -UKOBALT_READER_HARDWARE)
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Sql)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON ENABLE_EXPORTS ON)
            elseif(check STREQUAL "nickel_book_menu")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/book_menu.cpp")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::Widgets Qt6::Sql)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
            elseif(check STREQUAL "nickel_font_scale")
                # The scale holds Kobalt's style roots, which the looks set up.
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/native_font_scale.cpp")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core Qt6::Widgets)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}")
            elseif(check STREQUAL "touch_rotation")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/standby_input.cpp")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::GuiPrivate)
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
            elseif(check STREQUAL "standby_input" OR check STREQUAL "standby_diagnostics")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/standby_input.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-regression-runtime Qt6::GuiPrivate)
            elseif(check STREQUAL "pocketbook_orientation")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/pocketbook/orientation.cpp"
                    "${source}/platform/api/reader_orientation.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}" "${source}" "${KOBALT_ROOT}/tests/support/pocketbook")
                target_link_libraries(kobalt-${name}-tests PRIVATE Qt6::Gui Qt6::Sensors)
                set_target_properties(kobalt-${name}-tests PROPERTIES AUTOMOC ON)
            elseif(group STREQUAL "component")
                target_link_libraries(kobalt-${name}-tests PRIVATE kobalt-desktop kobalt-core kobalt-reader-inputs)
            elseif(check STREQUAL "reader_orientation")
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
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/android/assets.cpp")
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
            if(check MATCHES "^(search|reading_book|legacy_profiles)$")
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
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/nickel-qt5/touch_rotation.cpp")
            endif()
            if(check STREQUAL "crash_reports")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/crash_reports.cpp")
                target_include_directories(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}")
                # dladdr names the crashing test function only when it is exported.
                set_target_properties(kobalt-${name}-tests PROPERTIES ENABLE_EXPORTS ON)
            endif()
            if(check STREQUAL "reader")
                target_sources(kobalt-${name}-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/common/engine_positions.cpp"
                    "${KOBALT_ROOT}/platforms/pocketbook/positions.cpp")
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
            if(check STREQUAL "system_fonts")
                set(arguments "${KOBALT_ASSETS}/fonts/ebook-supplemental/NV_Bitter-Regular.ttf")
            endif()
            if(check STREQUAL "font_sources")
                set(arguments "${test_variable_font};${test_book}")
            endif()
            if(check STREQUAL "nickel_book_menu" OR check STREQUAL "alternate_layout")
                set(arguments "${test_book}")
            endif()
            set(test_timeout 120)
            if(lane STREQUAL "fast")
                set(test_timeout 30)
            endif()
            # The annotation database check makes hundreds of synced profile
            # writes, so a busy disk can stretch it past the fast lane's limit.
            if(check STREQUAL "annotation_database")
                set(test_timeout 120)
            endif()
            kobalt_add_regression(${group}.${name} "${executable}" "${arguments}" ${test_timeout} "${group};${lane}")
        endforeach()
    endfunction()
    kobalt_regressions(model storage_assets android_assets android_light profile_storage legacy_profiles record_writer main_thread reading_history bookmark_store custom_pins highlight_store annotation_database appearance_settings text_presets header_footer
        resource_cache reading_pace reading_speed engine_activity
        local_resources zip_resource diagnostics crash_reports dictionary_store image_damage page_pixels
        logical_word_counter brightness_gesture qt_compat page_refresh_regions screen_refresh plain_archive reading_progress
        library kosync sync_coordinator annotation_draft chapter_progress style_sample_cache preview_store save_wait saved_words reading_activity)
    kobalt_regressions(model font_axes touch_rotation)
    if(KOBALT_DESKTOP_SENSORS)
        kobalt_regressions(platform pocketbook_orientation)
    endif()
    kobalt_regressions(platform kindle_network pocketbook_associations pocketbook_color_refresh pocketbook_frontlight pocketbook_home_progress pocketbook_network pocketbook_sleep_art reader_orientation font_sources system_fonts nickel_dictionary_selection
        nickel_reading_pace_cache nickel_save_trace nickel_account nickel_authorization nickel_session_calls nickel_session_volume nickel_book_menu nickel_font_scale native_progress native_sync_network native_dialog_overlay native_lifecycle standby_input standby_diagnostics usb_removal page_transition_native page_animation)
    kobalt_regressions(engine epub_compatibility large_toc ncx_time_estimates vertical_spacing source_index location_round_trip engine_contract text_sample page_estimate layout_interrupt spine_window chapter_slices chapter_parity fast_surfaces fast_shaping columns advanced_text paragraph_spacing beautifier alignment indentation page_layout vertical_writing mathml line_breaking
        css_class_index compiled_hyphenation fallback_styles svg_limits svg_size image_proportions figure_layout whitespace links search word_selection reader publisher_markup local_reader document_word_count document_cache large_book_storage image_decode_cache spine_item_rows alternate_layout)
    kobalt_regressions(component ui acknowledgments kosync_ui)
    target_sources(kobalt-page-animation-tests PRIVATE "${KOBALT_ROOT}/platforms/kobo/display/page_animation.cpp")
    target_include_directories(kobalt-page-animation-tests PRIVATE "${KOBALT_ROOT}" "${source}")
    target_link_libraries(kobalt-ui-tests PRIVATE Qt6::GuiPrivate)
    target_link_libraries(kobalt-kosync-ui-tests PRIVATE Qt6::Test)
    kobalt_regressions(session reading_book bookmark_session highlight_session reader_session)
    kobalt_regressions(resource image_policy resource_provider)
    kobalt_regressions(corpus multilingual)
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
    # Each test gets one area label on top of its group and lane labels, so that
    # `ctest -L <area>` runs the checks for one feature area. Each area has a
    # file under doc/validation/, except `build`, which Building describes. The
    # first pattern that matches a test name gives its area. `-L` takes a
    # regular expression, so an area name must not contain another label, and
    # `light`, `fast` and `integration` must not appear in one because the lane
    # presets filter on them.
    set(kobalt_test_areas
        "gallery:^(build\\.screenshotBooks|desktop\\.(gallery.*|phoneFrame|primaryViews))$"
        "evaluation:^(build\\.(loadLock|eval-device-outcomes)|desktop\\.(scenarioCacheRemoval|scenarioResultFile|timingEvents|fastLocateText|deviceChecks)|platform\\.scenario-sleep|lifecycle\\.(benchmarkNoticeAfterRun|benchmarkChapterNavigation))$"
        "kosync:^(platform[.](kindle|pocketbook)-network|lifecycle\\.(kosync.*|wifi.*)|desktop\\.(fastKosyncChoice|kosyncChoice|syncChoiceView)|model\\.(kosync|sync-coordinator)|component\\.kosync-ui|platform\\.native-sync-network)$"
        "keyboard:^ui\\.widgetKeyboard.*$"
        "brightness:^(desktop\\.(lightGesture.*|lightSwipeLimits)|lifecycle\\.lightReplacesDefaultMenu|model\\.(brightness-gesture|android-light))$"
        "dictionary:^(desktop\\.(dictionary.*|savedWords(Layout|Rotation)?)|model\\.(dictionary-store|saved-words)|platform\\.nickel-dictionary-selection)$"
        "images:^(desktop\\.imageViewer|engine\\.(image-proportions|svg-limits|svg-size)|resource\\.image-policy)$"
        "viewport:^(platform\\.(reader|pocketbook)-orientation|desktop\\.(viewport.*|bookmarkRibbonSafeArea|fullWidthPanels)|engine\\.alternate-layout|lifecycle\\.(rotationOwnership|settingsOrientationHandoff|exactRotationLock|rotationRoundTripKeepsReadingResponsive|sleepRequestFreezesOrientationBeforeHandoff|close.*Orientation.*)|ui\\.libraryCanvasFollowsViewport|model\\.touch-rotation)$"
        "display:^(platform[.]pocketbook-(color-refresh|frontlight)|platform\\.page-(animation|transition-native)|desktop\\.(pageAnimationCompatibility|pageAnimationDarkMode|softwarePageAnimations|refreshPreview|boox.*)|ui\\.(pageTurnFrames|boox.*|libraryThemeSurface|.*Paints.*|openingFirstPaintCallback|openingProgressStepsPaintAtOnce|openingLogoSplash|openingCoverFirstFrame|openingLogoLayout|openingMessages|openingHandoffLayout|continuationHintClears|hidingSelectionMenuKeepsDamageCompact|keyboardDamageStaysApartFromEditor|landscapeStatsReturnKeepsDestination|landscapeStatsReturnFitsTabLabels|navigationPressKeepsDamageInItsTab|navigationRefreshKeepsOverlayAndPanelPolicies)|model\\.(screen-refresh|page-refresh-regions|image-damage|page-pixels)|lifecycle\\.(appearanceOpeningDoesNotRepaintToolbar|menuOverIllustration|navigationDismissalWaitsForPanel))$"
        "chrome:^(lifecycle\\.(readingTimeStatsVisibility|layoutTimeEndsWhenWholeBookIsReady|readingTimeStatus|liveBatteryIndicators|headerFooterSlotOptions|clock.*|minuteClock|idleTimers|timeRemainingFormatShared|exit.*|closeGuard.*)|model\\.header-footer|desktop\\.(headerFooter.*|menuBookProgress|menuCountsPagesWithoutTurn|percentageFormat|batteryPercentageOnly|largeInterfaceScale.*|desktopControls|deviceZoom|openingFollowsPreviewScale|liveTextSize|liveTextSizeRepeated|liveTextSizeDeferred|liveTextSizeKeepsTextTabFont|liveTextSizeDropped|liveTextSizeRestoreDefaults|liveTextSizeReplayedState|liveTextSizeOneFrame|liveTextSizeSleepBeforeRebuild|liveTextSizeCancelled|liveTextSizeRows|liveTextSizeStripsFit|liveTextSizeLegacyOption|prepared(ReaderPanels|Panels.*)|readerWindowFlags|abandonedReload)|ui\\.(chapterPageSurvivesLongTitles|batteryTextAlignment|readingStripChangesLeaveBodyUnpainted))$"
        "library:^(desktop\\.(library.*|resourceFolders|restartFinishedBooks)|ui\\.library.*|model\\.library)$"
        "input:^(ui\\.(paged.*|pageTurnTapFilter|pageTurnFilterSeparatesInputClocks|hold.*|fontHoldCancellation|canvas.*|cancelledCanvasTouchRestoresSlider|listPressFeedback|optionAndSwatchPressFeedback)|desktop\\.(navigation|swipeChoices|pageSwipes|menuGesture|menuGestureTapZones|buttonMapping|buttonMappingActions|buttonMappingFollowsRotation|buttonMappingUnavailable|largeToc|chapterGroups|contentsReturn|mainTextBoundaries|mainTextChapterAnchors|mainTextSplitChapterEnd|illustratedNavigation|printedPageNavigation|hardwarePageButtons\\..*|wordSelection\\..*|touchCursor.*|annotationTwoFingerTapConsumesWholeSequence|annotationRightClickRejectsChords)|lifecycle\\.(pageTurnTimingIgnoresNoopNavigation|pageButtonsAfterTouchUseDeliveryTime|pageFrameDuringHold|pageImageDuringHold|pageGestureBurstIgnoresRapidTurns|cursorArrowsReachReaderEditors|remoteKeyActivityRequiresActiveReading))$"
        "links:^(desktop\\.(searchScopeAfterNavigation|links|inpageFootnotes|footnote.*|revealedLinkPress|linkDiscoveryStrip|directLinkFeedback|tappableLinks|bookmarkCornerLinks)|engine\\.(links|search|word-selection)|lifecycle\\.(staleSearchReplyIgnored|searchScopesAndPagination|searchSurvivesReflow|searchHighlightClearsOnReflow))$"
        "annotations:^(desktop\\.(annotation.*|quickAnnotations|bookmark.*|fastSavedLists|pinnedBookmarks|customPinnedBookmarks|coordinateProbeSerialization|selectionCrossPageDrag)|ui\\.(annotation.*|noteEditor.*|marksSortingAndAnnotationRows)|lifecycle\\.(annotation.*|closeWithPendingBookmark)|model\\.(bookmark-store|custom-pins|highlight-store|annotation-database|annotation-draft)|session\\.(bookmark|highlight)-session|engine\\.source-index)$"
        "fonts:^(desktop\\.(publisherFontDefault|fontPagingClearsCaptions|interfaceFontSizeLimit|kfFontVariants|opticalSize)|ui\\.fontSelectionDoesNotToggle|model\\.font-axes|platform\\.(font-sources|system-fonts)|resource\\.resource-provider)$"
        "progress:^(platform[.]pocketbook-home-progress|desktop\\.(graphMode|activity.*|mainTextHybridRanges|fastBookEnd|fastFirstNavigateJump|fastProgressSurfaces|hybridCountsPages|hybridColumnPairs|hybridSearchPages|hybridNavigateHandoff|hybridReopensCounted|hybridFooterAfterMarginReflow)|lifecycle\\.(activityCoverReplacement|progress.*|hybridTurnPreparationDuringExit|finish.*|developmentOptions|nativeProgressWaitsForSleep)|model\\.(reading-activity|reading-pace|reading-speed|reading-progress|chapter-progress|logical-word-counter)|engine\\.(document-word-count|large-toc|ncx-time-estimates)|platform\\.(native-progress|nickel-reading-pace-cache))$"
        "storage:^(model\\.(storage-assets|android-assets|profile-storage|legacy-profiles|record-writer|main-thread|save-wait|reading-history)|session\\.reading-book|lifecycle\\.(closeWaitsFor.*|closeWritesPositionBeforeNativeTime|closeWithoutWaitingForHost|slowCloseSave|sleepCancelsPendingExit|preSleepCloseAcknowledgedAfterWake|retryFailedSaveAfterWake|closeRetriesRequiredNativeSaves|closeRetriesBusyDatabase|closeWithUnusableSettings|sleepWritesPositionBeforeNativeTime|background.*|chargingCableReadingTime|standaloneReadingHistory|revokedNativeDrainRetainsLocalSave|quitAfterFailedLocalSaveRetry|appearanceRetryCooldown|automaticUpdateOnOpen|recoveryNoticeAfterFirstPage|activityBatchesAndLowBattery)|desktop\\.(sameProcessReadersDoNotRecoverEachOther|settingsKeepIndependentMargins|standaloneHistorySourceKeys|desktopProfileReset)|platform\\.nickel-(event|reading)-save)$"
        "sleep:^(platform[.]pocketbook-sleep-art|lifecycle\\.(sleep.*|readerStandbySetting|readerUsesSelectedSleepScreen|closedReaderDoesNotSaveSleepScreen|usb.*|persistedSleepScreen.*|homeSleepScreen.*|pageTurnsResumeWhenReaderIsShownAfterSleep|shutdownFinalSave.*|teardownRemovesApplicationFilter)|platform\\.(shutdown|sleep-persistence|kobo-power-screen|usb-removal|native-lifecycle)|desktop\\.(deviceEmulation|sleepRandomStatusSelection|standbyWaitsForQueuedWrites)|model\\.engine-activity)$"
        "diagnostics:^(model\\.(diagnostics|crash-reports)|desktop\\.(engineMonitor|engineMonitorSlowdown|engineMonitorReading|fastConsecutiveChapterJumps|diagnostics|storageDiagnostics|settingChangesLogged)|lifecycle\\.developmentStateReports|platform\\.standby-(input|diagnostics))$"
        "kobo:^(platform\\.(startup-recovery|native-startup-wait|screensaver-loader|native-dialog-overlay|nickel-.*)|lifecycle\\.nativeOpeningStatus|model\\.qt-compat|ui\\.updateWindow.*)$"
        "settings:^(platform[.]pocketbook-associations|desktop\\.(settings.*|backgroundStyleSamplesYieldToReader|lightDarkModeShortcut|themeChanges|themeApplyProgress|defaultIconTheme|androidColorSchemes|zenToolbarIconStyle|prototypeThemeKeys)|lifecycle\\.(settingsTeardownReleasesConfirmation|settingsStandaloneModeAsksBeforeRestart|settingsChoiceSheetReusesRows|settingsFontSheetReusesRows|interfaceFontSections|settingsChoiceFitsAfterResize|appearance.*|textPresetsWithoutOpeningWait|preparedSettings|settingsPageBindings|settingsBindingBuildsAnotherPage|uneditedPanelTransitions|overflowClosesCurrentPanel|turnSkipsHiddenControls)|model\\.(appearance-settings|text-presets|style-sample-cache|preview-store)|component\\.(ui|acknowledgments)|ui\\.(regularIconWeight|connectedModalFooter|modalFitsCompletedContentsOnShow|modalListDividers|modalClosesOnBackdropOnly|choiceSheetListFillsCard|paletteSwitchKeepsSheetColors|connectionsBusyState))$"
        "layout:^(engine\\..*|corpus\\..*|desktop\\.(columns|globalLayout|advancedText|verticalJustification|stylesheet)|model\\.layout-(cache|compatibility))$"
        "reading:^(desktop\\.(startup|reading|directOpeningWaitsForPaint|openingProgressStages|standaloneReopensParsedBook|standaloneOpeningPassageFollowsRequest|errors|formattingWarning|memoryLimitWarning|features)|lifecycle\\.(preloadedBookOpensWithFreshHost|readerAsPageOfAnotherWindow)|ui\\.openingLogoLayout|session\\.reader-session|model\\.(local-resources|zip-resource|resource-cache|plain-archive))$"
        "build:^build\\..*$")
    get_property(registered_tests DIRECTORY PROPERTY TESTS)
    foreach(test IN LISTS registered_tests)
        set(test_area)
        string(REGEX REPLACE "[.](fast|hybrid)$" "" area_name "${test}")
        foreach(entry IN LISTS kobalt_test_areas)
            string(FIND "${entry}" ":" split)
            string(SUBSTRING "${entry}" 0 ${split} area)
            math(EXPR pattern_start "${split} + 1")
            string(SUBSTRING "${entry}" ${pattern_start} -1 pattern)
            if(area_name MATCHES "${pattern}")
                set(test_area ${area})
                break()
            endif()
        endforeach()
        if(NOT test_area)
            message(FATAL_ERROR "Test ${test} has no area label. Add it to kobalt_test_areas in "
                "platforms/desktop/CMakeLists.txt and give its test function a one-line comment that says what it checks.")
        endif()
        get_test_property(${test} LABELS labels)
        if("lifecycle" IN_LIST labels OR (test_area STREQUAL "annotations" AND "desktop" IN_LIST labels)
            OR test MATCHES "^(desktop[.](startup|reading)|ui[.]openingLogoSplash)$"
            OR area_name MATCHES "^session[.](highlight|reader)-session$"
            # These engine checks include cases that only an instrumented engine reports.
            OR test MATCHES "^engine[.](epub-compatibility|image-proportions|document-cache)$")
            set_property(TEST ${test} APPEND PROPERTY LABELS sanitize)
        endif()
        if(NOT test_area IN_LIST labels)
            set_property(TEST ${test} APPEND PROPERTY LABELS ${test_area})
        endif()
    endforeach()
    # A full capture that completes is recorded for the validation guard.
    # Captures filtered by KOBALT_GALLERY_SCENE or KOBALT_GALLERY_CASE are not.
    add_custom_target(screenshots
        COMMAND "${CMAKE_COMMAND}" -DMODE=begin "-DRUN=gallery:${KOBALT_DESKTOP_PLATFORM}"
            -P "${KOBALT_ROOT}/platforms/validation-record.cmake"
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${KOBALT_ROOT}/build/screenshot-books"
            "-DREFERENCES=${KOBALT_ROOT}/tests/fixtures/screenshot-books.json"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/prepare-screenshot-books.cmake"
        COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
            "-DTEST_ARGUMENTS=--screenshots;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}"
            "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=600"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake"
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
            -P "${CMAKE_CURRENT_SOURCE_DIR}/prepare-screenshot-books.cmake"
        COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=${perf_executable}"
            "-DTEST_ARGUMENTS=${perf_arguments}"
            "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=600"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake"
        DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
    add_custom_target(screenshots-light
        COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
            "-DTEST_ARGUMENTS=--screenshots;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}-light;--light"
            "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=120"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake"
        DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
    add_custom_target(screenshot-gallery
        COMMAND "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
            "-DTEST_ARGUMENTS=--gallery;${KOBALT_ROOT}/build/screenshots/${KOBALT_DESKTOP_PLATFORM}"
            "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp" "-DTEST_TIMEOUT=30"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run-test.cmake"
        DEPENDS kobalt-desktop-tests USES_TERMINAL VERBATIM)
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
