# The Kobo update window and firmware 4's touch input are checked here too.
add_executable(kobalt-reader-ui-tests
    "${KOBALT_ROOT}/tests/integration/reader_ui/annotations.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/boox.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/canvas.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/connections.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/controls.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/damage.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/input.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/input_helpers.h"
    "${KOBALT_ROOT}/tests/integration/reader_ui/keyboard.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/kobo_update.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/library.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/main.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/marks.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/modals.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/navigation.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/opening.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/page_turn.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/progress.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/reader_ui.h"
    "${KOBALT_ROOT}/tests/integration/reader_ui/reading_page.cpp"
    "${KOBALT_ROOT}/tests/integration/reader_ui/sleep.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/common/native_font_scale.cpp"
    "${KOBALT_ROOT}/src/hosts/kobo/nickel-qt5/touch_input.cpp")
# The firmware 4 adapter uses Qt 5's touch point API, which Qt 6 deprecates.
set_source_files_properties("${KOBALT_ROOT}/src/hosts/kobo/nickel-qt5/touch_input.cpp"
    PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
target_link_libraries(kobalt-reader-ui-tests PRIVATE kobalt-desktop kobalt-core Qt6::Test Qt6::GuiPrivate)
target_compile_options(kobalt-reader-ui-tests PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(kobalt-reader-ui-tests PRIVATE KOBALT_TEST_ASSET_ROOT="${KOBALT_ASSETS}")
add_dependencies(kobalt-tests kobalt-reader-ui-tests)
foreach(check androidKeyboardHandoff widgetKeyboardEntry widgetKeyboardAccents widgetKeyboardLayouts widgetKeyboardCase widgetKeyboardLifetime
        pagedListSwipes pagedChapterGroups pagedSwipesRespectControls pagedFontSwipesKeepHolds
        sleepProgressFigures customSleepPreview
        pageTurnTapFilter pageTurnFilterSeparatesInputClocks holdSourceTime holdReleaseTime holdInvalidatedTarget holdInvalidationStopsTimer holdTimerDoesNotRepeatOnRelease fontHoldCancellation fontSelectionDoesNotToggle
        holdCallbackCanDeleteReader canvasPreservesTouchTime canvasTouchFocusesTextField cancelledCanvasTouchRestoresSlider
        canvasCancellationCanDeleteTarget
        canvasCancellationKeepsReentrantGesture
        canvasReleaseCanDeleteWidgets
        canvasInputRespectsModalBarrier
        modalClosesOnBackdropOnly
        choiceSheetListFillsCard
        modalFitsCompletedContentsOnShow
        connectedModalFooter
        modalListDividers
        modalFillsPages
        libraryActionButtons
        libraryPressKeepsBookIdentity
        librarySettingsCaptions
        libraryAbout libraryTrialUpdates libraryUpdateSettings updateWindowTakesTouch updateWindowKeepsLargePrintOut
        libraryFolderPicker
        libraryTransfer
        libraryTransferLiveUpload
        libraryScanCaption
        libraryUnavailableBook
        libraryThemeSurface
        libraryCanvasChildUpdates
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
        preparedReaderSurvivesAnimationChange
        partlyPreparedReaderSeesAnimationChange
        openingProgressStepsPaintAtOnce
        openingLogoLayout
        openingCoverFirstFrame
        openingMessages
        openingDamagedDatabase
        openingHandoffLayout
        openingFirstPaintCallback
        openingLogoSplash
        chapterCountRepaint
        pagePaintsPaperAroundBody
        readingStripChangesLeaveBodyUnpainted
        stripSizesIgnoreInterfaceText
        landscapeStatsReturnKeepsDestination
        landscapeStatsReturnFitsTabLabels
        unchangedCellRuleDoesNotRepaint
        navigationPressKeepsDamageInItsTab
        navigationRefreshKeepsOverlayAndPanelPolicies
        buttonFeedbackPointsInsideButton
        paletteSwitchKeepsSheetColors
        chapterPageSurvivesLongTitles
        centeredPageCounts
        pageCountBesideLongTitle
        batteryTextAlignment
        annotationPaintPreservesText
        annotationDamageBatchesLogicalUpdate
        annotationFrameDamageJoinsRawDamage
        annotationContourKeepsParagraphGaps annotationHandlesDragAndCancel
        annotationHitTargets annotationDragRelease annotationMenuCallbacks
        connectionsBusyState)
    add_test(NAME ui.${check} COMMAND "${CMAKE_COMMAND}"
        "-DTEST_EXECUTABLE=$<TARGET_FILE:kobalt-reader-ui-tests>" "-DTEST_ARGUMENTS=${check}"
        "-DTEST_TIMEOUT=120" "-DTEST_TMP_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-tmp"
        -P "${KOBALT_ROOT}/cmake/desktop/run-test.cmake")
    set_tests_properties(ui.${check} PROPERTIES ENVIRONMENT "${headless_environment}"
        LABELS "ui;integration" TIMEOUT 125)
endforeach()
