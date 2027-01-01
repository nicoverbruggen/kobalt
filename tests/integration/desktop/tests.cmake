# The hostile-host gallery holds Kobo's Large Print scale out as Kobo does.
add_executable(kobalt-desktop-tests
    "${KOBALT_ROOT}/tools/scenario/player.cpp" "${KOBALT_ROOT}/tools/scenario/resources.cpp" "${KOBALT_ROOT}/tools/scenario/files.cpp"
    "${KOBALT_ROOT}/tools/scenario/sync_server.cpp"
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
function(register_desktop_tests lane)
    foreach(check IN LISTS ARGN)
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
        if(check MATCHES "^(settingsTextPresetLatestChoice|advancedText|globalLayout|pageMargins|phoneMargins|columns|publisherFontDefault|opticalSize)$")
            list(APPEND modes fast hybrid)
        elseif(check MATCHES "^(contentsReturn|returnAfterReflow|returnHiddenOnItsPage|navigationPageLabels|customPinnedBookmarks|features|links|pinnedBookmarks|reading)$")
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
endfunction()

register_desktop_tests(fast
    illustratedNavigation printedPageNavigation viewportTransition viewportChanges
    viewportWhileSuspended viewportDuringApply imageViewerDithering)
register_desktop_tests(integration
    imageViewer imageViewerDuringResize pageAnimationCompatibility pageAnimationDarkMode lightGestureFeedback
    lightGestureUnavailable lightDarkModeShortcut)
register_desktop_tests(fast settingsDisableWarmthSwipes)
register_desktop_tests(integration
    lightGestureFeedbackPersistence lightSwipeLimits annotationDefaultView)
register_desktop_tests(fast
    gallerySceneSelection galleryWorkerFailure galleryIntegrity)
register_desktop_tests(integration sameProcessReadersDoNotRecoverEachOther)
register_desktop_tests(fast liveBackgroundCheckpoints)
register_desktop_tests(fast readerInspection)
register_desktop_tests(fast destroyAfterFailedOpen)
register_desktop_tests(integration readerFindsMovedBook readerOpensTransferEditions readerReopensParsedBook readerReleasesClosedBook)
register_desktop_tests(fast readerInterruptedProgress openingProgressStages)
register_desktop_tests(integration readerOpeningPassageFollowsRequest readerReusesEmbeddedControls)
register_desktop_tests(fast readerCloseDuringSaveFailure readerReadingClock damagedDatabaseStartsFresh
    libraryRecoveryNotice)
register_desktop_tests(integration readerHistorySourceKeys verticalJustification)
register_desktop_tests(fast
    startup settingsKeepIndependentMargins settingsKeepPendingLibrarySort libraryOnboarding
    libraryDirectSwitch libraryRecentBooks libraryUpdateRetry libraryProgressOnClose librarySettings libraryGlobalSettings libraryAbout reading pollingWithoutCheckpoint hostileCaptureSets restartFinishedBooks errors formattingWarning
    memoryLimitWarning)
register_desktop_tests(integration diagnostics scenarioRecovery)
register_desktop_tests(fast
    storageDiagnostics scenarioCacheRemoval scenarioResultFile scenarioJournal scenarioClosing scenarioSelection scenarioScratchProfile timingEvents)
register_desktop_tests(integration
    features stylesheet bookmarks pinnedBookmarks customPinnedBookmarks resourceFolders
    bookmarkMerge bookmarkActionsOnReopen bookmarkSaveRetry annotations annotationImmediatelySaveHighlight annotationModeFeedback
    annotationUnknownColor
    annotationSelection annotationNotes annotationNoteSurvivesExit annotationNoteDiscardQuestion bookmarkPinEditorSurvivesSleep quickAnnotations coordinateProbeSerialization
    annotationGripMenus annotationPageEndMenu annotationCrossPageDrag selectionCrossPageDrag
    annotationCrossPageOverlap annotationOverlap touchCursor touchCursorOutsideReader links
    inpageFootnotes footnoteReferenceAcrossPages)
register_desktop_tests(fast
    footnoteHitTargets footnoteHighlightShapes footnoteRevealTarget revealedLinkPress
    linkDiscoveryStrip directLinkFeedback)
register_desktop_tests(integration tappableLinks bookmarkCornerLinks)
register_desktop_tests(fast
    settingsTextPreviewPages settingsTextSizeDialog settingsDisplayOnePage settingsModesRow
    settingsModesFeedback settingsModesRotation settingsZenLayoutsKept)
register_desktop_tests(integration
    directOpeningDefersLibrary directOpeningWaitsForPaint libraryOpeningDelay softwarePageAnimations
    annotationSectionBoundary themeChanges)
register_desktop_tests(fast settingsSearch settingsLazyPages settingsPlainChecks)
register_desktop_tests(integration
    settingsSectionCaptions hybridCountsPages hybridColumnPairs hybridSearchPages
    hybridNavigateHandoff hybridReopensCounted hybridFooterAfterMarginReflow)
register_desktop_tests(fast
    engineMonitor engineMonitorSlowdown engineMonitorReading)
register_desktop_tests(integration fastLocateText fastKosyncChoice)
register_desktop_tests(fast
    fastConsecutiveChapterJumps fastFirstNavigateJump backgroundStyleSamplesYieldToReader)
register_desktop_tests(integration
    fastSavedLists fastBookEnd fastProgressSurfaces settingsRendering percentageFormat
    headerFooterSizes menuBookProgress)
register_desktop_tests(fast headerFooterProgressTop)
register_desktop_tests(integration headerFooterTicksHybrid)
register_desktop_tests(fast
    headerFooterTicksNested headerFooterTicksMainText headerFooterChapterOpening)
register_desktop_tests(integration
    headerFooterChapterMode headerFooterBookStatus menuCountsPagesWithoutTurn
    headerFooterChapterCountsWithoutMenu headerFooterCountsWithoutTurn)
register_desktop_tests(fast headerFooterSheetHidesWithLayout)
register_desktop_tests(integration
    batteryPercentageOnly headerFooterDismissal settings settingsOpeningCover
    settingsSleepPrivacy)
register_desktop_tests(fast
    sleepEditorImages sleepEditorLabels sleepEditorTabs sleepRandomStatusSelection settingsViewsFollowResize
    settingsStandby settingsAutomaticOpening settingsSystemGrayscale
    settingsAndroidBrightness settingsZenPage settingsFeatures settingsFilteredMenuStyle settingsDebugMode
    settingsDebugLog settingsBatteryHistory settingsFeatureLists settingsZenMode)
register_desktop_tests(integration settingsStylingSamples)
register_desktop_tests(fast
    settingsReadingTimeout settingsCloseFonts settingsWriterOrdering settingsDiscardUnsaved settingsWriterResponsive settingsWriterPrivacy
    settingsRestorePresets settingsRestoreBook settingsRestoreBookLast
    settingsPausedPresetCaption themeApplyProgress settingsTextPresetTileCrop)
register_desktop_tests(integration settingsTextPresetGallery settingsTextPresetFullList settingsQuickTextPreset)
register_desktop_tests(fast settingsTextPresetLatestChoice)
register_desktop_tests(integration settingsTextPresetName settingsTextPresetActions)
register_desktop_tests(fast settingsTextPresetRebuild)
register_desktop_tests(integration settingsTextPresetLandscape)
register_desktop_tests(fast settingChangesLogged)
register_desktop_tests(integration publisherFontDefault fontPagingClearsCaptions)
register_desktop_tests(fast interfaceFontSizeLimit kfFontVariants)
register_desktop_tests(integration
    advancedText ruledLines fineTypography globalLayout pageMargins phoneMargins columns fullWidthPanels dictionarySafeArea)
register_desktop_tests(fast dictionaryReadingCards)
register_desktop_tests(integration
    dictionaryRedraw dictionaryAppearance dictionaryEditing dictionaryVerticalJapaneseLookup
    dictionaryNestedLookup dictionaryRemoval dictionaryDownloadWithoutWifi)
register_desktop_tests(fast searchScopeAfterNavigation searchPagesFollowLayout)
register_desktop_tests(integration
    dictionaryBookSearch dictionaryBookSearchUnicode savedWords savedWordsLayout
    savedWordsRotation dictionaryDismissal lookupEndsWithItsPage dictionaryMenuTap)
register_desktop_tests(fast standbyWaitsForQueuedWrites)
register_desktop_tests(integration opticalSize)
register_desktop_tests(fast phoneFrame)
register_desktop_tests(integration bookmarkRibbonSafeArea)
register_desktop_tests(fast desktopProfileReset)
register_desktop_tests(integration desktopControls)
register_desktop_tests(fast
    deviceZoom openingFollowsPreviewScale liveTextSize liveTextSizeRepeated
    liveTextSizeDeferred liveTextSizeKeepsTextTabFont liveTextSizeDropped
    liveTextSizeRestoreDefaults liveTextSizeReplayedState liveTextSizeOneFrame
    liveTextSizeSleepBeforeRebuild liveTextSizeCancelled liveTextSizeRows
    liveTextSizeStripsFit liveTextSizeLegacyOption readerWindowFlags)
register_desktop_tests(integration
    preparedReaderPanels preparedLightScale preparedPanelsOpen preparedPanelsAfterTextSize)
register_desktop_tests(fast abandonedReload reloadGivesWay)
register_desktop_tests(integration
    deviceEmulation refreshPreview navigation navigationInterrupted swipeChoices pageSwipes tapHeaderFooter menuGesture
    menuGestureTapZones tapZonesLayout buttonMapping buttonMappingActions buttonMappingFollowsRotation
    buttonMappingUnavailable largeToc chapterGroups)
register_desktop_tests(fast contentsReturn returnAfterReflow returnHiddenOnItsPage navigationPageLabels)
register_desktop_tests(integration
    mainTextBoundaries mainTextChapterAnchors mainTextSplitChapterEnd mainTextHybridRanges
    graphMode)
register_desktop_tests(fast
    activity activityVisibility defaultIconTheme androidColorSchemes zenToolbarIconStyle
    prototypeThemeKeys labelBaselines activityCalendarDisplay activityCalendarPadding activityCopyNavigation activityAuthorCaption
    activityChartLabels activityDelete)
register_desktop_tests(integration
    settingsChoicePopupDismissal largeInterfaceScale largeInterfaceScaleLongExit
    nitpicksTypographyPage
    bookmarkReturn booxMenuDismissalRefresh booxRetirementFrame)
register_desktop_tests(fast
    annotationTwoFingerTapConsumesWholeSequence annotationRightClickRejectsChords)
register_desktop_tests(integration
    library libraryTextInheritance libraryGridRows libraryHold libraryScanningCaption
    librarySearch libraryBookStatus libraryMetadataDirection libraryRemoveBook libraryMissingBook libraryFolderRescan
    libraryDrop libraryWordPassage
    libraryAtStart libraryScanWork)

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
