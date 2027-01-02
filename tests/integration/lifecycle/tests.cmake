set(lifecycle "${KOBALT_ROOT}/tests/integration/lifecycle")
add_executable(kobalt-reader-lifecycle-tests
    "${lifecycle}/annotations.cpp"
    "${lifecycle}/appearance.cpp"
    "${lifecycle}/checkpoints.cpp"
    "${lifecycle}/clock.cpp"
    "${lifecycle}/closing.cpp"
    "${lifecycle}/exit_progress.cpp"
    "${lifecycle}/exports.cpp"
    "${lifecycle}/fixture.cpp"
    "${lifecycle}/fixture.h"
    "${lifecycle}/main.cpp"
    "${lifecycle}/navigation.cpp"
    "${lifecycle}/opening.cpp"
    "${lifecycle}/orientation.cpp"
    "${lifecycle}/page_turns.cpp"
    "${lifecycle}/progress.cpp"
    "${lifecycle}/recovery.cpp"
    "${lifecycle}/search.cpp"
    "${lifecycle}/settings.cpp"
    "${lifecycle}/shutdown.cpp"
    "${lifecycle}/sleep.cpp"
    "${lifecycle}/sleep_paint.cpp"
    "${lifecycle}/sleep_settings.cpp"
    "${lifecycle}/sleep_widgets.cpp"
    "${lifecycle}/standby.cpp"
    "${lifecycle}/status.cpp"
    "${lifecycle}/suite.h"
    "${lifecycle}/sync.cpp"
    "${lifecycle}/sync_network.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/sync_exclusion.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/engine_positions.cpp")
target_link_libraries(kobalt-reader-lifecycle-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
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
        OR name MATCHES "^lifecycle[.](appearanceTeardownStopsPanelCallbacks|appearanceCloseDuringPreview)$"
        OR name STREQUAL "lifecycle.lightReplacesDefaultMenu"
        OR name STREQUAL "lifecycle.annotationFramesKeepFirstPaintComplete"
        OR name MATCHES "^lifecycle[.](pageButtonsAfterTouchUseDeliveryTime|pageResizeDuringHold|pageFrameDuringHold|pageImageDuringHold|pageNumberDuringHold|shortTapAfterHoldTimeout|pageGestureBurstIgnoresRapidTurns|pageTurnTimingIgnoresNoopNavigation)$"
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
            -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
        set_tests_properties(${test} PROPERTIES ENVIRONMENT "${headless_environment}"
            LABELS "${labels}" TIMEOUT ${ctest_timeout})
        if(test MATCHES "[.]hybrid$")
            set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT KOBALT_CHAPTER_MODE=2)
        endif()
    endforeach()
endfunction()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(kobalt-reader-lifecycle-tests PRIVATE "${lifecycle}/usb_storage.cpp")
    kobalt_add_regression(lifecycle.usbStorageLifetime "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
        "usbStorageLifetime" 120 "lifecycle;integration")
endif()
foreach(check teardownRemovesApplicationFilter settingsTeardownReleasesConfirmation settingsKobaltLibraryVisibility settingsChoiceSheetReusesRows settingsFontSheetReusesRows interfaceFontSections settingsChoiceFitsAfterResize appearancePreviewInterruptsEstimate appearanceTeardownStopsPanelCallbacks shutdownFinalSaveTimesOut
        backgroundWriteFailureRetriesWithoutCountingPause backgroundCheckpointStopsBeforeOtherCallbacks chargingCableReadingTime readerReadingHistory menuOverIllustration popupAfterRefresh navigationDismissalWaitsForPanel jumpKeepsPanelUntilPageReady uneditedPanelTransitions lightReplacesDefaultMenu appearanceApplyOnNavigation appearanceRelayoutPreservesPassage
        overflowClosesCurrentPanel appearanceSettingsRetainsDraft appearanceWriteFailureRetainsDraft
        appearanceSleepRetainsDraft appearanceFailedPreviewDismisses appearanceApplyFailureCanExit
        appearanceResourceFailureKeepsPageTurnsAndSettings
        appearanceCloseDuringPreview appearanceSleepDuringFirstEdit appearanceDragsDuringPreview
        sleepDuringTurnResumesReadingClock pageTurnsResumeWhenReaderIsShownAfterSleep readerAsPageOfAnotherWindow sleepFinishesHighlightSave clockUpdatesOnlyReadingStrips clockStopsWhileReaderIsHidden preloadedBookOpensWithFreshHost closeWithPendingBookmark closeWithBookmarkDuringWholeBookLayout
        progressExitDuringSync slowCloseSave sleepCancelsPendingExit exitResumesWithTheApp sleepOpeningSaveFailure preSleepCloseAcknowledgedAfterWake retryFailedSaveAfterWake hybridTurnPreparationDuringExit layoutTimeEndsWhenWholeBookIsReady closeWaitsForLocalSave closeRetriesRequiredNativeSaves closeRetriesBusyDatabase quitAfterFailedLocalSaveRetry closeWritesPositionBeforeNativeTime sleepWritesPositionBeforeNativeTime revokedNativeDrainRetainsLocalSave
        pageTurnTimingIgnoresNoopNavigation pageButtonsAfterTouchUseDeliveryTime pageResizeDuringHold pageFrameDuringHold pageImageDuringHold pageNumberDuringHold shortTapAfterHoldTimeout pageGestureBurstIgnoresRapidTurns exitThroughReaderAndReopen closeGuardUsesTapTime staleSearchReplyIgnored searchPanelReuseDropsOldDetails searchScopesAndPagination searchSurvivesReflow
        searchHighlightClearsOnReflow
        settingsOrientationHandoff exactRotationLock rotationRoundTripKeepsReadingResponsive sleepRequestFreezesOrientationBeforeHandoff closePublishesHeldOrientationBeforeBackgroundPaint
        closeRestoresOrientationBeforeBackgroundPaint rotationOwnership readerUsesSelectedSleepScreen
        closedReaderDoesNotSaveSleepScreen usbDoesNotSaveSleepScreen sleepScreenFollowsDecimalPercentages usbSavesBeforeReleaseWithinDeadline closeWaitsForBookmarkRetry persistedSleepScreenRejectsStaleAndDamagedFrames
        homeSleepScreenUsesSelectedBook nativeOpeningStatus cancelMovedBookDuringPagination
        sleepPocketBookKeepsFirmwareArtwork sleepScreenUpdatesWhilePluggedIn sleepWidgetsKeepTimeAcrossSessionTimeout sleepWidgetsUseLocalDay sleepWidgetsUseSavedDay sleepPowerOffWithoutCoverKeepsDesign sleepRandomStatusUntilWake sleepCustomPowerOffUsesItsOwnLook sleepCustomPowerOffRedrawsItsWallpaper sleepCustomEditorShowsTheCover activityCoverReplacement sleepKobaltFolderStaysOutOfNickelLibrary sleepPrivateBookOverridesEveryDesign sleepPrivateBookRetainsNeutralFrameWhenHandoffFails sleepPrivatePreviewsHideBookPixels sleepPrivateBookCloseSavesAnonymousDesign sleepScreenDimsOnlyItsOwnedPage sleepTilesRepaintOnlyTheirArea sleepDesignsRepaintOnlyTheirStatus sleepPillOmitsUnknownProgress sleepMetadataStaysInsideItsLayout sleepTitlesRenderVietnamese sleepLetterPreservesLiteralPlaceholders sleepBackdropsUsePortrait sleepHandoffKeepsPortraitDirection sleepRefreshUsesDisplayedContent sleepClassifiesReaderOverlay
        sleepSnapshotMatchesTheDisplayedPage
        sleepSnapshotReplacesEachClockWithoutChangingTheReadingPage sleepTimeLeftUsesHoursAboveTwoHours sleepTimeLeftApproximate timeRemainingFormatShared
        sleepScreenDefaultsMigrateOnce sleepPngOverlaysUseEitherFolder sleepNativePreviewFollowsSettings sleepSettingsShowWhereToAddPngs openSettingsSavedBeforeLeaving sleepGalleryCancelsInterruptedPresses sleepGreetingEditor sleepOverlayUsesTheDimmedPage sleepCoverFitsWithoutCroppingOrDimming
        sleepCoverDecodingIsBoundedAndHonorsSourceCancellation wifiStatus menuRadioStatus readingTimeStatsVisibility readingTimeStatus cursorArrowsReachReaderEditors pocketBookPageButtons remoteKeyActivityRequiresActiveReading
        textPresetsWithoutOpeningWait preparedSettings settingsPageBindings settingsBindingBuildsAnotherPage closeWithoutWaitingForHost closeKeepsMenuUntilExitCompletes finishChoiceSurvivesSleepAndRequiresActiveReader finishPromptPersistence progressPercentagesAgree kosyncAccountGating kosyncSignInValidation kosyncOpening kosyncAutoApplyForward kosyncNetwork kosyncBackgroundWifi kosyncWifiRelease kosyncMoments minuteClock clockRestsWithoutConsumers clockAsksPaceForTimeLeft liveBatteryIndicators headerFooterDefaults headerFooterSlotOptions headerFooterReplaceCustom turnSkipsHiddenControls idleTimers readerStandbySetting wifiPowerSaver wifiPowerSaverAtSleep kosyncManualToolbar kosyncManualConnection kosyncDialogResume kosyncBufferedTurn kosyncInvalidPosition kosyncFailure kosyncMissingProgress kosyncMetadata kosyncPasswordSleep kosyncSignInSleep kosyncSleepSavesSyncTime kosyncPause kosyncFinal nativeProgressWaitsForSleep appearanceRetryCooldown closeWithUnusableSettings automaticUpdateOnOpen recoveryNoticeAfterFirstPage benchmarkNoticeAfterRun benchmarkChapterNavigation activityBatchesAndLowBattery shutdownFinalSave developmentOptions developmentStateReports annotationExportHandoff annotationExportOwnerDestruction
        kosyncChapterBack kosyncPocketBookWake kosyncHome progressDefaultNavigate progressChoiceKeepAndGo progressChoiceWaitsForSettings progressChoiceWaitsForBookmarks
        finishedSyncWithoutPositionKeepsLocalReading
        returnHiddenOnReflowedNote
        progressChoiceForOlderAlert progressChoiceUnavailablePosition progressStackBookmarkOnClose progressOpeningPreservesUnresolvedBookmark
        progressFallbackRestoresNoteContinuation
        appearanceOpeningDoesNotRepaintToolbar annotationFramesKeepFirstPaintComplete annotationListResolvesPagesOnDemand)
    if(NOT KOBALT_DESKTOP_SENSORS AND check MATCHES "^(settingsOrientationHandoff|exactRotationLock|rotationRoundTripKeepsReadingResponsive|sleepRequestFreezesOrientationBeforeHandoff|closePublishesHeldOrientationBeforeBackgroundPaint)$")
        continue()
    endif()
    kobalt_add_regression(lifecycle.${check} "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
        "${check}" 120 "lifecycle;integration")
endforeach()

kobalt_add_regression(model.kosync-https "$<TARGET_FILE:kobalt-kosync-tests>"
    "--dummy-server" 60 "model;integration")
kobalt_add_regression(lifecycle.kosyncHttps "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "--dummy-server;kosyncFinal" 120 "lifecycle;integration;kosync")

target_sources(kobalt-reader-lifecycle-tests PRIVATE "${lifecycle}/crosspoint.cpp")
kobalt_add_regression(lifecycle.kosyncCrosspointUpgrade "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointUpgrade" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointMatching "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointMatching" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointFallback "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointFallback" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointClippings "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointClippings" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointBookmarkPlace "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointBookmarkPlace" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointBooks "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointBooks" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointLayoutChange "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointLayoutChange" 60 "lifecycle;integration;kosync")
kobalt_add_regression(lifecycle.kosyncCrosspointRestart "$<TARGET_FILE:kobalt-reader-lifecycle-tests>"
    "kosyncCrosspointRestart" 60 "lifecycle;integration;kosync")
