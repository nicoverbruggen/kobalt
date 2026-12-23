#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/sliders/setting_slider.h"
#include "suite.h"

#include "fixture.h"
#include "support/epub_fixture.h"

using namespace desktop_tests;

void ScreenshotTests::international_data()
{
    QTest::addColumn<QJsonObject>("entry");
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("vertical");
    QTest::addColumn<bool>("dark");
    QFile catalog(QStringLiteral(KOBALT_TEST_CORPUS) + "/screenshot-catalog.json");
    QVERIFY(catalog.open(QIODevice::ReadOnly));
    const auto entries = QJsonDocument::fromJson(catalog.readAll()).array();
    QCOMPARE(entries.size(), 16);
    QSet<QString> languages;
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        const auto language = entry["language"].toString();
        QVERIFY(!languages.contains(language));
        languages.insert(language);
        for (const bool vertical : { false, true }) {
            if (vertical && !test::verticalWritingTour(language))
                continue;
            for (const int preset : { 1, 2, 3, 4, 5 }) {
                const auto name =
                        QString::number(preset) + '-' + language + (vertical ? "-vertical" : "");
                for (const auto &theme : test::screenshotThemes(screenshotDevice(preset)))
                    QTest::newRow(qPrintable(name + '-' + theme))
                            << entry << preset << vertical << (theme == "dark");
            }
        }
    }
}

void ScreenshotTests::international()
{
    QFETCH(QJsonObject, entry);
    QFETCH(int, preset);
    QFETCH(bool, vertical);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto files =
            test::literaryBook(QStringLiteral(KOBALT_TEST_CORPUS), entry, vertical, captureBook);
    QVERIFY2(!files.isEmpty(),
             qPrintable("Literary fixture checksum or metadata failed: "
                        + entry["language"].toString()));
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QVERIFY(writeBook(fixture.directory.path(), "literature.epub", files));
    QFile epub(fixture.directory.path() + "/literature.epub");
    QVERIFY(epub.open(QIODevice::ReadOnly));
    captureBook["epub_sha256"] = QString::fromLatin1(
            QCryptographicHash::hash(epub.readAll(), QCryptographicHash::Sha256).toHex());
    QJsonArray chapters;
    for (const auto &value : captureBook["chapters"].toArray()) {
        auto chapter = value.toObject();
        chapter.remove("paragraphs");
        chapters.append(chapter);
    }
    captureBook["chapters"] = chapters;
    const auto name = screenshotVariant(preset, dark) + "-international-"
            + entry["language"].toString() + (vertical ? "-vertical" : "");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(epub.fileName());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(capture(fixture, name + "-reading"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(capture(fixture, name + "-chapters"));
    QVERIFY(fixture.press("chapter0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationText"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    // The final font page shows general supplemental families.
    auto *counter = qobject_cast<QLabel *>(fixture.widget("fontPagerPage"));
    QVERIFY(counter);
    QSet<QString> seen;
    for (int i = 0; i < 20; ++i) {
        const auto label = counter->text();
        QVERIFY(!seen.contains(label));
        seen.insert(label);
        auto *next = fixture.widget("fontPagerNext");
        if (!next || !next->isVisible() || !next->isEnabled())
            break;
        QVERIFY(fixture.click(next));
        QCoreApplication::processEvents();
        if (counter->text().startsWith("1 ")) {
            QVERIFY(fixture.press("fontPagerPrevious"));
            break;
        }
    }
    QVERIFY(capture(fixture, name + "-fonts"));
}

void ScreenshotTests::mixedWriting_data()
{
    QTest::addColumn<QString>("chapter");
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    for (const auto *chapter : { "vertical", "horizontal" })
        for (const int preset : { 1, 2, 3, 4, 5 }) {
            const auto name = QString::number(preset) + '-' + QString(chapter);
            for (const auto &theme : test::screenshotThemes(screenshotDevice(preset)))
                QTest::newRow(qPrintable(name + '-' + theme))
                        << QString(chapter) << preset << (theme == "dark");
        }
}

// The first page of each chapter of the book that engine.mixed-writing checks.
void ScreenshotTests::mixedWriting()
{
    QFETCH(QString, chapter);
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const QDir source(QStringLiteral(KOBALT_TEST_CORPUS) + "/../mixed-writing/book");
    test::BookFiles files;
    for (const auto &name : { chapter + ".xhtml", QStringLiteral("style.css") }) {
        QFile file(source.filePath(name));
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
        files[name] = file.readAll();
    }
    QVERIFY(writeBook(fixture.directory.path(), "mixed-writing.epub",
                      test::epub(files, { "港の手帳", "ja" })));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/mixed-writing.epub");
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-mixed-writing-" + chapter));
}

void ScreenshotTests::publications_data()
{
    QTest::addColumn<QString>("publication");
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    for (const auto *publication : { "alice", "maths", "moby-dick" })
        for (const int preset : { 1, 2, 3, 4, 5 }) {
            const auto name = QString::number(preset) + '-' + QString(publication);
            for (const auto &theme : test::screenshotThemes(screenshotDevice(preset)))
                QTest::newRow(qPrintable(name + '-' + theme))
                        << QString(publication) << preset << (theme == "dark");
        }
}

void ScreenshotTests::typography_data()
{
    screenshotVariants();
}

void ScreenshotTests::paragraphSpacing_data()
{
    screenshotVariants();
}

void ScreenshotTests::paragraphSpacing()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(!fixture.widget("settingsParagraphSpacingSlider"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsBeautifierSettings"));
    QCOMPARE(fixture.widget("settingsBeautifierSettings")->font(),
             fixture.widget("settingsWordSpacing")->font());
    // Book normalization is a settings page. A change applies to the draft
    // at once, and Back returns to Styling.
    const auto tap = [&fixture](const char *rule) {
        return revealSettingsOption(fixture, rule) && fixture.press(rule);
    };
    const auto checked = [&fixture](const char *rule) {
        return fixture.widget(rule)->property("checked").toBool();
    };
    QVERIFY(fixture.press("settingsBeautifierSettings"));
    QTRY_VERIFY(fixture.visible("settingsNormalizationOptions"));
    QVERIFY(fixture.visible("settingsBack"));
    QVERIFY(!fixture.widget("settingsBeautifierPopup"));
    QVERIFY(!fixture.widget("beautifierEnabled"));
    QVERIFY(!checked("settingsBeautifierInitials"));
    QVERIFY(fixture.widget("settingsBeautifierInitials")->isEnabled());
    QVERIFY(!fixture.widget("smartStylingSection"));
    QVERIFY(!fixture.widget("avoidWastefulStyling"));
    QVERIFY(checked("settingsNormalizationRecommended"));
    QVERIFY(checked("settingsNormalizationMargins"));
    QVERIFY(!checked("settingsNormalizationWrapperMargins"));
    QVERIFY(checked("settingsNormalizationChapters"));
    QVERIFY(!checked("settingsNormalizationTextColors"));
    QVERIFY(!checked("settingsNormalizationLightWeights"));
    QVERIFY(!checked("settingsNormalizationBlankPages"));
    QVERIFY(checked("settingsNormalizationBodyFontSize"));
    QVERIFY(capture(fixture, name + "-beautifier-off"));
    QVERIFY(tap("settingsNormalizationFull"));
    // Full shows the whole list. The selector stays reachable as its pages turn.
    capturePages(fixture, name + "-beautifier-full", "settingsOptions", 20, [&fixture] {
        auto *reader = fixture.window.readerWindow();
        auto *preset = fixture.widget("settingsNormalizationPresetHeading");
        auto *rules = fixture.widget("settingsNormalizationPageHeading");
        auto *clip = fixture.widget("settingsPageClip");
        if (preset->mapTo(reader, QPoint()).x() != rules->mapTo(reader, QPoint()).x()
            || preset->width() != rules->width()
            || preset->parentWidget()->geometry().bottom() + 1 != clip->y())
            return false;
        for (const auto *name : { "settingsNormalizationRecommended", "settingsNormalizationFull",
                                  "settingsNormalizationCustom" }) {
            auto *button = fixture.widget(name);
            auto *hit = reader->childAt(button->mapTo(reader, button->rect().center()));
            if (hit != button && !button->isAncestorOf(hit))
                return false;
        }
        return true;
    });
    for (const auto *rule :
         { "settingsNormalizationBodyFontSize", "settingsNormalizationMargins",
           "settingsNormalizationWrapperMargins", "settingsNormalizationChapters",
           "settingsBeautifierInitials", "settingsBeautifierSpacing", "settingsBeautifierIndent",
           "settingsNormalizationTextColors", "settingsNormalizationLightWeights",
           "settingsNormalizationBlankPages" })
        QVERIFY(checked(rule));
    QVERIFY(fixture.press("settingsNormalizationCustom"));
    QVERIFY(checked("settingsBeautifierIndent"));
    QVERIFY(tap("settingsNormalizationRecommended"));
    auto *initials =
            static_cast<ui::DescribedOption *>(fixture.widget("settingsBeautifierInitials"));
    QVERIFY(initials->presentation().dividers.testFlag(Qt::BottomEdge));
    // Tap the description side of the row, well away from its checkbox.
    // A short screen pages the list, so turn to the row before measuring it.
    QVERIFY(fixture.reveal(initials));
    QVERIFY(fixture.click(initials, QPoint(initials->width() / 4, initials->height() * 2 / 3)));
    QTRY_VERIFY(initials->isChecked());
    QVERIFY(checked("settingsNormalizationCustom"));
    QVERIFY(tap("settingsNormalizationTextColors"));
    QVERIFY(tap("settingsNormalizationLightWeights"));
    // The wrapper rule only adds to Use Kobalt page margins.
    auto *wrapper = fixture.widget("settingsNormalizationWrapperMargins");
    QVERIFY(wrapper->isEnabled());
    QVERIFY(tap("settingsNormalizationMargins"));
    QVERIFY(!wrapper->isEnabled());
    QVERIFY(tap("settingsNormalizationMargins"));
    QVERIFY(wrapper->isEnabled());
    QVERIFY(capture(fixture, name + "-beautifier-rules"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsBeautifierSettings"));
    QVERIFY(!fixture.visible("settingsNormalizationOptions"));
    QVERIFY(!fixture.visible("settingsNormalizationCustom"));
    QVERIFY(capture(fixture, name + "-beautifier-settings"));
    QVERIFY(fixture.press("settingsBeautifierSettings"));
    QTRY_VERIFY(fixture.visible("settingsNormalizationOptions"));
    QVERIFY(checked("settingsBeautifierInitials"));
    QVERIFY(checked("settingsNormalizationTextColors"));
    QVERIFY(checked("settingsNormalizationLightWeights"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsBeautifierSettings"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("beautifier_initials").toBool());
    QVERIFY(fixture.state().value("normalize_text_colors").toBool());
    QVERIFY(fixture.state().value("normalize_light_weights").toBool());
    QVERIFY(!fixture.state().value("beautifier_spacing").toBool());
    QVERIFY(fixture.state().value("normalize_page_margins").toBool());
    QVERIFY(!fixture.state().value("normalize_wrapper_margins").toBool());
    QVERIFY(fixture.state().value("reduce_chapter_spacing").toBool());
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsBeautifierSettings"));
    QVERIFY(fixture.press("settingsBeautifierSettings"));
    QTRY_VERIFY(fixture.visible("settingsNormalizationOptions"));
    QVERIFY(checked("settingsBeautifierInitials"));
    QVERIFY(checked("settingsNormalizationTextColors"));
    QVERIFY(checked("settingsNormalizationLightWeights"));
    QVERIFY(!checked("settingsBeautifierSpacing"));
    QVERIFY(tap("settingsBeautifierInitials"));
    QVERIFY(tap("settingsNormalizationTextColors"));
    QVERIFY(tap("settingsNormalizationLightWeights"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsBeautifierSettings"));
    while (fixture.widget("settingsOptionsPrevious")->isEnabled())
        QVERIFY(fixture.press("settingsOptionsPrevious"));
    QVERIFY(revealSettingsOption(fixture, "settingsParagraphSpacing"));
    QCOMPARE(fixture.widget("settingsParagraphSpacing")->font(),
             fixture.widget("settingsWordSpacing")->font());
    QCOMPARE(fixture.widget("settingsParagraphSpacing")->minimumHeight(),
             fixture.widget("settingsWordSpacing")->minimumHeight());
    QCOMPARE(fixture.widget("settingsParagraphSpacing")->maximumHeight(),
             fixture.widget("settingsWordSpacing")->maximumHeight());
    for (const auto *name :
         { "settingsWordSpacing", "settingsJustificationTracking", "settingsParagraphSpacing",
           "settingsWidowsOrphans", "settingsVerticalSpacing" }) {
        QVERIFY(revealSettingsOption(fixture, name));
        const auto *row = fixture.widget(name);
        const auto font = ui::interfaceFont(ui::metrics::chrome::descriptionText);
        const int textWidth = row->width() - ui::metrics::chrome::inset
                - ui::metrics::chrome::actionRight - ui::metrics::chrome::cellIcon - ui::px(20);
        // Descriptions are written to fit one line at the standard size.
        // Larger text wraps them, and the row grows to fit.
        if (largeTextVariant() || phonePreset(preset))
            QVERIFY2(row->height() >= row->heightForWidth(row->width()), name);
        else
            QVERIFY2(ui::wrappedInterfaceTextHeight(row->accessibleDescription(), font, textWidth)
                             < 2 * ui::interfaceLineHeight(font),
                     name);
    }
    QVERIFY(revealSettingsOption(fixture, "settingsParagraphSpacing"));
    QVERIFY(capture(fixture, name + "-styling-paragraph-row"));
    QVERIFY(fixture.press("settingsParagraphSpacing"));
    QTRY_VERIFY(fixture.visible("settingsParagraphSpacingPopup"));
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
    auto *preview = fixture.widget("settingsStylingPreview");
    const auto *skip = fixture.widget("settingsParagraphIndentSkipOpening");
    QVERIFY(skip && skip->isVisible());
    QVERIFY(skip->property("checked").toBool());
    const auto controls = fixture.widget("settingsParagraphControls")->geometry();
    QVERIFY(preview->geometry().bottom() < controls.top()
            || preview->geometry().right() < controls.left());
    const auto publisher = preview->grab().toImage();
    QCOMPARE(fixture.widget("settingsParagraphSpacingSlider")->property("value").toInt(), -1);
    QVERIFY(!fixture.visible("settingsParagraphSpacingSliderCurrentPrefix"));
    QVERIFY(!fixture.visible("settingsParagraphIndentSliderCurrentPrefix"));
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("settingsParagraphSpacingValue"))->text(),
             strings::get("controls.currently") + " " + strings::get("reader.publisher_spacing"));
    QVERIFY(capture(fixture, name + "-styling-paragraph-publisher"));
    QCOMPARE(preview->property("paragraph_gap_count").toInt(), 2);
    QVERIFY(fixture.press("settingsParagraphSpacingMore"));
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    QTRY_VERIFY(preview->grab().toImage() != publisher);
    QVERIFY(capture(fixture, name + "-styling-paragraph-custom"));
    QCOMPARE(preview->property("paragraph_gap_count").toInt(), 0);
    auto *gapSlider =
            static_cast<ui::SettingSlider *>(fixture.widget("settingsParagraphSpacingSlider"));
    const auto selectGap = [&](int stop) {
        const int inset = ui::metrics::control::sliderInset;
        return fixture.click(
                gapSlider,
                QPoint(inset + (gapSlider->width() - 2 * inset) * stop / 5,
                       (gapSlider->height() + ui::metrics::control::sliderLabelHeight) / 2));
    };
    QVERIFY(selectGap(3));
    QTRY_COMPARE(gapSlider->value(), 100);
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    QCOMPARE(preview->property("paragraph_gap_count").toInt(), 2);
    QVERIFY(capture(fixture, name + "-styling-paragraph-gaps"));
    QVERIFY(selectGap(1));
    QTRY_COMPARE(gapSlider->value(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    const auto spaced = preview->grab().toImage();
    QCOMPARE(fixture.widget("settingsParagraphIndentSlider")->property("value").toInt(), -1);
    QVERIFY(fixture.press("settingsParagraphIndentMore"));
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    QTRY_VERIFY(preview->grab().toImage() != spaced);
    QCOMPARE(fixture.widget("settingsParagraphSpacingSlider")->property("value").toInt(), 0);
    auto *indentSlider =
            static_cast<ui::SettingSlider *>(fixture.widget("settingsParagraphIndentSlider"));
    QVERIFY(fixture.click(
            indentSlider,
            QPoint(indentSlider->width() / 2,
                   (indentSlider->height() + ui::metrics::control::sliderLabelHeight) / 2)));
    QTRY_COMPARE(indentSlider->value(), 100);
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    QVERIFY(capture(fixture, name + "-styling-paragraph-indent"));
    const auto skipped = preview->grab().toImage();
    QVERIFY(fixture.press("settingsParagraphIndentSkipOpening"));
    QVERIFY(!skip->property("checked").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(preview->property("sample_ready").toBool(), 10000);
    QTRY_VERIFY(preview->grab().toImage() != skipped);
    QVERIFY(fixture.press("settingsParagraphSpacingClose"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("paragraph_spacing").toInt(-2),
             -1);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("paragraph_spacing").toInt(-2),
             0);
    const auto preferences = storage::readJson(fixture.paths.preferences());
    QCOMPARE(preferences.value("paragraph_indent").toInt(-2), 100);
    QCOMPARE(preferences.value("paragraph_indent_skip_opening"), QJsonValue(false));
    QTRY_COMPARE(fixture.state().value("paragraph_spacing").toInt(-2), 0);
    const auto other = fixture.directory.path() + "/other-paragraph-book.epub";
    QVERIFY(QFile::copy(book, other));
    fixture.window.openBook(other);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("paragraph_spacing").toInt(-2), 0);
    QCOMPARE(fixture.state().value("paragraph_indent").toInt(-2), 100);
    QCOMPARE(fixture.state().value("paragraph_indent_skip_opening"), QJsonValue(false));
}

void ScreenshotTests::typography()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    QFile font(QStringLiteral(KOBALT_TEST_VARIABLE_FONT));
    QVERIFY(font.open(QIODevice::ReadOnly));
    const auto files = test::publisherPackage(
            "en", "Embedded font family",
            { { "Amstelvar.ttf", font.readAll() },
              { "text.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>Embedded family</title>"
                "<style>@font-face{font-family:Embedded;src:url(Amstelvar.ttf)}body{font-family:Embedded}</style></head>"
                "<body><h1>Embedded family</h1><p>Publisher font family text with a real embedded font.</p></body></html>" } },
            "<itemref idref=\"text.xhtml\"/>");
    QVERIFY(writeBook(fixture.directory.path(), "embedded.epub", files));
    captureBook = { { "title", "Embedded font family" },
                    { "fixture", "offline EPUB with pinned Amstelvar font" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/embedded.epub");
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(capture(fixture, name + "-embedded-reading"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    QVERIFY(capture(fixture, name + "-embedded-fonts"));
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    captureBook = { { "title", "Trevelyan's Type Tester v1.2" } };
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(capture(fixture, name + "-text-size-preview"));
    QVERIFY(fixture.press("appearanceHeavier"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(capture(fixture, name + "-text-weight-preview"));
    QVERIFY(fixture.press("appearanceLooser"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(capture(fixture, name + "-text-spacing-preview"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
    QVERIFY(fixture.press("settingsBionicReading"));
    QVERIFY(capture(fixture, name + "-bionic-setting"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(capture(fixture, name + "-bionic-reading"));
}

void ScreenshotTests::chapterGraphLengths_data()
{
    screenshotVariants();
}

// Checks proportional chapter lengths and the Stats layout in every viewport.
void ScreenshotTests::chapterGraphLengths()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationStats"));
    auto *graph = dynamic_cast<ChapterGraph *>(fixture.widget("chapterGraph"));
    QVERIFY(graph && graph->isVisible());
    QVector<ChapterLink> chapters;
    for (int i = 0; i < 23; ++i)
        chapters.append({ QString("Chapter %1").arg(i + 1), QString::number(i), i, 0, 1000 });
    chapters[5].words = 8900;
    chapters[6].words = 9500;
    chapters[7].words = 6500;
    graph->setDense(true);
    graph->setData(chapters, { 7, 8, 1, 65 }, true, {});
    graph->setChapterNumber(8, 23);
    graph->setProgress("The next chapter", 1, 65, 10, 100, 300);
    graph->setReading(55, 100000, 64 * 60000, 170 * 60000);
    const auto *bars = graph->findChild<QWidget *>("chapterBars");
    QVERIFY(bars);
    const auto *mode = graph->findChild<QPushButton *>("graphMode");
    const auto *position = graph->findChild<QLabel *>("graphChapterPosition");
    QVERIFY(mode && position);
    QVERIFY(!position->geometry().intersects(mode->geometry()));
    const auto *caption = graph->findChild<QLabel *>("graphChapterNumber");
    const auto *title = graph->findChild<QLabel *>("graphChapterTitle");
    QVERIFY(caption && title);
    // The page in the chapter follows the contents position on its line.
    QCOMPARE(position->y(), caption->y());
    QVERIFY(position->x() > caption->geometry().right());
    const auto heading = caption->geometry().united(title->geometry());
    QVERIFY(qAbs(heading.center().y() - mode->geometry().center().y()) <= 1);
    QVERIFY(caption->geometry().bottom() < title->y());
    QVERIFY(!graph->findChild<QLabel *>("graphLengthCaption"));
    QVERIFY(bars->y()
            >= int(ui::metrics::chapters::rowHeight) + int(ui::metrics::chapters::barsTop));
    auto *navigation = fixture.widget("bottomNavigation");
    QVERIFY(navigation);
    QVERIFY(graph->geometry().bottom() < navigation->y());
    const auto *cells = graph->findChild<QWidget *>("graphChapterCell");
    QVERIFY(cells && graph->rect().contains(cells->geometry()));
    // The fixture replaces the data after opening Stats. Match the rule
    // that Navigation::update positions during a normal reader refresh.
    auto *rule = fixture.widget("navigationLowerEdge");
    QVERIFY(rule);
    rule->move(0, graph->y());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-stats-lengths"));
    QVERIFY(fixture.press("graphWordScope"));
    QVERIFY(fixture.visible("statsWordScopePopup"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-stats-word-scope"));
}

// Dense mode can open on the selected chapter. Capture from the first page
// and restore the selection's page for the following scene.
static void captureGraph(Fixture &fixture, ChapterGraph *graph, const QString &name)
{
    const int original = graph->graphPage();
    const int pages = graph->graphPages();
    QVERIFY(pages > 0);
    QVERIFY(fixture.widget("graphPage") && fixture.widget("graphNext"));
    const auto backTo = [&](int page) {
        while (graph->graphPage() > page) {
            const int before = graph->graphPage();
            QVERIFY(fixture.press("graphPrevious"));
            QTRY_COMPARE(graph->graphPage(), before - 1);
        }
        QCOMPARE(graph->graphPage(), page);
    };
    backTo(0);
    for (int page = 0; page < pages; ++page) {
        if (page)
            QVERIFY(fixture.press("graphNext"));
        QTRY_COMPARE(graph->graphPage(), page);
        QCOMPARE(graph->graphPages(), pages);
        QVERIFY(capture(fixture, page ? name + '-' + QString::number(page + 1) : name));
    }
    QVERIFY(!fixture.widget("graphNext")->isEnabled());
    backTo(original);
}

void ScreenshotTests::chapterGraphBook_data()
{
    screenshotVariants();
}

// Exercises both graph modes with the pinned, unmodified War and Peace EPUB.
void ScreenshotTests::chapterGraphBook()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QFile references(QStringLiteral(KOBALT_SCREENSHOT_REFERENCES));
    QVERIFY(references.open(QIODevice::ReadOnly));
    captureBook =
            QJsonDocument::fromJson(references.readAll()).object()["war-and-peace"].toObject();
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto path =
            QStringLiteral(KOBALT_SCREENSHOT_BOOKS) + '/' + captureBook["filename"].toString();
    QFile input(path);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256).toHex()),
             captureBook["sha256"].toString());
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    query->setText("Well, Prince, so Genoa and Lucca");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // Clear the search highlight, leaving the actual opening chapter visible.
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.turnPage(-1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto position = fixture.state().value("position");
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinName"));
    qobject_cast<QLineEdit *>(fixture.widget("pinName"))->setText("Book One");
    QVERIFY(fixture.press("pinIcon_map"));
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
    QVERIFY(fixture.press("navigationStats"));
    auto *graph = dynamic_cast<ChapterGraph *>(fixture.widget("chapterGraph"));
    auto *mode = qobject_cast<QPushButton *>(fixture.widget("graphMode"));
    QVERIFY(graph && mode
            && !(mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
    const auto *caption = graph->findChild<QLabel *>("graphChapterNumber");
    const auto *title = graph->findChild<QLabel *>("graphChapterTitle");
    QVERIFY(caption && title);
    const auto heading = caption->geometry().united(title->geometry());
    QVERIFY(qAbs(heading.center().y() - mode->geometry().center().y()) <= 1);
    QVERIFY(caption->geometry().bottom() < title->y());
    QVERIFY(graph->graphPages() > 2);
    checkStatsPins(fixture, 1);
    const auto name = screenshotVariant(preset, dark);
    QVERIFY(capture(fixture, name + "-stats-book-paged-first"));
    QVERIFY(fixture.press("graphNext"));
    QVERIFY(capture(fixture, name + "-stats-book-paged-next"));
    while (fixture.widget("graphNext")->isEnabled())
        QVERIFY(fixture.press("graphNext"));
    QVERIFY(capture(fixture, name + "-stats-book-paged-last"));
    QVERIFY(fixture.press("graphMode"));
    QTRY_VERIFY(mode->isEnabled());
    QVERIFY((mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
    QCOMPARE(fixture.state().value("position"), position);
    checkStatsPins(fixture, 1);
    captureGraph(fixture, graph, name + "-stats-book-compact");
    QVERIFY(fixture.press("graphMode"));
    QTRY_VERIFY(mode->isEnabled());
    QVERIFY(!(mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(graph->graphPage() < graph->graphPages() - 1);
}

void ScreenshotTests::publications()
{
    QFETCH(QString, publication);
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QFile references(QStringLiteral(KOBALT_SCREENSHOT_REFERENCES));
    QVERIFY(references.open(QIODevice::ReadOnly));
    captureBook = QJsonDocument::fromJson(references.readAll()).object()[publication].toObject();
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto path =
            QStringLiteral(KOBALT_SCREENSHOT_BOOKS) + '/' + captureBook["filename"].toString();
    QFile input(path);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256).toHex()),
             captureBook["sha256"].toString());
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    const auto name = screenshotVariant(preset, dark) + '-'
            + (publication == "moby-dick" ? "stats-dense" : publication);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(capture(fixture, name + "-reading"));
    if (publication == "moby-dick") {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        auto *graph = dynamic_cast<ChapterGraph *>(fixture.widget("chapterGraph"));
        QVERIFY(graph);
        QVERIFY(fixture.press("graphMode"));
        QTRY_VERIFY(fixture.widget("graphMode")->isEnabled());
        // Current Dense mode preserves a minimum bar width. This pinned
        // 145-chapter edition needs more pages at narrower viewports.
        QTRY_VERIFY(graph->graphPages() >= 2);
        QTRY_VERIFY(
                storage::readJson(fixture.paths.preferences()).value("dense_stats_chart").toBool());
        captureGraph(fixture, graph, name + "-graph");
    } else if (publication == "maths") {
        // Search through the real panel for the pinned equation passage.
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
        QVERIFY(query);
        query->setText("IN this chapter we go to work finding solutions");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        // Leave and return to clear the transient search-result highlight.
        const int origin = fixture.state().value("page").toInt();
        QVERIFY(fixture.turnPage(1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), origin + 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(-1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), origin);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        for (int i = 1; i <= 4; ++i) {
            QVERIFY(capture(fixture, name + "-equations-" + QString::number(i)));
            if (i < 4)
                QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
        }
    }
}

void ScreenshotTests::verticalJustification_data()
{
    screenshotVariants();
}

void ScreenshotTests::verticalJustification()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    verticalJustificationTour(fixture, name, true);
}

void ScreenshotTests::inpageFootnotes_data()
{
    screenshotVariants();
}

void ScreenshotTests::inpageFootnotes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    inpageFootnotesTour(fixture, screenshotDevice(preset) + ('-' + screenshotTheme(dark)), true);
}

void ScreenshotTests::corpusFootnotes_data()
{
    screenshotVariants();
}

void ScreenshotTests::corpusFootnotes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QFile references(QStringLiteral(KOBALT_SCREENSHOT_REFERENCES));
    QVERIFY(references.open(QIODevice::ReadOnly));
    captureBook = QJsonDocument::fromJson(references.readAll()).object()["maths"].toObject();
    captureBook["fixture"] =
            "Unmodified Gutenberg EPUB; automatic note recognition and Kobalt note styling.";
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["inpage_footnotes"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    const auto path =
            QStringLiteral(KOBALT_SCREENSHOT_BOOKS) + '/' + captureBook["filename"].toString();
    QFile input(path);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256).toHex()),
             captureBook["sha256"].toString());
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);

    struct Sample
    {
        const char *query;
        const char *label;
        const char *scene;
    };

    for (const auto &sample :
         { Sample{ "The witty Dean Swift", "[2]", "citation" },
           Sample{ "small quantity of the second order", "[1]", "explanation" },
           Sample{ "is what we set out to find", "[3]", "equations" },
           Sample{ "slope of the original curve", "[4]", "cross-reference" } }) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
        QVERIFY(query);
        query->setText(QString::fromLatin1(sample.query));
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        // Clear the temporary search highlight before capturing the passage.
        const int page = fixture.state().value("page").toInt();
        QVERIFY(fixture.turnPage(1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), page + 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(-1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), page);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (fixture.linkPoint(path, sample.label).x() < 0) {
            QVERIFY(fixture.turnPage(-1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
        }
        QVERIFY2(fixture.linkPoint(path, sample.label).x() >= 0, sample.scene);
        QVERIFY(capture(fixture,
                        screenshotVariant(preset, dark) + "-footnotes-corpus-" + sample.scene));
        if (QString::fromLatin1(sample.scene) == "citation"
            || QString::fromLatin1(sample.scene) == "equations") {
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
            QVERIFY(capture(fixture,
                            screenshotVariant(preset, dark) + "-footnotes-corpus-" + sample.scene
                                    + "-following"));
        }
    }
}

void ScreenshotTests::corpusProseFootnotes_data()
{
    screenshotVariants();
}

void ScreenshotTests::corpusProseFootnotes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QFile references(QStringLiteral(KOBALT_SCREENSHOT_REFERENCES));
    QVERIFY(references.open(QIODevice::ReadOnly));
    captureBook =
            QJsonDocument::fromJson(references.readAll()).object()["war-and-peace"].toObject();
    captureBook["fixture"] =
            "Unmodified Gutenberg EPUB; original inline asterisk notes without links.";
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto path =
            QStringLiteral(KOBALT_SCREENSHOT_BOOKS) + '/' + captureBook["filename"].toString();
    QFile input(path);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256).toHex()),
             captureBook["sha256"].toString());
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    for (const auto &sample : { qMakePair(QString("la femme la plus"), QString("french")),
                                qMakePair(QString("humanum est errare"), QString("latin")) }) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
        QVERIFY(query);
        query->setText(sample.first);
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        const int page = fixture.state().value("page").toInt();
        QVERIFY(fixture.turnPage(1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), page + 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(-1));
        QTRY_COMPARE(fixture.state().value("page").toInt(), page);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(capture(fixture,
                        screenshotVariant(preset, dark) + "-footnotes-prose-" + sample.second));
        if (sample.second == "french") {
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
            QVERIFY(capture(fixture,
                            screenshotVariant(preset, dark) + "-footnotes-prose-french-following"));
        }
    }
}
