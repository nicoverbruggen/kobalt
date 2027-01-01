#include "ui/controls/text_field.h"
#include "app/reader/settings/text_presets_controller.h"
#include "app/reader/settings/text_preset_gallery.h"
#include "app/reader/settings/text_preset_style.h"
#include "ui/dialogs/modal_overlay.h"
#include "suite.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"

#include "fixture.h"
#include "composition.h"

using namespace desktop_tests;

void DesktopTests::settingsTextPresetName()
{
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
    QTRY_VERIFY(fixture.visible("textPresetAll"));
    QVERIFY(fixture.press("textPresetAll"));
    QTRY_VERIFY(fixture.visible("textPresetGallery"));
    auto *grid = fixture.widget("textPresetGrid");
    QVERIFY(grid);
    const auto save = [&] {
        return fixture.click(grid, QPoint(grid->width() / 4, grid->height() / 6));
    };
    QVERIFY(save());
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    auto *input = fixture.window.readerWindow()->findChild<ui::TextField *>("textPresetNameInput");
    QVERIFY(input);
    QTRY_COMPARE(input->selectedText(), input->text());
    auto *keyboard = fixture.widget("textPresetName")->findChild<QWidget *>("widgetKeyboard");
    QVERIFY(keyboard);
    QTRY_VERIFY(keyboard->isVisible());
    QPushButton *letter = nullptr;
    for (auto *key : keyboard->findChildren<QPushButton *>())
        if (key->property("keyboard.character").toString().compare("b", Qt::CaseInsensitive) == 0)
            letter = key;
    QVERIFY(letter);
    // Rotation places the keyboard again and keeps the card above it.
    auto *dialog = fixture.widget("textPresetName");
    const auto portrait = keyboard->geometry();
    const auto size = dialog->size();
    dialog->resize(size.height(), size.width());
    QCoreApplication::processEvents();
    QCOMPARE(keyboard->geometry().bottomRight(), dialog->rect().bottomRight());
    QCOMPARE(keyboard->width(), dialog->width());
    auto *saveName = fixture.widget("textPresetNameSave");
    QVERIFY(saveName->mapTo(dialog, saveName->rect().bottomLeft()).y() < keyboard->y());
    dialog->resize(size);
    QCoreApplication::processEvents();
    QCOMPARE(keyboard->geometry(), portrait);
    // A system keyboard reports its size later, without a new size for the dialog.
    auto *root = kobalt::platform::readerRoot(dialog);
    const auto reported = kobalt::platform::keyboardBounds(root);
    auto taller = reported;
    taller.setTop(saveName->mapTo(root->window(), QPoint()).y());
    kobalt::platform::setKeyboardBounds(root, taller);
    QCoreApplication::processEvents();
    QVERIFY(saveName->mapTo(root->window(), saveName->rect().bottomLeft()).y() < taller.y());
    // Hide the keyboard before the queued layout pass for its new size.
    kobalt::platform::setKeyboardBounds(root, reported);
    kobalt::platform::setKeyboardBounds(root, {});
    QCoreApplication::processEvents();
    auto *card = static_cast<kobalt::ui::ModalOverlay *>(dialog)->card();
    QCOMPARE(card->geometry().center(), dialog->rect().center());
    kobalt::platform::setKeyboardBounds(root, reported);
    QCoreApplication::processEvents();
    QVERIFY(fixture.click(letter));
    QCOMPARE(input->text().toLower(), QString("b"));
    // Nickel deselects synchronously before it delivers the key event.
    kobalt::platform::setNativeKeyboardEditor(input, input, true);
    input->setText("Libron 11.5");
    input->selectAll();
    input->deselect();
    QTest::keyClick(input, Qt::Key_Shift);
    input->deselect();
    QTest::keyClicks(input, "b");
    QCOMPARE(input->text(), QString("b"));
    QTest::keyClicks(input, "c");
    QCOMPARE(input->text(), QString("bc"));
    input->selectAll();
    input->deselect();
    QTest::keyClick(input, Qt::Key_Backspace);
    QVERIFY(input->text().isEmpty());
    // A deliberate deselection in an earlier event must stay deselected.
    input->setText("name");
    input->selectAll();
    input->deselect();
    QCoreApplication::processEvents();
    QTest::keyClicks(input, "b");
    QCOMPARE(input->text(), QString("nameb"));
    kobalt::platform::setNativeKeyboardEditor(input, input, false);
    input->setText("Evening");
    QVERIFY(fixture.press("textPresetNameSave"));
    QTRY_VERIFY(!fixture.widget("textPresetName"));
    const auto saved = [&] {
        return textpresets::load(storage::readJson(fixture.paths.preferences()));
    };
    QTRY_COMPARE(saved().first().name, QString("Evening"));
    QCOMPARE(saved().size(), textpresets::examples().size() + 1);
    QTRY_VERIFY(grid->isEnabled());
    QVERIFY(save());
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    input = fixture.window.readerWindow()->findChild<ui::TextField *>("textPresetNameInput");
    QVERIFY(input);
    // A keyboard can still be composing the entire replacement on Save.
    QTest::keyClick(input, Qt::Key_Backspace);
    QVERIFY(input->text().isEmpty());
    composeText(input, "Libron2");
    QCOMPARE(input->shownText(), QString("Libron2"));
    QVERIFY(input->text().isEmpty());
    QVERIFY(fixture.press("textPresetNameSave"));
    QTRY_VERIFY(!fixture.widget("textPresetName"));
    QTRY_COMPARE(saved().first().name, QString("Libron2"));
    QCOMPARE(saved()[1].name, QString("Evening"));
    QCOMPARE(saved()[2].id, QString("kobalt"));
    const auto order = saved();
    QTRY_VERIFY(grid->isEnabled());
    // Save is first, Libron2 second, Evening third. Applying Evening keeps the order.
    QVERIFY(fixture.click(grid, QPoint(grid->width() / 4, grid->height() / 2)));
    QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    QTRY_COMPARE(fixture.widget("textPresetToggle")->accessibleDescription(), QString("Evening"));
    QCOMPARE(saved(), order);
}

// Edit the default preset at the limit, cancel deletion, then free its slot and open a new book.
void DesktopTests::settingsTextPresetActions()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto options = storage::readJson(fixture.paths.preferences());
    auto full = textpresets::examples();
    while (full.size() < textpresets::maximumCount) {
        auto entry = full.first();
        entry.example = false;
        entry.id = QString("custom-%1").arg(full.size());
        entry.name = QString("Custom %1").arg(full.size());
        entry.quarterPoints = 60;
        full.prepend(entry);
    }
    const auto id = full.first().id;
    textpresets::store(options, full);
    options[textpresets::newBookKey] = id;
    options[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), options));
    const auto saved = [&] {
        return textpresets::load(storage::readPreferencesOnly(fixture.paths.preferences()).object);
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(textpresets::capture(fixture.state()).quarterPoints, 60);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    if (!fixture.visible("textPresetAll"))
        QVERIFY(fixture.press("textPresetToggle"));
    QTRY_VERIFY(fixture.visible("textPresetAll"));
    QVERIFY(fixture.press("textPresetAll"));
    QTRY_VERIFY(fixture.visible("textPresetGrid"));
    auto *grid = fixture.widget("textPresetGrid");
    const QPoint save(grid->width() / 4, grid->height() / 6);
    const QPoint custom(3 * grid->width() / 4, grid->height() / 6);
    const auto actions = [&] {
        return QTest::qWaitFor([&] { return grid->isEnabled(); })
                && fixture.holdDrag(grid, custom, custom, [&] {
                       return QTest::qWaitFor([&] { return fixture.visible("textPresetActions"); });
                   });
    };
    QVERIFY(fixture.click(grid, save));
    QTRY_VERIFY(fixture.visible("textPresetLimitOk"));
    QVERIFY(fixture.press("textPresetLimitOk"));
    QTRY_VERIFY(!fixture.visible("textPresetLimit"));
    QCOMPARE(saved(), full);
    auto *gallery = static_cast<reader::TextPresetGallery *>(fixture.widget("textPresetGallery"));
    const auto firstPage = gallery->visibleIds();
    QVERIFY(fixture.drag(grid, custom, save));
    QTRY_VERIFY(gallery->visibleIds() != firstPage);
    QVERIFY(!QTest::qWaitFor([&] { return fixture.visible("textPresetActions"); },
                             2 * reader::presetStyle::holdMilliseconds));
    QVERIFY(fixture.press("textPresetGalleryPrevious"));
    QTRY_COMPARE(gallery->visibleIds(), firstPage);
    QVERIFY(actions());
    QVERIFY(fixture.press("textPresetRename"));
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    auto *input = qobject_cast<QLineEdit *>(fixture.widget("textPresetNameInput"));
    QVERIFY(input);
    QCOMPARE(input->text(), full.first().name);
    input->setText("Eve");
    composeText(input, "ning");
    QCOMPARE(input->text(), QString("Eve"));
    QVERIFY(fixture.press("textPresetNameSave"));
    QTRY_VERIFY(!fixture.visible("textPresetName"));
    full.first().name = "Evening";
    QTRY_COMPARE(saved(), full);
    QVERIFY(actions());
    QVERIFY(fixture.press("textPresetUpdateFrom"));
    QTRY_VERIFY(!fixture.visible("textPresetActions"));
    QTRY_COMPARE(saved().value(0).quarterPoints, 62);
    QCOMPARE(saved().first().id, id);
    QCOMPARE(saved().first().name, QString("Evening"));
    const auto updated = saved();
    QCOMPARE(updated.mid(1), full.mid(1));
    for (const bool confirm : { false, true }) {
        QVERIFY(actions());
        QVERIFY(fixture.press("textPresetDelete"));
        QTRY_VERIFY(fixture.visible("textPresetDeleteDialog"));
        QVERIFY(fixture.press(confirm ? "textPresetDeleteConfirm" : "textPresetDeleteCancel"));
        QTRY_VERIFY(!fixture.visible("textPresetDeleteDialog"));
        if (!confirm) {
            QCOMPARE(saved(), updated);
            QCOMPARE(storage::readPreferencesOnly(fixture.paths.preferences())
                             .object.value(textpresets::newBookKey),
                     QJsonValue(id));
        }
    }
    QTRY_COMPARE(saved(), updated.mid(1));
    QVERIFY(!storage::readPreferencesOnly(fixture.paths.preferences())
                     .object.contains(textpresets::newBookKey));
    QVERIFY(fixture.click(grid, save));
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    QVERIFY(fixture.press("textPresetNameSave"));
    QTRY_COMPARE(saved().size(), textpresets::maximumCount);
    const auto restored = saved();
    QCOMPARE(restored.mid(1), updated.mid(1));
    QVERIFY(!restored.first().id.isEmpty());
    for (const auto &entry : updated)
        QVERIFY(entry.id != restored.first().id);
    QVERIFY(fixture.press("textPresetGalleryClose"));
    QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(textpresets::capture(fixture.state()).quarterPoints, 62);
    const auto next = fixture.directory.filePath("new.epub");
    QVERIFY(copyAsOtherBook(book, next));
    fixture.window.openBook(next);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(textpresets::capture(fixture.state()).quarterPoints,
             textpresets::examples().first().quarterPoints);
}

// An old editor's deferred close must spare its replacement, even after a text size change.
void DesktopTests::settingsTextPresetRebuild()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openGallery = [&] {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationText"));
        QVERIFY(fixture.press("navigationText"));
        QTRY_VERIFY(fixture.visible("textPresetToggle"));
        if (!fixture.visible("textPresetAll"))
            QVERIFY(fixture.press("textPresetToggle"));
        QTRY_VERIFY(fixture.visible("textPresetAll"));
        QVERIFY(fixture.press("textPresetAll"));
        QTRY_VERIFY(fixture.visible("textPresetGallery"));
    };
    const auto openEditor = [&] {
        auto *grid = fixture.widget("textPresetGrid");
        QVERIFY(grid && fixture.click(grid, QPoint(grid->width() / 4, grid->height() / 6)));
        QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    };

    openGallery();
    openEditor();
    auto *dialog = dynamic_cast<ui::ModalOverlay *>(fixture.widget("textPresetName"));
    QVERIFY(dialog && dialog->dismissed);
    // Submission can defer this close until the keyboard has returned.
    const auto lateClose = dialog->dismissed;
    QVERIFY(fixture.press("textPresetNameCancel"));
    QTRY_VERIFY(!fixture.widget("textPresetName"));
    openEditor();
    lateClose();
    QVERIFY(fixture.visible("textPresetNameInput"));
    QVERIFY(fixture.press("textPresetNameCancel"));
    QTRY_VERIFY(!fixture.widget("textPresetName"));
    QVERIFY(fixture.press("textPresetGalleryClose"));
    QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("appearanceFont") && !fixture.state().value("busy").toBool());

    QVERIFY(fixture.press("readingPage") && fixture.press("readingMenuSettings")
            && fixture.press("settingsSystem") && revealSettingsOption(fixture, "settingsTheming")
            && fixture.press("settingsTheming")
            && revealSettingsOption(fixture, "settingsThemingTextSize"));
    QPointer<QWidget> oldSettings = fixture.widget("settingsPanel");
    QVERIFY(oldSettings && chooseTextSize(fixture, 115));
    QTRY_VERIFY(!oldSettings && fixture.visible("settingsPanel"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    openGallery();
    openEditor();
    lateClose();
    QVERIFY(fixture.visible("textPresetNameInput"));
    QVERIFY(fixture.press("textPresetNameCancel"));
    QTRY_VERIFY(!fixture.widget("textPresetName"));
    QCOMPARE(opened.count(), 1);
}

void DesktopTests::settingsTextPresetLandscape_data()
{
    screenshotVariants();
}

void DesktopTests::settingsTextPresetLandscape()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto presets = textpresets::examples();
    if (preset == 5 && !dark) {
        // On the phone, page two now has the same samples as page one
        // under different names. Each page still needs both previews.
        auto copy = presets.first();
        copy.id = "preset-copy";
        copy.name = "My Kobalt";
        copy.example = false;
        presets.prepend(copy);
        auto preferences = storage::readJson(fixture.paths.preferences());
        textpresets::store(preferences, presets);
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QCOMPARE(fixture.visible("textPresetToggle"), preset != 5);
    const auto gallery = [&fixture] {
        return dynamic_cast<reader::TextPresetGallery *>(fixture.widget("textPresetGallery"));
    };
    if (preset != 5) {
        QVERIFY(fixture.press("textPresetToggle"));
        QTRY_VERIFY(fixture.visible("textPresetAll"));
        if (preset == 4) {
            auto *card = fixture.widget("textPreset_modern");
            QVERIFY(card && card->isVisible());
            QVERIFY(fixture.visible("appearanceNext"));
            const auto start = card->rect().center();
            QVERIFY(fixture.drag(card, start, start - QPoint(card->width(), 0)));
            QTRY_VERIFY(fixture.widget("appearancePrevious")->isEnabled());
            QVERIFY(!QTest::qWaitFor([&] { return fixture.visible("textPresetActions"); },
                                     2 * reader::presetStyle::holdMilliseconds));
            QVERIFY(fixture.press("appearancePrevious"));
        }
        QVERIFY(fixture.press("textPresetAll"));
        QTRY_VERIFY(fixture.visible("textPresetGallery"));
        if (preset == 4) {
            // Save current text occupies the first of four tiles.
            QVERIFY(gallery());
            QCOMPARE(gallery()->visibleIds().size(), 3);
        }
        QVERIFY(fixture.press("textPresetGalleryClose"));
        QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    }
    if (preset != 4 && preset != 5)
        return;

    // Both landscape layouts offer Text for new books through Settings.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("appearanceFont"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsDefaults"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsTextForNewBooks"));
    QVERIFY(fixture.press("settingsTextForNewBooks"));
    QTRY_VERIFY(fixture.visible("textPresetGallery"));
    auto *grid = fixture.widget("textPresetGrid");
    QVERIFY(gallery() && grid);
    QStringList expected{ "book", "last" };
    for (const auto &entry : presets)
        expected.append(entry.id);
    const int perPage = preset == 4 ? 4 : 2;
    for (int start = 0; start < expected.size(); start += perPage) {
        if (start)
            QVERIFY(fixture.press("textPresetGalleryNext"));
        const auto ids = gallery()->visibleIds();
        QCOMPARE(ids, expected.mid(start, perPage));
        // Check the painted paragraph below the first line. A completed
        // render can still show a blank tile or just a heading after cropping.
        const int inset = ui::px(10);
        for (int i = 0; i < ids.size(); ++i) {
            const QPoint origin(i % 2 * grid->width() / 2, i / 2 * grid->height() / 2);
            const QRect preview(origin, gallery()->previewSize());
            const auto body = preview.adjusted(inset, preview.height() / 3, -inset, -inset);
            QTRY_VERIFY2_WITH_TIMEOUT(hasText(grid->grab(body).toImage()), qPrintable(ids.at(i)),
                                      30000);
        }
        // Book default, last used, My Kobalt and Kobalt share one cold sample.
        if (preset == 5 && !dark && start < 4)
            QCOMPARE(gallery()->property("preview_renders").toInt(), 1);
    }
    QVERIFY(!fixture.widget("textPresetGalleryNext")->isEnabled());
}

// At the InkPad Color 3's tile width, keep the complete line and omit the cut line.
void DesktopTests::settingsTextPresetTileCrop()
{
    const auto &colors = ui::themeColors(false);
    QImage sample(680, 480, QImage::Format_RGB32);
    sample.fill(Qt::white);
    QPainter painter(&sample);
    painter.fillRect(32, 30, 510, 20, Qt::black);
    painter.fillRect(32, 180, 510, 80, Qt::black);
    painter.end();

    const auto tile = reader::presetTileImage(sample, QSize(700, 230), colors);
    QCOMPARE(tile.pixelColor(100, 40), colors.ink);
    QCOMPARE(tile.pixelColor(100, 200), colors.paper);
}

// Checks that the All presets gallery renders each tile of its page once, although showing
// it resizes it and refreshes the reader; that opening it again shows the same tiles at once,
// without the engine; and that a book opened later prepares them from storage, again without
// the engine.
void DesktopTests::settingsTextPresetGallery()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto gallery = [&fixture] {
        return dynamic_cast<reader::TextPresetGallery *>(fixture.widget("textPresetGallery"));
    };
    const auto openAll = [&fixture] {
        return fixture.press("readingPage")
                && QTest::qWaitFor([&] { return fixture.visible("navigationText"); })
                && fixture.press("navigationText")
                && QTest::qWaitFor([&] { return fixture.visible("textPresetToggle"); })
                && (fixture.visible("textPresetAll") || fixture.press("textPresetToggle"))
                && QTest::qWaitFor([&] {
                       auto *all = fixture.widget("textPresetAll");
                       return all && all->isVisible() && all->isEnabled();
                   })
                && fixture.press("textPresetAll")
                && QTest::qWaitFor([&] { return fixture.visible("textPresetGallery"); });
    };
    const auto closeAll = [&fixture, &gallery] {
        QPointer<QWidget> open = gallery();
        return fixture.press("textPresetGalleryClose") && QTest::qWaitFor([&] { return !open; });
    };

    // The engine is held before the reader prepares the grid, so the tiles render when
    // All opens, once each.
    QImage shown;
    int wanted = 0;
    {
        const auto gate = holdEngine();
        auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(openAll());
        wanted = gallery()->visibleIds().size();
        QVERIFY(wanted > 0);
    }
    QTRY_COMPARE_WITH_TIMEOUT(gallery()->property("previews_shown").toInt(), wanted, 30000);
    auto *reader = fixture.window.readerWindow();
    QCOMPARE(gallery()->property("preview_renders").toInt(), wanted);
    QCOMPARE(gallery()->geometry().bottom(), reader->rect().bottom());
    auto *tab = fixture.widget("navigationText");
    QVERIFY(tab);
    const QPoint tabCenter = tab->mapTo(reader, tab->rect().center());
    auto *aboveTab = reader->childAt(tabCenter);
    QVERIFY(aboveTab && gallery()->isAncestorOf(aboveTab));
    auto *grid = fixture.widget("textPresetGrid");
    QVERIFY(grid);
    QVERIFY(fixture.click(grid, QPoint(grid->width() / 4, grid->height() / 6)));
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    QVERIFY(fixture.press("textPresetNameCancel"));
    QTRY_VERIFY(!fixture.visible("textPresetName"));
    shown = gallery()->grab().toImage();
    QVERIFY(closeAll());

    {
        const auto gate = holdEngine();
        const auto unblock = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.press("textPresetAll"));
        QTRY_VERIFY(fixture.visible("textPresetGallery"));
        QCOMPARE(gallery()->property("previews_shown").toInt(), wanted);
        QCOMPARE(gallery()->property("preview_renders").toInt(), 0);
        QCOMPARE(gallery()->grab().toImage(), shown);
    }
    QVERIFY(closeAll());

    // A new reader has nothing in memory. With the engine held, its tiles can come only
    // from storage.
    reader->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto gate = holdEngine();
    const auto unblock = qScopeGuard([gate] { gate->release.release(); });
    QTRY_VERIFY(gate->entered.load());
    reader = fixture.window.readerWindow();
    QVERIFY(openAll());
    QTRY_COMPARE_WITH_TIMEOUT(gallery()->property("previews_shown").toInt(), wanted, 10000);
    QCOMPARE(gallery()->property("preview_renders").toInt(), 0);
    QCOMPARE(gallery()->grab().toImage(), shown);
    // Galleries use the standard pager route even though they are not one
    // of the original reader panels. A single page still owns the keys.
    auto *counter = gallery()->findChild<QLabel *>("textPresetGalleryPage");
    QVERIFY(counter);
    const auto firstPage = counter->text();
    const auto readingPage = fixture.state().value("page");
    reader->physicalPageButton(Qt::Key_F23, -1);
    QCOMPARE(counter->text(), firstPage);
    for (int page = 0; page < 20 && fixture.widget("textPresetGalleryNext")->isEnabled(); ++page) {
        const auto before = counter->text();
        reader->physicalPageButton(Qt::Key_F24, 1);
        QVERIFY(counter->text() != before);
    }
    QVERIFY(!fixture.widget("textPresetGalleryNext")->isEnabled());
    const auto lastPage = counter->text();
    reader->physicalPageButton(Qt::Key_F24, 1);
    QCOMPARE(counter->text(), lastPage);
    for (int page = 0; page < 20 && fixture.widget("textPresetGalleryPrevious")->isEnabled();
         ++page)
        reader->physicalPageButton(Qt::Key_F23, -1);
    QCOMPARE(counter->text(), firstPage);
    QCOMPARE(fixture.state().value("page"), readingPage);
}

// A full preset list saves, shows a preview on every page without drawing it twice, and
// draws only the changed preset after an update.
void DesktopTests::settingsTextPresetFullList()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto options = storage::readJson(fixture.paths.preferences());
    const auto examples = textpresets::examples();
    QVector<textpresets::Preset> full;
    while (full.size() < textpresets::maximumCount) {
        auto entry = examples[full.size() % examples.size()];
        entry.example = false;
        entry.id = textpresets::newId(full);
        entry.name = QString("A long preset name %1").arg(full.size());
        entry.quarterPoints = 2 * (18 + full.size() / examples.size());
        full.append(entry);
    }
    textpresets::store(options, full);
    options[textpresets::newBookKey] = full.first().id;
    options[textpresets::rowKey] = true;
    options[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writePreferences(fixture.paths.preferences(), options));
    QCOMPARE(textpresets::load(storage::readPreferencesOnly(fixture.paths.preferences()).object),
             full);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("textPresetAll"));
    const auto gallery = [&fixture] {
        return static_cast<kobalt::reader::TextPresetGallery *>(
                fixture.widget("textPresetGallery"));
    };
    // Turns through every page and returns how many tiles the engine drew.
    const auto browse = [&]() -> int {
        if (!fixture.press("textPresetAll")
            || !QTest::qWaitFor([&] { return fixture.visible("textPresetGallery"); }))
            return -1;
        for (;;) {
            const int wanted = gallery()->visibleIds().size();
            if (!QTest::qWaitFor(
                        [&] { return gallery()->property("previews_shown").toInt() == wanted; },
                        60000))
                return -1;
            auto *next = fixture.widget("textPresetGalleryNext");
            if (!next || !next->isEnabled())
                break;
            gallery()->setProperty("previews_shown", 0);
            if (!fixture.press("textPresetGalleryNext"))
                return -1;
        }
        const int drawn = gallery()->property("preview_renders").toInt();
        QPointer<QWidget> open = gallery();
        return fixture.press("textPresetGalleryClose") && QTest::qWaitFor([&] { return !open; })
                ? drawn
                : -1;
    };
    const auto files = [&] {
        return QDir(fixture.paths.previews()).entryInfoList({ "*.preview" }, QDir::Files);
    };
    QCOMPARE(browse(), full.size());
    QTRY_COMPARE(files().size(), full.size());
    QCOMPARE(browse(), 0);

    // No preset has text this small, so the change belongs to none of them.
    QVERIFY(fixture.press("appearanceSmaller"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QTRY_VERIFY(fixture.visible("textPresetUpdate"));
    QVERIFY(fixture.press("textPresetUpdate"));
    QTRY_COMPARE(files().size(), full.size() + 1);
    QCOMPARE(browse(), 0);
}
