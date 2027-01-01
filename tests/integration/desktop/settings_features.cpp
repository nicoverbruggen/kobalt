#include "ui/controls/text.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/options/described_option.h"
#include "suite.h"
#include "app/reader/settings/dialogs/control_choice.h"
#include "app/reader/settings/pages/zen_page.h"
#include "ui/dialogs/modal_overlay.h"

#include "fixture.h"
#include "platform/api/reader_refresh.h"

using namespace desktop_tests;

// Checks feature visibility, dependent defaults, persistence and re-enabling through System.
void DesktopTests::settingsDebugMode()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto options = storage::readJson(fixture.paths.preferences());
    options[renderingMode::preferenceKey] = "fast";
    options["debug_mode"] = false;
    options["smart_justification"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), options));
    QVERIFY(writeBook(fixture.directory.path(), "links.epub", test::linkBook()));
    const auto path = fixture.directory.path() + "/links.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openSettings = [&] {
        return fixture.press("readingPage") && fixture.press("readingMenuSettings")
                && QTest::qWaitFor([&] { return fixture.visible("settingsClose"); });
    };
    const auto closeSettings = [&] {
        return fixture.press("settingsClose") && QTest::qWaitFor([&] {
                   return !fixture.visible("settingsClose")
                           && !fixture.state().value("busy").toBool();
               });
    };
    const auto setDebugMode = [&](bool on) {
        if (!fixture.press("settingsSystem") || !revealSettingsOption(fixture, "settingsDebugMode"))
            return false;
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsDebugMode"));
        if (!option || (option->isChecked() != on && !fixture.click(option)))
            return false;
        return QTest::qWaitFor([&] { return fixture.widget("settingsDebug")->isHidden() != on; });
    };
    // The fields that the picker for the header's left slot offers, on all its pages.
    const auto pickerFields = [&] {
        QStringList shown;
        if (!fixture.press("readingPage") || !fixture.press("navigationLayout")
            || !QTest::qWaitFor([&] { return fixture.visible("headerFooter"); })
            || !fixture.press("headerFooter")
            || !QTest::qWaitFor([&] { return fixture.visible("headerFooterView"); })
            || !fixture.press("headerFooterSlot0")
            || !QTest::qWaitFor([&] { return fixture.visible("headerFooterChooser"); }))
            return QStringList{ "failed" };
        for (int page = 0; page < 12; ++page) {
            for (const auto *row : fixture.window.readerWindow()->findChildren<QWidget *>(
                         QRegularExpression("^headerFooterField_")))
                if (row->isVisible() && !shown.contains(row->objectName()))
                    shown.append(row->objectName());
            auto *next = fixture.widget("headerFooterFieldsNext");
            if (!next || !next->isVisible() || !next->isEnabled() || !fixture.click(next))
                break;
            QCoreApplication::processEvents();
        }
        fixture.press("headerFooterFieldsClose");
        fixture.press("headerFooterClose");
        fixture.press("readingPage");
        if (!QTest::qWaitFor([&] { return !fixture.visible("readingMenuPanel"); }))
            shown.append("menu stayed open");
        return shown;
    };
    const auto debugFields = [](const QStringList &fields) {
        return fields.contains("headerFooterField_book_status")
                || fields.contains("headerFooterField_page_turn_time")
                || fields.contains("headerFooterField_chapter_load_time");
    };
    auto fields = pickerFields();
    QVERIFY2(fields.contains("headerFooterField_time"), qPrintable(fields.join(", ")));
    QVERIFY2(!debugFields(fields), qPrintable(fields.join(", ")));

    // A saved experiment cannot affect a normal reader, even before visiting Settings.
    QCOMPARE(fixture.state().value("smart_justification"), QJsonValue(false));
    // A saved Faster opens as Hybrid. Visiting Settings must not overwrite it.
    QVERIFY(openSettings());
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(!fixture.visible("settingsJustification"));
    QVERIFY(revealSettingsOption(fixture, "settingsJustificationTracking"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    auto *row = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsRendering"));
    QVERIFY(row);
    QCOMPARE(row->caption(), strings::get("settings.rendering_hybrid").toUpper());
    QVERIFY(closeSettings());
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value(renderingMode::preferenceKey),
             QJsonValue("fast"));
    QVERIFY(openSettings());
    QVERIFY(setDebugMode(true));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    row = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsRendering"));
    QVERIFY(row);
    QCOMPARE(row->caption(), strings::get("settings.rendering_fast").toUpper());
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsJustification"));
    QVERIFY(fixture.press("settingsJustification"));
    QVERIFY(fixture.press("settingsJustification_smart"));
    QVERIFY(fixture.press("settingsJustificationClose"));
    auto *mode = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsJustification"));
    QVERIFY(mode);
    QCOMPARE(mode->caption(), strings::get("settings.justification_smart").toUpper());
    QVERIFY(setDebugMode(false));
    QVERIFY(setDebugMode(true));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsJustification"));
    QCOMPARE(mode->caption(), strings::get("settings.justification_classic").toUpper());
    QVERIFY(setDebugMode(false));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(!fixture.visible("settingsJustification"));
    QCOMPARE(row->caption(), strings::get("settings.rendering_hybrid").toUpper());
    QVERIFY(closeSettings());
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value(renderingMode::preferenceKey),
                 QJsonValue("hybrid"));

    QTRY_COMPARE(fixture.state().value("smart_justification"), QJsonValue(false));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("smart_justification"),
                 QJsonValue(false));
    // Debug mode is off: no Debug tab, and Faster is not an engine choice.
    QVERIFY(openSettings());
    QVERIFY(fixture.widget("settingsDebug")->isHidden());
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(!fixture.widget("settingsBatteryInformation"));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    QVERIFY(fixture.press("settingsRendering"));
    QTRY_VERIFY(fixture.visible("settingsRendering_hybrid"));
    QVERIFY(!fixture.widget("settingsRendering_fast"));
    QVERIFY(fixture.press("settingsRendering_hybrid"));
    QTRY_VERIFY(!fixture.visible("settingsRendering_hybrid"));

    // The checkbox shows the tab at once, and Faster becomes a choice.
    QVERIFY(setDebugMode(true));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    QVERIFY(fixture.press("settingsRendering"));
    QTRY_VERIFY(fixture.visible("settingsRendering_fast"));
    QVERIFY(fixture.press("settingsRendering_fast"));
    QTRY_VERIFY(!fixture.visible("settingsRendering_fast"));
    auto *rendering = static_cast<ui::CaptionButton *>(fixture.widget("settingsRendering"));
    QCOMPARE(rendering->caption(), strings::get("settings.rendering_fast").toUpper());
    // Leaving debug mode takes Faster back to Hybrid.
    QVERIFY(setDebugMode(false));
    QCOMPARE(rendering->caption(), strings::get("settings.rendering_hybrid").toUpper());
    QVERIFY(setDebugMode(true));
    QVERIFY(fixture.press("settingsDebug"));
    QTRY_VERIFY(fixture.visible("settingsDebugEvictCache"));
    QVERIFY(!fixture.widget("settingsSystemBooxRefresh"));
    // The rows with a caption and a description fit both in their cell.
    for (const auto *name : { "settingsDebugEvictCache", "settingsDebugClearCaches" }) {
        auto *row = fixture.widget(name);
        QVERIFY(row);
        QVERIFY2(row->height() >= row->heightForWidth(row->width()),
                 qPrintable(QString("%1: %2 < %3")
                                    .arg(name)
                                    .arg(row->height())
                                    .arg(row->heightForWidth(row->width()))));
    }
    QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugQt"))->caption(),
             QString::fromLatin1(qVersion()));
    QVERIFY(!static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugCores"))
                     ->caption()
                     .isEmpty());
    QTRY_VERIFY(!static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugStorage"))
                         ->caption()
                         .isEmpty());

    // The desktop host simulates firmware 4 turning Wi-Fi on before Bluetooth.
    const auto chooseHost = [&](SimulatedRadios host) {
        const auto row = QByteArray("settingsDebugRadioHost") + QByteArray::number(int(host));
        return revealSettingsOption(fixture, "settingsDebugRadioHost")
                && fixture.press("settingsDebugRadioHost")
                && QTest::qWaitFor([&] { return fixture.widget(row.constData()); })
                && fixture.reveal(fixture.widget(row.constData())) && fixture.press(row.constData())
                && QTest::qWaitFor([&] { return !fixture.visible("settingsDebugRadioHosts"); });
    };
    QVERIFY(!fixture.visible("settingsConnections"));
    QVERIFY(chooseHost(SimulatedRadios::Kobo4));
    QTRY_VERIFY(fixture.visible("settingsConnections"));
    QVERIFY(fixture.press("settingsConnections"));
    QTRY_VERIFY(fixture.visible("connectionsBluetooth"));
    auto *wifi = dynamic_cast<ui::DescribedOption *>(fixture.widget("connectionsWifi"));
    auto *bluetooth = dynamic_cast<ui::DescribedOption *>(fixture.widget("connectionsBluetooth"));
    QVERIFY(wifi && wifi->isChecked() && bluetooth && !bluetooth->isChecked());
    QVERIFY(fixture.click(wifi));
    QVERIFY(wifi->busy() && !wifi->isChecked());
    QVERIFY(fixture.click(wifi));
    QTRY_VERIFY(!wifi->busy() && !wifi->isChecked());
    QCOMPARE(bluetooth->descriptionText(), strings::get("connections.bluetooth_turns_on_wifi"));
    QVERIFY(fixture.click(bluetooth));
    QVERIFY(wifi->busy() && bluetooth->busy());
    QTRY_VERIFY(!wifi->busy() && wifi->isChecked());
    QTRY_VERIFY(!bluetooth->busy() && bluetooth->isChecked());
    QCOMPARE(wifi->descriptionText(), strings::get("connections.wifi_connected"));
    QCOMPARE(bluetooth->descriptionText(), strings::get("connections.bluetooth_not_connected"));
    QVERIFY(fixture.press("connectionsClose"));
    QTRY_VERIFY(!fixture.widget("connectionsSheet"));
    QVERIFY(chooseHost(SimulatedRadios::Kobo4WithoutBluetooth));
    QVERIFY(fixture.press("settingsConnections"));
    QTRY_VERIFY(fixture.visible("connectionsWifi"));
    QVERIFY(!fixture.visible("connectionsBluetooth"));
    QVERIFY(fixture.press("connectionsClose"));
    QTRY_VERIFY(!fixture.widget("connectionsSheet"));
    QVERIFY(chooseHost(SimulatedRadios::None));
    QTRY_VERIFY(!fixture.visible("settingsConnections"));
    QVERIFY(closeSettings());
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("debug_mode").toBool(false));
    QCOMPARE(storage::readJson(fixture.paths.preferences())
                     .value(renderingMode::preferenceKey)
                     .toString(),
             QString("hybrid"));

    // In debug mode the picker offers the performance fields.
    fields = pickerFields();
    QVERIFY2(fields.contains("headerFooterField_book_status")
                     && fields.contains("headerFooterField_page_turn_time"),
             qPrintable(fields.join(", ")));

    // Cancelling and evicting one book must both spare the other preview.
    const auto preview = fixture.paths.previews() + "/" + QString(64, 'a') + ".preview";
    const auto unrelated = fixture.paths.previews() + "/keep.preview";
    QVERIFY(QDir().mkpath(fixture.paths.previews()));
    for (const auto &file : { preview, unrelated }) {
        QFile tile(file);
        QVERIFY(tile.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(tile.write("tile"), qint64(4));
    }
    QVERIFY(openSettings());
    QVERIFY(fixture.press("settingsDebug"));
    QTRY_VERIFY(fixture.visible("settingsDebugEvictCache"));
    QVERIFY(fixture.press("settingsDebugClearCaches"));
    QTRY_VERIFY(fixture.visible("cacheEviction"));
    auto *allBooks = qobject_cast<QLabel *>(fixture.widget("cacheEvictionPrompt"));
    QVERIFY(allBooks);
    QCOMPARE(allBooks->text(), strings::get("debug.clear_caches_title"));
    QVERIFY(fixture.press("cacheEvictionCancel"));
    QTRY_VERIFY(!fixture.widget("cacheEviction"));
    QVERIFY(fixture.window.readerWindow());
    QVERIFY(QFileInfo::exists(preview));
    QVERIFY(fixture.press("settingsDebugEvictCache"));
    QTRY_VERIFY(fixture.visible("cacheEviction"));
    auto *thisBook = qobject_cast<QLabel *>(fixture.widget("cacheEvictionPrompt"));
    QVERIFY(thisBook);
    QCOMPARE(thisBook->text(), strings::get("debug.evict_cache_title"));
    QVERIFY(fixture.press("cacheEvictionCancel"));
    QTRY_VERIFY(!fixture.widget("cacheEviction"));
    QVERIFY(fixture.window.readerWindow());
    QVERIFY(fixture.press("settingsDebugEvictCache"));
    QTRY_VERIFY(fixture.visible("cacheEviction"));
    QVERIFY(fixture.press("cacheEvictionConfirm"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.window.readerWindow(), 30000);
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(QFileInfo::exists(preview));
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position");
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    QVERIFY(openSettings());
    QVERIFY(fixture.press("settingsDebug"));
    QTRY_VERIFY(fixture.visible("settingsDebugClearCaches"));
    QVERIFY(fixture.press("settingsDebugClearCaches"));
    QTRY_VERIFY(fixture.visible("cacheEvictionConfirm"));
    QVERIFY(fixture.press("cacheEvictionConfirm"));
    QTRY_VERIFY(fixture.window.idle());
    QTRY_VERIFY(!QFileInfo::exists(preview));
    QVERIFY(QFileInfo::exists(unrelated));
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), position);
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    QVERIFY(storage::readJson(fixture.paths.preferences()).value("debug_mode").toBool());
}

// Hiding a tab in the draft can remove the saved style and shift the remaining choices.
void DesktopTests::settingsFilteredMenuStyle()
{
    const auto check = [](const QJsonObject &hidden, const QString &saved, const QString &choice) {
        QWidget host;
        host.resize(1080, 1440);
        host.show();
        QJsonObject edit;
        auto *sheet = reader::controlChoice(
                &host, reader::ControlsPage::Row::MenuView, { { "default_menu_view", saved } },
                hidden, false,
                [&](const QString &key, const QJsonValue &value) { edit[key] = value; });
        sheet->show();
        QVERIFY(!sheet->findChild<QCheckBox *>("menuView_" + saved));
        for (auto *option : sheet->findChildren<QCheckBox *>())
            QVERIFY(!option->isChecked());
        auto *row = sheet->findChild<QCheckBox *>("menuView_" + choice);
        QVERIFY(row && row->isVisible() && row->isEnabled());
        row->click();
        QCOMPARE(edit, (QJsonObject{ { "default_menu_view", choice } }));
    };
    check({ { "disable_navigate", true } }, "seek", "stats");
    check({ { "disable_stats", true } }, "stats", "seek");
    check({ { "disable_navigate", true }, { "disable_stats", true } }, "stats", "none");
}

void DesktopTests::settingsFeatures()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(writeBook(fixture.directory.path(), "links.epub", test::linkBook()));
    const auto path = fixture.directory.path() + "/links.epub";
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["default_menu_view"] = "stats";
    saved["dense_stats_chart"] = true;
    saved["navigation_bar_buttons"] = "pages";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    const char *keys[] = { "disable_recent_books", "disable_navigate",
                           "disable_stats",        "disable_menu_book_progress",
                           "disable_kosync",       "disable_annotations",
                           "disable_bookmarks",    "disable_highlight_links",
                           "disable_words" };
    for (int pass = 0; pass < 2; ++pass) {
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(path);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QCOMPARE(fixture.visible("readingMenuRecentBooks"), pass == 0);
        if (pass) {
            QVERIFY(!fixture.visible("navigationSeek"));
            QVERIFY(!fixture.visible("navigationStats"));
            QVERIFY(!fixture.visible("readingMenuAnnotate"));
            QVERIFY(!fixture.visible("readingMenuBookmarks"));
            QVERIFY(!fixture.visible("scrubberLinks"));
            QVERIFY(!fixture.visible("readingMenuProgress"));
        }
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsDisabledFeatures"));
        auto *featuresButton =
                static_cast<ui::CaptionButton *>(fixture.widget("settingsDisabledFeatures"));
        const auto allHidden = QStringList{ strings::get("features.recent_books"),
                                            strings::get("features.navigate"),
                                            strings::get("features.stats"),
                                            strings::get("features.activity"),
                                            strings::get("features.menu_book_progress"),
                                            strings::get("features.kosync"),
                                            strings::get("features.annotations"),
                                            strings::get("features.bookmarks"),
                                            strings::get("features.highlight_links"),
                                            strings::get("features.words") }
                                       .join(", ");
        QCOMPARE(featuresButton->caption(),
                 pass ? allHidden : strings::get("settings.hidden_features_none"));
        QVERIFY(fixture.press("settingsDisabledFeatures"));
        QTRY_VERIFY(fixture.visible("settingsDisabledFeaturesPopup"));
        auto *recent = fixture.widget("settingsDisableFeature_disable_recent_books");
        auto *navigate = fixture.widget("settingsDisableFeature_disable_navigate");
        QVERIFY(recent && navigate && recent->isVisible());
        QVERIFY(recent->y() < navigate->y());
        if (!pass) {
            auto *activity = qobject_cast<QCheckBox *>(
                    fixture.widget("settingsDisableFeature_disable_activity"));
            QVERIFY(activity);
            QVERIFY(fixture.revealCardRow(activity));
            QVERIFY(fixture.press("settingsDisableFeature_disable_activity"));
            auto *stats = fixture.widget("settingsDisableFeature_disable_stats");
            QVERIFY(fixture.revealCardRow(stats));
            QVERIFY(fixture.press("settingsDisableFeature_disable_stats"));
            QVERIFY(activity->isChecked() && !activity->isEnabled());
            QVERIFY(fixture.press("settingsDisableFeature_disable_stats"));
            QVERIFY(activity->isChecked() && activity->isEnabled());
            QVERIFY(fixture.press("settingsDisabledFeaturesCancel"));
            QTRY_VERIFY(!fixture.widget("settingsDisabledFeaturesPopup"));
            QCOMPARE(featuresButton->caption(), strings::get("settings.hidden_features_none"));
            QVERIFY(fixture.press("settingsDisabledFeatures"));
            QTRY_VERIFY(fixture.visible("settingsDisabledFeaturesPopup"));
        }
        for (const auto *key : keys) {
            const auto name = QString("settingsDisableFeature_%1").arg(key);
            auto *option = qobject_cast<QCheckBox *>(fixture.widget(name.toUtf8().constData()));
            QVERIFY(option);
            QVERIFY(fixture.revealCardRow(option));
            QCOMPARE(option->isChecked(), bool(pass));
            QVERIFY(fixture.press(name.toUtf8().constData()));
        }
        auto *activity = qobject_cast<QCheckBox *>(
                fixture.widget("settingsDisableFeature_disable_activity"));
        QVERIFY(activity);
        QCOMPARE(activity->isChecked(), !pass);
        QCOMPARE(activity->isEnabled(), bool(pass));
        QVERIFY(fixture.press("settingsDisabledFeaturesDone"));
        QCOMPARE(featuresButton->caption(),
                 pass ? strings::get("settings.hidden_features_none") : allHidden);
        QCOMPARE(fixture.widget("settingsKosync")->isHidden(), pass == 0);
        if (!fixture.visible("settingsControls"))
            QVERIFY(fixture.press("settingsBack"));
        QVERIFY(fixture.press("settingsControls"));
        QVERIFY(revealSettingsOption(fixture, "settingsControlsLightHeading"));
        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
        if (!pass && !output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(fixture.window.readerWindow()->grab().save(output + "/controls.png"));
        }
        QVERIFY(!fixture.widget("settingsControlsNavigationBarHeading"));
        QVERIFY(!fixture.widget("settingsNavigationBarButtons"));
        QVERIFY(!fixture.widget("settingsControlsMenuHeading")->isHidden());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        for (const auto *key : keys)
            QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value(key).toBool(),
                         pass == 0);
        QVERIFY(!storage::readJson(fixture.paths.preferences()).value("disable_activity").toBool());
        QVERIFY(!fixture.visible("readingMenuControlsTop"));
        QVERIFY(fixture.press("readingPage"));
        QCOMPARE(fixture.visible("readingMenuRecentBooks"), pass == 1);
        QCOMPARE(fixture.visible("navigationSeek"), pass == 1);
        QCOMPARE(fixture.visible("navigationStats"), pass == 1);
        QCOMPARE(fixture.visible("readingMenuAnnotate"), pass == 1);
        QCOMPARE(fixture.visible("readingMenuBookmarks"), pass == 1);
        QCOMPARE(fixture.visible("scrubberLinks"), pass == 1);
        QVERIFY(!fixture.visible("readingMenuProgress"));
        if (!pass) {
            const auto *toolbar = fixture.widget("readingMenuControlsTop");
            const auto *tabs = fixture.widget("bottomNavigation");
            const auto frame = fixture.window.readerWindow()->grab().toImage();
            QCOMPARE(frame.pixelColor(1, toolbar->geometry().bottom()),
                     toolbar->palette().color(QPalette::WindowText));
            QCOMPARE(frame.pixelColor(1, tabs->y()), tabs->palette().color(QPalette::WindowText));
        }
        const auto preferences = storage::readJson(fixture.paths.preferences());
        QCOMPARE(preferences.value("default_menu_view").toString(), QString("minimal"));
        QVERIFY(!preferences.value("dense_stats_chart").toBool());
        QVERIFY(!preferences.contains("navigation_bar_buttons"));
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
    }
}

// Checks Zen mode's setting, its centered menu groups, the strips it hides
// while the menu is open, and its tabs when the marks features are hidden.
void DesktopTests::settingsZenMode_data()
{
    QTest::addColumn<bool>("marks");
    QTest::addColumn<bool>("annotationsOnly");
    QTest::newRow("all-features") << true << false;
    QTest::newRow("marks-hidden") << false << false;
    QTest::newRow("annotations-only") << true << true;
}

void DesktopTests::settingsZenMode()
{
    QFETCH(bool, marks);
    QFETCH(bool, annotationsOnly);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.preferences(),
                               { { "disable_bookmarks", !marks || annotationsOnly },
                                 { "disable_annotations", !marks } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    // Zen mode is the first option Settings shows.
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsZenMode"));
    auto *zen = qobject_cast<QCheckBox *>(fixture.widget("settingsZenMode"));
    QVERIFY(zen && !zen->isChecked());
    // The other modes share its row; every other option is below it.
    auto *modes = fixture.widget("settingsModes");
    for (auto *option : fixture.widget("settingsDisplayOptions")->findChildren<QCheckBox *>())
        if (option->parentWidget() != modes && option->isVisible())
            QVERIFY2(option->y() > modes->y(), qPrintable(option->objectName()));
    QCOMPARE(zen->text(), strings::get("settings.zen_mode"));
    // The reading menu's mark is the Zen badge with a shorter word.
    std::unique_ptr<QLabel> reference(
            ui::makeZenMark(fixture.window.readerWindow(), "testZenMarkReference"));
    reference->setText(strings::get("settings.zen_mode").toUpper());
    reference->ensurePolished();
    const auto displayMarkSize = reference->sizeHint();
    const auto displayMarkFont = reference->font();
    reference.reset();
    QVERIFY(fixture.click(zen));
    QVERIFY(zen->isChecked());
    // Switching modes replaces the whole menu, so the first frame after
    // Settings closes clears the panel.
    auto *reader = fixture.window.readerWindow();
    platform::takeScreenCleanup(reader);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto ribbon = page->ribbonRect();
    auto tips = ribbon;
    tips.setTop(page->topHeight());
    QImage plain, marked, sleeping;
    if (marks && !annotationsOnly) {
        QVERIFY(!tips.isEmpty());
        plain = page->grab(tips).toImage();
        QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
        QTRY_VERIFY(page->bookmarked);
        marked = page->grab(tips).toImage();
        QVERIFY(marked != plain);
        sleeping = page->snapshot(true).copy(ribbon);
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("bottomNavigation"));
    QTRY_VERIFY(platform::screenCleanupPending(reader));

    // The header and footer hide. The groups lie over the rest of the page,
    // clipped to their rounded shape.
    QVERIFY(page->stripsHidden());
    if (!plain.isNull()) {
        // The ribbon extends into the body. Only sleep keeps the bookmark visible.
        QCOMPARE(page->grab(tips).toImage(), plain);
        QCOMPARE(page->snapshot(true).copy(ribbon), sleeping);
    }
    QVERIFY(!fixture.widget("bottomNavigation")->mask().isEmpty());
    for (const char *name :
         { "navigationChapters", "navigationSearch", "readingMenuReturn", "readingMenuSettings" })
        QVERIFY2(fixture.visible(name), name);
    for (const char *name : { "navigationSeek", "navigationText", "navigationLayout",
                              "navigationLight", "navigationStats", "readingMenuSearchOpen",
                              "readingMenuAnnotate", "readingMenuBookmarks" })
        QVERIFY2(!fixture.visible(name), name);
    QCOMPARE(fixture.visible("navigationAnnotate"), marks);
    QCOMPARE(fixture.visible("navigationBookmarks"), marks);
    // Both groups are centered and narrower than the window.
    const int width = fixture.window.readerWindow()->width();
    const auto *bar = fixture.widget("bottomNavigation");
    QVERIFY(bar->width() < width);
    QVERIFY(qAbs(bar->geometry().center().x() - width / 2) <= 1);
    const int cell = fixture.widget("navigationChapters")->width();
    QVERIFY(cell <= int(ui::metrics::chrome::zenCellWidth));
    QCOMPARE(fixture.widget("navigationSearch")->width(), cell);
    auto *exit = fixture.widget("readingMenuReturn");
    const auto *settings = fixture.widget("readingMenuSettings");
    const auto *stats = fixture.widget("zenStats");
    const auto *recent = fixture.widget("readingMenuRecentBooks");
    QVERIFY(recent && recent->isVisible());
    QCOMPARE(recent->width(), settings->width());
    QCOMPARE(exit->width(), settings->width());
    QCOMPARE(stats->width(), settings->width());
    QCOMPARE(exit->geometry().right() + 1, recent->x());
    QCOMPARE(recent->geometry().right() + 1, stats->x());
    QCOMPARE(stats->x() + stats->width(), settings->x());
    QVERIFY(qAbs((exit->x() + settings->geometry().right() + 1) / 2 - width / 2) <= 1);
    QVERIFY(!fixture.visible("readingMenuReturnTitle"));
    const auto arrow = exit->grab().toImage();
    QCOMPARE(QColor::fromRgb(arrow.pixel(arrow.width() - 1, arrow.height() / 2)),
             exit->palette().color(QPalette::Window));
    QVERIFY(!fixture.visible("zenStatsPanel"));
    QCOMPARE(fixture.visible("zenMark"), fixture.visible("menuClock"));
    // The mark keeps the same space to its left as above and below it.
    if (auto *mark = qobject_cast<QLabel *>(fixture.widget("zenMark")); mark && mark->isVisible()) {
        QCOMPARE(mark->text(), strings::get("navigation.zen"));
        QCOMPARE(mark->font(), displayMarkFont);
        QCOMPARE(mark->height(), displayMarkSize.height());
        QVERIFY(mark->width() < displayMarkSize.width());
        const auto *divider = fixture.widget("zenStats");
        const int above = mark->y(), below = divider->y() - (mark->y() + mark->height());
        QVERIFY(qAbs(above - below) <= int(ui::metrics::control::border) + 1);
        QCOMPARE(mark->x() - exit->x(), above);
    }

    if (marks) {
        QVERIFY(fixture.press("navigationBookmarks"));
        QTRY_VERIFY(fixture.visible("bookmarkList"));
        QVERIFY(qobject_cast<QPushButton *>(fixture.widget("navigationBookmarks"))->isChecked());
        QVERIFY(fixture.widget("zenViewBase")->isVisible());
        // Bookmarks also ends on the attached tabs' heavy rule.
        const auto *list = fixture.widget("bookmarkList");
        QCOMPARE(list->mapTo(fixture.window.readerWindow(), QPoint(0, list->height())).y(),
                 fixture.widget("zenViewBase")->y());
        // Opened views keep the regular top bar.
        QVERIFY(!fixture.visible("zenMark"));

        // Closing Bookmarks with its tab is a tab-panel dismissal, as for
        // Chapters: one screen update instead of separate partial ones.
        struct DismissalWatch final : QObject
        {
            int count = 0;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                if (platform::RefreshHintChange::is(event,
                                                    platform::RefreshHint::NavigationDismissal)
                    && platform::controlsRefresh(static_cast<QWidget *>(object))
                               .navigationDismissal)
                    ++count;
                return false;
            }
        } dismissals;

        fixture.window.readerWindow()->installEventFilter(&dismissals);
        QVERIFY(fixture.press("navigationBookmarks"));
        QTRY_VERIFY(!fixture.visible("bookmarkList"));
        QTRY_VERIFY(dismissals.count > 0);
        fixture.window.readerWindow()->removeEventFilter(&dismissals);
    }
    // Opening Chapters is one screen update: the display would otherwise
    // refresh the view and the paper beside the bottom group separately.
    platform::setControlsOpening(reader, false);
    const auto *chaptersTab = fixture.widget("navigationChapters");
    const auto tabPlace = [&] {
        return QRect(chaptersTab->mapTo(fixture.window.readerWindow(), QPoint()),
                     chaptersTab->size());
    };
    const auto menuTab = tabPlace();
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QTRY_VERIFY(platform::controlsRefresh(reader).opening);
    // The tabs attach to the view and keep their cells, so the tapped tab
    // does not move.
    QCOMPARE(tabPlace(), menuTab);
    // Chapters fills the screen down to the tabs. Paper covers the page
    // beside them, from the view's heavy rule to the bottom edge.
    const auto *base = fixture.widget("zenViewBase");
    QVERIFY(base && base->isVisible());
    const auto *contents = fixture.widget("contents");
    QCOMPARE(base->y(),
             contents->mapTo(fixture.window.readerWindow(), QPoint()).y() + contents->height());
    QCOMPARE(base->x(), 0);
    QCOMPARE(base->width(), width);
    QCOMPARE(base->geometry().bottom(), fixture.window.readerWindow()->height() - 1);
    QCOMPARE(base->y() + int(ui::metrics::chrome::heavyRule),
             chaptersTab->mapTo(fixture.window.readerWindow(), QPoint()).y());
    {
        const auto image = const_cast<QWidget *>(base)->grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        const int x = image.width() / 2;
        QCOMPARE(image.pixelColor(x, 0), base->palette().color(QPalette::WindowText));
        QCOMPARE(image.pixelColor(x, int(ui::metrics::chrome::heavyRule * ratio)),
                 base->palette().color(QPalette::Window));
    }
    // The group is square under the rule: its mask keeps its top corners.
    QVERIFY(bar->mask().contains(QPoint(0, bar->height() - chaptersTab->height())));
    // The regular bar's full-width rule stays hidden; the paper draws it.
    QVERIFY(!fixture.visible("navigationLowerEdge"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(!fixture.visible("contents"));
    QVERIFY(!base->isVisible());
    // Back in the menu, the group is rounded again.
    QVERIFY(!bar->mask().contains(QPoint(0, bar->height() - chaptersTab->height())));
    QCOMPARE(tabPlace(), menuTab);
    // Closing the menu brings the strips back without a new layout.
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("bottomNavigation"));
    QVERIFY(!page->stripsHidden());
    QCOMPARE(fixture.state().value("position"), position);
    if (!marked.isNull())
        QCOMPARE(page->grab(tips).toImage(), marked);
    // Every way out of the Zen menu clears the panel, also a chapter jump.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    platform::takeScreenCleanup(reader);
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.visible("bottomNavigation"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(platform::screenCleanupPending(reader));
    QVERIFY(!page->stripsHidden());
    // Search covers the page, so the cleanup waits for the page it
    // returns to.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationSearch"));
    platform::takeScreenCleanup(reader);
    QVERIFY(fixture.press("navigationSearch"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    QVERIFY(!platform::screenCleanupPending(reader));
    auto *query = reader->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query);
    query->setText("Trevelyan");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("searchResult0"), 30000);
    QVERIFY(!platform::screenCleanupPending(reader));
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_VERIFY(!fixture.visible("search"));
    QTRY_VERIFY(platform::screenCleanupPending(reader));
    // Leaving Search without a jump clears the panel too, not on the
    // next page turn.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationSearch"));
    QVERIFY(fixture.press("navigationSearch"));
    QTRY_VERIFY(fixture.visible("searchBack"));
    platform::takeScreenCleanup(reader);
    QVERIFY(fixture.press("searchBack"));
    QTRY_VERIFY(!fixture.visible("search"));
    QTRY_VERIFY(platform::screenCleanupPending(reader));

    // The reading stats count this session's page turns. The stats
    // button is a lasting toggle. The panel opens with the menu until it
    // is turned off, and the choice is saved.
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("zenStats"));
    const int closedHeight = fixture.widget("readingMenuSettings")->parentWidget()->height();
    QVERIFY(fixture.press("zenStats"));
    QTRY_VERIFY(fixture.visible("zenStatsPanel"));
    QVERIFY2(fixture.widget("zenStatsPanel")->accessibleName().contains("2 Pages turned"),
             qPrintable(fixture.widget("zenStatsPanel")->accessibleName()));
    QVERIFY(fixture.widget("readingMenuSettings")->parentWidget()->height() > closedHeight);
    // A page button turn with the menu open counts too.
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY2(fixture.widget("zenStatsPanel")->accessibleName().contains("3 Pages turned"),
                 qPrintable(fixture.widget("zenStatsPanel")->accessibleName()));
    QVERIFY(fixture.visible("zenStatsPanel"));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("zen_stats").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("bottomNavigation"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("zenStatsPanel"));
    QVERIFY(fixture.press("zenStats"));
    QTRY_VERIFY(!fixture.visible("zenStatsPanel"));
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences()).value("zen_stats").toBool());

    if (marks) {
        // Without the Bookmarks feature the tab opens annotations, as the
        // toolbar button does.
        QCOMPARE(fixture.widget("navigationBookmarks")->accessibleName(),
                 strings::get(annotationsOnly ? "navigation.annotations" : "navigation.bookmarks"));
        // Annotate turns highlight mode on and closes the menu.
        auto *annotate = qobject_cast<QPushButton *>(fixture.widget("readingMenuAnnotate"));
        QVERIFY(fixture.press("navigationAnnotate"));
        QTRY_VERIFY(annotate->isChecked());
        QTRY_VERIFY(!fixture.visible("bottomNavigation"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationAnnotate"));
        QVERIFY(qobject_cast<QPushButton *>(fixture.widget("navigationAnnotate"))->isChecked());
        QVERIFY(fixture.press("navigationAnnotate"));
        QTRY_VERIFY(!annotate->isChecked());
        QTRY_VERIFY(!fixture.visible("bottomNavigation"));
    }

    // Returning from Settings to the Zen menu is one screen update too.
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsClose"));
    platform::setControlsOpening(reader, false);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!platform::controlsRefresh(reader).opening);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QTRY_VERIFY(platform::controlsRefresh(reader).opening);

    // Turning Zen mode off brings back the regular menu. In Zen mode,
    // Settings turns it off only after a held press.
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsZenLeave"));
    QVERIFY(!fixture.visible("settingsZenMode"));
    auto *leave = qobject_cast<QPushButton *>(fixture.widget("settingsZenLeave"));
    QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 10));
    QTest::mousePress(leave, Qt::LeftButton);
    QTRY_VERIFY(fixture.visible("settingsZenMode"));
    QTest::mouseRelease(leave, Qt::LeftButton);
    QVERIFY(!qobject_cast<QCheckBox *>(fixture.widget("settingsZenMode"))->isChecked());
    platform::takeScreenCleanup(reader);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QTRY_VERIFY(platform::screenCleanupPending(reader));
    for (const char *name :
         { "navigationLayout", "readingMenuSearchOpen", "readingMenuReturnTitle" })
        QVERIFY2(fixture.visible(name), name);
    QCOMPARE(fixture.visible("readingMenuAnnotate"), marks);
    for (const char *name : { "zenMark", "zenStats", "navigationSearch", "navigationAnnotate" })
        QVERIFY2(!fixture.visible(name), name);
    QVERIFY(fixture.widget("bottomNavigation")->mask().isEmpty());
    QVERIFY(fixture.widget("readingMenuSettings")->parentWidget()->mask().isEmpty());
    QCOMPARE(fixture.widget("bottomNavigation")->width(), fixture.window.readerWindow()->width());
    QCOMPARE(fixture.widget("readingMenuSettings")->width(), int(ui::metrics::chrome::cellWidth));
    QVERIFY(!page->stripsHidden());
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
}

// Checks that a user's setting changes are logged per key, without free-text values.
void DesktopTests::settingChangesLogged()
{
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path());
    QMutex mutex;
    QVector<QJsonObject> changes;
    kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() != QLatin1String("setting-changed"))
            return;
        QMutexLocker lock(&mutex);
        changes.append(event);
    });
    const auto change = [&](const char *setting) {
        QMutexLocker lock(&mutex);
        for (const auto &event : changes)
            if (event.value("setting").toString() == QLatin1String(setting))
                return event;
        return QJsonObject();
    };
    {
        Fixture fixture;
        QVERIFY(fixture.prepared);
        // The keys exist, as after any earlier save of Settings.
        QVERIFY(storage::writeJson(
                fixture.paths.preferences(),
                { { "zen_mode", false }, { "zen_stats", false }, { "bold_reading", "off" } }));
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsZenMode"));
        QVERIFY(fixture.press("settingsZenMode"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_VERIFY(!change("zen_mode").isEmpty());
        const auto zen = change("zen_mode");
        QCOMPARE(zen.value("previous").toBool(true), false);
        QCOMPARE(zen.value("value").toBool(false), true);
        QVERIFY(!zen.contains("restore_defaults"));
        // Keys that did not change are not logged.
        QVERIFY(change("bold_reading").isEmpty());

        // A switch saved on the writer thread is logged too.
        QVERIFY(!fixture.visible("readingMenuControlsTop"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("zenStats"));
        QVERIFY(fixture.press("zenStats"));
        QTRY_VERIFY(!change("zen_stats").isEmpty());
        QCOMPARE(change("zen_stats").value("value").toBool(false), true);

        // A choice token is logged with its values. Bold reading is on
        // Display, which returns once a held press leaves Zen mode.
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsZenLeave"));
        auto *leave = qobject_cast<QPushButton *>(fixture.widget("settingsZenLeave"));
        QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 10));
        QTest::mousePress(leave, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("settingsRail"));
        QTest::mouseRelease(leave, Qt::LeftButton);
        QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
        QVERIFY(fixture.press("settingsBionicReading"));
        QTRY_VERIFY(!change("bold_reading").isEmpty());
        const auto bold = change("bold_reading");
        QCOMPARE(bold.value("previous").toString(), QStringLiteral("off"));
        QCOMPARE(bold.value("value").toString(), QStringLiteral("bold"));

        // No logged value is free text, and each change is logged once.
        static const QRegularExpression token(QStringLiteral("^[a-z0-9_-]{1,32}$"));
        QMutexLocker lock(&mutex);
        for (const char *setting : { "zen_mode", "zen_stats", "bold_reading" }) {
            int count = 0;
            for (const auto &event : changes)
                count += event.value("setting").toString() == QLatin1String(setting);
            QVERIFY2(count == 1, setting);
        }
        for (const auto &event : changes)
            for (const char *field : { "previous", "value" }) {
                const auto value = event.value(QLatin1String(field));
                QVERIFY2(!value.isString() || token.match(value.toString()).hasMatch(),
                         qPrintable(event.value("setting").toString()));
            }
    }
    kobalt::setDiagnosticObserver({});
    kobalt::pauseDiagnostics(true);
}

// Checks the shared list and toolbar when either marks feature is hidden independently.
void DesktopTests::settingsFeatureLists_data()
{
    QTest::addColumn<bool>("bookmarks");
    QTest::addColumn<bool>("annotations");
    QTest::newRow("bookmarks-only") << true << false;
    QTest::newRow("annotations-only") << false << true;
    QTest::newRow("both") << true << true;
}

void DesktopTests::settingsFeatureLists()
{
    QFETCH(bool, bookmarks);
    QFETCH(bool, annotations);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(
            fixture.paths.preferences(),
            { { "disable_bookmarks", !bookmarks }, { "disable_annotations", !annotations } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QCOMPARE(fixture.visible("readingMenuAnnotate"), annotations);
    const auto label = strings::get(!bookmarks            ? "annotations.tab"
                                            : annotations ? "reader.bookmarks"
                                                          : "bookmarks.title");
    QCOMPARE(fixture.widget("readingMenuBookmarks")->accessibleName(), label);
    const auto *settings = fixture.widget("readingMenuSettings");
    const auto *marks = fixture.widget("readingMenuBookmarks");
    QCOMPARE(marks->geometry().right() + 1, settings->geometry().left());
    // A changed label and icon keep the flat style of the other toolbar buttons.
    const auto *marksButton = dynamic_cast<const ui::Button *>(marks);
    const auto *settingsButton = dynamic_cast<const ui::Button *>(settings);
    QVERIFY(marksButton && settingsButton);
    QCOMPARE(marksButton->paintMode(), settingsButton->paintMode());
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmarkList"));
    QCOMPARE(fixture.visible("bookmarksTab"), bookmarks);
    QCOMPARE(fixture.visible("annotationsTab"), annotations);
    const auto *list = static_cast<BookmarkList *>(fixture.widget("bookmarkList"));
    QCOMPARE(list->annotationsShown(), !bookmarks);
    QVERIFY(fixture.press("bookmarkListClose"));
}

void DesktopTests::settingsDebugLog()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));

    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    // Keep a background event from recreating the active log after the clear.
    const bool writes = setDiagnosticFileWrites(false);
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    const auto drainLog = qScopeGuard([writes] {
        pauseDiagnostics(true);
        setDiagnosticFileWrites(writes);
    });
    const auto path = diagnosticLogPath();
    QCOMPARE(path, logs.filePath("events.jsonl"));
    const QStringList generations{ path, path + ".previous", path + ".previous.2" };
    for (const auto &name : generations) {
        QFile file(name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(333333));
    }
    QFile unrelated(path + ".notes");
    QVERIFY(unrelated.open(QIODevice::WriteOnly));
    QCOMPARE(unrelated.write("keep"), 4);
    unrelated.close();

    QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
    QVERIFY(fixture.press("settingsDebugMode"));
    QTRY_VERIFY(!fixture.widget("settingsDebug")->isHidden());
    QVERIFY(fixture.press("settingsDebug"));
    QVERIFY(revealSettingsOption(fixture, "settingsDebugClearLog"));
    auto *log = static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugClearLog"));
    QVERIFY(log);
    QTRY_COMPARE(log->caption(), QString("1.0 MB"));
    QVERIFY(fixture.press("settingsDebugClearLog"));
    QTRY_COMPARE(log->caption(), QString("0.0 MB"));
    for (const auto &name : generations)
        QVERIFY(!QFile::exists(name));
    QVERIFY(unrelated.open(QIODevice::ReadOnly));
    QCOMPARE(unrelated.readAll(), QByteArray("keep"));
}
