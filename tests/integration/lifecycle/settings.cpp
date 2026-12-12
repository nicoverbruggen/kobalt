#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// Checks that an event delivered during reader destruction no longer reaches the reader's application filter.
void ReaderLifecycleTests::teardownRemovesApplicationFilter()
{
    class Probe : public QWidget
    {
    public:
        using QWidget::QWidget;
        bool received = false;

        bool event(QEvent *event) override
        {
            if (event->type() == QEvent::HoverEnter) {
                received = true;
                return true;
            }
            return QWidget::event(event);
        }
    };

    bool delivered = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.display.presentation = [&](QWidget *reader) {
            auto *probe = new Probe(reader);
            auto presentation = std::make_unique<test::HostPresentation>();
            presentation->resumed = [&, probe] {
                QEvent event(QEvent::HoverEnter);
                QCoreApplication::sendEvent(probe, &event);
                delivered = probe->received;
            };
            return presentation;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.shutdown();
    QTRY_VERIFY(host.idle());
    QVERIFY2(delivered, "The reader's application filter still consumed events during teardown");
}

void ReaderLifecycleTests::settingsTeardownReleasesConfirmation()
{
    QWidget window;
    reader::SettingsPanelInputs inputs;
    inputs.automaticBookOpeningSupported = true;
    auto settings = std::make_unique<reader::SettingsPanel>(&window, inputs);
    settings->settingsTabButtons[int(reader::SettingsPage::System)]->click();
    auto *automatic = settings->findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY(automatic && automatic->isEnabled());
    automatic->setChecked(true);
    automatic->click();
    const QPointer<QWidget> dialog =
            window.findChild<QWidget *>("settingsAutomaticBookOpeningConfirmation");
    QVERIFY(dialog && dialog->parentWidget() == &window);
    settings.reset();
    QVERIFY2(!dialog, "The detached confirmation still refers to the deleted Settings panel");
}

void ReaderLifecycleTests::settingsStandaloneModeAsksBeforeRestart()
{
    {
        QWidget window;
        reader::SettingsPanel settings(&window, {});
        settings.settingsTabButtons[int(reader::SettingsPage::System)]->click();
        QVERIFY2(!settings.findChild<QCheckBox *>("settingsStandaloneMode"),
                 "A host without Standalone Mode still showed its row");
    }
    QWidget window;
    reader::SettingsPanelInputs inputs;
    inputs.automaticBookOpeningSupported = true;
    inputs.standaloneModeSupported = true;
    window.resize(720, 1440);
    reader::SettingsPanel settings(&window, inputs);
    window.show();
    settings.settingsTabButtons[int(reader::SettingsPage::System)]->click();
    QList<bool> chosen;
    settings.standaloneModeChosen = [&](bool on) { chosen.append(on); };
    auto *mode = settings.findChild<QCheckBox *>("settingsStandaloneMode");
    QVERIFY(mode && mode->isEnabled() && !mode->isChecked());
    // It has its own Experimental section, right above Developer.
    auto *rows = mode->parentWidget()->layout();
    auto *experimental = settings.findChild<QWidget *>("settingsSystemExperimentalHeading");
    auto *developer = settings.findChild<QWidget *>("settingsSystemDeveloperHeading");
    QVERIFY(experimental && developer);
    QCOMPARE(rows->indexOf(mode), rows->indexOf(experimental) + 1);
    QCOMPARE(rows->indexOf(developer), rows->indexOf(mode) + 1);
    auto *automatic = settings.findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY(automatic && automatic->isEnabled());

    // Turning it on asks first, because saving it restarts the device.
    mode->click();
    QVERIFY2(!mode->isChecked(), "The row changed before the confirmation");
    auto *on = window.findChild<QWidget *>("settingsStandaloneModeOnConfirmation");
    QVERIFY(on && on->isVisible());
    on->findChild<QPushButton *>("settingsKeepStandaloneMode")->click();
    QVERIFY(!on->isVisible() && !mode->isChecked() && chosen.isEmpty());
    mode->click();
    on->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(chosen, QList<bool>{ true });

    // Turning it off asks too.
    mode->setChecked(true);
    mode->click();
    QVERIFY2(mode->isChecked(), "The row changed before the confirmation");
    auto *off = window.findChild<QWidget *>("settingsStandaloneModeOffConfirmation");
    QVERIFY(off && off->isVisible());
    off->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(chosen, (QList<bool>{ true, false }));

    // In Standalone Mode, Nickel always opens its own books.
    QWidget activeWindow;
    inputs.standaloneModeActive = true;
    reader::SettingsPanel active(&activeWindow, inputs);
    active.settingsTabButtons[int(reader::SettingsPage::System)]->click();
    auto *disabled = active.findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY2(disabled && !disabled->isEnabled(),
             "Open books automatically stayed available in Standalone Mode");
}

void ReaderLifecycleTests::settingsChoiceSheetReusesRows()
{
    QWidget window;
    window.resize(720, 1440);
    reader::SettingsPanel settings(&window, {});
    window.show();
    QStringList chosen;
    settings.showTimeRemainingFormats("detailed",
                                      [&](const QString &value) { chosen.append("-" + value); });
    QPointer<QWidget> overlay = window.findChild<QWidget *>("settingsTimeRemainingFormatPopup");
    QPointer<QCheckBox> first =
            window.findChild<QCheckBox *>("settingsTimeRemainingFormat_detailed");
    QPointer<QCheckBox> second =
            window.findChild<QCheckBox *>("settingsTimeRemainingFormat_approximate");
    QVERIFY(overlay && overlay->isVisible() && first && second && first->isChecked());
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(overlay && !overlay->isVisible());
    QVERIFY(chosen.isEmpty());

    QString format;
    settings.showPercentageFormats("whole", [&](const QString &value) { format = value; });
    auto *decimal = window.findChild<QCheckBox *>("settingsPercentageFormat_decimal");
    QVERIFY(decimal && decimal->isVisible());
    decimal->click();
    QCOMPARE(format, QStringLiteral("decimal"));

    window.resize(1440, 720);
    settings.showTimeRemainingFormats("approximate",
                                      [&](const QString &value) { chosen.append(value); });
    QVERIFY(overlay && overlay->isVisible());
    QCOMPARE(overlay->geometry(), window.rect());
    auto *card = overlay->findChild<QWidget *>("modalCard");
    QVERIFY(card && overlay->rect().contains(card->geometry()));
    QVERIFY(first
            && first == overlay->findChild<QCheckBox *>("settingsTimeRemainingFormat_detailed"));
    QVERIFY(second
            && second
                    == overlay->findChild<QCheckBox *>("settingsTimeRemainingFormat_approximate"));
    QVERIFY(!first->isChecked() && second->isChecked());
    first->click();
    QCOMPARE(chosen, QStringList{ "detailed" });
    QVERIFY(!overlay->isVisible());
}

void ReaderLifecycleTests::interfaceFontSections_data()
{
    QTest::addColumn<bool>("personalFirst");
    QTest::newRow("default") << false;
    QTest::newRow("sideloaded-first") << true;
}

void ReaderLifecycleTests::interfaceFontSections()
{
    QFETCH(bool, personalFirst);
    QWidget window;
    window.resize(720, 1440);
    reader::SettingsPanel settings(&window, {});
    window.show();
    const QVector<ReadingFont> catalog{
        { "Libron", {}, FontOrigin::Recommended, {}, {} },
        { "Adelph", {}, FontOrigin::Interface, {}, {} },
        { "Device", {}, FontOrigin::BuiltIn, {}, {} },
        { "Personal", {}, FontOrigin::Sideloaded, {}, {} },
        { "IBM Plex Sans", {}, FontOrigin::Interface, {}, {} },
        { "Noto Sans Math", {}, FontOrigin::Interface, {}, {} },
        { "Noto Serif", {}, FontOrigin::Interface, {}, {} },
        { "Noto Serif Armenian", {}, FontOrigin::Interface, {}, {} },
        { "Noto Serif CJK JP", {}, FontOrigin::Interface, {}, {} }
    };
    for (const bool interfacePicker : { true, false }) {
        settings.showFontChoices(
                "Font", catalog, "Libron", "Default", interfacePicker, [](const QString &) { },
                personalFirst);
        auto *sheet = window.findChild<QWidget *>("settingsFontPopup");
        QVERIFY(sheet);
        auto *header = sheet->findChild<QWidget *>("settingsFontSection");
        auto *next = sheet->findChild<QPushButton *>("settingsFontNext");
        QVERIFY(header && next);
        if (personalFirst) {
            auto *previous = sheet->findChild<QPushButton *>("settingsFontPrevious");
            QVERIFY(previous && previous->isEnabled());
            previous->click();
        }
        QStringList sections;
        QStringList families;
        for (int page = 0; page < catalog.size(); ++page) {
            const auto caption = static_cast<ui::ListHeader *>(header)->leftLabel()->text();
            if (sections.isEmpty() || sections.last() != caption)
                sections.append(caption);
            for (auto *row : sheet->findChildren<QCheckBox *>())
                if (row->isVisible()) {
                    const auto family = row->property("reader_font_family").toString();
                    if (family.startsWith("Noto "))
                        QCOMPARE(caption, QStringLiteral("SUPPLEMENTAL FONTS (INTERNATIONAL)"));
                    families.append(family);
                }
            if (families.size() == catalog.size() || !next->isEnabled())
                break;
            next->click();
        }
        QStringList expected{ "Libron",           "Adelph",
                              "Device",           "IBM Plex Sans",
                              "Personal",         "Noto Sans Math",
                              "Noto Serif",       "Noto Serif Armenian",
                              "Noto Serif CJK JP" };
        if (personalFirst)
            expected.move(expected.indexOf("Personal"), 0);
        QCOMPARE(families, expected);
        QStringList captions{ "RECOMMENDED FONTS", "KOBALT COLLECTION",
                              "SYSTEM FONTS",      "UI FONTS",
                              "SIDELOADED FONTS",  "SUPPLEMENTAL FONTS (INTERNATIONAL)" };
        if (personalFirst)
            captions.move(captions.indexOf("SIDELOADED FONTS"), 0);
        QCOMPARE(sections, captions);
        QTest::keyClick(sheet, Qt::Key_Escape);
    }
}

void ReaderLifecycleTests::settingsFontSheetReusesRows_data()
{
    QTest::addColumn<QSize>("viewport");
    QTest::addColumn<qreal>("scale");
    QTest::addColumn<bool>("twoColumns");
    QTest::newRow("phone") << QSize(720, 1440) << qreal(1) << false;
    QTest::newRow("clara") << QSize(1072, 1448) << qreal(1) << true;
    QTest::newRow("clara-large") << QSize(1072, 1448) << qreal(1.5) << true;
}

void ReaderLifecycleTests::settingsFontSheetReusesRows()
{
    QFETCH(QSize, viewport);
    QFETCH(qreal, scale);
    QFETCH(bool, twoColumns);
    const auto previous = ui::textScale();
    const auto restore = qScopeGuard([&] { ui::setLargeText(previous); });
    ui::setLargeText(scale);
    QWidget window;
    window.resize(viewport);
    reader::SettingsPanel settings(&window, {});
    window.show();
    QVector<ReadingFont> catalog{ { {}, {}, FontOrigin::Recommended, {}, {} },
                                  { "NV Jost", {}, FontOrigin::Recommended, {}, {} },
                                  { "Libron", {}, FontOrigin::BuiltIn, {}, {} } };
    QStringList chosen;
    settings.showFontChoices("Main font", catalog, "NV Jost", "Publisher", false,
                             [&](const QString &value) { chosen.append("main:" + value); });
    QPointer<QWidget> sheet = window.findChild<QWidget *>("settingsFontPopup");
    QPointer<QCheckBox> empty = window.findChild<QCheckBox *>("settingsFontChoice0");
    QPointer<QCheckBox> jost = window.findChild<QCheckBox *>("settingsFontChoice1");
    QPointer<QCheckBox> libron = window.findChild<QCheckBox *>("settingsFontChoice2");
    QVERIFY(sheet && empty && jost && libron && jost->isVisible() && jost->isChecked());
    QCOMPARE(empty->y() == jost->y(), twoColumns);
    QCOMPARE(empty->x() == jost->x(), !twoColumns);
    QVERIFY(!empty->geometry().intersects(jost->geometry()));
    // The Mac reader proxy can deliver this pending resize while painting
    // the first frame of a font picker opened outside Settings.
    QResizeEvent pendingResize(settings.size(), QSize());
    QCoreApplication::sendEvent(&settings, &pendingResize);
    QVERIFY(sheet->isVisible());
    QCOMPARE(empty->text(), QStringLiteral("Publisher"));
    QTest::keyClick(sheet, Qt::Key_Escape);
    QVERIFY(sheet && !sheet->isVisible());
    QVERIFY(chosen.isEmpty());

    window.resize(viewport.transposed());
    settings.showFontChoices("Strip font", catalog, "Libron", "Default", false,
                             [&](const QString &value) { chosen.append("strip:" + value); });
    QVERIFY(sheet && sheet->isVisible());
    QCOMPARE(sheet->geometry(), window.rect());
    auto *card = sheet->findChild<QWidget *>("modalCard");
    auto *title = sheet->findChild<QLabel *>("settingsFontTitle");
    QVERIFY(card && sheet->rect().contains(card->geometry()) && title);
    QCOMPARE(title->text(), QStringLiteral("Strip font"));
    QVERIFY(empty && empty == sheet->findChild<QCheckBox *>("settingsFontChoice0"));
    QVERIFY(jost && !jost->isChecked());
    QVERIFY(libron && libron == sheet->findChild<QCheckBox *>("settingsFontChoice2"));
    QCOMPARE(empty->text(), QStringLiteral("Default"));
    QVERIFY(libron->isVisible() && libron->isChecked());
    QCOMPARE(libron->width(), libron->parentWidget()->width());
    libron->click();
    QCOMPARE(chosen, QStringList{ "strip:Libron" });

    QPointer<ui::ModalOverlay> activeSheet;
    settings.sheetShown = [&](ui::ModalOverlay *shown) { activeSheet = shown; };
    catalog[2].family = QStringLiteral("NV Bitter");
    catalog[2].origin = FontOrigin::Sideloaded;
    settings.showFontChoices("Strip font", catalog, "NV Bitter", "Default", false,
                             [&](const QString &value) { chosen.append(value); });
    QVERIFY(activeSheet && activeSheet->isVisible());
    auto *replacement = activeSheet->findChild<QCheckBox *>("settingsFontChoice2");
    QVERIFY(replacement && replacement->isVisible() && replacement->isChecked());
    QCOMPARE(replacement->property("reader_font_family").toString(), QStringLiteral("NV Bitter"));
    replacement->click();
    QCOMPARE(chosen, (QStringList{ "strip:Libron", "NV Bitter" }));
}

void ReaderLifecycleTests::settingsChoiceFitsAfterResize_data()
{
    QTest::addColumn<QString>("tabName");
    QTest::addColumn<QString>("buttonName");
    QTest::newRow("session-timeout")
            << QString("settingsSystem") << QString("settingsSessionTimeout");
    QTest::newRow("screen-refresh")
            << QString("settingsDisplay") << QString("settingsScreenRefresh");
}

void ReaderLifecycleTests::settingsChoiceFitsAfterResize()
{
    QFETCH(QString, tabName);
    QFETCH(QString, buttonName);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const QSize portraitSize(720, 1440);
    host.open(fixture(), portraitSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *window = host.window();
    window->show();
    QTRY_VERIFY(window->readyForPresentation());
    QVERIFY(openSettings(host));
    auto *tab = window->findChild<QPushButton *>(tabName);
    QVERIFY(tab);
    tab->click();
    auto *button = window->findChild<QPushButton *>(buttonName);
    QVERIFY(button);
    button->click();
    const auto popupName = buttonName + QStringLiteral("Popup");
    const QPointer<QWidget> popup = window->findChild<QWidget *>(popupName);
    QVERIFY(popup && popup->isVisible());
    QCOMPARE(popup->geometry(), window->rect());

    auto *card = popup->findChild<QWidget *>("modalCard");
    QVERIFY(card && popup->rect().contains(card->geometry()));
    window->resize(portraitSize.transposed());
    QCOMPARE(window->size(), portraitSize.transposed());
    QCOMPARE(popup->geometry(), window->rect());
    QVERIFY2(popup->rect().contains(card->geometry()), "Changing orientation clipped the chooser");
    auto *choices = popup->findChild<QWidget *>(buttonName + QStringLiteral("Choices"));
    auto *next = popup->findChild<QPushButton *>(buttonName + QStringLiteral("Next"));
    auto *previous = popup->findChild<QPushButton *>(buttonName + QStringLiteral("Previous"));
    QVERIFY(choices && next && previous);
    const auto options = choices->findChildren<QCheckBox *>();
    QVERIFY(!options.isEmpty());
    for (int i = 0; i < options.size() && previous->isEnabled(); ++i)
        previous->click();
    QSet<QCheckBox *> seen;
    for (int i = 0; i < options.size(); ++i) {
        for (auto *option : options) {
            if (option->isVisible()) {
                const QRect bounds(option->mapTo(popup, QPoint()), option->size());
                QVERIFY(popup->rect().contains(bounds));
                seen.insert(option);
            }
        }
        if (!next->isEnabled())
            break;
        next->click();
    }
    QCOMPARE(seen.size(), options.size());
    window->resize(portraitSize);
    QCOMPARE(window->size(), portraitSize);
    QVERIFY(popup->rect().contains(card->geometry()));
    QVERIFY(!next->isVisible());
    for (auto *option : options)
        QVERIFY(option->isVisible());
    QTest::keyClick(popup, Qt::Key_Escape);
    QTRY_VERIFY(!popup);
    window->resize(portraitSize.transposed());
    button->click();
    auto *reopened = window->findChild<QWidget *>(popupName);
    QVERIFY(reopened && reopened->isVisible());
    card = reopened->findChild<QWidget *>("modalCard");
    QVERIFY2(card && reopened->rect().contains(card->geometry()),
             "Opening the chooser in landscape clips its card");
}

void ReaderLifecycleTests::settingsPageBindings_data()
{
    QTest::addColumn<bool>("otherPagesPrepared");
    QTest::addColumn<bool>("zenPrepared");
    QTest::newRow("all deferred") << false << false;
    QTest::newRow("all except Zen prepared") << true << false;
    QTest::newRow("only Zen prepared") << false << true;
    QTest::newRow("all prepared") << true << true;
}

// Binding may happen before or after a page exists. Each page must
// receive the book's settings once, even when opened more than once.
void ReaderLifecycleTests::settingsPageBindings()
{
    QFETCH(bool, otherPagesPrepared);
    QFETCH(bool, zenPrepared);
    using reader::SettingsPage;
    QWidget parent;
    reader::SettingsPanel panel(&parent, {});
    bool sawZenConstruction = false;
    panel.widgetCreated = [&](QWidget *widget) {
        if (sawZenConstruction || !widget->findChild<QWidget *>("settingsZenMark"))
            return;
        sawZenConstruction = true;
        panel.ensurePage(SettingsPage::Zen);
        QVERIFY(!panel.pageIsBuilt(SettingsPage::Zen));
    };
    QList<SettingsPage> prepared;
    for (int index = 0; index < panel.settingsPages->count(); ++index) {
        const auto page = SettingsPage(index);
        if (page == SettingsPage::Zen ? zenPrepared : otherPagesPrepared) {
            panel.ensurePage(page);
            prepared.append(page);
        }
    }
    reader::SettingsPanelInputs inputs;
    inputs.warmthSupported = true;
    QList<QJsonObject> edits;
    inputs.normalizationChosen = [&](QJsonObject draft) { edits.append(draft); };
    QList<SettingsPage> bound;
    panel.bindReader(inputs, [&](SettingsPage page) {
        QVERIFY(panel.pageIsBuilt(page));
        const auto *content = panel.settingsPages->widget(int(page));
        QVERIFY(content && content->layout() && content->layout()->count() > 0);
        if (page == SettingsPage::Zen) {
            auto *light = dynamic_cast<ui::CaptionButton *>(
                    panel.findChild<QWidget *>("settingsZenLight"));
            QVERIFY(light);
            QCOMPARE(light->caption(), strings::get("settings.zen_light_caption"));
        } else if (page == SettingsPage::Display) {
            QVERIFY(panel.findChild<QWidget *>("settingsPageAnimations"));
        }
        bound.append(page);
    });
    QCOMPARE(bound.size(), prepared.size());
    for (int index = 0; index < panel.settingsPages->count(); ++index) {
        const auto page = SettingsPage(index);
        QCOMPARE(bound.count(page), int(prepared.contains(page)));
        QCOMPARE(panel.pageIsBuilt(page), prepared.contains(page));
        panel.ensurePage(page);
        panel.ensurePage(page);
        QCOMPARE(bound.count(page), 1);
    }
    QVERIFY(sawZenConstruction);

    // Reopening the page must not add another callback. Restoring a draft
    // updates the controls without sending another edit to the reader.
    auto *full = panel.findChild<QPushButton *>("settingsNormalizationFull");
    auto *margins = panel.findChild<QCheckBox *>("settingsNormalizationMargins");
    auto *wrapper = panel.findChild<QCheckBox *>("settingsNormalizationWrapperMargins");
    QVERIFY(full && margins && wrapper);
    QVERIFY(edits.isEmpty());
    full->click();
    QCOMPARE(edits.size(), 1);
    QCOMPARE(edits.first().value("book_normalization_preset").toString(), QString("full"));
    QVERIFY(margins->isChecked() && wrapper->isChecked());
    margins->click();
    QCOMPARE(edits.size(), 2);
    QCOMPARE(edits.last().value("book_normalization_preset").toString(), QString("custom"));
    QVERIFY(!edits.last().value("normalize_page_margins").toBool());
    QVERIFY(edits.last().value("normalize_wrapper_margins").toBool());
    QVERIFY(!wrapper->isEnabled());
    panel.showNormalization(edits.first());
    QCOMPARE(edits.size(), 2);
    QVERIFY(full->isChecked() && margins->isChecked() && wrapper->isEnabled());
}

// A section built by another section's binding is bound once.
void ReaderLifecycleTests::settingsBindingBuildsAnotherPage()
{
    using reader::SettingsPage;
    QWidget parent;
    reader::SettingsPanel panel(&parent, {});
    panel.ensurePage(SettingsPage::Display);
    QList<SettingsPage> bound;
    panel.bindReader({}, [&](SettingsPage page) {
        bound.append(page);
        if (page == SettingsPage::Display)
            panel.ensurePage(SettingsPage::Zen);
    });
    QCOMPARE(bound, QList<SettingsPage>({ SettingsPage::Display, SettingsPage::Zen }));
}

// The first Settings visit reuses the panel built before the reader is shown.
void ReaderLifecycleTests::preparedSettings()
{
    auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVERIFY(host.window()->findChild<QWidget *>("appearanceFont"));
    auto *prepared = dynamic_cast<reader::SettingsPanel *>(
            host.window()->findChild<QWidget *>("settingsPanel"));
    QVERIFY(prepared);
    QVERIFY(prepared->isHidden());
    QVERIFY(prepared->pageIsBuilt(reader::SettingsPage::Display));
    QVERIFY(prepared->pageIsBuilt(reader::SettingsPage::Zen));
    host.window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(host.window()));
    auto *settings = dynamic_cast<reader::SettingsPanel *>(openSettings(host));
    QVERIFY(settings);
    QCOMPARE(settings, prepared);
    QCOMPARE(settings->parentWidget(), static_cast<QWidget *>(host.window()));
    QVERIFY(settings->findChild<QWidget *>("settingsZenLight"));
}

// Checks that opening a book draws no text preset tiles: a tile depends
// only on its preset and is drawn when a preset is saved or a gallery
// first needs it, so presentation never waits for one.
void ReaderLifecycleTests::textPresetsWithoutOpeningWait()
{
    auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QTRY_VERIFY_WITH_TIMEOUT(presented, 10000);
    Canvas canvas(host.window(), nativeSize);
    const int start = host.session()->page();
    QVERIFY(host.session()->turn(1));
    QTRY_COMPARE(host.session()->page(), start + 1);
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(host.window()->property("text_preset_tile_draws").toInt(), 0);
}

// While a book sits open and nobody reads, nothing on the main thread may
// wake more often than the reader's minute clock.
void ReaderLifecycleTests::idleTimers()
{
    auto paths = testPaths();
    // Ten o'clock exactly: the clock is armed for a minute and stays out of the window.
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [] { return testLocalTime(10 * 3600000); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QVERIFY(presented);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    // The turn's follow-up work ends on its own: neighbour pages, the
    // opening record and the short delays after a turn.
    QTRY_VERIFY2_WITH_TIMEOUT(
            activeReaderTimers(host.window()).isEmpty(),
            qPrintable("Active reader timers: " + activeReaderTimers(host.window()).join(", ")),
            10000);

    // No timer of any main-thread object fires for a few idle seconds:
    // this also covers unparented timers and single-shot calls.
    struct TimerEvents final : QObject
    {
        QStringList seen;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (event->type() == QEvent::Timer) {
                auto name = QString::fromLatin1(object->metaObject()->className());
                if (!object->objectName().isEmpty())
                    name += ' ' + object->objectName();
                if (auto *timer = qobject_cast<QTimer *>(object))
                    name += QString(" (%1 ms)").arg(timer->interval());
                seen.append(name);
            }
            return false;
        }
    } events;

    qApp->installEventFilter(&events);
    QTest::qWait(3000);
    qApp->removeEventFilter(&events);
    events.seen.removeDuplicates();
    QVERIFY2(events.seen.isEmpty(),
             qPrintable("Timer events while idle: " + events.seen.join(", ")));
}
