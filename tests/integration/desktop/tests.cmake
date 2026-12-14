# The hostile-host gallery holds Kobo's Large Print scale out as Kobo does.
add_executable(kobalt-desktop-tests
    "${KOBALT_ROOT}/tools/scenario/player.cpp" "${KOBALT_ROOT}/tools/scenario/resources.cpp" "${KOBALT_ROOT}/tools/scenario/files.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp")
add_subdirectory("${KOBALT_ROOT}/tests/integration/desktop" desktop-tests)
target_include_directories(kobalt-desktop-tests PRIVATE "${KOBALT_ROOT}/tests")
qt_add_resources(kobalt-desktop-tests "screenshot-gallery" PREFIX "/"
    BASE "${KOBALT_ROOT}/src/hosts/desktop" FILES "${KOBALT_ROOT}/src/hosts/desktop/screenshot-gallery.html")
target_link_libraries(kobalt-desktop-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
target_compile_definitions(kobalt-desktop-tests PRIVATE
    KOBALT_ACTIVITY_CALENDAR_COLORS=$<BOOL:${KOBALT_ACTIVITY_CALENDAR_COLORS}>
    KOBALT_TEST_SANITIZED=$<BOOL:${KOBALT_SANITIZE}>
    KOBALT_TEST_ASSETS="${KOBALT_ASSETS}" KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}" KOBALT_TEST_BOOK="${test_book}"
    KOBALT_TEST_CORPUS="${KOBALT_ROOT}/tests/fixtures/public-domain"
    KOBALT_SCREENSHOT_BOOKS="${KOBALT_ROOT}/build/screenshot-books"
    KOBALT_SCREENSHOT_REFERENCES="${KOBALT_ROOT}/tests/fixtures/screenshot-books.json"
    KOBALT_SOURCE_ROOT="${KOBALT_ROOT}" KOBALT_SCENARIOS="${KOBALT_ROOT}/tools/eval/scenarios.json"
    KOBALT_TEST_VARIABLE_FONT="${test_variable_font}" KOBALT_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-tmp")
set(headless_environment "QT_QPA_PLATFORM=minimal:enable_fonts:freetype" "QT_STYLE_OVERRIDE=Fusion" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/test-tmp")
foreach(check illustratedNavigation printedPageNavigation viewportTransition viewportChanges imageViewer pageAnimationCompatibility pageAnimationDarkMode lightGestureFeedback lightGestureUnavailable lightDarkModeShortcut settingsDisableWarmthSwipes lightGestureFeedbackPersistence lightSwipeLimits annotationDefaultView gallerySceneSelection galleryWorkerFailure galleryIntegrity sameProcessReadersDoNotRecoverEachOther standaloneInspection standaloneReopensParsedBook standaloneInterruptedProgress openingProgressStages standaloneOpeningPassageFollowsRequest standaloneCloseDuringSaveFailure standaloneReadingClock standaloneHistorySourceKeys verticalJustification startup settingsKeepIndependentMargins settingsKeepPendingLibrarySort libraryOnboarding libraryProgressOnClose libraryAbout reading restartFinishedBooks errors formattingWarning memoryLimitWarning diagnostics storageDiagnostics scenarioCacheRemoval scenarioResultFile timingEvents features stylesheet bookmarks pinnedBookmarks customPinnedBookmarks resourceFolders bookmarkMerge annotations annotationImmediatelySaveHighlight annotationModeFeedback annotationSelection annotationNotes quickAnnotations coordinateProbeSerialization annotationGripMenus annotationPageEndMenu annotationCrossPageDrag selectionCrossPageDrag annotationCrossPageOverlap annotationOverlap touchCursor touchCursorOutsideReader links inpageFootnotes footnoteHitTargets footnoteHighlightShapes footnoteRevealTarget revealedLinkPress linkDiscoveryStrip directLinkFeedback tappableLinks bookmarkCornerLinks
        settingsTextPreviewPages settingsTextSizeDialog settingsDisplayOnePage settingsModesRow settingsModesFeedback settingsModesRotation settingsZenLayoutsKept directOpeningWaitsForPaint softwarePageAnimations annotationSectionBoundary themeChanges settingsSearch settingsLazyPages settingsPlainChecks settingsSectionCaptions hybridCountsPages hybridColumnPairs hybridSearchPages hybridNavigateHandoff hybridReopensCounted hybridFooterAfterMarginReflow engineMonitor engineMonitorSlowdown engineMonitorReading fastLocateText fastKosyncChoice fastConsecutiveChapterJumps fastFirstNavigateJump backgroundStyleSamplesYieldToReader fastSavedLists fastBookEnd fastProgressSurfaces settingsRendering percentageFormat headerFooterSizes menuBookProgress headerFooterProgressTop headerFooterTicksHybrid headerFooterTicksNested headerFooterTicksMainText headerFooterChapterOpening headerFooterChapterMode headerFooterBookStatus menuCountsPagesWithoutTurn headerFooterChapterCountsWithoutMenu headerFooterCountsWithoutTurn headerFooterSheetHidesWithLayout batteryPercentageOnly headerFooterDismissal settings settingsOpeningCover settingsSleepPrivacy sleepRandomStatusSelection settingsStandby settingsAutomaticOpening settingsAndroidBrightness settingsZenPage settingsFeatures settingsDebugMode settingsFeatureLists settingsZenMode settingsStylingSamples settingsCloseFonts settingsWriterOrdering settingsWriterResponsive settingsWriterPrivacy settingsRestorePresets settingsRestoreBook settingsRestoreBookLast settingsPausedPresetCaption themeApplyProgress settingsTextPresetTileCrop settingsTextPresetGallery settingsQuickTextPreset settingsTextPresetLatestChoice settingsTextPresetName settingsTextPresetRebuild settingsTextPresetLandscape settingChangesLogged publisherFontDefault fontPagingClearsCaptions interfaceFontSizeLimit kfFontVariants advancedText globalLayout columns fullWidthPanels dictionarySafeArea dictionaryReadingCards dictionaryRedraw dictionaryAppearance dictionaryEditing dictionaryVerticalJapaneseLookup dictionaryNestedLookup searchScopeAfterNavigation dictionaryBookSearch dictionaryBookSearchUnicode savedWords savedWordsLayout savedWordsRotation dictionaryDismissal standbyWaitsForQueuedWrites opticalSize phoneFrame bookmarkRibbonSafeArea desktopProfileReset desktopControls deviceZoom openingFollowsPreviewScale liveTextSize liveTextSizeRepeated liveTextSizeDeferred liveTextSizeKeepsTextTabFont liveTextSizeDropped liveTextSizeRestoreDefaults liveTextSizeReplayedState liveTextSizeOneFrame liveTextSizeSleepBeforeRebuild liveTextSizeCancelled liveTextSizeRows liveTextSizeStripsFit liveTextSizeLegacyOption readerWindowFlags preparedReaderPanels preparedPanelsOpen preparedPanelsAfterTextSize abandonedReload deviceEmulation refreshPreview navigation swipeChoices pageSwipes menuGesture menuGestureTapZones buttonMapping buttonMappingActions buttonMappingFollowsRotation buttonMappingUnavailable largeToc chapterGroups contentsReturn returnAfterReflow navigationPageLabels mainTextBoundaries mainTextChapterAnchors mainTextSplitChapterEnd mainTextHybridRanges graphMode activity activityVisibility defaultIconTheme androidColorSchemes zenToolbarIconStyle prototypeThemeKeys activityCalendarDisplay activityCopyNavigation activityAuthorCaption activityChartLabels activityDelete settingsChoicePopupDismissal largeInterfaceScale largeInterfaceScaleLongExit bookmarkReturn booxMenuDismissalRefresh booxRetirementFrame annotationTwoFingerTapConsumesWholeSequence annotationRightClickRejectsChords library libraryTextInheritance libraryGridRows libraryHold libraryScanningCaption libraryAtStart)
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
    elseif(check MATCHES "^(contentsReturn|returnAfterReflow|navigationPageLabels|customPinnedBookmarks|features|links|pinnedBookmarks|reading)$")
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
            -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "${environment}"
            LABELS "desktop;${lane}" TIMEOUT ${ctest_timeout})
    endforeach()
endforeach()
add_test(NAME desktop.primaryViews COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--light-tests"
    "-DTEST_TIMEOUT=300" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(desktop.primaryViews PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "desktop;light" TIMEOUT 305)
add_test(NAME desktop.syncChoiceView COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--screen-tests;syncChoiceView"
    "-DTEST_TIMEOUT=30" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(desktop.syncChoiceView PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "desktop;fast" TIMEOUT 35)
add_test(NAME desktop.kosyncChoice COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=--screen-tests;kosyncChoice"
    "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(desktop.kosyncChoice PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "desktop;integration" TIMEOUT 125)
# The device checks of the scenario file, through the same player that
# runs them on a Kobo. A failed check fails the test.
add_test(NAME desktop.deviceChecks COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>"
    "-DTEST_ARGUMENTS=--perf;${CMAKE_CURRENT_BINARY_DIR}/test-tmp/device-checks.json"
    "-DTEST_TIMEOUT=300" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(desktop.deviceChecks PROPERTIES
    ENVIRONMENT "${headless_environment};KOBALT_PERF_FILTER=check.;KOBALT_PERF_REPETITIONS=5"
    LABELS "desktop;integration" TIMEOUT 305)
foreach(check startup reading errors storageDiagnostics galleryIntegrity gallerySceneSelection galleryWorkerFailure)
    set_property(TEST desktop.${check} APPEND PROPERTY LABELS light)
endforeach()
foreach(profile 300-light 300-dark 0-light 0-dark)
    add_test(NAME desktop.wordSelection.${profile} COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=wordSelection:${profile}"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
    set_tests_properties(desktop.wordSelection.${profile} PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;integration" TIMEOUT 125)
endforeach()
add_test(NAME desktop.libraryPageButtons COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=libraryPageButtons"
    "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
    -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
set_tests_properties(desktop.libraryPageButtons PROPERTIES ENVIRONMENT "${headless_environment}"
    LABELS "desktop;integration" TIMEOUT 125)
foreach(view dictionary dictionary-choices footnote settings settings-fonts reading-fonts stats fields chapters
        bookmarks search acknowledgments license downloaded-dictionaries blocked-modal)
    add_test(NAME desktop.hardwarePageButtons.${view} COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-desktop-tests>" "-DTEST_ARGUMENTS=hardwarePageButtons:${view}"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
    set_tests_properties(desktop.hardwarePageButtons.${view} PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "desktop;integration" TIMEOUT 125)
endforeach()
