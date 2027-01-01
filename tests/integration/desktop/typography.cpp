#include "app/reader/activity/activity_calendar.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/settings/controls/tap_zone_button.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_overlay.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::labelBaselines_data()
{
    QTest::addColumn<QString>("name");
    for (const auto *name :
         { "tapZone", "settingsOptionsPage", "activityMonthsPage", "graphChapterWords",
           "graphBookWords", "sleepEditorBackdrop", "sleepEditorStatus" })
        QTest::newRow(name) << QString(name);
}

// Checks that descenders do not move captions or changing labels in fixed rows.
void DesktopTests::labelBaselines()
{
    QFETCH(QString, name);
    QWidget host;
    ui::TapZoneButton zone(tapZones::Layout::LeftRight, tapZones::MenuTap::Enabled, false, &host);
    if (name == "settingsOptionsPage")
        new reader::SettingsPanel(&host, {});
    ActivityCalendar calendar(&host, false);
    ChapterGraph graph(&host);
    reader::SleepEditor editor(&host, {});
    host.show();
    graph.show();
    auto *label = host.findChild<QLabel *>(name);
    QVERIFY(label || name == "tapZone");
    if (label)
        label->setFixedSize(ui::px(320), ui::px(60));
    else
        zone.resize(zone.sizeHint());

    // The top of H must stay on the same row when a g extends below the baseline.
    const auto inkRows = [&](const QString &text) {
        QImage image;
        if (label) {
            label->setText(text);
            image = label->grab(label->contentsRect()).toImage();
        } else {
            zone.setText(text);
            image = zone.grab(QRect(0, ui::px(232), zone.width(), ui::px(40))).toImage();
        }
        QRect rows;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qGray(image.pixel(x, y)) < 180) {
                    rows |= QRect(0, y, 1, 1);
                    break;
                }
        return rows;
    };
    const auto plain = inkRows("H");
    const auto descender = inkRows("Hg");
    QVERIFY(!plain.isEmpty());
    QCOMPARE(descender.top(), plain.top());
    QVERIFY(descender.bottom() > plain.bottom());
}

void DesktopTests::inpageFootnotes_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void DesktopTests::inpageFootnotes()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    inpageFootnotesTour(fixture, dark ? "six-inch-dark" : "six-inch-light", false);
}

// Force page breaks so searches before, on and after the reference must all
// reach the citing paragraph, even with an identically labeled backlink.
void DesktopTests::footnoteReferenceAcrossPages()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><body>"
            "<p>Opening paragraph.</p>"
            "<p style='page-break-before:always'>Before the citation.</p>"
            "<p style='page-break-before:always'>Citing paragraph."
            "<a id='ref' epub:type='noteref' href='Notes/foot%20notes.xhtml#short'>[1]</a></p>"
            "<p style='page-break-before:always'>After the citation."
            "<a role='doc-backlink' href='#ref'>[1]</a></p>"
            "<p style='page-break-before:always'>Final paragraph.</p></body></html>";
    const auto path = fixture.directory.filePath("citation.epub");
    QVERIFY(writeBook(fixture.directory.path(), "citation.epub", files));
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["inpage_footnotes"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    for (const auto *phrase : { "Before the citation", "Citing paragraph", "After the citation" }) {
        findFootnoteReference(fixture, path, phrase, "[1]");
        if (QTest::currentTestFailed())
            return;
        const bool citing = fixture.coordinateQuery(path, false, [](EngineDocument &document) {
            return !document.searchPage("Citing paragraph", document.page()).hits.isEmpty();
        });
        QVERIFY2(citing, phrase);
    }
}

// Checks the Page spacing sheet through the reader: every mode and scope, the sample, one and two columns, and saved values.
void DesktopTests::verticalJustification()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    verticalJustificationTour(fixture, "six-inch-light", false);
}

void DesktopTests::advancedText_data()
{
    QTest::addColumn<int>("dpi");
    QTest::addColumn<QString>("bookFont");
    QTest::addColumn<QString>("alignment");
    QTest::newRow("300dpi") << 300 << QString("NV Literata") << QString("left");
    QTest::newRow("native") << 0 << QString("NV Literata") << QString("justify");
    QTest::newRow("publisher-300dpi") << 300 << QString() << QString("publisher");
    QTest::newRow("publisher-native") << 0 << QString() << QString("right");
}

// Checks rendered Styling options, drafts until Settings closes, and global persistence.
void DesktopTests::advancedText()
{
    QFETCH(int, dpi);
    QFETCH(QString, bookFont);
    QFETCH(QString, alignment);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["debug_mode"] = true;
    preferences["last_text_layout"] =
            QJsonObject{ { "font_face", bookFont }, { "text_alignment", alignment } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto *resolution = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    QVERIFY(resolution);
    resolution->setCurrentIndex(resolution->findData(dpi));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    // Let the first page paint and Hybrid prepare its neighbours before
    // Settings covers the page and the test blocks the engine worker.
    auto *openingReader = fixture.window.readerWindow();
    QVERIFY(openingReader);
    QTRY_VERIFY_WITH_TIMEOUT(openingReader->isVisible() && !openingReader->automation().busy(),
                             10000);
    QCOMPARE(fixture.state().value("font_face").toString(), bookFont);
    const auto beforeStyling = fixture.state();
    const auto sampleFace =
            bookFont.isEmpty() ? fixture.state().value("text_font_face").toString() : bookFont;
    QVERIFY(!sampleFace.isEmpty());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    // Entering Styling must not request samples. Opening a sheet requests
    // only that feature, and reopening it reuses the prepared choices.
    {
        auto *panel = static_cast<reader::SettingsPanel *>(fixture.widget("settingsPanel"));
        QVERIFY(panel);
        const auto prepare = panel->stylingRequested;
        QVector<reader::SettingsPanel::AdvancedText> requested;
        panel->stylingRequested = [&](reader::SettingsPanel::AdvancedText feature) {
            requested.append(feature);
            prepare(feature);
        };
        auto restorePrepare = qScopeGuard([&] { panel->stylingRequested = prepare; });

        struct Gate
        {
            QSemaphore release;
            std::atomic_bool entered{ false };
        };

        // Opening the menu makes Hybrid prepare neighbouring pages again.
        // Let that finish before blocking its worker.
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.window.readerWindow()->automation().busy(), 10000);
        auto gate = std::make_shared<Gate>();
        auto unblock = qScopeGuard([gate] { gate->release.release(); });
        qt::invoke(
                engineWorker(),
                [gate] {
                    EngineJob activity;
                    gate->entered.store(true);
                    gate->release.acquire();
                },
                Qt::QueuedConnection);
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.press("settingsStyling"));
        QVERIFY(requested.isEmpty());
        QVERIFY(!fixture.window.readerWindow()->automation().busy());
        // Opening a page illustration must not wait for the engine.
        for (const auto *row : { "settingsWidowsOrphans", "settingsVerticalSpacing" }) {
            for (int page = 0; page < 4
                 && !fixture.widget(row)->visibleRegion().contains(
                         fixture.widget(row)->rect().center());
                 ++page)
                QVERIFY(fixture.press("settingsOptionsNext"));
            QVERIFY(fixture.press(row));
            QCOMPARE(requested.size(), QString(row) == "settingsWidowsOrphans" ? 1 : 2);
            QVERIFY(fixture.widget("settingsStylingPreview")->property("sample_ready").toBool());
            const QPointer<QWidget> closedSheet =
                    fixture.widget(qPrintable(QString(row) + "Popup"));
            QVERIFY(fixture.press(qPrintable(QString(row) + "Close")));
            QTRY_VERIFY(closedSheet.isNull());
            const int prepared = requested.size();
            QVERIFY(fixture.press(row));
            QCOMPARE(requested.size(), prepared);
            QVERIFY(fixture.widget("settingsStylingPreview")->property("sample_ready").toBool());
            QVERIFY(fixture.press(qPrintable(QString(row) + "Close")));
        }
        for (int page = 0; page < 4 && fixture.visible("settingsOptionsPrevious")
             && fixture.widget("settingsOptionsPrevious")->isEnabled();
             ++page)
            QVERIFY(fixture.press("settingsOptionsPrevious"));
        gate->release.release();
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.window.readerWindow()->automation().busy(), 10000);
    }
    QTRY_VERIFY(fixture.visible("settingsClose"));
    QVERIFY(fixture.visible("settingsTitle"));
    QCOMPARE(fixture.widget("settingsTitle")->font().family(),
             ui::brandFont(ui::metrics::chrome::titleText).family());
    QCOMPARE(fixture.widget("settingsTitle")->font().pixelSize(),
             int(ui::metrics::chrome::titleText));
    for (const auto *name : { "readingMenuReturn", "readingMenuSettings", "readingMenuSearchOpen",
                              "readingMenuBookmarks", "readingMenuAnnotate" })
        QVERIFY2(!fixture.visible(name), name);
    auto *continuation = qobject_cast<QLabel *>(fixture.widget("settingsOptionsContinuationHint"));
    QVERIFY(continuation);
    // The hint only appears if the last complete row leaves enough room.
    const bool hintOnFirstPage = continuation->isVisible();
    QVERIFY(continuation->font().italic());
    QVERIFY(fixture.press("settingsOptionsNext"));
    QTRY_VERIFY(!continuation->isVisible());
    QVERIFY(fixture.press("settingsOptionsPrevious"));
    QTRY_COMPARE(continuation->isVisible(), hintOnFirstPage);
    QVERIFY(fixture.widget("settingsJustification")
                    ->visibleRegion()
                    .contains(fixture.widget("settingsJustification")->rect()));
    const auto reveal = [&fixture](const char *name) {
        for (int page = 0; page < 8; ++page) {
            auto *row = fixture.widget(name);
            if (row && row->visibleRegion().contains(row->rect().center()))
                return true;
            if (!fixture.press("settingsOptionsNext"))
                return false;
            QCoreApplication::processEvents();
        }
        return false;
    };
    QVERIFY(reveal("settingsWordSpacing"));
    auto *wordSpacing = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsWordSpacing"));
    QVERIFY(wordSpacing);
    QCOMPARE(wordSpacing->caption(), strings::percentage(100));
    QVERIFY(fixture.press("settingsWordSpacing"));
    QTRY_VERIFY(fixture.visible("settingsWordSpacingSlider"));
    // The sheet shows CREngine pages of a bundled sample. They arrive from
    // the engine worker, and every option must look different.
    const auto preview = [&fixture] {
        auto *widget = fixture.widget("settingsStylingPreview");
        return widget ? widget->grab().toImage() : QImage();
    };
    // Some options can lay out these lines the same way, for example two
    // spacings on justified text. At least two options must differ.
    const auto compareOptions = [&](const char *popup, const QStringList &names) {
        QVector<QImage> images;
        int descriptionHeight = -1;
        for (const auto &name : names) {
            QVERIFY(fixture.press(qPrintable(name)));
            QTRY_VERIFY(qobject_cast<QPushButton *>(fixture.widget(qPrintable(name)))->isChecked());
            // Choosing keeps the sheet open, so the options can be compared.
            QVERIFY(fixture.visible(popup));
            // A longer description must not move the controls below it.
            const int height = fixture.widget("settingsAdvancedTextDescription")->height();
            QVERIFY2(descriptionHeight < 0 || height == descriptionHeight, qPrintable(name));
            descriptionHeight = height;
            QCoreApplication::processEvents();
            const auto image = preview();
            QVERIFY(!image.isNull());
            if (!images.contains(image))
                images.append(image);
        }
        QVERIFY2(images.size() > 1, popup);
    };
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    QVERIFY(!fixture.visible("settingsStylingSameNote"));
    auto *slider = qobject_cast<QSlider *>(fixture.widget("settingsWordSpacingSlider"));
    auto *value = qobject_cast<QLabel *>(fixture.widget("settingsWordSpacingValue"));
    QVERIFY(slider && value);
    QCOMPARE(slider->minimum(), 80);
    QCOMPARE(slider->maximum(), 120);
    QCOMPARE(slider->value(), 100);
    QCOMPARE(value->text(), strings::percentage(100));
    const auto center = slider->rect().center();
    QWheelEvent wheel(center, slider->mapToGlobal(center), {}, { 0, 120 }, Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(slider, &wheel);
    QCOMPARE(slider->value(), 100);
    QCOMPARE(value->text(), strings::percentage(100));
    QCOMPARE(wordSpacing->caption(), strings::percentage(100));
    const auto normalSpacing = preview();
    QVERIFY(!normalSpacing.isNull());
    const int inset = ui::metrics::control::sliderInset;
    const QPoint target(inset + qRound((slider->width() - 2 * inset) * 7 / 40.0),
                        slider->height() / 2);
    QTest::mousePress(slider, Qt::LeftButton, {}, slider->rect().center());
    QTest::mouseMove(slider, target);
    QCOMPARE(slider->value(), 87);
    QCOMPARE(value->text(), strings::percentage(87));
    QCOMPARE(wordSpacing->caption(), strings::percentage(100));
    QTest::mouseRelease(slider, Qt::LeftButton, {}, target);
    QCOMPARE(wordSpacing->caption(), strings::percentage(87));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    if (alignment == "left")
        QVERIFY(preview() != normalSpacing);
    QVERIFY(fixture.press("settingsWordSpacingMore"));
    QCOMPARE(slider->value(), 88);
    QCOMPARE(value->text(), strings::percentage(88));
    QVERIFY(fixture.press("settingsWordSpacingLess"));
    QCOMPARE(slider->value(), 87);
    QVERIFY(fixture.press("settingsWordSpacingClose"));
    QTRY_VERIFY(!fixture.visible("settingsWordSpacingPopup"));
    QCOMPARE(wordSpacing->caption(), strings::percentage(87));
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("word_spacing"));
    QVERIFY(reveal("settingsJustification"));
    auto *justification =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsJustification"));
    QVERIFY(justification);
    QCOMPARE(justification->caption(), strings::get("settings.justification_classic").toUpper());
    QVERIFY(fixture.press("settingsJustification"));
    QTRY_VERIFY(fixture.visible("settingsJustification_smart"));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    auto *classic =
            dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsJustification_classic"));
    auto *smart =
            dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsJustification_smart"));
    QVERIFY(classic && smart && classic->isChecked() && !smart->isChecked());
    auto *modeNote = qobject_cast<QLabel *>(fixture.widget("settingsJustificationNote"));
    QVERIFY(modeNote && modeNote->visibleRegion().contains(modeNote->rect()));
    QCOMPARE(modeNote->text(), strings::get("settings.justification_experimental"));
    QVERIFY(modeNote->font().italic());
    const auto bottom = smart->mapTo(modeNote->parentWidget(), smart->rect().bottomLeft());
    QVERIFY(modeNote->y() > bottom.y());
    for (auto *option : { classic, smart }) {
        QVERIFY(!option->descriptionText().contains(modeNote->text()));
        QVERIFY(option->presentation().indicator == ui::DescribedOption::Indicator::Radio);
        QVERIFY(!option->descriptionText().isEmpty());
        QVERIFY(option->visibleRegion().contains(option->rect()));
    }
    const auto captureMode = [&fixture](const QString &mode) {
        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(fixture.window.readerWindow()->grab().save(
                    output + "/justification-" + mode + "-" + QTest::currentDataTag() + ".png"));
        }
    };
    captureMode("classic");
    const auto classicPreview = preview();
    QVERIFY(fixture.press("settingsJustification_smart"));
    QVERIFY(smart->isChecked() && !classic->isChecked());
    QVERIFY(fixture.visible("settingsJustificationPopup"));
    QTRY_VERIFY(preview() != classicPreview);
    captureMode("smart");
    QVERIFY(fixture.press("settingsJustification_classic"));
    QTRY_COMPARE(preview(), classicPreview);
    QVERIFY(fixture.press("settingsJustification_smart"));
    QVERIFY(fixture.press("settingsJustificationClose"));
    QTRY_VERIFY(!fixture.visible("settingsJustificationPopup"));
    QCOMPARE(justification->caption(), strings::get("settings.justification_smart").toUpper());
    captureMode("summary");
    QVERIFY(reveal("settingsJustificationTracking"));
    auto *tracking =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsJustificationTracking"));
    auto *widows = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsWidowsOrphans"));
    QVERIFY(tracking && widows);
    QCOMPARE(tracking->accessibleDescription(),
             strings::get("settings.justification_tracking_summary"));
    QCOMPARE(widows->accessibleDescription(), strings::get("settings.widows_orphans_summary"));
    QVERIFY(tracking->height() >= tracking->heightForWidth(tracking->width()));
    const auto *advancedHeading = fixture.widget("settingsStylingAdvancedTextHeading");
    const auto *breaksHeading = fixture.widget("settingsStylingVerticalSpacingHeading");
    const auto *normalizationHeading = fixture.widget("settingsStylingNormalizationHeading");
    const auto *contentHeading = fixture.widget("settingsStylingAdvancedContentHeading");
    QVERIFY(advancedHeading && breaksHeading && normalizationHeading && contentHeading);
    QVERIFY(advancedHeading->y() < breaksHeading->y()
            && breaksHeading->y() < normalizationHeading->y()
            && normalizationHeading->y() < contentHeading->y());
    QCOMPARE(tracking->caption(), strings::get("settings.justification_tracking_off").toUpper());
    QCOMPARE(widows->caption(), strings::get("settings.widows_orphans_publisher").toUpper());
    QVERIFY(fixture.press("settingsJustificationTracking"));
    QTRY_VERIFY(fixture.visible("settingsTracking_more"));
    auto *notice = qobject_cast<QLabel *>(fixture.widget("settingsTrackingAlignmentNotice"));
    QVERIFY(notice && notice->isVisible());
    const auto suffix = alignment == "left" ? "left"
            : alignment == "justify"        ? "justified"
            : alignment == "publisher"      ? "publisher"
                                            : "other";
    QCOMPARE(notice->text(),
             strings::get((QString("settings.justification_tracking_current_") + suffix)
                                  .toUtf8()
                                  .constData()));
    QVERIFY(notice->visibleRegion().contains(notice->rect()));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    compareOptions("settingsTrackingPopup",
                   { "settingsTracking_off", "settingsTracking_subtle", "settingsTracking_more" });
    QVERIFY(fixture.press("settingsTrackingClose"));
    QTRY_VERIFY(!fixture.visible("settingsTrackingPopup"));
    QCOMPARE(tracking->caption(), strings::get("settings.justification_tracking_more").toUpper());
    QVERIFY(reveal("settingsHangingPunctuation"));
    auto *hanging = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsHangingPunctuation"));
    QVERIFY(hanging);
    QCOMPARE(hanging->caption(), strings::get("common.off").toUpper());
    QVERIFY(fixture.press("settingsHangingPunctuation"));
    QTRY_VERIFY(fixture.visible("settingsHangingPunctuation_on"));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    // The paper must keep its logical size on Retina too. Measure the painted
    // sample rather than accepting a correctly sized but mostly empty widget.
    const auto sampleImage = preview();
    const auto background = sampleImage.pixel(0, 0);
    int sampleLeft = sampleImage.width(), sampleRight = -1;
    for (int y = 0; y < sampleImage.height(); ++y)
        for (int x = 0; x < sampleImage.width(); ++x)
            if (sampleImage.pixel(x, y) != background) {
                sampleLeft = qMin(sampleLeft, x);
                sampleRight = qMax(sampleRight, x);
            }
    const qreal paintedWidth = (sampleRight - sampleLeft + 1) / sampleImage.devicePixelRatio();
    QVERIFY(paintedWidth
            >= qMin(ui::px(600),
                    fixture.widget("settingsStylingPreview")->width() - 2 * ui::px(48)));
    compareOptions("settingsHangingPunctuationPopup",
                   { "settingsHangingPunctuation_off", "settingsHangingPunctuation_on" });
    QVERIFY(fixture.press("settingsHangingPunctuationClose"));
    QTRY_VERIFY(!fixture.visible("settingsHangingPunctuationPopup"));
    QCOMPARE(hanging->caption(), strings::get("common.on").toUpper());
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("hanging_punctuation"));
    QVERIFY(reveal("settingsWidowsOrphans"));
    QVERIFY(fixture.press("settingsWidowsOrphans"));
    QTRY_VERIFY(fixture.visible("settingsWidowsOrphans_avoid"));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    auto *sheet = fixture.widget("settingsWidowsOrphansPopup");
    auto *samplePages = fixture.widget("settingsStylingPreview");
    QVERIFY(sheet && samplePages && samplePages->visibleRegion().contains(samplePages->rect()));
    // Keeping lines together changes the native page-break illustration.
    compareOptions("settingsWidowsOrphansPopup",
                   { "settingsWidowsOrphans_allow", "settingsWidowsOrphans_avoid" });
    QVERIFY(!fixture.visible("settingsStylingSameNote"));
    QVERIFY(fixture.press("settingsWidowsOrphansClose"));
    QTRY_VERIFY(!fixture.visible("settingsWidowsOrphansPopup"));
    const auto saved = storage::readJson(fixture.paths.preferences());
    QVERIFY(!saved.contains("justification_tracking"));
    QCOMPARE(saved.value("widows_orphans"), preferences.value("widows_orphans"));
    // The preview changes while the book keeps its applied typography until Settings closes.
    const auto duringStyling = fixture.state();
    for (const auto *key : { "word_spacing", "smart_justification", "justification_tracking",
                             "hanging_punctuation", "widows_orphans" })
        QCOMPARE(duringStyling.value(key), beforeStyling.value(key));
    // Fallback fonts are font defaults, in the Defaults tab with Default font.
    QVERIFY(fixture.press("settingsDefaults"));
    auto *defaultsPage = fixture.widget("settingsDefaultsOptions");
    QVERIFY(defaultsPage);
    for (const auto *name : { "settingsDefaultsFontsFamiliesHeading", "settingsSerifFont",
                              "settingsSansFont", "settingsMonoFont" })
        QVERIFY2(defaultsPage->isAncestorOf(fixture.widget(name)), name);
    auto *closeSettings = qobject_cast<QPushButton *>(fixture.widget("settingsClose"));
    QVERIFY(closeSettings);
    QCOMPARE(closeSettings->accessibleName(), strings::get("settings.close"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.window.idle());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.visible("readingMenuReturn"));
    QVERIFY(!fixture.visible("readingMenuSettings"));
    QVERIFY(!fixture.visible("settingsClose"));
    // Exit-guard timing has its own lifecycle check. Here the settings
    // reflow can outlast that guard; close only after layout has settled.
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("word_spacing").toInt(), 87);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("justification_tracking").toInt(),
             15);
    QVERIFY(storage::readJson(fixture.paths.preferences()).value("hanging_punctuation").toBool());
    QVERIFY(storage::readJson(fixture.paths.preferences()).value("smart_justification").toBool());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("widows_orphans").toString(),
             "avoid");
    QTRY_COMPARE(fixture.state().value("word_spacing").toInt(), 87);
    QTRY_COMPARE(fixture.state().value("justification_tracking").toInt(), 15);
    QTRY_VERIFY(fixture.state().value("hanging_punctuation").toBool());
    QTRY_VERIFY(fixture.state().value("smart_justification").toBool());
    QTRY_COMPARE(fixture.state().value("widows_orphans").toString(), "avoid");
    if (!fixture.visible("readingMenuReturn"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    opened.clear();
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("word_spacing").toInt(), 87);
    QTRY_COMPARE(fixture.state().value("justification_tracking").toInt(), 15);
    QTRY_VERIFY(fixture.state().value("hanging_punctuation").toBool());
    QTRY_VERIFY(fixture.state().value("smart_justification").toBool());
    QTRY_COMPARE(fixture.state().value("widows_orphans").toString(), "avoid");

    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsWordSpacing"));
    QVERIFY(fixture.press("settingsWordSpacing"));
    auto *savedWordSpacing = qobject_cast<QSlider *>(fixture.widget("settingsWordSpacingSlider"));
    QVERIFY(savedWordSpacing);
    QCOMPARE(savedWordSpacing->value(), 87);
    QVERIFY(fixture.press("settingsWordSpacingClose"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
    QVERIFY(fixture.press("settingsDebugMode"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsJustificationTracking"));
    QVERIFY(!fixture.visible("settingsJustification"));
    captureMode("regular");
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(fixture.state().value("smart_justification"), QJsonValue(false));
    QCOMPARE(fixture.state().value("justification_tracking").toInt(), 15);
}

// Check the Styling sheet, its preview, the draft and the saved book.
void DesktopTests::ruledLines()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("ruled_lines").toString(), "off");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));

    QVERIFY(!fixture.widget("settingsDisplayRuledLines"));
    QVERIFY(!fixture.widget("settingsDisplayAccessibilityHeading"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsRuledLines"));
    auto *lines = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsRuledLines"));
    QVERIFY(lines);
    QCOMPARE(lines->caption(), strings::get("settings.ruled_lines_off").toUpper());
    QVERIFY(fixture.press("settingsRuledLines"));
    QTRY_VERIFY(fixture.visible("settingsRuledLinesPopup"));
    const auto preview = [&fixture] {
        QImage image;
        if (QTest::qWaitFor(
                    [&fixture] {
                        auto *widget = fixture.widget("settingsStylingPreview");
                        return widget && widget->property("sample_ready").toBool();
                    },
                    10000))
            image = fixture.widget("settingsStylingPreview")->grab().toImage();
        return image;
    };
    // Shade, width and position have no effect without lines.
    QVERIFY(!fixture.widget("settingsRuledLinesShade_dark")->isEnabled());
    QVERIFY(!fixture.widget("settingsRuledLinesWidth_page")->isEnabled());
    QVERIFY(!fixture.widget("settingsRuledLinesOffset")->isEnabled());
    QVector<QImage> previews{ preview() };
    for (const auto *choice : { "settingsRuledLines_solid", "settingsRuledLines_dotted",
                                "settingsRuledLinesShade_lightest", "settingsRuledLinesShade_light",
                                "settingsRuledLinesShade_black", "settingsRuledLinesShade_dark",
                                "settingsRuledLinesWidth_text", "settingsRuledLinesWidth_page" }) {
        QVERIFY(fixture.press(choice));
        QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget(choice))->isChecked());
        const auto image = preview();
        QVERIFY2(!image.isNull() && !previews.contains(image), choice);
        previews.append(image);
    }
    // The check mark is black on the light grays and white on the dark ones.
    for (const auto *shade : { "lightest", "light", "medium", "black", "dark" }) {
        const QString name = QStringLiteral("settingsRuledLinesShade_") + shade;
        QVERIFY(fixture.press(name.toUtf8().constData()));
        auto swatch = fixture.widget(name.toUtf8().constData())->grab().toImage();
        swatch = swatch.copy(swatch.rect().adjusted(swatch.width() / 4, swatch.height() / 4,
                                                    -swatch.width() / 4, -swatch.height() / 4));
        const bool dark = QByteArray(shade) == "dark" || QByteArray(shade) == "black";
        int marked = 0;
        for (int y = 0; y < swatch.height(); ++y)
            for (int x = 0; x < swatch.width(); ++x)
                marked += qGray(swatch.pixel(x, y)) == (dark ? 255 : 0);
        QVERIFY2(marked > 0, shade);
    }
    auto *offset = qobject_cast<QSlider *>(fixture.widget("settingsRuledLinesOffset"));
    QVERIFY(offset);
    for (int points = 1; points <= 3; ++points) {
        QVERIFY(fixture.press("settingsRuledLinesOffsetMore"));
        QCOMPARE(offset->value(), points);
        const auto image = preview();
        QVERIFY2(!image.isNull() && !previews.contains(image), qPrintable(QString::number(points)));
        previews.append(image);
    }
    // A quick second choice must not lose the picture still being drawn.
    const auto button = [&fixture](const char *name) {
        return qobject_cast<QAbstractButton *>(fixture.widget(name));
    };
    button("settingsRuledLinesShade_light")->click();
    button("settingsRuledLines_solid")->click();
    QVERIFY(!preview().isNull());
    button("settingsRuledLinesShade_dark")->click();
    button("settingsRuledLines_dotted")->click();
    QCOMPARE(preview(), previews.last());
    QVERIFY(fixture.press("settingsRuledLinesClose"));
    QTRY_VERIFY(!fixture.visible("settingsRuledLinesPopup"));
    QCOMPARE(lines->caption(), strings::get("settings.ruled_lines_dotted").toUpper());
    QVERIFY(fixture.press("settingsRuledLines"));
    QTRY_VERIFY(fixture.visible("settingsRuledLinesPopup"));
    for (const auto *choice : { "settingsRuledLines_dotted", "settingsRuledLinesShade_dark",
                                "settingsRuledLinesWidth_page" })
        QVERIFY2(qobject_cast<QAbstractButton *>(fixture.widget(choice))->isChecked(), choice);
    QCOMPARE(qobject_cast<QSlider *>(fixture.widget("settingsRuledLinesOffset"))->value(), 3);
    QVERIFY(fixture.press("settingsRuledLines_solid"));
    QVERIFY(fixture.press("settingsRuledLinesClose"));
    QTRY_VERIFY(!fixture.visible("settingsRuledLinesPopup"));

    const auto before = fixture.state();
    QCOMPARE(before.value("ruled_lines").toString(), "off");
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(fixture.state().value("ruled_lines").toString(), "solid");
    const auto after = fixture.state();
    QCOMPARE(after.value("ruled_lines_shade").toString(), "dark");
    QCOMPARE(after.value("ruled_lines_width").toString(), "page");
    QCOMPARE(after.value("ruled_lines_offset").toInt(), 3);
    for (const auto *key : { "page", "pages", "position" })
        QCOMPARE(after.value(key), before.value(key));
    const auto saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value("ruled_lines").toString(), "solid");
    QCOMPARE(saved.value("ruled_lines_shade").toString(), "dark");
    QCOMPARE(saved.value("ruled_lines_width").toString(), "page");
    QCOMPARE(saved.value("ruled_lines_offset").toInt(), 3);
}

// Checks the Nitpicks choice for finer text sizes and tighter lines: the steps it gives, and that turning it off keeps the saved values.
void DesktopTests::fineTypography()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(fixture.readingReady());

    const auto openText = [&] {
        if (!fixture.visible("navigationText"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationText"));
        if (!fixture.visible("textSize"))
            QVERIFY(fixture.press("navigationText"));
        QTRY_VERIFY(fixture.visible("textSize"));
    };
    const auto closeText = [&] {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(!fixture.visible("textSize") && fixture.readingReady());
    };
    const auto toggle = [&](bool on) {
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsFineTypography"));
        QVERIFY(fixture.press("settingsFineTypography"));
        QVERIFY(revealNitpick(fixture, "settingsKeepFootnotesTogether"));
        QVERIFY(fixture.press("settingsKeepFootnotesTogether"));
        QCOMPARE(qobject_cast<QCheckBox *>(fixture.widget("settingsFineTypography"))->isChecked(),
                 on);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                             .value("keep_footnotes_together")
                             .toBool(),
                     on);
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                             .value(appearance::fineTypographyKey)
                             .toBool(),
                     on);
    };
    // The caption must hold after the preview with the change comes back.
    const auto settled = [&] {
        return QTest::qWaitFor([&] { return previewSettled(fixture); }, 5000);
    };
    const auto press = [&](const char *button, const char *value, const QString &expected) {
        QVERIFY(fixture.press(button));
        QCOMPARE(labelText(fixture, value), expected);
        QVERIFY(settled());
        QCOMPARE(labelText(fixture, value), expected);
    };
    const auto points = [](const char *size) {
        return strings::get("reader.text_size_value").arg(QString::fromLatin1(size));
    };
    const auto spacingStop = [&](qreal position) {
        auto *slider = fixture.widget("lineSpacing");
        const int inset = ui::metrics::control::sliderInset;
        return fixture.click(
                slider,
                { inset + qRound((slider->width() - 2 * inset) * position), slider->height() / 2 });
    };

    // The normal steps and range.
    openText();
    QCOMPARE(labelText(fixture, "textSizeValue"), points("11"));
    press("appearanceLarger", "textSizeValue", points("11.5"));
    press("appearanceSmaller", "textSizeValue", points("11"));
    QVERIFY(spacingStop(0));
    QCOMPARE(labelText(fixture, "lineSpacingValue"), strings::percentage(100));
    press("appearanceTighter", "lineSpacingValue", strings::percentage(100));
    closeText();
    QCOMPARE(fixture.state().value("line_spacing").toInt(), 100);

    // Quarter points and line spacing down to 80%.
    toggle(true);
    openText();
    press("appearanceSmaller", "textSizeValue", points("10.75"));
    press("appearanceSmaller", "textSizeValue", points("10.5"));
    press("appearanceSmaller", "textSizeValue", points("10.25"));
    press("appearanceTighter", "lineSpacingValue", strings::percentage(99));
    QVERIFY(spacingStop(0));
    QCOMPARE(labelText(fixture, "lineSpacingValue"), strings::percentage(80));
    press("appearanceTighter", "lineSpacingValue", strings::percentage(80));
    QVERIFY(spacingStop(1. / 11));
    QVERIFY(settled());
    QCOMPARE(labelText(fixture, "lineSpacingValue"), strings::percentage(90));
    closeText();
    const auto check = [&](int quarterPoints, int spacing) {
        QTRY_COMPARE(fixture.state().value("font_pixels").toInt(),
                     quarterPointPixels(quarterPoints));
        QCOMPARE(fixture.state().value("line_spacing").toInt(), spacing);
    };
    check(41, 90);

    // Turning the choice off changes the steps, not the book.
    toggle(false);
    check(41, 90);
    openText();
    QCOMPARE(labelText(fixture, "textSizeValue"), points("10.25"));
    QCOMPARE(labelText(fixture, "lineSpacingValue"), strings::percentage(90));
    press("appearanceTighter", "lineSpacingValue", strings::percentage(90));
    press("appearanceLarger", "textSizeValue", points("10.5"));
    press("appearanceLarger", "textSizeValue", points("11"));
    QCOMPARE(labelText(fixture, "lineSpacingValue"), strings::percentage(90));
    press("appearanceLooser", "lineSpacingValue", strings::percentage(100));
    press("appearanceTighter", "lineSpacingValue", strings::percentage(100));
    closeText();
    check(44, 100);
}

// Checks that panels and toolbars span a wide Mac window, Styling sheets keep their width, and toolbars follow narrower sizes.
void DesktopTests::fullWidthPanels_data()
{
    bookmarks_data();
}

void DesktopTests::fullWidthPanels()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    fixture.window.resize(2200, 1000);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto checkBounds = [&](QWidget *panel) {
        const auto *reader = fixture.window.readerWindow();
        QCOMPARE(panel->width(), reader->width());
        QCOMPARE(panel->x(), 0);
    };
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLayout"));
    checkBounds(fixture.widget("readingMenuControlsTop"));
    checkBounds(fixture.widget("bottomNavigation"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("appearanceMargins"));
    checkBounds(fixture.widget("readingMenuPanel"));
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QCoreApplication::processEvents();
        QVERIFY(fixture.window.grab().save(
                output + (dark ? "/full-width-layout-dark.png" : "/full-width-layout-light.png")));
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("navigationLayout"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    checkBounds(fixture.widget("settingsPanel"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
    QVERIFY(fixture.press("settingsDebugMode"));
    QVERIFY(fixture.press("settingsStyling"));
    for (const auto *row :
         { "settingsParagraphSpacing", "settingsWordSpacing", "settingsJustification",
           "settingsJustificationTracking", "settingsHangingPunctuation", "settingsWidowsOrphans",
           "settingsVerticalSpacing" }) {
        QVERIFY(revealSettingsOption(fixture, row));
        QVERIFY(fixture.press(row));
        const QString prefix =
                QString(row) == "settingsJustificationTracking" ? "settingsTracking" : row;
        auto *popup = fixture.widget(qPrintable(prefix + "Popup"));
        QVERIFY(popup);
        auto *overlay = dynamic_cast<ui::ModalOverlay *>(popup);
        QVERIFY(overlay);
        QCOMPARE(overlay->card()->width(), int(ui::px(1264)));
        QVERIFY(overlay->rect().contains(overlay->card()->geometry()));
        QTRY_VERIFY_WITH_TIMEOUT(
                fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
        if (QString(row) == "settingsParagraphSpacing")
            QVERIFY(fixture.widget("settingsStylingPreview")->geometry().bottom()
                    < fixture.widget("settingsParagraphControls")->geometry().top());
        if (!output.isEmpty()) {
            QCoreApplication::processEvents();
            QVERIFY(fixture.window.readerWindow()->grab().save(
                    output + "/wide-" + row + (dark ? "-dark.png" : "-light.png")));
        }
        QVERIFY(fixture.press(qPrintable(prefix + "Close")));
    }
    if (!output.isEmpty()) {
        QCoreApplication::processEvents();
        QVERIFY(fixture.window.grab().save(
                output
                + (dark ? "/full-width-settings-dark.png" : "/full-width-settings-light.png")));
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    // A new screen size repaginates the book, which takes longer under load.
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
    if (!fixture.visible("navigationLayout"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLayout"));
    auto *reader = fixture.window.readerWindow();
    QCOMPARE(fixture.widget("readingMenuControlsTop")->width(), reader->width());
    QCOMPARE(fixture.widget("bottomNavigation")->width(), reader->width());
    reader->resize(720, 1000);
    QTRY_COMPARE(fixture.widget("readingMenuControlsTop")->width(), 720);
    QTRY_COMPARE(fixture.widget("bottomNavigation")->width(), 720);
}

// Checks that margins, orientation and Beautifier choices are global over another book's saved values, also after a relaunch.
void DesktopTests::globalLayout()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto globalBeautifier = storage::readJson(fixture.paths.preferences());
    globalBeautifier["beautifier_initials"] = true;
    globalBeautifier["normalize_text_colors"] = true;
    globalBeautifier["beautifier_spacing"] = false;
    globalBeautifier["beautifier_indent"] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), globalBeautifier));
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("appearanceWider"));
    QVERIFY(fixture.press("appearanceWider"));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("verticalMarginsMore"));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("orientation2"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool() && !fixture.visible("appearanceMargins"));
    const auto first = fixture.state();
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value("page_margins")
                         .toObject()
                         .value("margin_pixels")
                         .toInt(),
                 marginDesign(first.value("margin_pixels").toInt()));
    const auto settings = storage::readJson(fixture.paths.preferences());
    QCOMPARE(settings.value("orientation").toInt(), 2);
    const auto margins = settings.value("page_margins").toObject();
    QCOMPARE(margins.value("margin_pixels").toInt(),
             marginDesign(first.value("margin_pixels").toInt()));
    QCOMPARE(margins.value("top_margin_pixels").toInt(),
             marginDesign(first.value("top_margin_pixels").toInt()));
    QVERIFY(!settings.value("last_text_layout").toObject().contains("margin_pixels"));
    const auto firstSaved =
            storage::readBookState(fixture.paths, first.value("book").toString()).object;
    QVERIFY(!firstSaved.contains("margin_pixels") && !firstSaved.contains("orientation"));
    const auto other = fixture.directory.path() + "/other-layout.epub";
    QVERIFY(QFile::copy(book, other));
    const auto identity = QUrl::fromLocalFile(other).toString();
    QVERIFY(storage::writeJson(fixture.paths.bookState(identity),
                               { { "book", identity },
                                 { "fingerprint", first.value("fingerprint") },
                                 { "font_pixels", 34 },
                                 { "margin_pixels", 3 },
                                 { "top_margin_pixels", 6 },
                                 { "bottom_margin_pixels", 9 },
                                 { "orientation", 1 },
                                 { "book_beautifier", false },
                                 { "beautifier_spacing", true } }));
    fixture.window.openBook(other);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto second = fixture.state();
    QVERIFY(!second.contains("book_beautifier"));
    QVERIFY(second.value("beautifier_initials").toBool());
    QVERIFY(second.value("normalize_text_colors").toBool());
    QVERIFY(!second.value("beautifier_spacing").toBool());
    QVERIFY(!second.value("beautifier_indent").toBool());

    QCOMPARE(second.value("font_pixels").toInt(), 34);
    QCOMPARE(second.value("margin_pixels"), first.value("margin_pixels"));
    QCOMPARE(second.value("top_margin_pixels"), first.value("top_margin_pixels"));
    QCOMPARE(second.value("bottom_margin_pixels"), first.value("bottom_margin_pixels"));
    QCOMPARE(second.value("orientation").toInt(), 2);

    // Customize Full in the second book. The first book must use those rules on relaunch.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsStyling"));
    QVERIFY(fixture.press("settingsStyling"));
    const auto choose = [&](const char *name) {
        return revealSettingsOption(fixture, name) && fixture.press(name);
    };
    QVERIFY(choose("settingsBeautifierSettings"));
    QTRY_VERIFY(fixture.visible("settingsNormalizationOptions"));
    QVERIFY(choose("settingsNormalizationFull"));
    auto *wrapper = fixture.widget("settingsNormalizationWrapperMargins");
    QVERIFY(wrapper && wrapper->isEnabled() && wrapper->property("checked").toBool());
    QVERIFY(choose("settingsNormalizationMargins"));
    QVERIFY(!wrapper->isEnabled());
    QVERIFY(fixture.widget("settingsNormalizationCustom")->property("checked").toBool());
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsBeautifierSettings"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(fixture.readingReady());
    QTRY_COMPARE(fixture.state().value("normalize_page_margins"), QJsonValue(false));
    QCOMPARE(fixture.state().value("normalize_light_weights"), QJsonValue(true));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("book_normalization_preset"),
                 QJsonValue("custom"));
    fixture.window.close();
    QTRY_VERIFY(fixture.window.idle());
    desktop::Window relaunched(fixture.paths, fixture.fontInputs,
                               placeholderFontFamily(*assets, *copies));
    relaunched.resize(920, 800);
    relaunched.show();
    QSignalSpy reopened(&relaunched, &desktop::Window::bookOpened);
    relaunched.openBook(book);
    QTRY_COMPARE(reopened.count(), 1);
    QTRY_VERIFY(relaunched.readerWindow());
    const auto state = [&] {
        relaunched.readerWindow()->checkpoint();
        return storage::readJson(fixture.paths.stateReport);
    };
    QTRY_VERIFY(!state().value("busy").toBool());
    QCOMPARE(state().value("font_pixels"), first.value("font_pixels"));
    QCOMPARE(state().value("margin_pixels"), first.value("margin_pixels"));
    QCOMPARE(state().value("orientation").toInt(), 2);
    QCOMPARE(state().value("normalize_page_margins"), QJsonValue(false));
    QCOMPARE(state().value("normalize_light_weights"), QJsonValue(true));
    relaunched.close();
    QTRY_VERIFY(relaunched.idle());
}

// A copied margin is capped and saved before input. Rotation keeps that limit and the edited value.
void DesktopTests::pageMargins()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto settings = storage::readJson(fixture.paths.preferences());
    settings["page_margins"] = QJsonObject{ { "margin_pixels", 330 },
                                            { "top_margin_pixels", 330 },
                                            { "bottom_margin_pixels", 330 } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), settings));
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    const auto saved = [&] {
        return storage::readJson(fixture.paths.preferences()).value("page_margins").toObject();
    };
    QCOMPARE(saved().value("margin_pixels").toInt(), 267);
    QCOMPARE(saved().value("top_margin_pixels").toInt(), 267);
    QCOMPARE(saved().value("bottom_margin_pixels").toInt(), 267);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("margin_pixels").toInt(), 267);
    openPrologueBody(fixture);
    const auto openLayout = [&](int expected) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationLayout"));
        QVERIFY(fixture.press("navigationLayout"));
        QTRY_VERIFY(fixture.visible("appearanceMargins"));
        for (const auto *name : { "appearanceMargins", "verticalMargins" }) {
            auto *slider = qobject_cast<QSlider *>(fixture.widget(name));
            QVERIFY(slider);
            QCOMPARE(slider->maximum(), 267);
            QCOMPARE(slider->value(), expected);
        }
    };
    openLayout(267);
    QVERIFY(fixture.press("appearanceNarrower"));
    QVERIFY(fixture.press("verticalMarginsLess"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_COMPARE(fixture.state().value("margin_pixels").toInt(), 264);
    QTRY_COMPARE(saved().value("margin_pixels").toInt(), 264);
    QCOMPARE(saved().value("top_margin_pixels").toInt(), 264);
    QCOMPARE(saved().value("bottom_margin_pixels").toInt(), 264);
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    const auto portrait = fixture.window.readerWindow()->size();
    rotate->trigger();
    QTRY_COMPARE(fixture.window.readerWindow()->size(), portrait.transposed());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("margin_pixels").toInt(), 264);
    openLayout(264);
}

// The largest strips and margins leave less than one line on a landscape phone.
void DesktopTests::phoneMargins()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto layout = headerfooter::presetLayout(headerfooter::Preset::Default);
    layout.headerSize = layout.footerSize = headerfooter::maximumSize;
    layout.stripPadding = headerfooter::maximumExtraHeight;
    layout.progressBar = true;
    auto settings = storage::readJson(fixture.paths.preferences());
    settings[headerfooter::presetKey] = "custom";
    settings[headerfooter::customKey] = headerfooter::toJson(layout);
    settings["page_margins"] =
            QJsonObject{ { "top_margin_pixels", 180 }, { "bottom_margin_pixels", 180 } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), settings));
    selectPreview(fixture, 3);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(page && rotate);
    const auto portrait = page->image.size();
    rotate->trigger();
    QTRY_COMPARE(page->height(), 720);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(page->showHeader() && page->showFooter() && page->progressAtBottom());
    QVERIFY(page->image.height() < 450);
    // Count separate bands of ink on the rendered page, excluding the strips.
    const auto lines = [](const QImage &image) {
        int count = 0, lastInk = -10;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (qGray(image.pixel(x, y)) >= 128)
                    continue;
                if (y - lastInk > 5)
                    ++count;
                lastInk = y;
                break;
            }
        }
        return count;
    };
    QVERIFY(lines(page->image) >= 3);
    QCOMPARE(fixture.state().value("top_margin_pixels").toInt(), 180);
    QCOMPARE(fixture.state().value("bottom_margin_pixels").toInt(), 180);
    rotate->trigger();
    QTRY_COMPARE(page->image.size(), portrait);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(lines(page->image.copy(0, 0, portrait.width(), 180)), 0);
    const auto saved =
            storage::readJson(fixture.paths.preferences()).value("page_margins").toObject();
    QCOMPARE(saved.value("top_margin_pixels").toInt(), 180);
    QCOMPARE(saved.value("bottom_margin_pixels").toInt(), 180);
}

// Checks landscape columns in Settings > Display: the spacing choice, rotation, one global setting and the last-page hint.
void DesktopTests::columns_data()
{
    bookmarks_data();
}

void DesktopTests::columns()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto reveal = [&fixture](const char *name) {
        for (int page = 0; page < 8; ++page) {
            auto *row = fixture.widget(name);
            if (row && row->visibleRegion().contains(row->rect().center()))
                return true;
            if (!fixture.press("settingsOptionsNext"))
                return false;
            QCoreApplication::processEvents();
        }
        return false;
    };
    const auto capture = [&fixture, dark](const QString &name) {
        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
        if (output.isEmpty())
            return true;
        QCoreApplication::processEvents();
        return QDir().mkpath(output)
                && fixture.window.grab().save(output + "/" + name
                                              + (dark ? "-dark.png" : "-light.png"));
    };
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(!fixture.widget("columns1"));
    QVERIFY(!fixture.widget("columnSpacing"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("navigationLayout"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(reveal("settingsColumnsSettings"));
    QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget("settingsColumnsSettings"))->caption(),
             strings::get("settings.single_column").toUpper());
    QVERIFY(capture("columns-display-entry"));
    QVERIFY(fixture.press("settingsColumnsSettings"));
    QTRY_VERIFY(fixture.visible("settingsColumnsPopup"));
    QVERIFY(!fixture.widget("settingsColumnSpacingSetting")->isEnabled());
    QVERIFY(!fixture.widget("settingsChapterStartsSpread")->isEnabled());
    QVERIFY(capture("columns-disabled"));
    QVERIFY(fixture.press("settingsLandscapeColumns"));
    QVERIFY(fixture.press("settingsColumnsCancel"));
    QTRY_VERIFY(!fixture.visible("settingsColumnsPopup"));
    QVERIFY(fixture.press("settingsColumnsSettings"));
    QTRY_VERIFY(fixture.visible("settingsColumnsPopup"));
    QVERIFY(!fixture.widget("settingsColumnSpacingSetting")->isEnabled());
    QVERIFY(fixture.press("settingsLandscapeColumns"));
    QVERIFY(fixture.widget("settingsColumnSpacingSetting")->isEnabled());
    QVERIFY(fixture.press("settingsChapterStartsSpread"));
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("settingsColumnSpacingValue"))->text(),
             strings::get("settings.column_spacing_default"));
    QVERIFY(fixture.press("settingsColumnSpacingMore"));
    QVERIFY(capture("landscape-column-settings"));
    QVERIFY(fixture.press("settingsColumnsDone"));
    QTRY_VERIFY(!fixture.visible("settingsColumnsPopup"));
    QVERIFY(reveal("settingsColumnsSettings"));
    QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget("settingsColumnsSettings"))->caption(),
             strings::get("settings.two_in_landscape").toUpper());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 1);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("two_columns_landscape").toBool(),
             true);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("column_spacing_percent").toInt(),
             200);
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    const auto portrait = fixture.window.readerWindow()->size();
    rotate->trigger();
    QTRY_COMPARE(fixture.window.readerWindow()->size(), portrait.transposed());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 2);
    QVERIFY(storage::readJson(fixture.paths.preferences()).value("chapter_starts_spread").toBool());
    QVERIFY(fixture.state().value("chapter_starts_spread").toBool());
    QCOMPARE(fixture.state().value("column_spacing").toInt(),
             fixture.state().value("font_pixels").toInt() * 2);
    QTRY_VERIFY(!fixture.visible("navigationLayout"));
    QVERIFY(capture("columns-landscape"));
    // A short landscape list can leave enough space for a hint on its
    // final page. That space must stay empty on both reader sizes. An
    // earlier page shows the hint only when its rows leave room for it.
    bool hintShown = false;
    for (int screen : { 1, 2 }) {
        fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(screen);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        auto *hint = fixture.widget("settingsOptionsContinuationHint");
        auto *next = fixture.widget("settingsOptionsNext");
        auto *previous = fixture.widget("settingsOptionsPrevious");
        QVERIFY(hint && next && previous);
        for (int page = 0; page < 8 && previous->isEnabled(); ++page)
            QVERIFY(fixture.press("settingsOptionsPrevious"));
        bool beforeLast = false;
        for (int page = 0; page < 8 && next->isEnabled(); ++page) {
            QCoreApplication::processEvents();
            beforeLast = hint->isVisible();
            hintShown = hintShown || beforeLast;
            QVERIFY(fixture.press("settingsOptionsNext"));
        }
        QVERIFY(!next->isEnabled());
        QTRY_VERIFY(!hint->isVisible());
        QVERIFY(capture(QString("display-last-landscape-%1").arg(screen)));
        // Coming back from a page with the hint hides it again.
        if (beforeLast) {
            QVERIFY(fixture.press("settingsOptionsPrevious"));
            QTRY_VERIFY(hint->isVisible());
            QVERIFY(fixture.press("settingsOptionsNext"));
            QTRY_VERIFY(!hint->isVisible());
        }
        QVERIFY(fixture.press("settingsClose"));
    }
    // At least one reader size has room for the hint, so the checks
    // above saw it shown and hidden.
    QVERIFY(hintShown);
    rotate->trigger();
    QTRY_COMPARE(fixture.window.readerWindow()->size(), portrait);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 1);
    if (!fixture.visible("readingMenuReturn"))
        QVERIFY(fixture.press("readingPage"));
    // Settings guards Exit for the release of its Close tap. The guard
    // compares press times, and QTest clicks are 500 ms apart.
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    QVERIFY(createBook(fixture.directory.path(), "other-columns.epub"));
    fixture.window.openBook(fixture.directory.path() + "/other-columns.epub");
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("columns").toInt(), 1);
    QCOMPARE(fixture.state().value("column_spacing_percent").toInt(), 200);
    rotate->trigger();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 2);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(reveal("settingsColumnsSettings"));
    QVERIFY(fixture.press("settingsColumnsSettings"));
    QTRY_VERIFY(fixture.visible("settingsColumnsPopup"));
    QVERIFY(qobject_cast<QCheckBox *>(fixture.widget("settingsChapterStartsSpread"))->isChecked());
    QVERIFY(fixture.press("settingsLandscapeColumns"));
    QVERIFY(!fixture.widget("settingsColumnSpacingSetting")->isEnabled());
    QVERIFY(fixture.press("settingsColumnsDone"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 1);
    if (!fixture.visible("readingMenuReturn"))
        QVERIFY(fixture.press("readingPage"));
    // Settings guards Exit for the release of its Close tap. The guard
    // compares press times, and QTest clicks are 500 ms apart.
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("columns").toInt(), 1);
}

// Variable weight and optical size change independently and survive reopening.
void DesktopTests::opticalSize()
{
    Fixture fixture(false, true);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QVERIFY(fixture.press("appearanceFont"));
    QWidget *choice = nullptr;
    for (int page = 0; page < 20 && !choice; ++page) {
        QCoreApplication::processEvents();
        for (auto *button : fixture.window.readerWindow()->findChildren<QPushButton *>())
            if (button->isVisible() && button->objectName().startsWith("fontChoice")
                && button->accessibleName().contains("Amstelvar", Qt::CaseInsensitive))
                choice = button;
        if (!choice) {
            QVERIFY(fixture.widget("fontPagerNext")->isEnabled());
            QVERIFY(fixture.press("fontPagerNext"));
        }
    }
    QVERIFY(choice);
    QVERIFY(fixture.click(choice));
    QVERIFY(fixture.press("fontClose"));
    QTRY_VERIFY(fixture.visible("opticalSizeMore"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool());
    QTRY_VERIFY(fixture.state()
                        .value("preview_settings")
                        .toObject()
                        .value("font_face")
                        .toString()
                        .contains("Amstelvar"));
    QTRY_VERIFY(previewSettled(fixture));
    auto *weight = qobject_cast<QSlider *>(fixture.widget("variableFontWeight"));
    QVERIFY(weight && weight->isVisible() && weight->minimum() < weight->maximum());
    const auto initialWeight = weight->value();
    const auto preview = [&] { return fixture.state().value("preview_settings").toObject(); };
    const auto thickness = preview().value("weight_steps");
    QVERIFY(fixture.press("opticalSizeMore"));
    QTRY_COMPARE(
            fixture.state().value("preview_settings").toObject().value("font_optical_size").toInt(),
            15);
    QTRY_VERIFY(previewSettled(fixture));
    QCOMPARE(weight->value(), initialWeight);
    auto *sample = fixture.widget("appearancePreview");
    QVERIFY(sample && sample->isVisible());
    const auto before = sample->grab().toImage();
    const bool heavier = initialWeight < weight->maximum();
    QVERIFY(fixture.press(heavier ? "variableHeavier" : "variableLighter"));
    QTRY_VERIFY(previewSettled(fixture) && weight->value() != initialWeight);
    const auto changed = weight->value();
    QCOMPARE(changed > initialWeight, heavier);
    QCOMPARE(preview().value("font_weight").toInt(), changed);
    QCOMPARE(preview().value("font_optical_size").toInt(), 15);
    QCOMPARE(preview().value("weight_steps"), thickness);
    QVERIFY(sample->grab().toImage() != before);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state()
                        .value("font_face")
                        .toString()
                        .contains("Amstelvar", Qt::CaseInsensitive));
    const auto selected = fixture.state();
    QCOMPARE(selected.value("font_optical_size").toInt(), 15); // Font declares a 14 pt default.
    QCOMPARE(selected.value("font_weight").toInt(), changed);
    QCOMPARE(selected.value("weight_steps"), thickness);
    QCOMPARE(selected.value("font_pixels").toInt(), defaultFontPixels());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());

    // Reapply a saved preset at the low end of Amstelvar's 38–250 range.
    auto light = textpresets::capture(selected);
    light.id = "light";
    light.name = "Light";
    light.fontWeight = 38;
    auto preferences = storage::readJson(fixture.paths.preferences());
    textpresets::store(preferences, { light });
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_optical_size"), selected.value("font_optical_size"));
    QCOMPARE(fixture.state().value("font_weight").toInt(), changed);
    QCOMPARE(fixture.state().value("weight_steps"), thickness);
    QCOMPARE(fixture.state().value("font_face"), selected.value("font_face"));

    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("textPresetToggle"));
    QVERIFY(fixture.press("textPresetToggle"));
    QTRY_VERIFY(fixture.visible("textPreset_light"));
    QVERIFY(fixture.press("textPreset_light"));
    QTRY_VERIFY(previewSettled(fixture));
    QCOMPARE(preview().value("font_weight").toInt(), 38);
    QCOMPARE(preview().value("font_optical_size").toInt(), 15);
}
