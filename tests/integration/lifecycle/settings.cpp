#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "suite.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_check.h"
#include "fixture.h"
#include "support/percentage_text.h"

using namespace lifecycle;

void ReaderLifecycleTests::teardownRemovesApplicationFilter_data()
{
    QTest::addColumn<bool>("pendingRebuild");
    QTest::newRow("hidden") << false;
    QTest::newRow("visible-pending-rebuild") << true;
}

// Checks that an event delivered during reader destruction no longer reaches the reader's application filter.
void ReaderLifecycleTests::teardownRemovesApplicationFilter()
{
    QFETCH(bool, pendingRebuild);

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
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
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
    if (pendingRebuild) {
        // Keep the new size pending while the visible reader destroys its child timers.
        host.window()->show();
        QVERIFY(QTest::qWaitForWindowExposed(host.window()));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(openSettings(host, "settingsDisplay"));
        auto *size = host.window()->findChild<QPushButton *>("settingsTextSize");
        QVERIFY(size);
        size->click();
        auto *slider = host.window()->findChild<QSlider *>("uiTextSizeSlider");
        auto *apply = host.window()->findChild<QPushButton *>("uiTextSizeApply");
        QVERIFY(slider && apply);
        auto *blocker = new ui::ModalOverlay(host.window());
        blocker->show();
        slider->setValue(115);
        apply->click();
        QTRY_COMPARE(storage::readJson(paths.preferences()).value("interface_text_size").toInt(),
                     115);
        QTRY_VERIFY(!host.window()->pendingStorageSave() && !host.session()->busy());
        QVERIFY(host.window()->isVisible() && blocker->isVisible());
        QVERIFY(ui::textScale() != 1.15);
    }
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
    inputs.brand = ReaderBrand::Tolino;
    window.resize(720, 1440);
    auto settings = std::make_unique<reader::SettingsPanel>(&window, inputs);
    window.show();
    settings->settingsTabButtons[int(reader::SettingsPage::System)]->click();
    QList<bool> chosen;
    settings->standaloneModeChosen = [&](bool on) { chosen.append(on); };
    auto *mode = settings->findChild<QCheckBox *>("settingsStandaloneMode");
    QVERIFY(mode && mode->isEnabled() && !mode->isChecked());
    // It has its own Experimental section, right above Developer.
    auto *rows = mode->parentWidget()->layout();
    auto *experimental = settings->findChild<QWidget *>("settingsSystemExperimentalHeading");
    auto *developer = settings->findChild<QWidget *>("settingsSystemDeveloperHeading");
    QVERIFY(experimental && developer);
    QCOMPARE(rows->indexOf(mode), rows->indexOf(experimental) + 1);
    QCOMPARE(rows->indexOf(developer), rows->indexOf(mode) + 1);
    auto *automatic = settings->findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY(automatic && automatic->isEnabled());

    // Turning it on asks first, because saving it restarts the device.
    mode->click();
    QVERIFY2(!mode->isChecked(), "The row changed before the confirmation");
    QPointer<QWidget> on = window.findChild<QWidget *>("settingsStandaloneModeOnConfirmation");
    QVERIFY(on && on->isVisible());
    QCOMPARE(on->findChild<QLabel *>("modalDescription")->text(),
             strings::get("settings.standalone_mode_on_description"));
    on->findChild<QPushButton *>("settingsKeepStandaloneMode")->click();
    QVERIFY(!on->isVisible() && !mode->isChecked() && chosen.isEmpty());
    mode->click();
    on->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(chosen, QList<bool>{ true });

    // Turning it off asks too.
    mode->setChecked(true);
    mode->click();
    QVERIFY2(mode->isChecked(), "The row changed before the confirmation");
    QPointer<QWidget> off = window.findChild<QWidget *>("settingsStandaloneModeOffConfirmation");
    QVERIFY(off && off->isVisible());
    off->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(chosen, (QList<bool>{ true, false }));

    // The restart prompts belong to the window and outlive a hidden panel.
    for (bool enabled : { false, true }) {
        settings->show();
        settings->settingsTabButtons[int(reader::SettingsPage::System)]->click();
        mode->setChecked(enabled);
        mode->click();
        const auto prompt = enabled ? off : on;
        QVERIFY(prompt && prompt->isVisible());
        settings->hide();
        QVERIFY(prompt && prompt->isHidden());
        QCOMPARE(mode->isChecked(), enabled);
        QCOMPARE(chosen, (QList<bool>{ true, false }));
    }

    // A settings rebuild keeps the window that parents both confirmations.
    settings.reset();
    QVERIFY(!on);
    QVERIFY(!off);

    // In Standalone Mode, Nickel always opens its own books.
    QWidget activeWindow;
    inputs.standaloneModeActive = true;
    reader::SettingsPanel active(&activeWindow, inputs);
    active.settingsTabButtons[int(reader::SettingsPage::System)]->click();
    auto *disabled = active.findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY2(disabled && !disabled->isEnabled(),
             "Open books automatically stayed available in Standalone Mode");

    // On Kobo an opt-in requires Debug. Opening System must not reveal it.
    inputs.brand = ReaderBrand::Kobo;
    inputs.standaloneModeActive = false;
    QWidget freshWindow;
    freshWindow.resize(758, 1024);
    reader::SettingsPanel fresh(&freshWindow, inputs);
    freshWindow.show();
    QList<bool> confirmed;
    fresh.standaloneModeChosen = [&](bool on) { confirmed.append(on); };
    const auto debugIndex = int(reader::SettingsPage::Debug);
    auto *debug = fresh.settingsTabButtons[debugIndex];
    fresh.settingsTabButtons[int(reader::SettingsPage::System)]->click();
    QVERIFY(debug->isHidden() && !debug->isEnabled());
    QVERIFY(!fresh.findChild<QCheckBox *>("settingsStandaloneMode"));
    QVERIFY(!fresh.findChild<QWidget *>("settingsSystemExperimentalHeading"));
    auto *optIn = fresh.findChild<QCheckBox *>("settingsDebugMode");
    QVERIFY(optIn);
    optIn->click();
    QVERIFY(!debug->isHidden() && debug->isEnabled());
    debug->click();
    auto *debugPage = fresh.findChild<QWidget *>("settingsDebugOptions");
    QVERIFY(debugPage && debugPage->findChild<QWidget *>("settingsSystemExperimentalHeading"));
    auto *opt = debugPage->findChild<QCheckBox *>("settingsStandaloneMode");
    QVERIFY(opt && !opt->isChecked());
    opt->click();
    auto *ask = freshWindow.findChild<QWidget *>("settingsStandaloneModeOnConfirmation");
    QVERIFY(ask && ask->isVisible() && !opt->isChecked());
    auto *warning = ask->findChild<QLabel *>("modalDescription");
    QVERIFY(warning && warning->isVisible());
    QCOMPARE(warning->text(), strings::get("settings.standalone_mode_kobo_warning"));
    QVERIFY(warning->text().startsWith("This experimental feature"));
    QVERIFY(warning->text().contains("Android"));
    QVERIFY(warning->text().contains("future release"));
    auto *card = ask->findChild<QWidget *>("modalCard");
    QVERIFY(card && ask->rect().contains(card->geometry()));
    freshWindow.resize(1024, 758);
    QTRY_COMPARE(ask->size(), freshWindow.size());
    QVERIFY(ask->rect().contains(card->geometry()));
    QVERIFY(ask->findChild<QPushButton *>("settingsKeepStandaloneMode")->isVisible());
    QVERIFY(ask->findChild<QPushButton *>("settingsConfirmStandaloneMode")->isVisible());
    QVERIFY(confirmed.isEmpty());
    ask->findChild<QPushButton *>("settingsKeepStandaloneMode")->click();
    QVERIFY(confirmed.isEmpty() && !opt->isChecked());
    opt->click();
    ask->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(confirmed, QList<bool>{ true });
    fresh.settingsTabButtons[int(reader::SettingsPage::System)]->click();
    optIn->click();
    QVERIFY(debug->isHidden() && !debug->isEnabled());

    // A saved choice also works when Debug is the first page opened, before
    // the tab has registered or the System controls have been constructed.
    QList<bool> restart;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.brand = ReaderBrand::Kobo;
        services.integrations.standaloneMode = [] { return true; };
        services.integrations.setStandaloneMode = [&](bool on, std::function<void(bool)> done) {
            restart.append(on);
            done(false);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!host.session()->busy());
    auto *upgrade = dynamic_cast<reader::SettingsPanel *>(openSettings(host));
    QVERIFY(upgrade);
    auto *upgradeDebug = upgrade->settingsTabButtons[debugIndex];
    QVERIFY(upgradeDebug->isEnabled() && !upgradeDebug->isHidden());
    QVERIFY(!upgrade->systemPage.debugMode());
    upgradeDebug->click();
    auto *existing = upgrade->findChild<QCheckBox *>("settingsStandaloneMode");
    QVERIFY(existing && existing->isChecked());
    QVERIFY(!upgrade->findChild<QCheckBox *>("settingsDebugMode"));
    existing->click();
    auto *stop = host.window()->findChild<QWidget *>("settingsStandaloneModeOffConfirmation");
    QVERIFY(stop && existing->isChecked());
    QCOMPARE(stop->findChild<QLabel *>("modalDescription")->text(),
             strings::get("settings.standalone_mode_off_description"));
    stop->findChild<QPushButton *>("settingsConfirmStandaloneMode")->click();
    QCOMPARE(restart, QList<bool>{ false });
    upgrade->settingsTabButtons[int(reader::SettingsPage::System)]->click();
    QCOMPARE(upgrade->findChildren<QCheckBox *>("settingsStandaloneMode").size(), 1);
    QVERIFY(existing->isChecked() && upgradeDebug->isEnabled());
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
                    const auto family = kobalt::reader::fontChoiceFamily(row);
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
    QCOMPARE(kobalt::reader::fontChoiceFamily(replacement), QStringLiteral("NV Bitter"));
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

// Preparing Sync installs no account actions and starts no server detection.
// Both sections must use the current reader after binding or rebinding.
static void checkAboutAndSyncBindings(bool prepared, bool debug)
{
    using reader::SettingsPage;
    QWidget host;
    reader::SettingsPanelInputs inputs;
    inputs.window = &host;
    inputs.debugProgressAvailable = debug;
    reader::SettingsPanel panel(&host, inputs);
    auto *settingsStack = panel.findChild<QStackedWidget *>("settingsPages");
    QVERIFY(settingsStack);
    if (prepared) {
        panel.ensurePage(SettingsPage::About);
        panel.ensurePage(SettingsPage::Kosync);
    }
    int credits = 0, progress = 0, bindings = 0, visits = 0, logins = 0;
    inputs.acknowledgmentsRequested = [&] { ++credits; };
    inputs.debugProgressRequested = [&] { ++progress; };
    inputs.bindKosync = [&](reader::KosyncPage &page) {
        ++bindings;
        QVERIFY(panel.pageIsBuilt(SettingsPage::Kosync));
        QCOMPARE(settingsStack->widget(int(SettingsPage::Kosync)), static_cast<QWidget *>(&page));
        page.loginRequested = [&] { ++logins; };
        page.tabOpened = [&] {
            QCOMPARE(int(panel.currentPage()), int(SettingsPage::Kosync));
            ++visits;
        };
    };
    panel.bindReader(inputs, {});
    QCOMPARE(bindings, prepared ? 1 : 0);
    QCOMPARE(panel.pageIsBuilt(SettingsPage::About), prepared);
    for (auto section : { SettingsPage::About, SettingsPage::Kosync }) {
        panel.ensurePage(section);
        panel.ensurePage(section);
    }
    QCOMPARE(bindings, 1);
    QCOMPARE(visits, 0);
    auto *acknowledgments = panel.findChild<QPushButton *>("openAcknowledgments");
    auto *simulate = panel.findChild<QPushButton *>("settingsDebugProgress");
    auto *tab = panel.findChild<QPushButton *>("settingsKosync");
    auto *login = panel.findChild<QPushButton *>("kosyncLogin");
    QVERIFY(acknowledgments && tab && login);
    QCOMPARE(simulate != nullptr, debug);
    acknowledgments->click();
    if (simulate)
        simulate->click();
    tab->click();
    tab->click();
    login->click();
    QCOMPARE(credits, 1);
    QCOMPARE(progress, int(debug));
    QCOMPARE(visits, 2);
    QCOMPARE(logins, 1);
    QCOMPARE(bindings, 1);

    panel.bindReader({}, {});
    acknowledgments->click();
    if (simulate)
        simulate->click();
    tab->click();
    login->click();
    QCOMPARE(credits, 1);
    QCOMPARE(progress, int(debug));
    QCOMPARE(visits, 2);
    QCOMPARE(logins, 1);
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

// Display can change shape before the reader binds, then again with edits pending.
static void checkDisplayBinding(bool prepared)
{
    using reader::SettingsPage;
    QWidget host;
    reader::SettingsCheck dark, animations, zen, bold;
    dark.set(true);
    animations.set(true);
    reader::SettingsPanelInputs inputs;
    inputs.animationSupport = PageAnimationSupport::Supported;
    inputs.screenRefreshSupported = true;
    reader::SettingsPanel panel(&host, inputs);
    const int narrow = ui::metrics::settings::modeCellsWidth;
    if (prepared) {
        panel.ensurePage(SettingsPage::Display);
        panel.displayPage.fitWidth(narrow + 1);
    } else {
        QVERIFY(!panel.findChild<QCheckBox *>("settingsDarkMode"));
    }

    QList<bool> darkChanges, boldChanges;
    int bindings = 0, text = 0, refresh = 0, columns = 0;
    inputs.bindDisplay = [&](reader::DisplayPage &page) {
        ++bindings;
        reader::DisplayPage::Actions actions;
        actions.textSizeRequested = [&] { ++text; };
        actions.refreshRequested = [&] { ++refresh; };
        actions.columnsRequested = [&] { ++columns; };
        actions.darkChanged = [&](bool on) { darkChanges.append(on); };
        actions.boldChanged = [&](bool on) { boldChanges.append(on); };
        page.bind(&host, { dark, animations, zen, bold }, std::move(actions));
    };
    panel.bindReader(inputs, {});
    QCOMPARE(bindings, prepared ? 1 : 0);
    panel.ensurePage(SettingsPage::Display);
    panel.ensurePage(SettingsPage::Display);
    QCOMPARE(bindings, 1);
    auto *animation = panel.findChild<QCheckBox *>("settingsPageAnimations");
    QVERIFY(animation && animation->isEnabled() && animation->isChecked());
    animation->click();
    QVERIFY(!animations.checked());
    for (const char *name :
         { "settingsTextSize", "settingsScreenRefresh", "settingsColumnsSettings" }) {
        auto *action = panel.findChild<QPushButton *>(name);
        QVERIFY(action);
        action->click();
    }
    QCOMPARE(text, 1);
    QCOMPARE(refresh, 1);
    QCOMPARE(columns, 1);

    auto *first = panel.findChild<QCheckBox *>("settingsDarkMode");
    QVERIFY(first && first->isChecked());
    first->click();
    QVERIFY(!dark.checked() && darkChanges.isEmpty());
    panel.displayPage.fitWidth(prepared ? narrow : narrow + 1);
    auto *second = panel.findChild<QCheckBox *>("settingsDarkMode");
    QVERIFY(second && second != first && !second->isChecked());
    QTRY_COMPARE(darkChanges, QList<bool>({ false }));
    second->click();
    QTRY_COMPARE(darkChanges, QList<bool>({ false, true }));
    auto *boldMode = panel.findChild<QCheckBox *>("settingsBionicReading");
    auto *zenMode = panel.findChild<QCheckBox *>("settingsZenMode");
    QVERIFY(boldMode && zenMode);
    zenMode->click();
    boldMode->click();
    QVERIFY(boldChanges.isEmpty());
    panel.detachDisplay();
    QVERIFY(zen.checked() && bold.checked() && dark.checked() && !animations.checked());
    // The pending application belongs to the reader. A later click on the
    // retired page must neither apply another change nor edit the draft.
    boldMode->click();
    QTRY_COMPARE(boldChanges, QList<bool>({ true }));
    QVERIFY(bold.checked());
}

static void checkSettingsCaptions(reader::SettingsPanel &panel,
                                  const reader::SystemPage::Draft &systemDraft)
{
    auto &systemPage = panel.systemPage;
    auto *debug = panel.findChild<QCheckBox *>("settingsDebugMode");
    QVERIFY(debug);
    const auto caption = [&](const char *name) {
        auto *button = dynamic_cast<ui::CaptionButton *>(panel.findChild<QWidget *>(name));
        return button ? button->caption() : QString();
    };
    systemPage.setDraft(systemDraft);
    systemPage.showChoices();
    QCOMPARE(caption("settingsWebSearchProvider"),
             strings::get("settings.web_search_google").toUpper());
    QCOMPARE(caption("settingsRendering"), strings::get("settings.rendering_fast").toUpper());
    int choiceChanges = 0;
    systemPage.bindChoices(panel, [&] {
        ++choiceChanges;
        systemPage.showChoices();
    });
    debug->click();
    panel.detachSystemPage();
    QCOMPARE(choiceChanges, 1);
    QCOMPARE(systemPage.draft().rendering, QString("hybrid"));
    QCOMPARE(caption("settingsRendering"), strings::get("settings.rendering_hybrid").toUpper());
    const QJsonObject controlsDraft{
        { "page_navigation", "buttons_only" }, { "tap_zones", "reversed" },
        { "long_press_duration_ms", 750 },     { "tappable_links", "all" },
        { "annotation_interaction", "quick" }, { "navigation_bar_buttons", "pages" },
        { "chapter_groups", "off" },           { "pin_stats", true }
    };
    int barUpdates = 0;
    panel.controlsPage.showCaptions(controlsDraft, false, [&] {
        ++barUpdates;
        panel.controlsPage.showNavigationBar(pageNavigation::barButtons(controlsDraft));
    });
    QCOMPARE(barUpdates, 1);
    QCOMPARE(caption("settingsPageNavigation"),
             strings::get("settings.navigation_taps_and_swipes").toUpper());
    QCOMPARE(caption("settingsTapZones"), strings::get("settings.tap_reversed").toUpper());
    QCOMPARE(caption("settingsLongPress"),
             strings::get("header_footer.milliseconds").arg(750).toUpper());
    QCOMPARE(caption("settingsTappableLinks"),
             strings::get("settings.tappable_links_all").toUpper());
    QCOMPARE(caption("settingsAnnotationInteraction"),
             strings::get("settings.annotation_interaction_quick").toUpper());
    QCOMPARE(caption("settingsNavigationBarButtons"),
             strings::get("settings.navigation_bar_pages").toUpper());
    QCOMPARE(caption("settingsChapterGroups"),
             strings::get("settings.chapter_groups_off").toUpper());
    QCOMPARE(caption("settingsDefaultMenuView"),
             strings::get("settings.menu_view_stats").toUpper());
    panel.controlsPage.showPageNavigation(controlsDraft, true);
    QCOMPARE(caption("settingsPageNavigation"),
             strings::get("settings.navigation_buttons_only").toUpper());
}

// Binding may happen before or after a page exists. Each page must
// receive the book's settings once, even when opened more than once.
void ReaderLifecycleTests::settingsPageBindings()
{
    QFETCH(bool, otherPagesPrepared);
    QFETCH(bool, zenPrepared);
    checkDisplayBinding(otherPagesPrepared);
    checkAboutAndSyncBindings(otherPagesPrepared, zenPrepared);
    using reader::SettingsPage;
    QWidget parent;
    reader::SettingsPanelInputs preparedInputs;
    preparedInputs.wifiPowerSaverSupported = true;
    preparedInputs.automaticBookOpeningSupported = true;
    preparedInputs.readerStandbySupported = true;
    preparedInputs.lightSupported = true;
    preparedInputs.colorDisplay = true;
    preparedInputs.colorSchemes = true;
    reader::SettingsPanel panel(&parent, preparedInputs);
    auto *settingsStack = panel.findChild<QStackedWidget *>("settingsPages");
    QVERIFY(settingsStack);
    bool sawZenConstruction = false;
    panel.widgetCreated = [&](QWidget *widget) {
        if (sawZenConstruction || !widget->findChild<QWidget *>("settingsZenMark"))
            return;
        sawZenConstruction = true;
        panel.ensurePage(SettingsPage::Zen);
        QVERIFY(!panel.pageIsBuilt(SettingsPage::Zen));
    };
    QList<SettingsPage> prepared;
    for (int index = 0; index < settingsStack->count(); ++index) {
        const auto page = SettingsPage(index);
        if (page == SettingsPage::Zen ? zenPrepared : otherPagesPrepared) {
            panel.ensurePage(page);
            prepared.append(page);
        }
    }
    auto inputs = preparedInputs;
    using ThemeRow = reader::ThemingPage::Row;
    QList<ThemeRow> themeRequests;
    reader::SettingsCheck hideLabels, softerDividers;
    softerDividers.set(true);
    inputs.bindTheming = [&](reader::ThemingPage &theming) {
        theming.bindOptions(hideLabels, softerDividers, true);
        theming.requested = [&](ThemeRow row) { themeRequests.append(row); };
    };
    inputs.warmthSupported = true;
    auto &systemPage = panel.systemPage;
    reader::SystemPage::Draft systemDraft;
    systemDraft.hideBookOnSleep = true;
    systemDraft.disableStandby = true;
    systemDraft.wifiPowerSaver = true;
    systemDraft.debug = true;
    systemDraft.rendering = "fast";
    systemDraft.pagination = "quick";
    systemDraft.webSearchProvider = "google";
    systemPage.setDraft(systemDraft);
    systemPage.restoreDefaults(true);
    QCOMPARE(systemPage.draft().rendering, QString("hybrid"));
    QCOMPARE(systemPage.draft().pagination, QString("default"));
    QCOMPARE(systemPage.draft().webSearchProvider, QString("google"));
    QVERIFY(systemPage.draft().saveWords && systemPage.draft().wifiPowerSaver);
    QVERIFY(systemPage.draft().disableStandby && systemPage.draft().hideBookOnSleep);
    systemPage.setDraft(systemDraft);
    // Unsupported power options must leave stored values alone. Host and book
    // choices never enter the global preferences.
    QJsonObject globals;
    systemPage.draft().applyToPreferences(globals, panel.powerSupport());
    const QJsonObject expectedSystem{
        { "turn_off_wifi_on_open", true }, { "disable_reader_standby", true },
        { "save_looked_up_words", false }, { "debug_mode", true },
        { "rendering_mode", "fast" },      { "web_search_provider", "google" },
        { "hybrid_pagination", "quick" }
    };
    QCOMPARE(globals, expectedSystem);
    reader::SystemPage::Draft unsupported;
    unsupported.automaticOpening = unsupported.standaloneMode = true;
    unsupported.loadPreferences(globals, { false, false });
    QVERIFY(!unsupported.wifiPowerSaver && !unsupported.disableStandby);
    QVERIFY(unsupported.automaticOpening && unsupported.standaloneMode);
    unsupported.applyToPreferences(globals, { false, false });
    QCOMPARE(globals, expectedSystem);
    QCOMPARE(panel.pageIsBuilt(SettingsPage::System), otherPagesPrepared);
    int timeouts = 0, renderers = 0;
    QList<bool> debugChanges;
    inputs.bindSystem = [&](reader::SystemPage &page) {
        page.actions.sessionTimeout = [&] { ++timeouts; };
        page.actions.rendering = [&] { ++renderers; };
        page.actions.debugChanged = [&](bool enabled) { debugChanges.append(enabled); };
    };
    using Control = reader::ControlsPage::Row;
    using Feature = reader::StylingPage::Feature;
    QList<Feature> stylingRequests;
    QList<QJsonObject> edits;
    reader::SettingsCheck hideNonlinear, inpageFootnotes;
    hideNonlinear.set(true);
    inputs.bindStyling = [&](reader::StylingPage &page) {
        page.bindContent(hideNonlinear, inpageFootnotes);
        page.requested = [&](Feature feature) { stylingRequests.append(feature); };
        page.changed = [&](int unchanged) {
            QCOMPARE(unchanged, -1);
            edits.append(panel.stylingPage.draft().normalization);
        };
    };
    QList<Control> controlRequests;
    panel.controlsPage.setDraft({ true, false, true });
    QVERIFY(panel.controlsPage.draft().edgeLight);
    QCOMPARE(panel.pageIsBuilt(SettingsPage::Controls), otherPagesPrepared);
    inputs.bindControls = [&](reader::ControlsPage &controls) {
        controls.requested = [&](Control row) { controlRequests.append(row); };
        controls.updateButtonControls(pageButtons::paging(), {});
    };
    int dictionaryBindings = 0;
    inputs.bindDictionaries = [&](reader::DictionariesPage &page) {
        QCOMPARE(page.objectName(), QStringLiteral("dictionaries"));
        ++dictionaryBindings;
    };
    QList<bool> darkChanges;
    int lightRequests = 0;
    inputs.zenDarkChanged = [&](bool on) { darkChanges.append(on); };
    inputs.zenLightRequested = [&] { ++lightRequests; };
    using Restore = reader::DefaultsPage::Restore;
    int textRequests = 0;
    QStringList fontKeys;
    QList<Restore> restores;
    inputs.defaults.newBookTextRequested = [&] { ++textRequests; };
    inputs.defaults.fontRequested = [&](const QString &key) { fontKeys.append(key); };
    inputs.defaults.restoreConfirmed = [&](Restore which) { restores.append(which); };
    int gestures = 0;
    inputs.nitpicks.menuGesture = [&] { ++gestures; };
    auto &nitpicks = panel.nitpicksPage;
    nitpicks.load({ { "publisher_page_numbers", true },
                    { "sideloaded_fonts_first", true },
                    { "show_opening_cover", false },
                    { "time_remaining_format", "approximate" },
                    { "header_footer_percentage_format", "decimal" },
                    { "secondary_page_numbers", "prefixed" },
                    { "disable_warmth_swipes", true },
                    { "ignore_inactive_reading_time", false } });
    QCOMPARE(panel.pageIsBuilt(SettingsPage::Nitpicks), otherPagesPrepared);
    QVERIFY(nitpicks.sideloadedFirst() && nitpicks.draft().hideOpeningCover);
    const auto original = nitpicks.draft();
    nitpicks.restoreDefaults();
    QVERIFY(!nitpicks.sideloadedFirst() && nitpicks.draft().hideOpeningCover);
    QCOMPARE(nitpicks.draft().timeRemainingFormat, QString("detailed"));
    QCOMPARE(nitpicks.draft().percentageFormat, QString("whole"));
    QCOMPARE(nitpicks.draft().secondaryNumbers, QString("prefixed"));
    nitpicks.setDraft(original);
    QCOMPARE(panel.pageIsBuilt(SettingsPage::Nitpicks), otherPagesPrepared);
    QList<SettingsPage> bound;
    panel.bindReader(inputs, [&](SettingsPage page) {
        QVERIFY(panel.pageIsBuilt(page));
        const auto *content = settingsStack->widget(int(page));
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
    for (int index = 0; index < settingsStack->count(); ++index) {
        const auto page = SettingsPage(index);
        QCOMPARE(bound.count(page), int(prepared.contains(page)));
        QCOMPARE(panel.pageIsBuilt(page), prepared.contains(page));
        panel.ensurePage(page);
        panel.ensurePage(page);
        QCOMPARE(bound.count(page), 1);
    }
    QVERIFY(sawZenConstruction);
    QCOMPARE(dictionaryBindings, 1);

    auto *timeout = panel.findChild<QPushButton *>("settingsSessionTimeout");
    auto *rendering = panel.findChild<QPushButton *>("settingsRendering");
    auto *debug = panel.findChild<QCheckBox *>("settingsDebugMode");
    auto *wifi = dynamic_cast<ui::DescribedOption *>(
            panel.findChild<QCheckBox *>("settingsWifiPowerSaver"));
    auto *standby = dynamic_cast<ui::DescribedOption *>(
            panel.findChild<QCheckBox *>("settingsDisableReaderStandby"));
    QVERIFY(wifi && standby);
    QCOMPARE(wifi->font(), standby->font());
    QVERIFY(wifi->presentation() == standby->presentation());
    auto *rows = standby->parentWidget()->layout();
    QVERIFY(rows && rows->indexOf(wifi) >= 0);
    auto *pagination =
            dynamic_cast<ui::CaptionButton *>(panel.findChild<QPushButton *>("settingsPagination"));
    QVERIFY(pagination);
    QCOMPARE(pagination->caption(), strings::get("settings.pagination_quick").toUpper());
    QCOMPARE(rows->indexOf(wifi) + 1, rows->indexOf(pagination));
    QCOMPARE(rows->indexOf(pagination) + 1,
             rows->indexOf(panel.findChild<QWidget *>("settingsPowerStandbyHeading")));
    QCOMPARE(rows->indexOf(pagination) + 2, rows->indexOf(standby));
    auto *saveWords = panel.findChild<QCheckBox *>("settingsSaveWords");
    auto *automatic = panel.findChild<QCheckBox *>("settingsAutomaticBookOpening");
    QVERIFY(timeout && rendering && debug && wifi && saveWords && automatic);
    QVERIFY(wifi->isChecked() && debug->isChecked() && !saveWords->isChecked());
    QVERIFY(debugChanges.isEmpty());
    timeout->click();
    rendering->click();
    QCOMPARE(timeouts, 1);
    QCOMPARE(renderers, 1);
    debug->click();
    QCOMPARE(debugChanges, QList<bool>({ false }));
    QVERIFY(!systemPage.debugMode());
    systemPage.setAutomaticOpening(true);
    systemPage.enableAutomaticOpening(false);
    QVERIFY(automatic->isChecked() && !automatic->isEnabled());
    wifi->click();
    QVERIFY(!systemPage.draft().wifiPowerSaver);
    systemPage.restoreDefaults(true);
    QVERIFY(wifi->isChecked() && saveWords->isChecked() && automatic->isChecked());
    panel.detachSystemPage();
    rendering->click();
    QCOMPARE(renderers, 1);

    auto *hardware = panel.findChild<QPushButton *>("settingsButtonControls");
    auto *zones = panel.findChild<QPushButton *>("settingsTapZones");
    auto *edge = panel.findChild<QCheckBox *>("settingsEdgeLight");
    auto *feedback = panel.findChild<QCheckBox *>("settingsLightGestureFeedback");
    auto *minimal = panel.findChild<QCheckBox *>("settingsMinimalAnnotationMode");
    QVERIFY(hardware && zones && edge && feedback && minimal);
    QVERIFY(edge->isChecked() && !feedback->isChecked() && minimal->isChecked());
    feedback->click();
    QVERIFY(panel.controlsPage.draft().lightFeedback);
    panel.controlsPage.setDraft({ false, true, false });
    QVERIFY(!edge->isChecked() && feedback->isChecked() && !minimal->isChecked());
    checkSettingsCaptions(panel, systemDraft);
    QVERIFY(controlRequests.isEmpty());
    zones->click();
    hardware->click();
    QCOMPARE(controlRequests, QList<Control>({ Control::TapZones, Control::HardwareButtons }));
    panel.controlsPage.updateButtonControls({}, {});
    QVERIFY(hardware->isHidden() && !hardware->isEnabled());
    panel.detachControlsPage();
    zones->click();
    QCOMPARE(controlRequests.size(), 2);
    QCOMPARE(textRequests, 0);
    QVERIFY(fontKeys.isEmpty());
    for (const char *name : { "settingsTextForNewBooks", "settingsDefaultFont", "settingsSerifFont",
                              "settingsSansFont", "settingsMonoFont" }) {
        auto *button = panel.findChild<QPushButton *>(name);
        QVERIFY(button);
        button->click();
    }
    QCOMPARE(textRequests, 1);
    QCOMPARE(fontKeys,
             QStringList({ "default_font_face", "serif_font_face", "sans_font_face",
                           "monospace_font_face" }));

    struct RestoreCase
    {
        Restore which;
        const char *request, *cancel, *confirm;
    };

    const RestoreCase choices[] = { { Restore::Book, "settingsRestoreBookDefaults",
                                      "settingsKeepBookDefaults", "settingsConfirmBookDefaults" },
                                    { Restore::Appearance, "settingsRestoreDefaults",
                                      "settingsKeepDefaults", "settingsConfirmDefaults" },
                                    { Restore::Presets, "settingsRestorePresets",
                                      "settingsKeepPresets", "settingsConfirmPresets" } };
    QList<Restore> expected;
    for (const auto &choice : choices) {
        auto *request = panel.findChild<QPushButton *>(choice.request);
        QVERIFY(request && request->isEnabled());
        request->click();
        QCOMPARE(int(panel.currentPage()), int(SettingsPage::Defaults));
        auto *cancel = parent.findChild<QPushButton *>(choice.cancel);
        auto *confirm = parent.findChild<QPushButton *>(choice.confirm);
        QVERIFY(cancel && confirm);
        cancel->click();
        QCOMPARE(restores, expected);
        QVERIFY(request->isEnabled());
        request->click();
        confirm->click();
        expected.append(choice.which);
        QCOMPARE(restores, expected);
        QVERIFY(!request->isEnabled());
    }
    panel.defaultsPage.resetRestoreButtons();
    for (const auto &choice : choices)
        QVERIFY(panel.findChild<QPushButton *>(choice.request)->isEnabled());

    auto *dark = panel.findChild<QCheckBox *>("settingsZenDarkMode");
    auto *light = panel.findChild<QPushButton *>("settingsZenLight");
    QVERIFY(dark && light);
    panel.zenPage.setDarkMode(true, false);
    QVERIFY(dark->isChecked() && !dark->isEnabled());
    panel.zenPage.setDarkMode(true, true);
    QVERIFY(darkChanges.isEmpty());
    dark->click();
    QCOMPARE(darkChanges, QList<bool>({ false }));
    light->click();
    QCOMPARE(lightRequests, 1);

    auto *labels = panel.findChild<QCheckBox *>("settingsHideTabLabels");
    auto *dividers = panel.findChild<QCheckBox *>("settingsSofterDividers");
    QVERIFY(labels && labels->isHidden() && dividers && dividers->isChecked());
    dividers->click();
    QVERIFY(!softerDividers.checked());
    panel.selectTheme("custom", {});
    auto *palette =
            dynamic_cast<ui::CaptionButton *>(panel.findChild<QWidget *>("settingsColorTheme"));
    QVERIFY(palette && palette->sample());
    auto *preview = palette->sample();
    reader::InterfaceStyle style;
    style.palette = "sepia";
    panel.selectTheme("custom", style);
    QCOMPARE(palette->sample(), preview);
    QCOMPARE(palette->caption(), strings::get("settings.palette_sepia").toUpper());
    panel.themingPage.setTextSizeCaption("120%");
    auto *sizeRow = dynamic_cast<ui::CaptionButton *>(panel.themingPage.textSizeAnchor());
    QVERIFY(sizeRow);
    QCOMPARE(sizeRow->caption(), QString("120%"));
    QVERIFY(themeRequests.isEmpty());
    for (const char *name :
         { "settingsIconTheme", "settingsIconColor", "settingsColorTheme", "settingsUiFont",
           "settingsUiMonoFont", "settingsUiWeight", "settingsHeaderFooterFont",
           "settingsHeaderFooterWeight", "settingsDictionaryFont", "settingsDictionaryFontSize",
           "settingsDictionaryAlignment", "settingsThemingTextSize" }) {
        auto *button = panel.findChild<QPushButton *>(name);
        QVERIFY(button);
        button->click();
    }
    const QList<ThemeRow> expectedThemeRows{ ThemeRow::Icons,
                                             ThemeRow::IconColor,
                                             ThemeRow::Palette,
                                             ThemeRow::UiFont,
                                             ThemeRow::MonoFont,
                                             ThemeRow::UiWeight,
                                             ThemeRow::HeaderFooterFont,
                                             ThemeRow::HeaderFooterWeight,
                                             ThemeRow::DictionaryFont,
                                             ThemeRow::DictionarySize,
                                             ThemeRow::DictionaryAlignment,
                                             ThemeRow::TextSize };
    QCOMPARE(themeRequests, expectedThemeRows);
    panel.detachThemingPage();
    sizeRow->click();
    QCOMPARE(themeRequests, expectedThemeRows);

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

    auto *hidden = panel.findChild<QCheckBox *>("settingsHideNonlinearFragments");
    auto *footnotes = panel.findChild<QCheckBox *>("settingsInpageFootnotes");
    QVERIFY(hidden && footnotes);
    QVERIFY(hidden->isChecked() && !footnotes->isChecked());
    footnotes->click();
    QVERIFY(inpageFootnotes.checked());
    inpageFootnotes.set(false);
    QVERIFY(!footnotes->isChecked());
    auto *paragraph = dynamic_cast<ui::CaptionButton *>(
            panel.findChild<QWidget *>("settingsParagraphSpacing"));
    QVERIFY(paragraph);
    panel.stylingPage.setCaptions({ "recommended", 100, -1, 60, 5, true, "avoid", "center" });
    QCOMPARE(paragraph->caption(),
             strings::get("settings.paragraph_adjustments_value")
                     .arg(strings::get("reader.publisher_spacing"), strings::percentage(60))
                     .toUpper());
    QVERIFY(stylingRequests.isEmpty());
    for (const char *name :
         { "settingsWordSpacing", "settingsJustificationTracking", "settingsHangingPunctuation",
           "settingsParagraphSpacing", "settingsWidowsOrphans", "settingsVerticalSpacing" }) {
        auto *button = panel.findChild<QPushButton *>(name);
        QVERIFY(button);
        button->click();
    }
    const QList<Feature> expectedFeatures{ Feature::WordSpacing,        Feature::Tracking,
                                           Feature::HangingPunctuation, Feature::ParagraphSpacing,
                                           Feature::Pagination,         Feature::VerticalSpacing };
    QCOMPARE(stylingRequests, expectedFeatures);
    auto *beautifier = panel.findChild<QPushButton *>("settingsBeautifierSettings");
    QVERIFY(beautifier);
    panel.selectPage(SettingsPage::Styling);
    beautifier->click();
    QCOMPARE(int(panel.currentPage()), int(SettingsPage::Normalization));
    panel.detachStylingPage();
    const auto retired = panel.stylingPage.draft().normalization;
    auto *recommended = panel.findChild<QPushButton *>("settingsNormalizationRecommended");
    QVERIFY(recommended);
    recommended->click();
    QCOMPARE(edits.size(), 2);
    QCOMPARE(panel.stylingPage.draft().normalization, retired);
    paragraph->click();
    QCOMPARE(stylingRequests, expectedFeatures);
    auto *menu = panel.findChild<QPushButton *>("settingsMenuGesture");
    auto *percentage = dynamic_cast<ui::CaptionButton *>(
            panel.findChild<QWidget *>("settingsPercentageFormat"));
    auto *highlight = panel.findChild<QCheckBox *>("settingsImmediatelySaveHighlight");
    auto *inactive = panel.findChild<QCheckBox *>("settingsIgnoreInactiveReadingTime");
    QVERIFY(menu && percentage && highlight && inactive);
    QVERIFY(!inactive->isChecked() && !highlight->isChecked());
    QVERIFY(nitpicks.draft().publisherPages);
    QCOMPARE(percentage->caption(), strings::get("settings.percentage_decimal").toUpper());
    menu->click();
    percentage->click();
    QCOMPARE(gestures, 1);
    auto *whole = parent.findChild<QCheckBox *>("settingsPercentageFormat_whole");
    auto *decimal = parent.findChild<QCheckBox *>("settingsPercentageFormat_decimal");
    QVERIFY(whole && decimal && !whole->isChecked() && decimal->isChecked());
    whole->click();
    QCOMPARE(nitpicks.draft().percentageFormat, QString("whole"));
    QCOMPARE(percentage->caption(), strings::get("settings.percentage_whole").toUpper());
    nitpicks.setDraft(original);
    QCOMPARE(percentage->caption(), strings::get("settings.percentage_decimal").toUpper());
    highlight->click();
    nitpicks.restoreDefaults();
    const auto restored = nitpicks.draft();
    QVERIFY(!restored.publisherPages && !restored.sideloadedFirst && restored.hideOpeningCover);
    QVERIFY(inactive->isChecked() && highlight->isChecked());
    QJsonObject saved;
    restored.applyToPreferences(saved);
    QCOMPARE(saved.value("time_remaining_format"), QJsonValue("detailed"));
    QCOMPARE(saved.value("header_footer_percentage_format"), QJsonValue("whole"));
    QCOMPARE(saved.value("secondary_page_numbers"), QJsonValue("prefixed"));
    QCOMPARE(percentage->caption(), strings::get("settings.percentage_whole").toUpper());
    QVERIFY(saved.value("ignore_inactive_reading_time").toBool());
    QVERIFY(saved.value("disable_warmth_swipes").toBool());
    QVERIFY(saved.value("immediately_save_highlight").toBool());
    panel.detachNitpicks();
    menu->click();
    percentage->click();
    QVERIFY(!panel.sheet);
    QCOMPARE(gestures, 1);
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
