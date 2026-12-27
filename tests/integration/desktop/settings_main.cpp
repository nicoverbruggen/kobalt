#include "app/reader/settings/preferences_store.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/labels/sample_label.h"
#include "suite.h"

#include "fixture.h"
#include <QCheckBox>

using namespace desktop_tests;

// Exercise the Android display capability through a prepared reader and its real settings writer.
void DesktopTests::settingsReadingTimeout()
{
    int applied = -1;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.display.setReadingTimeout = [&](int minutes) { applied = minutes; };
        services.display.screenRefreshSupported = {};
    });
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(applied, 2);
    const auto capture = qEnvironmentVariable("KOBALT_READING_TIMEOUT_CAPTURE");
    for (int minutes : { 5, 15, 30, 0, 2 }) {
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsDisplay"));
        QVERIFY(revealSettingsOption(fixture, "settingsReadingTimeout"));
        auto *row = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsReadingTimeout"));
        QVERIFY(row);
        QCOMPARE(row->font(), fixture.widget("settingsTextSize")->font());
        QCOMPARE(row->caption(), reader::DisplayPage::readingTimeoutLabel(applied).toUpper());
        if (!capture.isEmpty() && minutes == 5)
            QVERIFY(fixture.window.readerWindow()->grab().save(capture + "-row.png"));
        QVERIFY(fixture.press("settingsReadingTimeout"));
        QTRY_VERIFY(fixture.visible("settingsReadingTimeoutPopup"));
        if (!capture.isEmpty() && minutes == 5)
            QVERIFY(fixture.window.readerWindow()->grab().save(capture + "-picker.png"));
        auto *current =
                fixture.widget("settingsReadingTimeoutPopup")
                        ->findChild<QCheckBox *>(QString("settingsReadingTimeout_%1").arg(applied));
        QVERIFY(current && current->isChecked());
        QVERIFY(fixture.press(qPrintable(QString("settingsReadingTimeout_%1").arg(minutes))));
        QTRY_VERIFY(!fixture.visible("settingsReadingTimeoutPopup"));
        QCOMPARE(row->caption(), reader::DisplayPage::readingTimeoutLabel(minutes).toUpper());
        QVERIFY(applied != minutes);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
        QTRY_COMPARE(applied, minutes);
        QCOMPARE(storage::readJson(fixture.paths.preferences())
                         .value("reading_timeout_minutes")
                         .toInt(-1),
                 minutes);
    }
}

// Checks Settings choices through the canvas: when each is saved, values after reopening, Keep defaults and a failed save.
void DesktopTests::settings_data()
{
    bookmarks_data();
}

void DesktopTests::settings()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["native_hide_status_bar"] = false;
    preferences["show_link_indicator"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(!fixture.visible("menuClock"));
    QVERIFY(!fixture.visible("menuBattery"));
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("native_hide_status_bar"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(!fixture.widget("settingsUI"));
    QVERIFY(!fixture.widget("hideStatusBar"));
    QVERIFY(!fixture.widget("showLinkIndicator"));
    QVERIFY(!fixture.widget("linkIndicator"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSessionTimeout"));
    auto *timeout = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsSessionTimeout"));
    QVERIFY(timeout);
    QCOMPARE(timeout->caption(), strings::get("settings.session_timeout_15").toUpper());
    int currentMinutes = 15;
    for (const int minutes : { 60, 240, 360, 720, 0, 15 }) {
        QVERIFY(fixture.press("settingsSessionTimeout"));
        QTRY_VERIFY(fixture.visible("settingsSessionTimeoutPopup"));
        auto *popup = fixture.widget("settingsSessionTimeoutPopup");
        auto *current = popup->findChild<QCheckBox *>(
                QString("settingsSessionTimeout_%1").arg(currentMinutes));
        QVERIFY(current && current->isChecked());
        auto *never = popup->findChild<QCheckBox *>("settingsSessionTimeout_0");
        QVERIFY(never && never->isEnabled());
        QCOMPARE(never->accessibleDescription(),
                 strings::get("settings.session_timeout_never_description"));
        currentMinutes = minutes;
        QVERIFY(fixture.press(qPrintable(QString("settingsSessionTimeout_%1").arg(minutes))));
        QTRY_VERIFY(!fixture.visible("settingsSessionTimeoutPopup"));
        QCOMPARE(storage::readJson(fixture.paths.preferences()).value("session_timeout_minutes"),
                 preferences.value("session_timeout_minutes"));
        QTRY_COMPARE(timeout->caption(),
                     strings::get(qPrintable(QString("settings.session_timeout_%1").arg(minutes)))
                             .toUpper());
    }
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(!fixture.widget("settingsReadingTimeout"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsTimeRemainingFormat"));
    auto *timeFormat =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsTimeRemainingFormat"));
    QVERIFY(timeFormat);
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    auto *weight = fixture.widget("settingsHeaderFooterWeight");
    QVERIFY(weight);
    QCOMPARE(weight->height(), int(ui::metrics::chrome::themingRowHeight));
    QCOMPARE(timeFormat->font(), weight->font());
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(revealNitpick(fixture, "settingsTimeRemainingFormat"));
    QCOMPARE(timeFormat->caption(), strings::get("settings.time_remaining_detailed").toUpper());
    const auto timeCapture = qEnvironmentVariable("KOBALT_TIME_FORMAT_CAPTURE");
    if (!timeCapture.isEmpty())
        QVERIFY(fixture.window.readerWindow()->grab().save(
                timeCapture + (dark ? "-row-dark.png" : "-row-light.png")));
    QVERIFY(fixture.press("settingsTimeRemainingFormat"));
    QTRY_VERIFY(fixture.visible("settingsTimeRemainingFormatPopup"));
    if (!timeCapture.isEmpty())
        QVERIFY(fixture.window.readerWindow()->grab().save(
                timeCapture + (dark ? "-picker-dark.png" : "-picker-light.png")));
    QVERIFY(fixture.press("settingsTimeRemainingFormat_approximate"));
    QTRY_VERIFY(!fixture.visible("settingsTimeRemainingFormatPopup"));
    QCOMPARE(timeFormat->caption(), strings::get("settings.time_remaining_approximate").toUpper());
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("time_remaining_format"));

    // Text for new books keeps the inheritance switch for older builds.
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsTextForNewBooks"));
    QVERIFY(fixture.press("settingsTextForNewBooks"));
    QTRY_VERIFY(fixture.visible("textPresetGallery"));
    // The first tile is Book default.
    auto *choices = fixture.widget("textPresetGrid");
    QVERIFY(fixture.click(choices, QPoint(choices->width() / 4, choices->height() / 6)));
    QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("new_book_text"),
             preferences.value("new_book_text"));
    QCOMPARE(
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsTextForNewBooks"))->caption(),
            strings::get("settings.new_book_book_default"));
    const QJsonObject expected{ { "time_remaining_format", "approximate" },
                                { "new_book_text", "book" },
                                { "session_timeout_minutes", 15 },
                                { "inherit_text_layout", false } };
    // Settings are a draft until the panel closes.
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    for (auto it = expected.begin(); it != expected.end(); ++it)
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value(it.key()), it.value());
    const auto saved = storage::readJson(fixture.paths.preferences());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsTimeRemainingFormat"));
    QCOMPARE(timeFormat->caption(), strings::get("settings.time_remaining_approximate").toUpper());
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsKeepDefaults"));
    QTRY_VERIFY(!fixture.visible("settingsRestoreConfirmation"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsWordSpacing"));
    QVERIFY(fixture.press("settingsWordSpacing"));
    QTRY_VERIFY(fixture.visible("settingsWordSpacingMore"));
    QVERIFY(fixture.press("settingsWordSpacingMore"));
    QVERIFY(fixture.press("settingsWordSpacingClose"));
    QTRY_VERIFY(!fixture.visible("settingsWordSpacingPopup"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    auto *nonlinear =
            fixture.window.readerWindow()->findChild<QCheckBox *>("settingsHideNonlinearFragments");
    QVERIFY(nonlinear);
    const bool previous = nonlinear->isChecked();
    const int spacing = saved.value("word_spacing").toInt(100) + 1;
    {
        BlockedFile blocked(fixture.paths.preferences());
        QVERIFY(blocked.active());
        QVERIFY(fixture.press("settingsHideNonlinearFragments"));
        QCOMPARE(nonlinear->isChecked(), !previous);
        // The dialog reports the error alone. The panel behind it does not move.
        const auto *options = fixture.widget("settingsPages")->parentWidget();
        const auto place = options->geometry();
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(fixture.visible("settingsWriteError"));
        QCoreApplication::processEvents();
        QCOMPARE(options->geometry(), place);
        QVERIFY(blocked.restore());
    }
    QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);
    QVERIFY(fixture.press("settingsWriteErrorConfirm"));
    QTRY_VERIFY(!fixture.visible("settingsWriteError"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("word_spacing").toInt(),
                 spacing);
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value("hide_nonlinear_fragments")
                         .toBool(),
                 !previous);

    // Reopen the book so the retry has to restore the saved draft from disk.
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("word_spacing").toInt(), spacing);
    QTRY_COMPARE(fixture.state().value("hide_nonlinear_fragments"), QJsonValue(!previous));
}

// A blocked writer can accept reversals, a newer edit and a pending Settings close.
void DesktopTests::settingsWriterOrdering()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    QJsonObject live{ { "dark_mode", false }, { "zen_stats", false } };
    QVERIFY(storage::writeJson(paths.preferences(), live));
    int errors = 0;
    bool editing = false;
    reader::PreferencesStore store(paths, live, [&] { ++errors; }, [&] { return editing; });
    const auto set = [&](QString key, QJsonValue value) {
        store.persistApplied({ { key, live.value(key) } }, { { key, value } });
        QCOMPARE(live.value(key), value);
    };
    QSemaphore gate;
    storage::RecordWriter blocker;
    const auto release = qScopeGuard([&] { gate.release(); });
    blocker.post([&] { return gate.tryAcquire(1, 5000); }, {});
    set("dark_mode", true);
    set("dark_mode", false);
    set("zen_stats", true);
    QVERIFY(store.appliedWritesPending());
    gate.release();
    QTRY_VERIFY(!store.appliedWritesPending());
    auto saved = storage::readJson(paths.preferences());
    QCOMPARE(saved.value("dark_mode"), QJsonValue(false));
    QCOMPARE(saved.value("zen_stats"), QJsonValue(true));
    {
        BlockedFile blocked(paths.preferences());
        QVERIFY(blocked.active());
        set("dark_mode", true);
        QTRY_COMPARE(errors, 1);
        QVERIFY(store.hasFailedApplied() && live.value("dark_mode").toBool());
        QVERIFY(blocked.restore());
    }
    set("zen_stats", false);
    QTRY_VERIFY(!store.appliedWritesPending());
    saved = storage::readJson(paths.preferences());
    QCOMPARE(saved.value("dark_mode"), QJsonValue(true));
    QCOMPARE(saved.value("zen_stats"), QJsonValue(false));
    editing = true;
    set("dark_mode", false);
    QVERIFY(!store.appliedWritesPending());
    QCOMPARE(storage::readJson(paths.preferences()), saved);
    editing = false;
    bool closed = false;
    store.saveDraft(live, {}, [&](const QJsonObject &values, bool ok) {
        QVERIFY(ok);
        live = values;
        closed = true;
    });
    set("zen_stats", true);
    QTRY_VERIFY(closed && !store.appliedWritesPending());
    QCOMPARE(live.value("zen_stats"), QJsonValue(true));
    saved = storage::readJson(paths.preferences());
    QCOMPARE(saved.value("dark_mode"), QJsonValue(false));
    QCOMPARE(saved.value("zen_stats"), QJsonValue(true));

    // Exercise both a queued draft and one already in the writer.
    for (bool queued : { true, false }) {
        blocker.post([&] { return gate.tryAcquire(1, 5000); }, {});
        if (queued)
            set("zen_stats", false);
        auto draft = live;
        draft["dark_mode"] = true;
        draft["marks_sort"] = "newest";
        closed = false;
        store.saveDraft(draft, {}, [&](const QJsonObject &values, bool ok) {
            QVERIFY(ok);
            live = values;
            closed = true;
        });
        store.persistApplied({ { "marks_sort", live.value("marks_sort") } },
                             { { "marks_sort", queued ? "oldest" : "position" } });
        set("dark_mode", true);
        set("dark_mode", false);
        gate.release();
        QTRY_VERIFY(closed && !store.appliedWritesPending());
        saved = storage::readJson(paths.preferences());
        QCOMPARE(live.value("dark_mode"), QJsonValue(false));
        QCOMPARE(saved.value("dark_mode"), live.value("dark_mode"));
        QCOMPARE(live.value("marks_sort").toString(),
                 queued ? QString("oldest") : QString("position"));
        QCOMPARE(saved.value("marks_sort"), live.value("marks_sort"));
    }

    // With no later edit to start a new batch, retry only the confirmed change.
    for (bool alreadyWriting : { false, true }) {
        BlockedFile blocked(paths.preferences());
        QVERIFY(blocked.active());
        // Close before the applied write reports its failure. Only the draft
        // callback should open a dialog, so it can offer Discard changes.
        const int before = errors;
        editing = !alreadyWriting;
        set("dark_mode", true);
        editing = true;
        auto draft = live;
        const auto original = saved.value("zen_stats");
        draft["zen_stats"] = !original.toBool();
        bool failed = false;
        store.saveDraft(draft, {}, [&](const QJsonObject &, bool ok) { failed = !ok; });
        QTRY_VERIFY(failed && !store.appliedWritesPending());
        QCOMPARE(errors, before);
        QVERIFY(store.hasFailedApplied());
        QVERIFY(blocked.restore());
        editing = false;
        store.retryApplied();
        QTRY_VERIFY(!store.appliedWritesPending());
        QVERIFY(!store.hasFailedApplied());
        saved = storage::readJson(paths.preferences());
        QCOMPARE(saved.value("dark_mode"), QJsonValue(true));
        QCOMPARE(saved.value("zen_stats"), original);
        set("dark_mode", false);
        QTRY_VERIFY(!store.appliedWritesPending());
    }

    // A failed Close must not replay an older choice over an edit made while saving.
    {
        BlockedFile blocked(paths.preferences());
        QVERIFY(blocked.active());
        editing = true;
        set("marks_sort", "oldest");
        bool failed = false;
        store.saveDraft(live, {}, [&](const QJsonObject &, bool ok) { failed = !ok; });
        set("marks_sort", "newest");
        QTRY_VERIFY(failed && !store.appliedWritesPending());
        QVERIFY(blocked.restore());
        closed = false;
        store.saveDraft(live, {}, [&](const QJsonObject &values, bool ok) {
            live = values;
            closed = ok;
        });
        QTRY_VERIFY(closed && !store.appliedWritesPending());
        saved = storage::readJson(paths.preferences());
        QCOMPARE(live.value("marks_sort").toString(), QString("newest"));
        QCOMPARE(saved.value("marks_sort"), live.value("marks_sort"));
        editing = false;
    }

    // Discard drops confirmed changes too. A write under way is put back.
    {
        const auto before = live;
        editing = true;
        set("dark_mode", !live.value("dark_mode").toBool());
        {
            BlockedFile blocked(paths.preferences());
            QVERIFY(blocked.active());
            bool failed = false;
            store.saveDraft(live, {}, [&](const QJsonObject &, bool ok) { failed = !ok; });
            QTRY_VERIFY(failed && !store.appliedWritesPending());
            live = store.discardUnsaved();
            QVERIFY(blocked.restore());
        }
        QCOMPARE(live, before);
        QVERIFY(!store.hasFailedApplied());
        editing = false;
        blocker.post([&] { return gate.tryAcquire(1, 5000); }, {});
        set("zen_stats", !live.value("zen_stats").toBool());
        QVERIFY(store.appliedWritesPending());
        live = store.discardUnsaved();
        QCOMPARE(live, before);
        gate.release();
        QTRY_VERIFY(!store.appliedWritesPending());
        QCOMPARE(storage::readJson(paths.preferences()), saved);
    }

    BlockedFile blocked(paths.preferences());
    QVERIFY(blocked.active());
    set("dark_mode", true);
    set("zen_stats", true);
    store.drainDraft();
    QTRY_VERIFY(store.hasFailedDraft());
    QVERIFY(blocked.restore());
    store.abandonFailedDraft();
    QVERIFY(store.draftLost());
    QVERIFY(!store.appliedWritesPending());
    QCOMPARE(storage::readJson(paths.preferences()), saved);
}

// Discard changes leaves Settings while storage fails and undoes what already took effect.
void DesktopTests::settingsDiscardUnsaved()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto open = [&] {
        return fixture.press("readingPage") && fixture.press("readingMenuSettings")
                && revealSettingsOption(fixture, "settingsDarkMode");
    };
    // A first save writes every setting, so the file can be compared later.
    QVERIFY(open());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto saved = storage::readJson(fixture.paths.preferences());
    const auto state = fixture.state();
    const int weight = ui::interfaceWeight();
    QVERIFY(!state.value("dark_mode").toBool());

    QVERIFY(open());
    QVERIFY(fixture.press("settingsDarkMode"));
    QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
    QVERIFY(fixture.press("settingsBionicReading"));
    QTRY_COMPARE(fixture.state().value("bold_reading").toString(), QString("bold"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(revealSettingsOption(fixture, "settingsUiWeight"));
    QVERIFY(fixture.press("settingsUiWeight"));
    QVERIFY(fixture.press("settingsUiWeight6"));
    QVERIFY(ui::interfaceWeight() != weight);
    {
        BlockedFile blocked(fixture.paths.preferences());
        QVERIFY(blocked.active());
        // OK keeps Settings and the draft for another try.
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(fixture.visible("settingsWriteErrorDiscard"));
        QVERIFY(fixture.press("settingsWriteErrorConfirm"));
        QTRY_VERIFY(!fixture.visible("settingsWriteError"));
        QVERIFY(fixture.visible("settingsPanel"));
        QVERIFY(fixture.state().value("dark_mode").toBool());
        QVERIFY(ui::interfaceWeight() != weight);

        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(fixture.visible("settingsWriteErrorDiscard"));
        QVERIFY(fixture.press("settingsWriteErrorDiscard"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QVERIFY(!fixture.visible("settingsWriteError"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(blocked.restore());
    }
    for (const auto *key : { "dark_mode", "bold_reading", "hide_nonlinear_fragments" })
        QCOMPARE(fixture.state().value(key), state.value(key));
    QVERIFY(!ui::WidgetTheme::locallyDark(fixture.window.readerWindow()));
    QCOMPARE(ui::interfaceWeight(), weight);
    QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);

    // Settings shows the saved values, and closing it writes nothing else.
    QVERIFY(open());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);
    QVERIFY(!fixture.state().value("dark_mode").toBool());
}

// Closing Settings must let the GUI dispatch events while the profile writer is busy.
void DesktopTests::settingsWriterResponsive()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    QPointer<QCheckBox> option =
            fixture.window.readerWindow()->findChild<QCheckBox *>("settingsHideNonlinearFragments");
    QVERIFY(option);
    const bool expected = !option->isChecked();
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QCOMPARE(option->isChecked(), expected);

    struct Gate
    {
        QSemaphore release;
        std::atomic_bool entered{ false }, timedOut{ false };
    };

    const auto gate = std::make_shared<Gate>();
    storage::RecordWriter blocker;
    const auto unblock = qScopeGuard([gate] { gate->release.release(); });
    blocker.post(
            [gate, path = fixture.paths.preferences()] {
                gate->entered.store(true);
                if (!gate->release.tryAcquire(1, 3000))
                    gate->timedOut.store(true);
                // The Library updates its own field after the reader took its snapshot.
                return storage::updatePreferences(
                        path, {}, { { "library", QJsonObject{ { "sort", "author" } } } });
            },
            {});
    QTRY_VERIFY(gate->entered.load());

    // Only the event after the tap releases the writer. The timeout keeps a
    // synchronous save from hanging the test.
    QVERIFY(fixture.press("settingsClose"));
    QVERIFY2(!gate->timedOut.load(), "Closing Settings blocked input on the profile writer");
    QVERIFY(fixture.visible("settingsPanel"));
    QVERIFY(fixture.window.readerWindow()->pendingStorageSave());
    // Later taps must not mutate the draft that the writer is about to save.
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QCOMPARE(option->isChecked(), expected);
    QVERIFY(fixture.press("settingsClose"));
    QTimer::singleShot(0, &fixture.window, [gate] { gate->release.release(); });
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("hide_nonlinear_fragments"),
                 QJsonValue(expected));
    QVERIFY2(!gate->timedOut.load(), "The GUI did not release the writer");
    QCOMPARE(storage::readJson(fixture.paths.preferences())
                     .value("library")
                     .toObject()
                     .value("sort"),
             QJsonValue("author"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("hide_nonlinear_fragments"), QJsonValue(expected));

    // An exit that cannot save the next draft must leave it available for retry.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QVERIFY(option);
    QCOMPARE(option->isChecked(), !expected);
    {
        BlockedFile blocked(fixture.paths.preferences());
        QVERIFY(blocked.active());
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(fixture.visible("settingsWriteError"));
        QVERIFY(blocked.restore());
    }
    QVERIFY(fixture.press("settingsWriteErrorConfirm"));
    QTRY_VERIFY(!fixture.visible("settingsWriteError"));
    QVERIFY(fixture.visible("settingsPanel"));
    QVERIFY(fixture.window.readerWindow()->isEnabled());
    QVERIFY(option);
    QCOMPARE(option->isChecked(), !expected);
    QCOMPARE(fixture.state().value("hide_nonlinear_fragments"), QJsonValue(expected));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("hide_nonlinear_fragments"), QJsonValue(!expected));
}

void DesktopTests::settingsWriterPrivacy_data()
{
    QTest::addColumn<QString>("handoff");
    QTest::addColumn<bool>("initiallyHidden");
    QTest::addColumn<QString>("failure");
    QTest::newRow("sleep") << QString("sleep") << false << QString();
    QTest::newRow("reveal") << QString("sleep") << true << QString();
    QTest::newRow("revoked") << QString("revoked") << false << QString();
    QTest::newRow("failed-reveal") << QString("revoked") << true << QString("persistent");
    QTest::newRow("saving-usb") << QString("usb") << false << QString();
    QTest::newRow("retry-usb") << QString("usb") << false << QString("once");
    QTest::newRow("open-shutdown") << QString("open") << false << QString();
    QTest::newRow("retry-shutdown") << QString("shutdown") << false << QString("once");
    QTest::newRow("failed-shutdown") << QString("shutdown") << false << QString("persistent");
    QTest::newRow("failed-usb") << QString("usb") << false << QString("persistent");
    QTest::newRow("failed-disposal") << QString("disposal") << false << QString("persistent");
    QTest::newRow("retry-disposal") << QString("disposal") << false << QString("once");
    QTest::newRow("manual-retry") << QString("shutdown") << false << QString("interactive");
    QTest::newRow("discard-usb") << QString("discard") << false << QString();
    QTest::newRow("deadline-usb") << QString("deadline") << false << QString();
}

// The reader and Home must both keep the book private while Settings saves.
void DesktopTests::settingsWriterPrivacy()
{
    QFETCH(QString, handoff);
    QFETCH(QString, failure);
    const auto state = std::make_shared<test::SleepPresentationState>();
    QHash<QString, bool> homePrivacy;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.lifecycle.sleepPrivacyChanged = [&](const QString &identity, bool hidden) {
            homePrivacy.insert(identity, hidden);
        };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *reader = fixture.window.readerWindow();
    const auto identity = fixture.state().value("book").toString();
    QVERIFY(!identity.isEmpty());
    const bool persistent = failure == "persistent";
    QString position;
    const auto previous = reader->automation().inspect().value("position");
    if (persistent) {
        const auto inspect = [&] { return reader->automation().inspect(); };
        reader->automation().scriptedPageButton(1);
        QTRY_VERIFY(!inspect().value("busy").toBool() && inspect().value("position") != previous);
        position = inspect().value("position").toString();
        QVERIFY(!position.isEmpty());
    }
    QFETCH(bool, initiallyHidden);
    if (initiallyHidden) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
        QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel") && !reader->pendingStorageSave());
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    if (handoff == "open") {
        QVERIFY(fixture.press("settingsDarkMode"));
        QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    auto *option = reader->findChild<QCheckBox *>("settingsHideNonlinearFragments");
    QVERIFY(option);
    const bool expected = !option->isChecked();
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QTRY_VERIFY(reader->flushBeforeStandby());
    QCOMPARE(homePrivacy.value(identity), initiallyHidden);

    const auto original = storage::readJson(fixture.paths.preferences());
    if (handoff == "open") {
        // Shutdown saves applied changes without committing the open panel's draft.
        QVERIFY(!original.value("dark_mode").toBool());
        const auto done = std::make_shared<bool>(false);
        reader->prepareShutdown([done] { *done = true; }, true);
        QTRY_VERIFY(*done);
        const auto saved = storage::readJson(fixture.paths.preferences());
        QCOMPARE(saved.value("dark_mode"), QJsonValue(true));
        QCOMPARE(saved.value("hide_nonlinear_fragments"),
                 original.value("hide_nonlinear_fragments"));
        return;
    }
    const bool interactive = failure == "interactive";
    if (persistent) {
        // A routine save may already have reached the new page. Seed the old
        // position after draining the writer to make the final checkpoint observable.
        auto saved = storage::readBookState(fixture.paths, identity).object;
        saved["position"] = previous;
        QVERIFY(storage::writeBookState(fixture.paths, identity, saved));
        QCOMPARE(storage::readBookState(fixture.paths, identity).object.value("position"),
                 previous);
    }
    const bool discard = handoff == "discard" || handoff == "deadline";
    const QByteArray future = "{\"schema\":2}";
    std::unique_ptr<BlockedFile> blocked;
    if (persistent || interactive) {
        QFile settings(fixture.paths.preferences());
        QVERIFY(settings.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(settings.write(future), future.size());
    } else if (failure == "once") {
        blocked = std::make_unique<BlockedFile>(fixture.paths.preferences());
        QVERIFY(blocked->active());
    }
    std::atomic_bool restored{ false };
    storage::RecordWriter restore;
    QSemaphore release;
    std::atomic_bool entered{ false }, timedOut{ false };
    storage::RecordWriter blocker;
    const auto unblock = qScopeGuard([&] { release.release(); });
    blocker.post(
            [&] {
                entered.store(true);
                if (!release.tryAcquire(1, 5000))
                    timedOut.store(true);
                return true;
            },
            {});
    QTRY_VERIFY(entered.load());
    QVERIFY(fixture.press("settingsClose"));
    QVERIFY(fixture.visible("settingsPanel"));
    QVERIFY(reader->pendingStorageSave());
    QVERIFY(homePrivacy.value(identity));

    if (handoff != "sleep") {
        // Queue the repair after the first draft write and before any retries.
        if (blocked)
            restore.post(
                    [&] {
                        restored.store(blocked->restore());
                        return restored.load();
                    },
                    {});
        const auto completions = std::make_shared<int>(0);
        const auto done = [completions] { ++*completions; };
        const bool revoked = handoff == "revoked";
        if (revoked)
            reader->revokeNativeReading();
        if (handoff == "disposal" || revoked) {
            reader->finishStorageSave(
                    [done, persistent](bool saved) {
                        done();
                        QCOMPARE(saved, !persistent);
                    },
                    !revoked);
            QVERIFY(homePrivacy.value(identity));
        } else if (handoff == "shutdown")
            reader->prepareShutdown(done, !interactive);
        else
            reader->prepareUsb(done, handoff != "discard");
        if (handoff == "deadline") {
            auto *timer = reader->findChild<QTimer *>("usbSaveDeadline");
            QVERIFY(timer && timer->isActive());
            QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        }
        release.release();
        if (interactive) {
            QTRY_VERIFY(reader->findChild<QPushButton *>("closeSaveRetry"));
            QVERIFY(homePrivacy.value(identity));
            QCOMPARE(*completions, 0);
            auto *notice = reader->findChild<QWidget *>("closeSaveError");
            QVERIFY(notice);
            auto *description = notice->findChild<QLabel *>("modalDescription");
            QVERIFY(description);
            auto *keep = notice->findChild<QPushButton *>("closeSaveReturn");
            auto *quit = notice->findChild<QPushButton *>("closeSaveQuit");
            QVERIFY(keep && keep->isHidden());
            QVERIFY(quit && quit->isVisible());
            QCOMPARE(quit->text(), strings::get("closing.quit"));
            QCOMPARE(description->text(),
                     strings::get("reader.settings_write_error_description") + "\n\n"
                             + strings::get("closing.quit_warning"));
            QVERIFY(storage::writeJson(fixture.paths.preferences(), original));
            reader->findChild<QPushButton *>("closeSaveRetry")->click();
        }
        QTRY_COMPARE_WITH_TIMEOUT(*completions, 1, 10000);
        QVERIFY(!blocked || restored.load());
        QVERIFY(!reader->pendingStorageSave());
        QCOMPARE(reader->automation().transitionSaveFailed(), persistent || interactive);
        QVERIFY(!fixture.visible("closeSaveRetry"));
    } else {
        const auto power = reader->powerScreenSnapshot();
        // Let the sleep checkpoint write, but do not dispatch the Settings completion first.
        release.release();
        reader->sleepReader();
        auto *mask = reader->findChild<QLabel *>("privateSleepFrame");
        const bool covered = mask && mask->isVisible();
        reader->prepareWake();
        reader->wakeReader();
        QVERIFY(covered);
        QVERIFY(power.privateBook);
        QTRY_VERIFY(!reader->pendingStorageSave());
    }
    QVERIFY(!timedOut.load());
    if (persistent || discard) {
        QCOMPARE(homePrivacy.value(identity), initiallyHidden);
        if (persistent) {
            QFile settings(fixture.paths.preferences());
            QVERIFY(settings.open(QIODevice::ReadOnly));
            QCOMPARE(settings.readAll(), future);
        } else {
            QCOMPARE(storage::readJson(fixture.paths.preferences()), original);
        }
        const auto saved = storage::readBookState(fixture.paths, identity).object;
        QCOMPARE(saved.value("hide_book_on_sleep_screen").toBool(), initiallyHidden);
        if (persistent)
            QCOMPARE(saved.value("position").toString(), position);
        return;
    }
    QCOMPARE(homePrivacy.value(identity), !initiallyHidden);
    QCOMPARE(storage::readPreferences(fixture.paths.preferences())
                     .object.value("hide_nonlinear_fragments"),
             QJsonValue(expected));
    QCOMPARE(storage::readBookState(fixture.paths, identity)
                     .object.value("hide_book_on_sleep_screen"),
             QJsonValue(!initiallyHidden));
}

void DesktopTests::settingsCloseFonts()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    const QJsonObject custom{ { "ui_theme", "custom" },
                              { "ui_font_face", "NV Jost" },
                              { "ui_mono_font_face", "NV Bitter" },
                              { "header_footer_font_face", "Libron" },
                              { "ui_added_weight", 6 },
                              { "header_footer_added_weight", 6 } };
    auto preferences = storage::readJson(fixture.paths.preferences());
    for (auto it = custom.begin(); it != custom.end(); ++it)
        preferences[it.key()] = it.value();
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    const auto checkCustomFonts = [&] {
        QCOMPARE(ui::interfaceFont().family(), custom.value("ui_font_face").toString());
        QCOMPARE(ui::chromeFont().family(), custom.value("ui_mono_font_face").toString());
        QCOMPARE(ui::headerFooterFont().family(),
                 custom.value("header_footer_font_face").toString());
        QCOMPARE(ui::headerFooterAddedWeight(), custom.value("header_footer_added_weight").toInt());
        QCOMPARE(ui::interfaceWeight(),
                 ui::heavierTextSteps + custom.value("ui_added_weight").toInt());
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    checkCustomFonts();
    // Count the times the reader applies its interface fonts again.
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    std::atomic_int applied{ 0 };
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == QLatin1String("interface-fonts-applied"))
            ++applied;
    });
    const auto resetDiagnostics = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    checkCustomFonts();
    QCOMPARE(applied.load(), 0);
    const auto saved = storage::readJson(fixture.paths.preferences());
    for (auto it = custom.begin(); it != custom.end(); ++it)
        QCOMPARE(saved.value(it.key()), it.value());

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    auto *mainRow = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsUiWeight"));
    auto *stripRow =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsHeaderFooterWeight"));
    QVERIFY(mainRow && stripRow);
    auto *mainSample = dynamic_cast<ui::SampleLabel *>(mainRow->sample());
    auto *stripSample = dynamic_cast<ui::SampleLabel *>(stripRow->sample());
    QVERIFY(mainSample && stripSample);
    for (auto *row : { mainRow, stripRow })
        QCOMPARE(row->text(), strings::get("settings.ui_font_weight"));
    QCOMPARE(mainSample->text(), strings::get("settings.ui_font_weight_sample"));
    QCOMPARE(mainSample->font().family(), ui::interfaceFont().family());
    QCOMPARE(stripSample->text(), strings::get("settings.header_footer_weight_sample"));
    QCOMPARE(stripSample->font().family(), ui::headerFooterFont().family());
    QVERIFY(revealSettingsOption(fixture, "settingsHeaderFooterWeight"));
    QCOMPARE(stripSample->geometry().top(), 0);
    QCOMPARE(stripSample->height(), stripRow->height());
    QImage stripPreview(stripRow->size(), QImage::Format_RGB32);
    stripRow->render(&stripPreview);
    const auto stripInk = returnInkBounds(stripPreview, stripSample->geometry(), false);
    QVERIFY(!stripInk.isEmpty());
    QVERIFY(qAbs(stripInk.center().y() - stripRow->rect().center().y()) <= 1);
    for (auto *sample : { mainSample, stripSample })
        QCOMPARE(sample->sampleAppearance().weight, ui::heavierTextSteps + 6);
    const auto heavyPreview = mainSample->grab().toImage();
    QVERIFY(!heavyPreview.isNull());
    for (const int steps : { 0, 6 }) {
        QVERIFY(revealSettingsOption(fixture, "settingsUiWeight"));
        QVERIFY(fixture.press("settingsUiWeight"));
        const auto option = QString("settingsUiWeight%1").arg(steps);
        QVERIFY(fixture.press(qPrintable(option)));
        QCOMPARE(ui::interfaceWeight(), ui::heavierTextSteps + steps);
        QCOMPARE(ui::headerFooterAddedWeight(), 6);
        QCOMPARE(ui::headerFooterTextWeight(), ui::heavierTextSteps + 6);
        QCOMPARE(mainSample->sampleAppearance().weight, ui::heavierTextSteps + steps);
        QCOMPARE(stripSample->sampleAppearance().weight, ui::heavierTextSteps + 6);
        if (!steps)
            QVERIFY(mainSample->grab().toImage() != heavyPreview);
    }
    for (const int steps : { 4, 6 }) {
        QVERIFY(revealSettingsOption(fixture, "settingsHeaderFooterWeight"));
        QVERIFY(fixture.press("settingsHeaderFooterWeight"));
        const auto option = QString("settingsHeaderFooterWeight%1").arg(steps);
        QVERIFY(fixture.press(qPrintable(option)));
        QCOMPARE(stripSample->sampleAppearance().weight, ui::heavierTextSteps + steps);
        QCOMPARE(mainSample->sampleAppearance().weight, ui::heavierTextSteps + 6);
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    checkCustomFonts();
    {
        BlockedFile blocked(fixture.paths.preferences());
        QVERIFY(blocked.active());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(fixture.visible("settingsWriteError"));
        checkCustomFonts();
        QVERIFY(blocked.restore());
    }
    QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);
    QVERIFY(fixture.press("settingsWriteErrorConfirm"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(applied.load() > 0);
    QCOMPARE(ui::interfaceFont().family(), QStringLiteral("IBM Plex Sans"));
    QCOMPARE(ui::chromeFont().family(), QStringLiteral("IBM Plex Mono"));
    QCOMPARE(ui::headerFooterFont().family(), QStringLiteral("NV Jost"));
    QCOMPARE(ui::interfaceWeight(), ui::heavierTextSteps);
    QCOMPARE(ui::headerFooterAddedWeight(), 2);
    const auto restored = storage::readJson(fixture.paths.preferences());
    QCOMPARE(restored.value("ui_theme").toString(), QStringLiteral("classic"));
    for (const char *key : { "ui_font_face", "ui_mono_font_face", "header_footer_font_face" })
        QVERIFY(restored.value(key).toString().isEmpty());
    QCOMPARE(restored.value("header_footer_added_weight").toInt(2), 2);
    QCOMPARE(restored.value("ui_added_weight").toInt(-1), 0);
}
