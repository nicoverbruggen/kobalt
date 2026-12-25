#include "app/reader/settings/text_preset_section.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::settingsRestorePresets()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto shipped = textpresets::examples();
    auto changed = shipped[0];
    changed.quarterPoints = 60;
    auto mine = shipped[1];
    mine.id = "preset-mine";
    mine.name = "Mine";
    mine.example = false;
    auto preferences = storage::readJson(fixture.paths.preferences());
    textpresets::store(preferences, { changed, mine });
    preferences["dictionary_font_size"] = 140;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto saved = [&fixture] {
        return textpresets::load(storage::readJson(fixture.paths.preferences()));
    };
    const auto openDefaults = [&fixture] {
        return fixture.press("readingPage")
                && QTest::qWaitFor([&] { return fixture.visible("readingMenuSettings"); })
                && fixture.press("readingMenuSettings") && fixture.press("settingsDefaults")
                && revealSettingsOption(fixture, "settingsRestorePresets");
    };
    const auto closeSettings = [&fixture] {
        if (!fixture.press("settingsClose")
            || !QTest::qWaitFor([&] { return !fixture.visible("settingsPanel"); }))
            return false;
        return QTest::qWaitFor([&] {
            return !fixture.visible("readingMenuControlsTop")
                    && !fixture.state().value("busy").toBool();
        });
    };

    QVERIFY(openDefaults());
    QVERIFY(fixture.press("settingsRestorePresets"));
    QTRY_VERIFY(fixture.visible("settingsRestorePresetsConfirmation"));
    QVERIFY(fixture.press("settingsKeepPresets"));
    QTRY_VERIFY(!fixture.visible("settingsRestorePresetsConfirmation"));
    QVERIFY(fixture.widget("settingsRestorePresets")->isEnabled());
    QVERIFY(closeSettings());
    QCOMPARE(saved(), (QVector<textpresets::Preset>{ mine, changed }));

    QVERIFY(openDefaults());
    QVERIFY(fixture.press("settingsRestorePresets"));
    QTRY_VERIFY(fixture.visible("settingsRestorePresetsConfirmation"));
    QVERIFY(fixture.press("settingsConfirmPresets"));
    QTRY_VERIFY(!fixture.visible("settingsRestorePresetsConfirmation"));
    QVERIFY(!fixture.widget("settingsRestorePresets")->isEnabled());
    // Nothing is saved before Settings closes.
    QCOMPARE(saved(), (QVector<textpresets::Preset>{ mine, changed }));
    QVERIFY(closeSettings());
    QTRY_COMPARE(saved(), QVector<textpresets::Preset>{ mine } + shipped);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("dictionary_font_size").toInt(),
             140);
    // Settings offers the restore again the next time it opens.
    QVERIFY(openDefaults());
    QVERIFY(fixture.widget("settingsRestorePresets")->isEnabled());
}

// Checks that a Styling sample is rendered once for each orientation: opening it again shows it without the engine.
void DesktopTests::settingsStylingSamples()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    const auto openStyling = [&fixture] {
        return fixture.press("readingPage")
                && QTest::qWaitFor([&] { return fixture.visible("readingMenuSettings"); })
                && fixture.press("readingMenuSettings") && fixture.press("settingsStyling")
                && revealSettingsOption(fixture, "settingsWordSpacing");
    };
    const auto ready = [&fixture] {
        auto *preview = fixture.widget("settingsStylingPreview");
        return preview && preview->property("sample_ready").toBool();
    };
    const auto closeStyling = [&fixture] {
        // Wait for retirement before another sheet reuses its control names.
        const QPointer<QWidget> sheet = fixture.widget("settingsWordSpacingPopup");
        if (!sheet || !fixture.press("settingsWordSpacingClose")
            || !QTest::qWaitFor([&] { return sheet.isNull(); }) || !fixture.press("settingsClose"))
            return false;
        return QTest::qWaitFor([&] {
            return !fixture.visible("readingMenuControlsTop") && !fixture.visible("settingsPanel")
                    && !fixture.state().value("busy").toBool();
        });
    };

    // Closing Settings cancels the queued sample. Its reply must release
    // the reader without filling the cache for the next opening.
    // A settings sheet can cover the page before its first paint. Let the
    // opening and its neighbour renders finish before holding the engine.
    auto *reader = fixture.window.readerWindow();
    QTRY_VERIFY_WITH_TIMEOUT(!reader->automation().busy(), 10000);
    QVERIFY(openStyling());
    QTRY_VERIFY_WITH_TIMEOUT(!reader->automation().busy(), 10000);
    {
        const auto gate = holdEngine();
        const auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.press("settingsWordSpacing"));
        QVERIFY(!ready());
        QVERIFY(closeStyling());
        QVERIFY(reader->automation().busy());
    }
    QTRY_VERIFY_WITH_TIMEOUT(!reader->automation().busy(), 10000);

    QVERIFY(openStyling());
    QVERIFY(fixture.press("settingsWordSpacing"));
    QVERIFY(!ready());
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 10000);
    const auto portrait = fixture.widget("settingsStylingPreview")->grab().toImage();
    {
        // Hold the engine before closing, so reopening cannot rely on the
        // gate's wait to process the old sheet's deferred deletion.
        const auto gate = holdEngine();
        const auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(closeStyling());

        // Settings forgets its samples when it closes. The reader keeps them.
        QVERIFY(openStyling());
        QVERIFY(fixture.press("settingsWordSpacing"));
        QVERIFY(ready());
        QCOMPARE(fixture.widget("settingsStylingPreview")->grab().toImage(), portrait);
    }
    QVERIFY(closeStyling());

    // Landscape has its own sample, and portrait keeps the first one.
    rotate->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
    QVERIFY(openStyling());
    QVERIFY(fixture.press("settingsWordSpacing"));
    QVERIFY(!ready());
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 10000);
    QVERIFY(closeStyling());
    for (int turn = 0; turn < 3; ++turn) {
        rotate->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
    }
    QVERIFY(openStyling());
    {
        const auto gate = holdEngine();
        const auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.press("settingsWordSpacing"));
        QVERIFY(ready());
        QCOMPARE(fixture.widget("settingsStylingPreview")->grab().toImage(), portrait);
    }
}

void DesktopTests::settingsQuickTextPreset_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("face");
    QTest::addColumn<bool>("duringCount");
    for (int mode : { 0, 1, 2 })
        for (const auto &preset :
             textpresets::examples().mid(0, reader::TextPresetSection::cardCount))
            if (preset.id != "kobalt")
                QTest::newRow(qPrintable(QString::number(mode) + "-" + preset.id))
                        << mode << preset.id << preset.fontFace << false;
    QTest::newRow("hybrid-counting-modern") << 2 << QString("modern") << QString("NV Jost") << true;
}

// A quick-access tap changes the preview and the reading page in each rendering mode.
void DesktopTests::settingsQuickTextPreset()
{
    QFETCH(int, mode);
    QFETCH(QString, id);
    QFETCH(QString, face);
    QFETCH(bool, duringCount);
    renderingMode::setOverride(mode);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(!QTest::currentTestFailed());
    QCOMPARE(fixture.state().contains("book_fraction"), mode != 0);
    QTemporaryDir logs;
    const auto gate = std::make_shared<EngineGate>();
    const auto counted = std::make_shared<EngineGate>();
    auto holdCount = std::make_shared<std::atomic_bool>(false);
    const auto prepared = std::make_shared<std::atomic_int>(0);
    const auto quiet = renderingMode::buildQuietMilliseconds();
    const auto cleanup = qScopeGuard([&] {
        gate->release.release();
        counted->release.release();
        if (duringCount) {
            setDiagnosticObserver({});
            pauseDiagnostics(true);
            renderingMode::setBuildQuietMilliseconds(quiet);
        }
    });
    if (duringCount) {
        QVERIFY(logs.isValid());
        initializeDiagnostics(logs.path());
        pauseDiagnostics(false);
        auto *worker = engineWorkerForIdle()->thread();
        auto *gui = QThread::currentThread();
        setDiagnosticObserver([gate, counted, holdCount, prepared, worker,
                               gui](const QJsonObject &event) {
            if (event.value("event") == "full-document-ready" && holdCount->exchange(false)) {
                counted->entered = true;
                counted->release.acquire();
            }
            if (event.value("event") == "engine-work-end"
                && event.value("work") == "Whole-book turn" && event.value("completed").toBool())
                ++*prepared;
            if (event.value("event") == "operation-start"
                && event.value("operation") == "engine-open" && QThread::currentThread() != worker
                && QThread::currentThread() != gui && !gate->entered.exchange(true))
                gate->release.acquire();
        });
        renderingMode::setBuildQuietMilliseconds(60000);
        for (int i = 0; i < 2; ++i)
            QVERIFY(fixture.turnPage(1));
        renderingMode::setBuildQuietMilliseconds(0);
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY_WITH_TIMEOUT(gate->entered.load(), 10000);
        renderingMode::setBuildQuietMilliseconds(60000);
    }
    QCOMPARE(fixture.state().value("font_face").toString(), QString("Libron"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("textPresetToggle"));
    QVERIFY(fixture.press("textPresetToggle"));
    if (!duringCount)
        QTRY_VERIFY(fixture.state().value("preview_ready").toBool());
    const auto card = "textPreset_" + id.toLatin1();
    QTRY_VERIFY(fixture.visible(card.constData()));
    auto *choice = fixture.widget(card.constData());
    QVERIFY(choice && fixture.reveal(choice));
    auto *reader = fixture.window.readerWindow();
    QTRY_VERIFY(reader->childAt(choice->mapTo(reader, choice->rect().center())) == choice);
    QVERIFY(fixture.click(choice));
    if (duringCount)
        gate->release.release();
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QTRY_COMPARE(fixture.state().value("preview_settings").toObject().value("font_face").toString(),
                 face);
    QCOMPARE(fixture.state().value("text_preset").toString(), id);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("appearanceFont") && !fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face").toString(), face);
    QCOMPARE(fixture.state().value("text_preset").toString(), id);
    QVERIFY(fixture.turnPage(1));
    QCOMPARE(fixture.state().value("font_face").toString(), face);
    if (duringCount) {
        // The old layout cannot be adopted over the chosen font. Wait for
        // the new count and turn onto the completed whole-book layout.
        QVERIFY(fixture.turnPage(1));
        prepared->store(0);
        *holdCount = true;
        renderingMode::setBuildQuietMilliseconds(0);
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY_WITH_TIMEOUT(counted->entered.load(), 15000);
        QVERIFY(fixture.state().contains("book_fraction"));
        QCOMPARE(fixture.state().value("font_face").toString(), face);
        QCOMPARE(prepared->load(), 0);
        counted->release.release();
        // A turn before the worker prepares the page can cancel the switch.
        for (int i = 0; i < 3 && fixture.state().contains("book_fraction"); ++i) {
            QTRY_VERIFY_WITH_TIMEOUT(prepared->load() > i, 10000);
            QVERIFY(fixture.turnPage(1));
        }
        QVERIFY(!fixture.state().contains("book_fraction"));
        QCOMPARE(fixture.state().value("font_face").toString(), face);
    }
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face").toString(), face);
    QCOMPARE(fixture.state().value("text_preset").toString(), id);
}

void DesktopTests::settingsTextPresetLatestChoice_data()
{
    QTest::addColumn<QString>("last");
    QTest::addColumn<QString>("face");
    QTest::newRow("return-to-start") << QString("kobalt") << QString("Libron");
    QTest::newRow("switch-to-bookish") << QString("bookish") << QString("NV Ancizar Serif");
}

void DesktopTests::settingsTextPresetLatestChoice()
{
    QFETCH(QString, last);
    QFETCH(QString, face);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("textPresetToggle"));
    QVERIFY(fixture.press("textPresetToggle"));
    QTRY_VERIFY(fixture.visible("textPreset_modern"));
    {
        // The reader still shows Kobalt while the Modern preview is queued.
        const auto gate = holdEngine();
        const auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.press("textPreset_modern"));
        QVERIFY(fixture.press("textPresetAll"));
        QTRY_VERIFY(fixture.visible("textPresetGallery"));
        auto *grid = fixture.widget("textPresetGrid");
        QVERIFY(grid && fixture.click(grid, QPoint(grid->width() / 4, grid->height() / 6)));
        QTRY_VERIFY(fixture.visible("textPresetNameInput"));
        auto *input = fixture.window.readerWindow()->findChild<QLineEdit *>("textPresetNameInput");
        QVERIFY(input);
        const auto name = input->text();
        input->setText("Evening reading");
        QVERIFY(fixture.press("textPresetNameSave"));
        const auto storedPreset = [&] {
            return textpresets::load(storage::readJson(fixture.paths.preferences())).first();
        };
        QTRY_COMPARE(storedPreset().name, QString("Evening reading"));
        const auto saved = storedPreset();
        QCOMPARE(saved.fontFace, QString("NV Jost"));
        QVERIFY(name.contains("Jost"));
        QTRY_VERIFY(!fixture.widget("textPresetName"));
        QTRY_VERIFY(fixture.widget("textPresetGalleryClose")->isEnabled());
        QVERIFY(fixture.press("textPresetGalleryClose"));
        const auto latest = "textPreset_" + last.toLatin1();
        QTRY_VERIFY(fixture.widget(latest.constData())->isEnabled());
        QVERIFY(fixture.press(latest.constData()));
        QVERIFY(fixture.press("readingPage"));
    }
    QTRY_VERIFY_WITH_TIMEOUT(
            !fixture.visible("appearanceFont") && !fixture.state().value("busy").toBool(), 30000);
    QCOMPARE(fixture.state().value("font_face").toString(), face);
    QCOMPARE(fixture.state().value("text_preset").toString(), last);
}
