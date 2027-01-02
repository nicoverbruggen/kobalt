# Each test gets one area label on top of its group and lane labels, so that
# `ctest -L <area>` runs the checks for one feature area. Each area has a
# file under doc/validation/, except `build`, which Building describes. The
# first pattern that matches a test name gives its area. `-L` takes a
# regular expression, so an area name must not contain another label, and
# `light`, `fast` and `integration` must not appear in one because the lane
# presets filter on them.
set(kobalt_test_areas
    "gallery:^(build\\.screenshotBooks|desktop\\.(gallery.*|hostileCaptureSets|phoneFrame|primaryViews))$"
    "evaluation:^(build\\.(loadLock|deviceValidation|evaluationContent|eval-(device-outcomes|fixtures|reading|report|workflow))|desktop\\.(scenarioCacheRemoval|scenario(ResultFile|Journal|Closing|Recovery|Selection|ScratchProfile)|timingEvents|fastLocateText|deviceChecks)|platform\\.scenario-sleep|lifecycle\\.(benchmarkNoticeAfterRun|benchmarkChapterNavigation))$"
    "kosync:^(platform[.](kindle|pocketbook)-network|lifecycle\\.(kosync.*|wifi.*|menuRadioStatus)|desktop\\.(fastKosyncChoice|kosyncChoice|syncChoiceView)|model\\.(kosync|kosync-https|sync-coordinator)|component\\.kosync-ui|platform\\.native-sync-network)$"
    "keyboard:^(ui\\.(androidKeyboardHandoff|widgetKeyboard.*)|component\\.text-field)$"
    "brightness:^(desktop\\.(lightGesture.*|lightSwipeLimits|preparedLightScale)|lifecycle\\.lightReplacesDefaultMenu|model\\.(brightness-gesture|android-light))$"
    "dictionary:^(desktop\\.(dictionary.*|savedWords(Layout|Rotation)?)|model\\.(dictionary-store|saved-words)|platform\\.nickel-dictionary-selection)$"
    "images:^(desktop\\.imageViewer(Dithering|DuringResize)?|engine\\.(image-proportions|svg-limits|svg-size)|resource\\.image-policy)$"
    "viewport:^(platform\\.(reader|pocketbook)-orientation|desktop\\.(viewport.*|bookmarkRibbonSafeArea|fullWidthPanels)|engine\\.alternate-layout|lifecycle\\.(rotationOwnership|settingsOrientationHandoff|exactRotationLock|rotationRoundTripKeepsReadingResponsive|sleepRequestFreezesOrientationBeforeHandoff|close.*Orientation.*)|ui\\.libraryCanvasFollowsViewport|model\\.touch-rotation)$"
    "display:^(platform[.]pocketbook-(color-refresh|frontlight|page-sweep)|platform\\.page-(animation|transition-native)|desktop\\.(pageAnimationCompatibility|pageAnimationDarkMode|softwarePageAnimations|refreshPreview|boox.*)|ui\\.(pageTurnFrames|boox.*|libraryThemeSurface|.*Paints.*|openingFirstPaintCallback|openingProgressStepsPaintAtOnce|openingLogoSplash|openingCoverFirstFrame|openingLogoLayout|openingMessages|openingDamagedDatabase|openingHandoffLayout|continuationHintClears|hidingSelectionMenuKeepsDamageCompact|keyboardDamageStaysApartFromEditor|landscapeStatsReturnKeepsDestination|landscapeStatsReturnFitsTabLabels|unchangedCellRuleDoesNotRepaint|navigationPressKeepsDamageInItsTab|navigationRefreshKeepsOverlayAndPanelPolicies)|model\\.(screen-refresh|page-refresh-regions|preview-paint|image-damage|page-pixels)|lifecycle\\.(appearanceOpeningDoesNotRepaintToolbar|menuOverIllustration|navigationDismissalWaitsForPanel|jumpKeepsPanelUntilPageReady))$"
    "chrome:^(lifecycle\\.(readingTimeStatsVisibility|layoutTimeEndsWhenWholeBookIsReady|readingTimeStatus|liveBatteryIndicators|headerFooterDefaults|headerFooterSlotOptions|headerFooterReplaceCustom|clock.*|minuteClock|idleTimers|timeRemainingFormatShared|exit.*|closeGuard.*)|model\\.header-footer|desktop\\.(headerFooter.*|menuBookProgress|menuCountsPagesWithoutTurn|percentageFormat|batteryPercentageOnly|largeInterfaceScale.*|nitpicksTypographyPage|desktopControls|deviceZoom|openingFollowsPreviewScale|liveTextSize|liveTextSizeRepeated|liveTextSizeDeferred|liveTextSizeKeepsTextTabFont|liveTextSizeDropped|liveTextSizeRestoreDefaults|liveTextSizeReplayedState|liveTextSizeOneFrame|liveTextSizeSleepBeforeRebuild|liveTextSizeCancelled|liveTextSizeRows|liveTextSizeStripsFit|liveTextSizeLegacyOption|prepared(ReaderPanels|Panels.*)|readerWindowFlags|abandonedReload|reloadGivesWay)|ui\\.(preparedReaderSurvivesAnimationChange|partlyPreparedReaderSeesAnimationChange|chapterCountRepaint|chapterPageSurvivesLongTitles|centeredPageCounts|pageCountBesideLongTitle|batteryTextAlignment|readingStripChangesLeaveBodyUnpainted|stripSizesIgnoreInterfaceText))$"
    "library:^(lifecycle\\.kindle\\.(bookFolders|finishedBookStartsAgain|updateFromSettings|updateSuccess)|desktop\\.(library.*|resourceFolders|restartFinishedBooks)|ui\\.library.*|model\\.(library|transfer-server)|platform\\.(android-library|pocketbook-instance-lock))$"
    "input:^(platform[.]pocketbook-keys|ui\\.(paged.*|pageTurnTapFilter|pageTurnFilterSeparatesInputClocks|hold.*|fontHoldCancellation|canvas.*|cancelledCanvasTouchRestoresSlider|listPressFeedback|optionAndSwatchPressFeedback|buttonFeedbackPointsInsideButton)|desktop\\.(navigation|navigationInterrupted|swipeChoices|pageSwipes|tapHeaderFooter|menuGesture|menuGestureTapZones|tapZonesLayout|buttonMapping|buttonMappingActions|buttonMappingFollowsRotation|buttonMappingUnavailable|largeToc|chapterGroups|contentsReturn|mainTextBoundaries|mainTextChapterAnchors|mainTextSplitChapterEnd|illustratedNavigation|printedPageNavigation|hardwarePageButtons\\..*|wordSelection\\..*|lookupEndsWithItsPage|touchCursor.*|annotationTwoFingerTapConsumesWholeSequence|annotationRightClickRejectsChords)|lifecycle\\.(pageTurnTimingIgnoresNoopNavigation|pageButtonsAfterTouchUseDeliveryTime|pageResizeDuringHold|pageFrameDuringHold|pageImageDuringHold|pageNumberDuringHold|shortTapAfterHoldTimeout|pageGestureBurstIgnoresRapidTurns|cursorArrowsReachReaderEditors|popupAfterRefresh|pocketBookPageButtons|remoteKeyActivityRequiresActiveReading))$"
    "links:^(desktop\\.(searchScopeAfterNavigation|searchPagesFollowLayout|returnAfterReflow|returnHiddenOnItsPage|navigationPageLabels|links|inpageFootnotes|footnote.*|revealedLinkPress|linkDiscoveryStrip|directLinkFeedback|tappableLinks|bookmarkCornerLinks)|engine\\.(links|search|word-selection)|lifecycle\\.(returnHiddenOnReflowedNote|staleSearchReplyIgnored|searchPanelReuseDropsOldDetails|searchScopesAndPagination|searchSurvivesReflow|searchHighlightClearsOnReflow))$"
    "annotations:^(desktop\\.(annotation.*|quickAnnotations|bookmark.*|fastSavedLists|pinnedBookmarks|customPinnedBookmarks|coordinateProbeSerialization|selectionCrossPageDrag)|ui\\.(annotation.*|noteEditor.*|marksSortingAndAnnotationRows)|lifecycle\\.(annotation.*|closeWithPendingBookmark|closeWithBookmarkDuringWholeBookLayout)|model\\.(bookmark-store|custom-pins|highlight-store|annotation-database|annotation-draft)|session\\.(bookmark|highlight)-session|engine\\.source-index)$"
    "fonts:^(desktop\\.(publisherFontDefault|fontPagingClearsCaptions|labelBaselines|interfaceFontSizeLimit|kfFontVariants|opticalSize)|ui\\.fontSelectionDoesNotToggle|model\\.font-axes|platform\\.(font-sources|system-fonts)|resource\\.resource-provider)$"
    "progress:^(platform[.]pocketbook-home-progress|desktop\\.(graphMode|activity.*|mainTextHybridRanges|fastBookEnd|fastFirstNavigateJump|fastProgressSurfaces|hybridCountsPages|hybridColumnPairs|hybridSearchPages|hybridNavigateHandoff|hybridReopensCounted|hybridFooterAfterMarginReflow)|lifecycle\\.(activityCoverReplacement|progress.*|hybridTurnPreparationDuringExit|finish.*|developmentOptions|nativeProgressWaitsForSleep)|model\\.(reading-activity|reading-pace|reading-speed|reading-progress|chapter-progress|logical-word-counter)|engine\\.(document-word-count|large-toc|ncx-time-estimates)|platform\\.(native-progress|nickel-reading-pace-cache))$"
    "storage:^(model\\.(storage-assets|android-assets|profile-storage|legacy-profiles|record-writer|main-thread|save-wait|reading-history)|session\\.reading-book|desktop\\.damagedDatabaseStartsFresh|lifecycle\\.(closeWaitsFor.*|closeWritesPositionBeforeNativeTime|closeWithoutWaitingForHost|closeKeepsMenuUntilExitCompletes|slowCloseSave|sleepCancelsPendingExit|exitResumesWithTheApp|preSleepCloseAcknowledgedAfterWake|retryFailedSaveAfterWake|closeRetriesRequiredNativeSaves|closeRetriesBusyDatabase|closeWithUnusableSettings|sleepWritesPositionBeforeNativeTime|background.*|chargingCableReadingTime|readerReadingHistory|revokedNativeDrainRetainsLocalSave|quitAfterFailedLocalSaveRetry|appearanceRetryCooldown|automaticUpdateOnOpen|recoveryNoticeAfterFirstPage|activityBatchesAndLowBattery)|desktop\\.(settingsKeepIndependentMargins|liveBackgroundCheckpoints|sameProcessReadersDoNotRecoverEachOther|readerHistorySourceKeys|desktopProfileReset)|platform\\.nickel-(event|reading)-save)$"
    "sleep:^(ui[.](sleepProgressFigures|customSleepPreview)|platform[.]pocketbook-sleep-art|lifecycle\\.(sleep.*|kindle\\.sleep.*|readerStandbySetting|readerUsesSelectedSleepScreen|closedReaderDoesNotSaveSleepScreen|usb.*|persistedSleepScreen.*|homeSleepScreen.*|pageTurnsResumeWhenReaderIsShownAfterSleep|shutdownFinalSave.*|teardownRemovesApplicationFilter)|platform\\.(shutdown|shutdown-sleep-only|sleep-persistence|kobo-power-screen|usb-removal|native-lifecycle)|desktop\\.(deviceEmulation|sleepEditorImages|sleepEditorLabels|sleepEditorTabs|sleepRandomStatusSelection|settingsViewsFollowResize|standbyWaitsForQueuedWrites|readerCloseDuringSaveFailure)|model\\.engine-activity)$"
    "diagnostics:^(model\\.(diagnostics|crash-reports)|desktop\\.(engineMonitor|engineMonitorSlowdown|engineMonitorReading|fastConsecutiveChapterJumps|diagnostics|storageDiagnostics|settingChangesLogged)|lifecycle\\.developmentStateReports|platform\\.(standby-(input|diagnostics)|battery-tracker))$"
    "kobo:^(platform\\.(providers|startup-recovery|native-startup-wait|screensaver-loader|native-dialog-overlay|nickel-.*)|lifecycle\\.nativeOpeningStatus|model\\.qt-compat|ui\\.updateWindow.*)$"
    "settings:^(platform[.]pocketbook-(associations|ota)|desktop\\.(settings.*|backgroundStyleSamplesYieldToReader|lightDarkModeShortcut|themeChanges|themeApplyProgress|defaultIconTheme|androidColorSchemes|zenToolbarIconStyle|prototypeThemeKeys)|lifecycle\\.(settingsTeardownReleasesConfirmation|settingsKobaltLibraryVisibility|settingsChoiceSheetReusesRows|settingsFontSheetReusesRows|interfaceFontSections|settingsChoiceFitsAfterResize|appearance.*|textPresetsWithoutOpeningWait|preparedSettings|openSettingsSavedBeforeLeaving|settingsPageBindings|settingsBindingBuildsAnotherPage|uneditedPanelTransitions|overflowClosesCurrentPanel|turnSkipsHiddenControls)|model\\.(appearance-settings|text-presets|style-sample-cache|preview-store)|component\\.(ui|acknowledgments)|ui\\.(regularIconWeight|connectedModalFooter|modalFitsCompletedContentsOnShow|modalListDividers|modalFillsPages|modalClosesOnBackdropOnly|choiceSheetListFillsCard|paletteSwitchKeepsSheetColors|connectionsBusyState))$"
    "layout:^(engine\\..*|corpus\\..*|desktop\\.(columns|globalLayout|pageMargins|phoneMargins|advancedText|ruledLines|fineTypography|verticalJustification|stylesheet)|model\\.layout-(cache|compatibility))$"
    "reading:^(desktop\\.(startup|reading|pollingWithoutCheckpoint|directOpeningDefersLibrary|directOpeningWaitsForPaint|libraryOpeningDelay|openingProgressStages|readerInspection|destroyAfterFailedOpen|readerFindsMovedBook|readerOpensTransferEditions|readerReopensParsedBook|readerReleasesClosedBook|readerInterruptedProgress|readerOpeningPassageFollowsRequest|readerReusesEmbeddedControls|readerReadingClock|errors|formattingWarning|memoryLimitWarning|features)|lifecycle\\.(preloadedBookOpensWithFreshHost|readerAsPageOfAnotherWindow|cancelMovedBookDuringPagination)|ui\\.openingLogoLayout|session\\.(reader-session|validation-book)|model\\.(local-resources|zip-resource|resource-cache|plain-archive))$"
    "build:^build\\..*$")
get_property(registered_tests DIRECTORY PROPERTY TESTS)
foreach(test IN LISTS registered_tests)
    set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT "KOBALT_TEST_NAME=${test}")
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
            "tests/areas.cmake and give its test function a one-line comment that says what it checks.")
    endif()
    get_test_property(${test} LABELS labels)
    # Keep host paths, the native loader and cases sensitive to Linux scheduling.
    if(test MATCHES "^(platform|model)[.]"
        OR area_name MATCHES "^(component[.]ui|engine[.](large-book-storage|chapter-slices([.](turns|continuity))?)|session[.]reading-book)$"
        OR area_name MATCHES "^(desktop[.](libraryAbout|diagnostics|settingsQuickTextPreset)|lifecycle[.](kosyncAccountGating|usbStorageLifetime))$")
        set_property(TEST ${test} APPEND PROPERTY LABELS linux-extra)
    endif()
    if("lifecycle" IN_LIST labels OR (test_area STREQUAL "annotations" AND "desktop" IN_LIST labels)
        # Annotation gestures belong to the input area.
        OR area_name MATCHES "^desktop[.]annotation"
        OR test MATCHES "^(desktop[.](startup|reading|destroyAfterFailedOpen)|ui[.]openingLogoSplash)$"
        OR area_name MATCHES "^session[.](highlight|reader)-session$"
        # These engine checks include cases that only an instrumented engine reports.
        OR test MATCHES "^engine[.](epub-compatibility|image-proportions|document-cache)$")
        set_property(TEST ${test} APPEND PROPERTY LABELS sanitize)
    endif()
    if(NOT test_area IN_LIST labels)
        set_property(TEST ${test} APPEND PROPERTY LABELS ${test_area})
    endif()
endforeach()
