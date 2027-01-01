#include "ui/controls/page_scrubber.h"
#include "ui/dialogs/modal_overlay.h"
#include "fixture.h"

namespace desktop_tests {
void formattingWarningTour(Fixture &fixture, const QString &name)
{
    QVERIFY(createBook(fixture.directory.path(), "formatting-page-warning.epub"));
    const auto previousBook = captureBook;
    captureBook = { { "title", "Current-page formatting warning fixture" } };
    const auto restoreBook = qScopeGuard([previousBook] { captureBook = previousBook; });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/formatting-page-warning.epub");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(!fixture.visible("formattingWarning"));
    QVERIFY(fixture.press("readingPage"));
    const auto turn = [&] {
        const auto before = fixture.state().value("position").toString();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        return QTest::qWaitFor(
                [&] {
                    return !fixture.state().value("busy").toBool()
                            && fixture.state().value("position").toString() != before;
                },
                10000);
    };
    QVERIFY(turn());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("formattingWarning"));
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-formatting-warning-menu"));
    QVERIFY(fixture.press("formattingWarning"));
    QTRY_VERIFY(fixture.visible("formattingWarningDialog"));
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-formatting-warning"));
    if (name.isEmpty()) {
        QPointer<QWidget> first = fixture.widget("formattingWarningDialog");
        QTest::keyClick(first, Qt::Key_Escape);
        QVERIFY(!first || first->isHidden());
        QTRY_VERIFY(!first);
        QVERIFY(fixture.press("formattingWarning"));
        QTRY_VERIFY(fixture.visible("formattingWarningDialog"));
    }
    QVERIFY(fixture.press("formattingWarningConfirm"));
    QTRY_VERIFY(!fixture.visible("formattingWarningDialog"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(turn());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(!fixture.visible("formattingWarning"));
}

void memoryLimitWarningTour(Fixture &fixture, const QString &name)
{
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setOverride(2);
    renderingMode::setBuildQuietMilliseconds(0);
    setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 100 * 1024, 300 * 1024 }; });
    const auto restore = qScopeGuard([quiet] {
        setMemorySampleProvider({});
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("memoryLimitWarning"), 10000);
    QTRY_VERIFY(fixture.state().value("whole_book_memory_limited").toBool());
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-memory-limit-warning-menu"));
    QVERIFY(fixture.press("memoryLimitWarning"));
    QTRY_VERIFY(fixture.visible("memoryLimitWarningDialog"));
    auto *dialog = fixture.widget("memoryLimitWarningDialog");
    QVERIFY(dialog);
    QString combinedText;
    for (auto *label : dialog->findChildren<QLabel *>())
        combinedText += label->text() + '\n';
    QVERIFY(combinedText.contains(strings::get("reader.memory_limit_warning")));
    QVERIFY(combinedText.contains(strings::get("reader.memory_limit_warning_description")));
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-memory-limit-warning"));
    QVERIFY(fixture.press("memoryLimitWarningConfirm"));
    QTRY_VERIFY(!fixture.visible("memoryLimitWarningDialog"));
    QVERIFY(!fixture.visible("memoryLimitWarning"));
}

void tour(Fixture &fixture, const QString &name, bool screenshots)
{
    const auto scene = [&](const QString &suffix) {
        return !screenshots || capture(fixture, name + '-' + suffix);
    };
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    const bool devicePreview =
            fixture.window.findChild<QComboBox *>("desktopScreenPicker")->currentIndex() != 0;
    // On narrow screens, Recent books moves the actions to a second row and hides the clock.
    const bool twoRows = fixture.visible("readingMenuRecentBooks")
            && fixture.widget("readingMenuRecentBooks")->y()
                    > fixture.widget("readingMenuReturn")->y();
    QCOMPARE(fixture.visible("menuClock"), devicePreview && !twoRows);
    QCOMPARE(fixture.visible("menuBattery"), devicePreview);
    QVERIFY(scene("menu"));
    QVERIFY(fixture.press("navigationSeek"));
    auto *navigator = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigator);
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(scene("navigate"));
    QVERIFY(fixture.press("navigationSeek"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(fixture.widget("chapter2"));
    if (screenshots)
        capturePages(fixture, name + "-chapters", "contents");
    const auto beforeChapter = fixture.state().value("position");
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool()
                                     && fixture.state().value("position") != beforeChapter,
                             30000);
    advanceIntoBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QVERIFY(scene("stats"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(!fixture.visible("chapterGraph"));
    if (screenshots) {
        activityTour(fixture, scene, [&](const QString &suffix, const char *prefix) {
            capturePages(fixture, name + '-' + suffix, prefix);
        });
        if (QTest::currentTestFailed())
            return;
        if (!fixture.visible("navigationText"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationText"));
    }
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QVERIFY(scene("text"));
    textPresetsTour(fixture, scene, screenshots);
    if (QTest::currentTestFailed())
        return;
    // The font picker leaves the page visible. Wait for the restored preset
    // to replace the hyphenation preview before capturing it.
    if (screenshots)
        QTRY_VERIFY_WITH_TIMEOUT(previewSettled(fixture), 30000);
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("fontChoice0"));
    if (screenshots)
        capturePages(fixture, name + "-fonts", "fontPager", 3);
    const auto originalTypography = fixture.state();
    const int originalSize = originalTypography.value("font_pixels").toInt();
    if (!screenshots)
        QVERIFY(fixture.press("fontChoice1"));
    QVERIFY(fixture.press("fontClose"));
    QTRY_VERIFY(!fixture.visible("choices"));
    if (!screenshots) {
        QVERIFY(fixture.press("appearanceLarger"));
        QVERIFY(fixture.press("appearanceHeavier"));
        QVERIFY(fixture.press("appearanceLooser"));
        QVERIFY(fixture.press("alignLeft"));
        QVERIFY(fixture.press("appearanceHyphenation_on"));
        QVERIFY(!fixture.visible("opticalSize")); // The bundled faces are static.
    }
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    if (!screenshots)
        QVERIFY(fixture.press("appearanceWider"));
    QVERIFY(scene("layout"));
    marginPreviewTour(fixture, scene);
    if (QTest::currentTestFailed())
        return;
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    if (screenshots) {
        capturePages(fixture, name + "-header-footer", "headerFooter");
        while (fixture.visible("headerFooterPrevious")
               && fixture.widget("headerFooterPrevious")->isEnabled())
            QVERIFY(fixture.press("headerFooterPrevious"));
        // The phone preset hides the header. Open a slot on its footer instead.
        const auto *slot =
                fixture.visible("headerFooterSlot0") ? "headerFooterSlot0" : "headerFooterSlot3";
        QVERIFY(fixture.press(slot));
        QTRY_VERIFY(fixture.visible("headerFooterChooser"));
        while (fixture.visible("headerFooterFieldsPrevious")
               && fixture.widget("headerFooterFieldsPrevious")->isEnabled())
            QVERIFY(fixture.press("headerFooterFieldsPrevious"));
        capturePages(fixture, name + "-header-footer-fields", "headerFooterFields");
        QVERIFY(fixture.press("headerFooterSlotOptions"));
        QTRY_VERIFY(fixture.visible("headerFooterSlotOptionsPopup"));
        QVERIFY(scene("header-footer-slot-options"));
        auto *slotOptions =
                dynamic_cast<ui::ModalOverlay *>(fixture.widget("headerFooterSlotOptionsPopup"));
        QVERIFY(slotOptions);
        for (const auto *optionName :
             { "headerFooterUppercase", "headerFooterGreyscale", "headerFooterAlignToMargin" }) {
            auto *option = fixture.widget(optionName);
            QVERIFY(option && fixture.revealCardRow(option));
            QVERIFY(slotOptions->rect().contains(slotOptions->card()->geometry()));
            QVERIFY(fixture.visible("headerFooterOptionsDone"));
        }
        QVERIFY(fixture.press("headerFooterOptionsCancel"));
        QTRY_VERIFY(!fixture.visible("headerFooterSlotOptionsPopup"));
        QVERIFY(fixture.press("headerFooterFieldsClose"));
    } else
        QVERIFY(scene("header-footer"));
    if (!screenshots) {
        QVERIFY(fixture.press("headerFooterPreset_alternative_a"));
        QTRY_VERIFY(fixture.widget("headerFooterClose")->isEnabled());
    }
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_VERIFY(!fixture.visible("readingMenuPanel"));
    if (!screenshots) {
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("font_pixels").toInt() > originalSize,
                                 30000);
        QVERIFY(!fixture.state().value("font_face").toString().isEmpty());
        QVERIFY(fixture.state().value("weight_steps").toInt()
                > originalTypography.value("weight_steps").toInt());
        QVERIFY(fixture.state().value("line_spacing").toInt()
                > originalTypography.value("line_spacing").toInt());
        QVERIFY(fixture.state().value("margin_pixels").toInt()
                > originalTypography.value("margin_pixels").toInt());
        QCOMPARE(fixture.state().value("text_alignment").toString(), QString("left"));
        QCOMPARE(fixture.state().value("hyphenation").toString(), QString("on"));
        QCOMPARE(fixture.state().value("header_footer_preset").toString(),
                 QString("alternative_a"));
    }
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.readingReady(), 30000);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("bookmarked").toBool(), 3000);
    QVERIFY(scene("bookmarked"));
    if (screenshots) {
        fixBookmarkDates(fixture);
        if (QTest::currentTestFailed())
            return;
        page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        QVERIFY(page);
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmark0"));
    QVERIFY(scene("bookmarks"));
    if (screenshots) {
        QVERIFY(fixture.bookmarkAction("bookmarkDelete"));
        QTRY_VERIFY(fixture.visible("removeBookmark"));
        QVERIFY(scene("bookmark-remove"));
        QVERIFY(fixture.press("keepBookmark"));
        QTRY_VERIFY(!fixture.visible("removeBookmark"));
    }
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("bookmarkListEmpty"));
    QVERIFY(fixture.widget("bookmarksTab")->x() < fixture.widget("annotationsTab")->x());
    for (const auto *name : { "bookmarksTab", "annotationsTab" }) {
        auto *heading = fixture.widget(name);
        QVERIFY(heading);
        QCOMPARE(heading->font().family(), ui::brandFont(ui::metrics::chrome::titleText).family());
        QCOMPARE(heading->font().pixelSize(), int(ui::metrics::chrome::titleText));
    }
    QVERIFY(scene("annotations"));
    if (!screenshots) {
        QVERIFY(fixture.widget("annotationMore")->isVisible());
        QVERIFY(fixture.widget("annotationMore")->isEnabled());
    }
    QVERIFY(fixture.press("bookmarkListClose"));
    if (!fixture.visible("readingMenuSearchOpen"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    auto *query = fixture.window.readerWindow()->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query);
    auto *searchDone = fixture.widget("search")->findChild<QPushButton *>("widgetKeyboardDone");
    QVERIFY(searchDone && searchDone->isVisible());
    QCOMPARE(searchDone->text(), strings::get("search_panel.search"));
    if (screenshots)
        QVERIFY(scene("search-empty"));
    QVERIFY(fixture.press("searchScope"));
    if (screenshots) {
        capturePages(fixture, name + "-search-scopes", "searchScopes");
        while (!fixture.visible("searchScope3"))
            QVERIFY(fixture.press("searchScopesPrevious"));
    }
    QVERIFY(fixture.press("searchScope3"));
    query->setText("Trevelyan");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
    auto *status = fixture.window.readerWindow()->findChild<QLabel *>("searchStatus");
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains("Searching", Qt::CaseInsensitive), 30000);
    if (screenshots) {
        QVERIFY(fixture.press("searchOptions"));
        QVERIFY(fixture.press("searchWholeWords"));
        QVERIFY(scene("search-options"));
        QVERIFY(fixture.press("searchOptionsCancel"));
        capturePages(fixture, name + "-search", "search", 3,
                     [&] { return fixture.searchResultsReady(); });
        query->setText("No matching words in this book xyzzy");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains("Searching", Qt::CaseInsensitive), 30000);
        QTRY_VERIFY(!fixture.visible("searchResult0"));
        QVERIFY(scene("search-no-results"));
        query->setText("e");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains("Searching", Qt::CaseInsensitive), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.searchResultsReady(), 30000);
        QVERIFY(fixture.press("searchPageJump"));
        QVERIFY(scene("search-page-jump"));
        auto *number = fixture.window.readerWindow()->findChild<QLineEdit *>("searchPageNumber");
        QVERIFY(number);
        const auto *validator = static_cast<const QIntValidator *>(number->validator());
        number->setText(QString::number(validator->top()));
        QVERIFY(fixture.press("searchPageGo"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.searchResultsReady(), 30000);
        QVERIFY(scene("search-last-page"));
        query->setText("Trevelyan");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
    }
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_VERIFY(!fixture.visible("search"));
    if (screenshots) {
        // Captures the same three screens as primaryViews, which the full
        // gallery skips. Opening the result again leaves the reader as it was.
        QVERIFY(scene("search-match"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("scrubberReturn"));
        QVERIFY(scene("search-return-menu"));
        QVERIFY(fixture.press("scrubberReturn"));
        QTRY_VERIFY(fixture.visible("searchOriginal") && fixture.searchResultsReady());
        QVERIFY(scene("search-restored"));
        QVERIFY(fixture.press("searchBack"));
        if (!fixture.visible("readingMenuSearchOpen"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QVERIFY(scene("search-previous"));
        QVERIFY(fixture.press("searchPreviousResults"));
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        QTRY_VERIFY(!fixture.visible("search"));
    }
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    // A narrow screen opens Settings on its section list.
    QTRY_VERIFY(fixture.visible("settingsPages") || fixture.visible("settingsRail"));
    if (screenshots) {
        for (const auto *tab : { "Display", "Controls", "Defaults", "Styling", "Kosync" }) {
            QVERIFY(fixture.press(qPrintable(QString("settings") + tab)));
            capturePages(fixture, name + "-settings-" + QString(tab).toLower(), "settingsOptions");
            if (QString(tab) == "Display") {
                // A mode that is on: its check box takes the tick. Where the
                // modes are rows, Bold Mode can be on a later page.
                QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
                QVERIFY(fixture.press("settingsBionicReading"));
                QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
                QVERIFY(capture(fixture, name + "-settings-display-modes"));
                QVERIFY(fixture.press("settingsBionicReading"));
                QVERIFY(revealSettingsOption(fixture, "settingsColumnsSettings"));
                QVERIFY(fixture.press("settingsColumnsSettings"));
                QTRY_VERIFY(fixture.visible("settingsColumnsPopup"));
                QVERIFY(fixture.press("settingsLandscapeColumns"));
                const auto *spacing = fixture.widget("settingsColumnSpacingValue");
                QVERIFY2(spacing->x() + spacing->sizeHint().width()
                                 <= spacing->parentWidget()->width(),
                         "The column spacing value is cut off");
                capturePages(fixture, name + "-settings-columns", "settingsColumnsPopup");
                QVERIFY(fixture.press("settingsColumnsCancel"));
            }
        }
        QVERIFY(fixture.press("settingsDefaults"));
        QVERIFY(revealSettingsOption(fixture, "settingsTextForNewBooks"));
        QVERIFY(fixture.press("settingsTextForNewBooks"));
        QTRY_VERIFY(fixture.visible("textPresetGallery"));
        // Previews render on the engine worker; give each one its paint.
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        QTest::qWait(100);
        QVERIFY(scene("settings-new-book-text"));
        QVERIFY(fixture.press("textPresetGalleryClose"));
        QTRY_VERIFY(!fixture.visible("textPresetGallery"));
        QVERIFY(revealSettingsOption(fixture, "settingsRestorePresets"));
        QVERIFY(fixture.press("settingsRestorePresets"));
        QTRY_VERIFY(fixture.visible("settingsRestorePresetsConfirmation"));
        QVERIFY(scene("settings-restore-presets"));
        QVERIFY(fixture.press("settingsKeepPresets"));
        QTRY_VERIFY(!fixture.visible("settingsRestorePresetsConfirmation"));
        QVERIFY(revealSettingsOption(fixture, "settingsRestoreBookDefaults"));
        QVERIFY(fixture.press("settingsRestoreBookDefaults"));
        QTRY_VERIFY(fixture.visible("settingsRestoreBookConfirmation"));
        QVERIFY(scene("settings-restore-book"));
        QVERIFY(fixture.press("settingsKeepBookDefaults"));
        QTRY_VERIFY(!fixture.visible("settingsRestoreBookConfirmation"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsTimeRemainingFormat"));
        QVERIFY(fixture.press("settingsTimeRemainingFormat"));
        QTRY_VERIFY(fixture.visible("settingsTimeRemainingFormatPopup"));
        QVERIFY(scene("settings-time-remaining-format"));
        QVERIFY(fixture.press("settingsTimeRemainingFormat_detailed"));
        QTRY_VERIFY(!fixture.visible("settingsTimeRemainingFormatPopup"));
        QVERIFY(fixture.press("settingsBack"));
        QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
        QVERIFY(fixture.press("settingsRendering"));
        QTRY_VERIFY(fixture.visible("settingsRenderingPopup"));
        QVERIFY(scene("settings-rendering"));
        QVERIFY(fixture.press("settingsRendering_hybrid"));
        QTRY_VERIFY(!fixture.visible("settingsRenderingPopup"));
        QVERIFY(revealSettingsOption(fixture, "settingsSessionTimeout"));
        QVERIFY(fixture.press("settingsSessionTimeout"));
        QTRY_VERIFY(fixture.visible("settingsSessionTimeoutPopup"));
        capturePages(fixture, name + "-session-timeout", "settingsSessionTimeout");
        while (fixture.visible("settingsSessionTimeoutPrevious")
               && fixture.widget("settingsSessionTimeoutPrevious")->isEnabled())
            QVERIFY(fixture.press("settingsSessionTimeoutPrevious"));
        QVERIFY(fixture.press("settingsSessionTimeout_15"));
        QTRY_VERIFY(!fixture.visible("settingsSessionTimeoutPopup"));
        QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
        QVERIFY(fixture.press("settingsDebugMode"));
        QVERIFY(fixture.press("settingsStyling"));
        for (auto *previous = fixture.widget("settingsOptionsPrevious");
             previous && previous->isVisible() && previous->isEnabled();)
            QVERIFY(fixture.press("settingsOptionsPrevious"));
        for (const auto &[row, popup, suffix] :
             { std::tuple{ "settingsWordSpacing", "settingsWordSpacingPopup",
                           "styling-word-spacing" },
               std::tuple{ "settingsJustification", "settingsJustificationPopup",
                           "styling-justification" },
               std::tuple{ "settingsHangingPunctuation", "settingsHangingPunctuationPopup",
                           "styling-hanging-punctuation" },
               std::tuple{ "settingsRuledLines", "settingsRuledLinesPopup", "styling-ruled-lines" },
               std::tuple{ "settingsWidowsOrphans", "settingsWidowsOrphansPopup",
                           "styling-widows" } }) {
            QVERIFY(revealSettingsOption(fixture, row));
            QVERIFY(fixture.press(row));
            QTRY_VERIFY(fixture.visible(popup));
            QTRY_VERIFY_WITH_TIMEOUT(
                    fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(),
                    10000);
            if (QString(row) == "settingsWordSpacing") {
                auto *slider = fixture.widget("settingsWordSpacingSlider");
                QVERIFY(slider);
                const int inset = ui::metrics::control::sliderInset;
                QVERIFY(fixture.click(
                        slider,
                        { inset + (slider->width() - 2 * inset) / 4, slider->height() / 2 }));
                QTRY_COMPARE(slider->property("value").toInt(), 90);
                QTRY_VERIFY_WITH_TIMEOUT(
                        fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(),
                        10000);
                QVERIFY(scene(suffix));
                QVERIFY(fixture.click(slider, slider->rect().center()));
            } else {
                QVERIFY(scene(suffix));
            }
            if (QString(row) == "settingsJustification") {
                QVERIFY(fixture.press("settingsJustification_smart"));
                QVERIFY(scene("styling-justification-smart"));
                QVERIFY(fixture.press("settingsJustification_classic"));
            }
            if (QString(row) == "settingsHangingPunctuation") {
                QVERIFY(fixture.press("settingsHangingPunctuation_on"));
                QVERIFY(scene("styling-hanging-punctuation-on"));
                QVERIFY(fixture.press("settingsHangingPunctuation_off"));
            }
            if (QString(row) == "settingsRuledLines") {
                QVERIFY(fixture.press("settingsRuledLines_solid"));
                QVERIFY(scene("styling-ruled-lines-solid"));
                for (const auto *choice :
                     { "settingsRuledLines_dotted", "settingsRuledLinesShade_dark",
                       "settingsRuledLinesWidth_page", "settingsRuledLinesOffsetMore",
                       "settingsRuledLinesOffsetMore", "settingsRuledLinesOffsetMore" })
                    QVERIFY(fixture.press(choice));
                QTRY_VERIFY_WITH_TIMEOUT(
                        fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(),
                        10000);
                QVERIFY(scene("styling-ruled-lines-dotted"));
                for (const auto *choice :
                     { "settingsRuledLinesShade_medium", "settingsRuledLinesWidth_column",
                       "settingsRuledLinesOffsetLess", "settingsRuledLinesOffsetLess",
                       "settingsRuledLinesOffsetLess", "settingsRuledLines_off" })
                    QVERIFY(fixture.press(choice));
            }
            if (QString(row) == "settingsWidowsOrphans") {
                QVERIFY(fixture.press("settingsWidowsOrphans_avoid"));
                QVERIFY(scene("styling-widows-avoid"));
                QVERIFY(fixture.press("settingsWidowsOrphans_allow"));
                QVERIFY(scene("styling-widows-allow"));
                QVERIFY(fixture.press("settingsWidowsOrphans_publisher"));
            }
            QVERIFY(fixture.press(qPrintable(QString(popup).replace("Popup", "Close"))));
            QTRY_VERIFY(!fixture.visible(popup));
        }
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
        QVERIFY(fixture.press("settingsDebugMode"));
        QVERIFY(fixture.press("settingsStyling"));
    }
    const bool fill =
            fixture.window.findChild<QComboBox *>("desktopScreenPicker")->currentIndex() == 0;
    QCOMPARE(fixture.visible("settingsDictionaries"), fill);
    QVERIFY(!fixture.widget("settingsUI"));
    QVERIFY(!fixture.widget("hideStatusBar"));
    if (fill) {
        QVERIFY(fixture.press("settingsDictionaries"));
        if (screenshots) {
            // Disk space is a host input, like the clock. Keep it fixed in
            // the screenshot fixture while retaining the real catalogue UI.
            auto *dictionaries =
                    dynamic_cast<reader::DictionariesPage *>(fixture.widget("dictionaries"));
            QVERIFY(dictionaries);
            dictionaries->setStorage({}, 32000000000LL);
        }
        QTRY_VERIFY(fixture.visible("dictionaryRow0"));
        QTRY_VERIFY(fixture.widget("dictionaryRow0")->width()
                    == fixture.widget("dictionaryRow0")->parentWidget()->width());
        QVERIFY(fixture.widget("dictionaryRow0")->width() > 200);
        QVERIFY(scene("dictionaries"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(!fixture.visible("settingsDictionaryFontSize"));
        QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
        QVERIFY(fixture.press("settingsTheming"));
        QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFontSize"));
        QVERIFY(scene("dictionary-ui"));
        QVERIFY(fixture.press("settingsDictionaryFontSize"));
        QTRY_VERIFY(fixture.visible("settingsDictionaryFontSizePopup"));
        QVERIFY(scene("dictionary-font-sizes"));
        QVERIFY(fixture.press("settingsDictionaryFontSize100"));
        QTRY_VERIFY(!fixture.visible("settingsDictionaryFontSizePopup"));
    }
    QVERIFY(fixture.press("settingsAbout"));
    QTRY_VERIFY(fixture.visible("aboutVersion"));
    if (screenshots)
        capturePages(fixture, name + "-about", "settingsOptions");
    else
        QVERIFY(scene("about"));
    if (screenshots) {
        QVERIFY(fixture.press("openAcknowledgments"));
        QTRY_VERIFY(fixture.visible("acknowledgments"));
        QVERIFY(scene("acknowledgments"));
        QVERIFY(fixture.press("acknowledgment0"));
        QTRY_VERIFY(fixture.visible("licenseText"));
        QVERIFY(scene("license"));
        QVERIFY(fixture.press("acknowledgmentsBack"));
        QVERIFY(fixture.press("acknowledgmentsBack"));
        // The desktop app shows the update controls and always reports the latest version.
        QVERIFY(fixture.press("manageUpdates"));
        QTRY_VERIFY(fixture.visible("updateChannels"));
        QVERIFY(scene("updates"));
        QVERIFY(fixture.press("updateChannels"));
        QTRY_VERIFY(fixture.visible("updateBeta"));
        QVERIFY(scene("update-channel"));
        QVERIFY(fixture.press("updateBeta"));
        QTRY_VERIFY(fixture.visible("automaticUpdateChecks"));
        QVERIFY(fixture.press("automaticUpdateChecks"));
        QTRY_VERIFY(fixture.visible("automaticUpdatesDaily"));
        QVERIFY(scene("update-schedule"));
        QVERIFY(fixture.press("automaticUpdatesOff"));
        QTRY_VERIFY(fixture.visible("checkForUpdate"));
        QVERIFY(fixture.press("checkForUpdate"));
        QTRY_VERIFY(fixture.visible("closeUpdateResult"));
        QVERIFY(scene("update-current"));
        QVERIFY(fixture.press("closeUpdateResult"));
        QTRY_VERIFY(fixture.visible("closeUpdateSettings"));
        QVERIFY(fixture.press("closeUpdateSettings"));
        QTRY_VERIFY(!fixture.visible("updateSettings"));
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (screenshots)
        openPrologueBody(fixture);
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.visible("annotationHeader"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(scene("annotating"));
    QVERIFY(fixture.press("readingPage"));
    if (screenshots) {
        const auto word = fixture.wordPoint();
        QVERIFY(word.x() >= 0);
        QVERIFY(fixture.selectWord(page, word));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
        // The menu opens on release. A tap outside it keeps the outlined draft,
        // and a tap on the draft opens the menu again.
        QTRY_VERIFY(fixture.visible("annotationStyle_shaded"));
        QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
        QTRY_VERIFY(!fixture.visible("annotationPopover"));
        QVERIFY(scene("annotation-start"));
        QVERIFY(fixture.click(page, word));
        QTRY_VERIFY(fixture.visible("annotationStyle_shaded"));
        QVERIFY(scene("annotation-actions"));
        QVERIFY(fixture.press("annotationStyle_shaded"));
        QVERIFY(fixture.press("annotationSave"));
        QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
        QTRY_VERIFY(!fixture.visible("annotationPopover"));
        // Persistence finishes before the engine delivers saved markup. Wait
        // for the yellow mark at the selected word before capturing the page.
        const auto savedTintPixels = [&] {
            const auto image = page->snapshot();
            const auto area =
                    QRect(word - QPoint(80, 80), QSize(160, 160)).intersected(image.rect());
            int colored = 0;
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    colored += pixel.red() > pixel.blue() + 5 && pixel.green() > pixel.blue() + 5;
                }
            return colored;
        };
        QTRY_VERIFY(savedTintPixels() > 0);
        QVERIFY(scene("annotation-saved"));
        QVERIFY(fixture.selectWord(page, word));
        QTRY_VERIFY(fixture.visible("annotationEdit"));
        QVERIFY(scene("annotation-edit"));
        QVERIFY(fixture.press("annotationAddNote"));
        QTRY_VERIFY(fixture.visible("noteText"));
        auto *noteText = qobject_cast<QTextEdit *>(fixture.widget("noteText"));
        QVERIFY(noteText);
        noteText->setPlainText(QStringLiteral(
                "Named on a whim, and yet the machines grew into their names. Compare the "
                "proof presses in chapter 3."));
        noteText->moveCursor(QTextCursor::End);
        QVERIFY(scene("annotation-note-editor"));
        QVERIFY(fixture.press("noteSave"));
        QTRY_VERIFY(!fixture.visible("noteEditor"));
        QTRY_VERIFY(!fixture.stored("highlights.json", "highlights")
                             .first()
                             .toObject()
                             .value("note")
                             .toString()
                             .isEmpty());
        QVERIFY(fixture.selectWord(page, word));
        QTRY_VERIFY(fixture.visible("annotationEditNote"));
        QVERIFY(scene("annotation-note"));
        QVERIFY(fixture.press("annotationAppearance"));
        QTRY_VERIFY(fixture.visible("annotationDiscard"));
        QVERIFY(scene("annotation-note-color"));
        QVERIFY(fixture.press("annotationDiscard"));
        QTRY_VERIFY(fixture.visible("annotationEditNote"));
        // Adjusting the range: Apply changes, Edit note and Discard.
        QVERIFY(fixture.press("annotationEdit"));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
        QVERIFY(fixture.click(page, word));
        QTRY_VERIFY(fixture.visible("annotationEditNote") && fixture.visible("annotationSave"));
        QVERIFY(scene("annotation-adjust"));
        QVERIFY(fixture.press("annotationCancel"));
        QTRY_VERIFY(page->annotationHandleRect(true).isEmpty());
        QVERIFY(fixture.selectWord(page, word));
        QTRY_VERIFY(fixture.visible("annotationEditNote"));
        QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
        QTRY_VERIFY(!fixture.visible("annotationPopover"));
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    if (screenshots) {
        QTRY_VERIFY(!fixture.visible("annotationModeNotice"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        // The book has a bookmark, so the list opens on Bookmarks.
        QTRY_VERIFY(fixture.visible("annotationsTab"));
        QVERIFY(fixture.press("annotationsTab"));
        QTRY_VERIFY(fixture.widget("annotationMore")->isVisible()
                    && fixture.widget("annotationMore")->isEnabled());
        QVERIFY(fixture.widget("annotationMore")->x() > fixture.widget("marksSort")->x());
        QVERIFY(scene("annotation-export-list"));
        QVERIFY(fixture.press("annotationMore"));
        QTRY_VERIFY(fixture.visible("annotationExportHtml"));
        QVERIFY(scene("annotation-export-menu"));
        auto *exportAction = qobject_cast<QPushButton *>(fixture.widget("annotationExportHtml"));
        auto *canvas = fixture.window.findChild<QGraphicsView *>();
        QVERIFY(exportAction && canvas);
        const auto exportPoint = canvas->mapFromScene(
                exportAction->mapTo(fixture.window.readerWindow(), exportAction->rect().center()));
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, exportPoint);
        QTRY_VERIFY(exportAction->isDown());
        QVERIFY(scene("annotation-export-pressed"));
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, exportPoint);
        QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
        QVERIFY(scene("annotation-export-confirmation"));
        QVERIFY(fixture.press("annotationExportConfirm"));
        QTRY_VERIFY(fixture.visible("annotationExportDone"));
        QVERIFY(scene("annotation-export-saved"));
        QVERIFY(fixture.press("annotationExportDone"));
    }
}
} // namespace desktop_tests
