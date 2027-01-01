#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/page_scrubber.h"
#include "fixture.h"

namespace desktop_tests {
void checkStatsPins(Fixture &fixture, int pins)
{
    QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
    auto *bar = fixture.widget("pinnedBookmarks");
    auto *stats = fixture.widget("chapterGraph");
    auto *reader = fixture.window.readerWindow();
    const int top = fixture.widget("readingMenuControlsTop")->geometry().bottom() + 1;
    const int bottom = fixture.widget("navigationText")->mapTo(reader, QPoint()).y();
    QVERIFY(reader->rect().contains(bar->geometry()));
    QVERIFY(bar->y() >= top && bar->geometry().bottom() < bottom);
    QVERIFY(!bar->geometry().intersects(stats->geometry()));
    QVERIFY(stats->y() >= top && stats->geometry().bottom() < bottom);
    if (bar->x() == stats->geometry().right() + 1) {
        QCOMPARE(bar->y(), top);
        QCOMPARE(bar->geometry().bottom() + 1, fixture.widget("bottomNavigation")->y());
        QCOMPARE(bar->geometry().right() + 1, reader->width());
        const auto image = bar->grab().toImage();
        QCOMPARE(image.pixelColor(0, image.height() / 2),
                 bar->palette().color(QPalette::WindowText));
        QCOMPARE(image.pixelColor(image.width() - 1, image.height() / 2),
                 ui::themeColors(bar).paper);
    }
    int visible = 0;
    bool hidden = false;
    for (int i = 0; i < BookmarkStore::maxPins; ++i) {
        auto *button = fixture.widget(QString("pinnedBookmark%1").arg(i).toLatin1().constData());
        if (!button->isVisible()) {
            hidden = true;
            continue;
        }
        QVERIFY(!hidden);
        ++visible;
        QVERIFY(bar->rect().contains(button->geometry()));
        QVERIFY(button->width() >= button->minimumWidth());
        QVERIFY(button->height() >= button->minimumHeight());
        QTRY_VERIFY(button->isEnabled());
    }
    QVERIFY(visible > 0 && visible <= pins);
    for (const auto *name :
         { "graphChapterCell", "graphBookCell", "graphSessionCell", "chapterBars" }) {
        auto *widget = fixture.widget(name);
        QTRY_VERIFY2_WITH_TIMEOUT(widget && widget->isVisible(), name, 10000);
        QVERIFY(stats->rect().contains(QRect(widget->mapTo(stats, QPoint()), widget->size())));
    }
}

void checkResourceFolders(int preset, bool dark)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    QStringList labels{ {}, {}, {} };
    int requested = -1, cleared = -1;
    start->setResourceFolders([&labels] { return labels; },
                              [&](int kind, bool clear) {
                                  if (clear) {
                                      cleared = kind;
                                      labels[kind].clear();
                                  } else {
                                      requested = kind;
                                  }
                              });
    start->showLibrary();
    auto *view = start->library();
    QTRY_COMPARE(view->size(), librarySize(preset));
    const auto name = screenshotVariant(preset, dark);
    const auto visible = [view](const QString &name) -> QWidget * {
        for (auto *widget : view->findChildren<QWidget *>(name))
            if (widget->isVisible())
                return widget;
        return nullptr;
    };
    const auto close = [&] {
        auto *button = visible("libraryResourceFoldersClose");
        QVERIFY(button);
        static_cast<QPushButton *>(button)->click();
    };
    const auto captures = [&](const QString &scene) {
        for (int page = 1; page < 10; ++page) {
            QCoreApplication::processEvents();
            QVERIFY(capture(fixture,
                            name + '-' + scene
                                    + (page == 1 ? QString() : '-' + QString::number(page))));
            auto *next = visible("libraryResourceFoldersNext");
            if (!next || !next->isEnabled())
                return;
            static_cast<QPushButton *>(next)->click();
        }
        QFAIL("Resource folder modal did not finish paging");
    };
    const auto openFolders = [&] {
        view->findChild<QPushButton *>("libraryMore")->click();
        view->findChild<QPushButton *>("libraryMoreResourceFolders")->click();
        auto *title = qobject_cast<QLabel *>(visible("modalTitle"));
        QVERIFY(title);
        QCOMPARE(title->text(), strings::get("library.resource_folders"));
    };
    const auto reveal = [&](const QString &objectName) {
        for (int i = 0; i < 4; ++i) {
            auto *widget = visible(objectName);
            if (widget && widget->isVisible())
                return widget;
            auto *next = static_cast<QPushButton *>(visible("libraryResourceFoldersNext"));
            if (!next || !next->isVisible() || !next->isEnabled())
                break;
            next->click();
        }
        return static_cast<QWidget *>(nullptr);
    };
    view->findChild<QPushButton *>("libraryMore")->click();
    QVERIFY(view->findChild<QPushButton *>("libraryMoreResourceFolders"));
    QVERIFY(capture(fixture, name + "-library-resource-options"));
    view->findChild<QPushButton *>("libraryMoreResourceFolders")->click();
    captures("library-resource-folders");
    close();
    for (int kind = 0; kind < 3; ++kind) {
        openFolders();
        auto *row = reveal(QString("libraryResourceFolder%1").arg(kind));
        QVERIFY(row);
        static_cast<QPushButton *>(row)->click();
        QCOMPARE(requested, kind);
        labels[kind] = QStringList{ "Dictionaries on SD card", "Reading fonts",
                                    "My bookmark icons" }[kind];
        QVERIFY(!fixture.window.readerWindow());
    }
    openFolders();
    captures("library-resource-folders-selected");
    close();
    for (int kind = 0; kind < 3; ++kind) {
        openFolders();
        auto *clear = reveal(QString("libraryResourceFolderClear%1").arg(kind));
        QVERIFY(clear);
        static_cast<QPushButton *>(clear)->click();
        QCOMPARE(cleared, kind);
        QVERIFY(labels[kind].isEmpty());
        close();
    }
}

void checkCustomPinnedBookmarks(int preset, bool dark)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QVERIFY(QDir().mkpath(fixture.paths.customPins()));
    QFile catFile(QStringLiteral(KOBALT_SOURCE_ROOT) + "/tests/fixtures/custom-pins/cat.svg");
    QVERIFY(catFile.open(QIODevice::ReadOnly));
    const auto cat = catFile.readAll();
    QVERIFY(!storage::customPinMask(cat).isNull());
    QFile file(fixture.paths.customPins() + "/cat.svg");
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(cat), qint64(cat.size()));
    file.close();
    for (int i = 0; i < 7; ++i) {
        QFile bad(fixture.paths.customPins() + QString("/unsupported-export-%1.svg").arg(i));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        QCOMPARE(bad.write("not XML"), qint64(7));
    }
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    fixBookmarkDates(fixture);
    opened.clear();
    const auto original = fixture.stored("bookmarks.json", "bookmarks").first().toObject();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinEditor"));
    QTRY_VERIFY(fixture.visible("pinIcon_custom:cat.svg"));
    QVERIFY(!fixture.widget("pinIconsPrevious")->isEnabled());
    QVERIFY(fixture.visible("pinIcon_map"));
    auto *iconGrid = fixture.widget("pinIconGrid");
    QVERIFY(fixture.widget("pinIcon_custom:cat.svg")->mapTo(iconGrid, QPoint()).x()
            < fixture.widget("pinIcon_map")->mapTo(iconGrid, QPoint()).x());
    auto *input = qobject_cast<QLineEdit *>(fixture.widget("pinName"));
    QVERIFY(input);
    input->setText("Cat");
    QVERIFY(fixture.press("pinIcon_custom:cat.svg"));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-custom-editor"));
    QVERIFY(!fixture.widget("pinHelp"));
    auto *warning = fixture.widget("pinErrors");
    QVERIFY(warning && warning->isVisible());
    QCOMPARE(warning->geometry().topRight(), QPoint(warning->parentWidget()->width() - 1, 0));
    QVERIFY(fixture.press("pinErrors"));
    QTRY_VERIFY(fixture.visible("pinErrorsPopup"));
    auto *errors = static_cast<ui::ModalOverlay *>(fixture.widget("pinErrorsPopup"));
    auto *editor = static_cast<ui::ModalOverlay *>(fixture.widget("pinEditor"));
    QVERIFY2(!editor->card()->isVisible(), "The pin editor shows around the warning");
    QCOMPARE(errors->card()->width(),
             qMin<int>(ui::metrics::notice::cardWidth,
                       errors->width() - 2 * ui::metrics::notice::sideClearance));
    auto *counter = errors->findChild<QLabel *>("pinErrorsPopupPage");
    auto *rows = errors->card()->rows();
    QSet<QString> checkedPages;
    QStringList shownFiles, expectedFiles;
    for (int i = 0; i < 5; ++i)
        expectedFiles.append(QString("unsupported-export-%1.svg").arg(i));
    capturePages(fixture, name + "-pinned-bookmark-custom-errors", "pinErrorsPopup", 20, [&] {
        const auto page = counter ? counter->text() : QString();
        if (!checkedPages.contains(page)) {
            checkedPages.insert(page);
            for (int i = 0; i < rows->count(); ++i) {
                auto *row = dynamic_cast<ui::ListRow *>(rows->itemAt(i)->widget());
                if (row && row->titleLabel()->isVisible())
                    shownFiles.append(row->titleLabel()->text());
            }
        }
        return true;
    });
    QCOMPARE(shownFiles, expectedFiles);
    // A bookmark refresh can raise the list while its warning is open.
    fixture.widget("bookmarkList")->raise();
    QVERIFY(fixture.press("pinErrorsClose"));
    QTRY_VERIFY(!fixture.visible("pinErrorsPopup"));
    QVERIFY(editor->card()->isVisible());
    auto *reader = fixture.window.readerWindow();
    auto *target = reader->childAt(warning->mapTo(reader, warning->rect().center()));
    QVERIFY2(target == warning || warning->isAncestorOf(target),
             "Closing the warning must return input to the pin editor");
    QCOMPARE(input->text(), QString("Cat"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"))->isChecked());
    auto *catButton = fixture.widget("pinIcon_custom:cat.svg");
    auto *mapButton = fixture.widget("pinIcon_map");
    const QRect catRect(catButton->mapTo(iconGrid, QPoint()), catButton->size());
    const QRect mapRect(mapButton->mapTo(iconGrid, QPoint()), mapButton->size());
    QCOMPARE(mapRect.x() - catRect.right() - 1, int(ui::metrics::control::border));
    const auto gridImage = iconGrid->grab().toImage();
    const auto divider = catButton->palette().color(QPalette::Mid).rgba();
    QCOMPARE(gridImage.pixel(catRect.right() + 1, catRect.center().y()), divider);
    auto *flagButton = fixture.widget("pinIcon_flag");
    const QRect flagRect(flagButton->mapTo(iconGrid, QPoint()), flagButton->size());
    if (flagRect.y() > catRect.y()) {
        QCOMPARE(flagRect.y() - catRect.bottom() - 1, int(ui::metrics::control::border));
        QCOMPARE(gridImage.pixel(catRect.center().x(), catRect.bottom() + 1), divider);
    }
    auto *list = static_cast<BookmarkList *>(fixture.widget("bookmarkList"));
    list->setCustomPinDirectory("~/Library/Application Support/Kobalt/Kobalt/config/custom-pins/");
    QVERIFY(fixture.press("pinErrors"));
    QTRY_VERIFY(fixture.visible("pinErrorsPopup"));
    QVERIFY(fixture.press("pinErrorsHelp"));
    QTRY_VERIFY(fixture.visible("pinHelpPopup"));
    auto *helpText = fixture.widget("pinHelpPopup")->findChild<QLabel *>("modalDescription");
    QVERIFY(helpText);
    QVERIFY(helpText->text().contains(
            "~/Library/Application Support/Kobalt/Kobalt/config/custom-pins/"));
    QVERIFY(!helpText->text().contains(".adds/"));
    QVERIFY(helpText->text().contains("You can add 120 icons"));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-custom-help"));
    QVERIFY(fixture.press("pinHelpClose"));
    QTRY_VERIFY(!fixture.visible("pinHelpPopup"));
    QVERIFY(fixture.visible("pinEditor"));
    QCOMPARE(input->text(), QString("Cat"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"))->isChecked());
    QVERIFY(fixture.press("pinIconsNext"));
    QVERIFY(fixture.press("pinIconsPrevious"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"))->isChecked());
    for (int turn = 0; turn < 3 && !fixture.visible("pinIcon_map"); ++turn)
        QVERIFY(fixture.press("pinIconsNext"));
    QVERIFY(fixture.visible("pinIcon_map"));
    for (int turn = 0; turn < 3 && !fixture.visible("pinIcon_custom:cat.svg"); ++turn)
        QVERIFY(fixture.press("pinIconsPrevious"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"))->isChecked());
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_COMPARE(
            fixture.stored("bookmarks.json", "bookmarks").first().toObject()["icon"].toString(),
            QString("custom:cat.svg"));
    const auto saved = fixture.stored("bookmarks.json", "bookmarks").first().toObject();
    QCOMPARE(saved["position"], original["position"]);
    QCOMPARE(saved["name"].toString(), QString("Cat"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinIcon_custom:cat.svg"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"))->isChecked());
    QVERIFY(fixture.press("pinCancel"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(fixture.visible("pinnedBookmark0")
                && fixture.widget("pinnedBookmark0")->isEnabled());
    QVERIFY(capture(fixture, name + "-pinned-bookmark-custom-shortcut"));
    const auto custom = fixture.widget("pinnedBookmark0")->grab().toImage();
    for (int toggle = 0; toggle < 2; ++toggle) {
        QVERIFY(fixture.press("readingMenuSettings"));
        if (!fixture.visible("settingsDisplayOptions"))
            QVERIFY(fixture.press("settingsDisplay"));
        QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
        QVERIFY(fixture.press("settingsDarkMode"));
        QTRY_COMPARE(fixture.state().value("dark_mode").toBool(), toggle == 0 ? !dark : dark);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("pinnedBookmark0"));
        auto *button = fixture.widget("pinnedBookmark0");
        const bool nextDark = toggle == 0 ? !dark : dark;
        // Theme and frame delivery are asynchronous. Wait for the rendered ink,
        // then check that the shortcut still has opaque paper in both themes.
        const int iconSide = qRound(1.2 * int(ui::metrics::chrome::cellIcon));
        const QPoint inkPoint(button->width() / 2,
                              (button->height() - iconSide) / 2 + qRound(iconSide * 21.0 / 24));
        QTRY_COMPARE(button->grab().toImage().pixelColor(inkPoint),
                     QColor(nextDark ? Qt::white : Qt::black));
        const auto frame = fixture.window.readerWindow()->grab().toImage();
        const auto paper = button->mapTo(fixture.window.readerWindow(),
                                         QPoint(button->width() / 2, ui::px(3)));
        QCOMPARE(frame.pixelColor(paper), QColor(nextDark ? Qt::black : Qt::white));
    }
    QVERIFY(QFile::remove(fixture.paths.customPins() + "/cat.svg"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    // Hybrid can show a disabled pin until it resolves the saved position.
    QTRY_VERIFY(fixture.visible("pinnedBookmark0")
                && fixture.widget("pinnedBookmark0")->isEnabled());
    QVERIFY(custom != fixture.widget("pinnedBookmark0")->grab().toImage());
    QVERIFY(capture(fixture, name + "-pinned-bookmark-custom-missing"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks").first().toObject(), saved);
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinEditor"));
    QTRY_VERIFY(fixture.visible("pinIcon_custom:cat.svg"));
    auto *missing = qobject_cast<QPushButton *>(fixture.widget("pinIcon_custom:cat.svg"));
    QVERIFY(missing->isChecked());
    QVERIFY(missing->accessibleName().contains("cat.svg"));
    QCOMPARE(ui::bookmarkIcon("custom:cat.svg"), ui::ControlIcon::Pin);
    QVERIFY(capture(fixture, name + "-pinned-bookmark-custom-placeholder"));
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks").first().toObject(), saved);
}

void checkPinnedBookmarks(int preset, bool dark)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("bookmarkAddCurrent"));
    QVERIFY(capture(fixture, name + "-bookmark-page-add-menu"));
    QVERIFY(fixture.click(fixture.widget("bookmarkActions"), QPoint(5, 5)));
    QTRY_VERIFY(!fixture.widget("bookmarkActions"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QVERIFY(fixture.press("readingPage"));

    QString firstPosition;
    const auto firstBookmark = [&] {
        for (const auto &value : fixture.stored("bookmarks.json", "bookmarks")) {
            const auto bookmark = value.toObject();
            if (bookmark.value("position").toString() == firstPosition)
                return bookmark;
        }
        return QJsonObject{};
    };
    const auto waitForCount = [&](int expected) {
        int actual = -1;
        const bool ready = QTest::qWaitFor(
                [&] {
                    actual = fixture.state().value("bookmark_count").toInt();
                    return actual == expected;
                },
                5000);
        if (!ready)
            qWarning() << "Expected bookmark count" << expected << "but got" << actual;
        return ready;
    };
    for (int i = 0; i < 9; ++i) {
        // Hybrid can finish a turn before it resolves bookmarks for the new layout.
        // The scrubber clears its marks during the lookup and the reader refuses taps.
        auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
        QVERIFY(scrubber);
        QTRY_COMPARE(scrubber->markedPages().size(), i);
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
        QVERIFY(waitForCount(i + 1));
        QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), i + 1);
        if (i == 0) {
            // The save can finish before Hybrid maps the mark to the new layout.
            QTRY_VERIFY(!fixture.state().value("busy").toBool() && page->bookmarked
                        && scrubber->markedPages().size() == 1);
            QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
            QVERIFY(waitForCount(0));
            QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 0);
            QVERIFY(!fixture.visible("removeBookmark"));
            QTRY_VERIFY(!fixture.state().value("busy").toBool() && !page->bookmarked
                        && scrubber->markedPages().isEmpty());
            QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
            QVERIFY(waitForCount(1));
            QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
            firstPosition = fixture.stored("bookmarks.json", "bookmarks")
                                    .first()
                                    .toObject()["position"]
                                    .toString();
            fixBookmarkDates(fixture);
        }
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        QTRY_VERIFY(fixture.visible("bookmarkList"));
        auto *list = static_cast<BookmarkList *>(fixture.widget("bookmarkList"));
        list->setSortOrder("newest");
        QTRY_VERIFY(fixture.visible("bookmarkMore0"));
        if (i == 1)
            QVERIFY(capture(fixture, name + "-pinned-bookmark-list"));
        if (i == 0) {
            QVERIFY(fixture.press("annotationMore"));
            QTRY_VERIFY(fixture.visible("bookmarkRemoveCurrent"));
            QVERIFY(capture(fixture, name + "-bookmark-page-remove-menu"));
            QVERIFY(fixture.click(fixture.widget("bookmarkActions"), QPoint(5, 5)));
            QTRY_VERIFY(!fixture.widget("bookmarkActions"));
        }
        QVERIFY(fixture.press("bookmarkMore0"));
        QTRY_VERIFY(fixture.visible("bookmarkRowActions"));
        QVERIFY(fixture.widget("bookmarkDelete")->height()
                >= int(ui::metrics::chrome::menuActionHeight));
        QVERIFY(fixture.press("bookmarkPin"));
        if (i == 8) {
            QTRY_VERIFY(fixture.visible("pinLimit"));
            QVERIFY(capture(fixture, name + "-pinned-bookmark-limit"));
            QVERIFY(fixture.press("pinLimitClose"));
            QVERIFY(!fixture.visible("bookmarkRowActions"));
            QVERIFY(fixture.press("bookmarkListClose"));
            break;
        }
        QTRY_VERIFY(fixture.visible("pinEditor"));
        QCOMPARE(labelText(fixture, "modalTitle"), strings::get("bookmarks.pin_title"));
        QVERIFY(fixture.visible("pinHelp"));
        QVERIFY(!fixture.widget("pinErrors"));
        auto *input = qobject_cast<QLineEdit *>(fixture.widget("pinName"));
        QVERIFY(input);
        if (i == 0) {
            input->setText("Cancelled name");
            QVERIFY(fixture.press("pinCancel"));
            QTRY_VERIFY(!fixture.visible("pinEditor"));
            QVERIFY(!fixture.visible("bookmarkRowActions"));
            QVERIFY(fixture.stored("bookmarks.json", "bookmarks")
                            .first()
                            .toObject()["icon"]
                            .toString()
                            .isEmpty());
            QVERIFY(fixture.bookmarkAction("bookmarkPin"));
            QTRY_VERIFY(fixture.visible("pinName"));
            input = qobject_cast<QLineEdit *>(fixture.widget("pinName"));
        }
        input->setText(i == 0 ? "Map" : QString("Reference %1").arg(i + 1));
        const auto token = ui::bookmarkIconNames()[i];
        QVERIFY(!ui::controlIcon(ui::bookmarkIcon(token)).isNull());
        // A short screen shows fewer icons per page.
        const auto iconName = ("pinIcon_" + token).toLatin1();
        for (int turn = 0; turn < 4 && !fixture.visible(iconName.constData()); ++turn)
            QVERIFY(fixture.press("pinIconsNext"));
        QVERIFY(fixture.press(iconName.constData()));
        if (i == 0)
            QVERIFY(capture(fixture, name + "-pinned-bookmark-editor"));
        QVERIFY(fixture.press("pinSave"));
        QTRY_VERIFY(!fixture.visible("pinEditor"));
        QTRY_COMPARE(
                fixture.stored("bookmarks.json", "bookmarks").last().toObject()["icon"].toString(),
                token);
        if (i == 0) {
            QVERIFY(fixture.bookmarkAction("bookmarkDelete"));
            QTRY_VERIFY(fixture.visible("removeBookmark"));
            QVERIFY(qobject_cast<QLabel *>(fixture.widget("removeBookmarkDetail"))
                            ->text()
                            .contains(strings::get("bookmarks.remove_pinned_description")));
            QVERIFY(fixture.press("keepBookmark"));
            QTRY_VERIFY(!fixture.visible("removeBookmark"));
        }
        QVERIFY(fixture.press("bookmarkListClose"));
        QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
        auto *bar = fixture.widget("pinnedBookmarks");
        auto *first = fixture.widget("pinnedBookmark0");
        auto *last = fixture.widget(QString("pinnedBookmark%1").arg(i).toLatin1().constData());
        // A short screen fills a second column; the first column stays the tallest.
        int lowest = 0;
        for (int pin = 0; pin <= i; ++pin) {
            const auto *button =
                    fixture.widget(QString("pinnedBookmark%1").arg(pin).toLatin1().constData());
            if (button->x() == first->x())
                lowest = qMax(lowest, button->y() + button->height());
        }
        QCOMPARE(first->y(), bar->height() - lowest);
        const int cell = first->width() + 2 * ui::px(12);
        const int columnStep = cell + ui::px(16);
        QVERIFY(last->x() >= first->x() && (last->x() - first->x()) % columnStep == 0
                && last->x() + cell <= bar->width() + first->x());
        if (last->x() > first->x()) {
            int firstRows = 0, lastRows = 0;
            for (int pin = 0; pin <= i; ++pin) {
                const auto *button =
                        fixture.widget(QString("pinnedBookmark%1").arg(pin).toLatin1().constData());
                firstRows += button->x() == first->x();
                lastRows += button->x() == last->x();
                QVERIFY(bar->rect().contains(button->geometry()));
            }
            QVERIFY(qAbs(firstRows - lastRows) <= 1);
            QWidget backdrop(fixture.window.readerWindow());
            backdrop.setGeometry(bar->geometry());
            backdrop.setStyleSheet("background:#515151;");
            backdrop.show();
            bar->raise();
            QCoreApplication::processEvents();
            const auto frame = fixture.window.readerWindow()->grab().toImage();
            const QPoint between(first->x() - ui::px(12) + cell + ui::px(8), bar->height() / 2);
            QCOMPARE(frame.pixelColor(bar->pos() + between), QColor("#515151"));
            backdrop.hide();
        }
        QCOMPARE(bar->geometry().right(), fixture.window.readerWindow()->width() - 1 - ui::px(20));
        if (i == 0) {
            QCOMPARE(first->accessibleName(), QString("Map"));
            // Rounded corners must reveal the page, including over images.
            QWidget backdrop(fixture.window.readerWindow());
            backdrop.setGeometry(bar->geometry());
            backdrop.setStyleSheet("background:#515151;");
            backdrop.show();
            bar->raise();
            QCoreApplication::processEvents();
            const auto frame = fixture.window.readerWindow()->grab().toImage();
            QCOMPARE(frame.pixelColor(bar->pos() + QPoint(2, 2)), QColor("#515151"));
            const QPoint inside(first->x() - ui::px(6), first->geometry().center().y());
            QCOMPARE(frame.pixelColor(bar->pos() + inside), QColor(dark ? Qt::black : Qt::white));
            QVERIFY(capture(fixture, name + "-pinned-bookmark-background"));
            backdrop.hide();
            // A transparent style sheet can replace the palette brush after a theme change.
            // Check both transitions, then leave the original theme for the remaining cases.
            for (int toggle = 0; toggle < 2; ++toggle) {
                QVERIFY(fixture.press("readingMenuSettings"));
                if (!fixture.visible("settingsDisplayOptions"))
                    QVERIFY(fixture.press("settingsDisplay"));
                QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
                QVERIFY(fixture.press("settingsDarkMode"));
                const bool nextDark = toggle == 0 ? !dark : dark;
                QTRY_COMPARE(fixture.state().value("dark_mode").toBool(), nextDark);
                QTRY_VERIFY(!fixture.state().value("busy").toBool());
                QVERIFY(fixture.press("settingsClose"));
                QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
                QVERIFY(fixture.press("readingPage"));
                QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
                backdrop.show();
                bar->raise();
                QCoreApplication::processEvents();
                const auto themedFrame = fixture.window.readerWindow()->grab().toImage();
                QCOMPARE(themedFrame.pixelColor(bar->pos() + inside),
                         QColor(nextDark ? Qt::black : Qt::white));
                QCOMPARE(themedFrame.pixelColor(bar->pos() + QPoint(2, 2)), QColor("#515151"));
                backdrop.hide();
            }

            QVERIFY(capture(fixture, name + "-pinned-bookmark-single"));
        }
        if (i == 0 || i == 7) {
            QVERIFY(fixture.press("navigationStats"));
            QTRY_VERIFY(fixture.visible("chapterGraph"));
            checkStatsPins(fixture, i + 1);
            if (i == 0 && captureDirectory.isEmpty()) {
                QVERIFY(fixture.press(fixture.visible("graphActivity") ? "graphActivity"
                                                                       : "graphActivityCell"));
                QTRY_VERIFY(fixture.visible("activityWelcome"));
                QVERIFY(!fixture.visible("pinnedBookmarks"));
                QVERIFY(fixture.press("activityWelcomeClose"));
                QTRY_VERIFY(fixture.widget("activityBooksTab")->isEnabled());
                QVERIFY(fixture.press("activityBooksTab"));
                QVERIFY(!fixture.visible("pinnedBookmarks"));
                QVERIFY(fixture.press("activityClose"));
                checkStatsPins(fixture, i + 1);
            }
            if (captureDirectory.isEmpty()) {
                auto *mode = qobject_cast<QPushButton *>(fixture.widget("graphMode"));
                QVERIFY(mode);
                const bool compact =
                        (mode->accessibleName() == strings::get("chapter_graph.show_wider_bars"));
                for (int toggle = 0; toggle < 2; ++toggle) {
                    QVERIFY(fixture.press("graphMode"));
                    QTRY_VERIFY(mode->isEnabled());
                    QCOMPARE((mode->accessibleName()
                              == strings::get("chapter_graph.show_wider_bars")),
                             toggle == 0 ? !compact : compact);
                    checkStatsPins(fixture, i + 1);
                }
            }
            QVERIFY(capture(fixture,
                            name
                                    + (i == 0 ? "-pinned-bookmark-stats-single"
                                              : "-pinned-bookmark-stats-eight")));
            QVERIFY(fixture.press("navigationStats"));
            QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
            QCOMPARE(bar->geometry().right(),
                     fixture.window.readerWindow()->width() - 1 - ui::px(20));
        }
        const int navigationTop = fixture.widget("navigationText")
                                          ->mapTo(fixture.window.readerWindow(), QPoint())
                                          .y();
        QVERIFY2(bar->geometry().bottom() < navigationTop,
                 "Bookmark shortcuts overlap the navigation tabs");
        if (i == 3)
            QVERIFY(capture(fixture, name + "-pinned-bookmark-four"));
        if (i == 7)
            QVERIFY(capture(fixture, name + "-pinned-bookmark-eight"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(!fixture.visible("pinnedBookmarks"));
        advanceIntoBody(fixture);
    }
    const auto waitForPosition = [&](const QJsonValue &destination, int timeout = 5000) {
        QJsonObject state;
        const bool ready = QTest::qWaitFor(
                [&] {
                    state = fixture.state();
                    return !state.value("busy").toBool() && state.value("position") == destination;
                },
                timeout);
        if (!ready)
            qWarning() << "Expected idle reader at" << destination << "but got"
                       << state.value("position") << "busy" << state.value("busy");
        return ready;
    };
    const auto readingOrigin = fixture.state().value("position");
    QVERIFY(fixture.press("pinnedBookmark0"));
    QVERIFY(waitForPosition(firstPosition));
    for (int shortcut : { 2, 4 }) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
        // Hybrid can still be resolving the pins in the new layout.
        const auto name = QString("pinnedBookmark%1").arg(shortcut).toLatin1();
        QTRY_VERIFY(fixture.visible(name.constData())
                    && fixture.widget(name.constData())->isEnabled());
        const auto destination =
                fixture.widget(name.constData())->property("bookmark_position").toString();
        QVERIFY(fixture.press(name.constData()));
        QVERIFY(waitForPosition(destination));
    }
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QVERIFY(waitForPosition(readingOrigin));
    advanceIntoBody(fixture);
    const auto nextOrigin = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
    QVERIFY(fixture.press("pinnedBookmark0"));
    QVERIFY(waitForPosition(firstPosition));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QVERIFY(waitForPosition(nextOrigin));

    QVERIFY(!fixture.visible("pinnedBookmarks"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    // Persist a creation order opposite to book order before reopening.
    const auto current = fixture.state();
    BookmarkStore reordered(fixture.paths.annotations(), current.value("book").toString(),
                            current.value("fingerprint").toString().toLatin1(), "Fixture",
                            fixture.paths.database());
    QVERIFY(reordered.load());
    auto entries = reordered.bookmarks();
    QStringList orderedPins;
    for (const auto &entry : entries)
        if (entry.pinned())
            orderedPins.append(entry.position);
    std::reverse(entries.begin(), entries.end());
    reordered.setBookmarks(entries);
    QVERIFY(reordered.save());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3); // Includes the fixed-date reopening.
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("pinnedBookmark7"));
    for (int i = 0; i < orderedPins.size(); ++i)
        QTRY_COMPARE(fixture.widget(QString("pinnedBookmark%1").arg(i).toLatin1().constData())
                             ->property("bookmark_position")
                             .toString(),
                     orderedPins[i]);

    QVERIFY(fixture.press("readingMenuBookmarks"));
    auto *list = static_cast<BookmarkList *>(fixture.widget("bookmarkList"));
    list->setSortOrder("position");
    QVERIFY(fixture.press("bookmarkMore0"));
    QTRY_VERIFY(fixture.visible("bookmarkPin"));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-actions"));
    QVERIFY(fixture.press("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinName"));
    QVERIFY(!fixture.widget("pinRemove"));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-edit"));
    qobject_cast<QLineEdit *>(fixture.widget("pinName"))
            ->setText(QString::fromUtf8("Carte 日本語"));
    // A pending bookmark refresh may raise the list behind an open editor.
    list->raise();
    QCoreApplication::processEvents();
    auto *icon = fixture.widget("pinIcon_compass");
    auto *reader = fixture.window.readerWindow();
    QCOMPARE(reader->childAt(icon->mapTo(reader, icon->rect().center())), icon);
    QVERIFY(fixture.press("pinIcon_compass"));
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_COMPARE(firstBookmark().value("name").toString(), QString::fromUtf8("Carte 日本語"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinIconsNext"));
    auto *pinKeyboard = fixture.widget("pinEditor")->findChild<QWidget *>("widgetKeyboard");
    QVERIFY(pinKeyboard && !pinKeyboard->isVisible());
    QVERIFY(!fixture.widget("pinIconsPrevious")->isEnabled());
    // Four pages of twelve icons; a short screen shows six per page.
    const int iconPages = preset == 5 ? 8 : 4;
    for (int iconPage = 2; iconPage <= iconPages; ++iconPage) {
        QVERIFY(fixture.press("pinIconsNext"));
        QTRY_COMPARE(qobject_cast<QLabel *>(fixture.widget("pinIconsPage"))->text(),
                     strings::get("navigation.page_count").arg(iconPage).arg(iconPages));
        // Every profile has cards for pages 2 to 4; the short screen's later pages are only checked.
        if (iconPage <= 4)
            QVERIFY(capture(fixture,
                            name + QString("-pinned-bookmark-icons-page%1").arg(iconPage)));
    }
    QVERIFY(fixture.visible("pinIcon_diamond"));
    QVERIFY(!fixture.widget("pinIconsNext")->isEnabled());
    QVERIFY(fixture.press("pinIcon_diamond"));
    QVERIFY(fixture.press("pinIconsPrevious"));
    QVERIFY(fixture.press("pinIconsNext"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_diamond"))->isChecked());
    auto *nameInput = fixture.widget("pinName");
    QCOMPARE(reader->childAt(nameInput->mapTo(reader, nameInput->rect().center())), nameInput);
    QVERIFY(fixture.press("pinName"));
    QTRY_VERIFY(pinKeyboard->isVisible());
    QTRY_VERIFY(!fixture.visible("pinIconSection"));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-name"));
    QVERIFY(fixture.click(pinKeyboard->findChild<QPushButton *>("widgetKeyboardDone")));
    QTRY_VERIFY(!pinKeyboard->isVisible());
    QTRY_VERIFY(fixture.visible("pinIcon_diamond"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_diamond"))->isChecked());
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_COMPARE(firstBookmark().value("icon").toString(), QString("diamond"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinIcon_diamond"));
    QVERIFY(qobject_cast<QPushButton *>(fixture.widget("pinIcon_diamond"))->isChecked());
    QVERIFY(fixture.press("pinIconsPrevious"));
    QVERIFY(fixture.press("pinCancel"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QCOMPARE(firstBookmark().value("icon").toString(), QString("diamond"));

    const auto beforeUnpin = fixture.stored("bookmarks.json", "bookmarks");
    auto afterUnpin = beforeUnpin;
    for (int i = 0; i < afterUnpin.size(); ++i) {
        auto entry = afterUnpin[i].toObject();
        if (entry["position"].toString() != firstPosition)
            continue;
        entry.remove("name");
        entry.remove("icon");
        afterUnpin[i] = entry;
    }
    QVERIFY(fixture.bookmarkAction("bookmarkUnpin"));
    QTRY_VERIFY(!fixture.visible("bookmarkRowActions"));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks"), afterUnpin);
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(fixture.visible("pinnedBookmark6"));
    QVERIFY(!fixture.visible("pinnedBookmark7"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 4);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks"), afterUnpin);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("pinnedBookmark6"));
    QTRY_VERIFY(fixture.widget("pinnedBookmark6")->isEnabled());
    QVERIFY(!fixture.visible("pinnedBookmark7"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    // The first bookmark has a fixed older date even before page estimates settle.
    static_cast<BookmarkList *>(fixture.widget("bookmarkList"))->setSortOrder("oldest");
    QVERIFY(fixture.press("bookmarkMore0"));
    QTRY_VERIFY(fixture.visible("bookmarkPin"));
    QCOMPARE(qobject_cast<QPushButton *>(fixture.widget("bookmarkPin"))->text(),
             strings::get("bookmarks.pin"));
    QVERIFY(!fixture.widget("bookmarkUnpin"));
    QVERIFY(fixture.press("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinName"));
    qobject_cast<QLineEdit *>(fixture.widget("pinName"))->setText("Map");
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_COMPARE(firstBookmark().value("name").toString(), QString("Map"));
    QVERIFY(!firstBookmark().value("icon").toString().isEmpty());

    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(fixture.visible("pinnedBookmarks"));
    const auto repinnedShortcut = [&]() -> QWidget * {
        for (int i = 0; i < BookmarkStore::maxPins; ++i) {
            auto *button =
                    fixture.widget(QString("pinnedBookmark%1").arg(i).toLatin1().constData());
            if (button && button->isVisible() && button->isEnabled()
                && button->property("bookmark_position").toString() == firstPosition)
                return button;
        }
        return nullptr;
    };
    QTRY_VERIFY(repinnedShortcut());
    QVERIFY(fixture.click(repinnedShortcut()));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position").toString(), firstPosition);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QTRY_VERIFY(page->bookmarked);
    const auto beforeRemoval = fixture.stored("bookmarks.json", "bookmarks");
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.visible("removeBookmark"));
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("removeBookmarkPrompt"))->text(),
             strings::get("bookmarks.remove_pinned_prompt"));
    QVERIFY(qobject_cast<QLabel *>(fixture.widget("removeBookmarkDetail"))
                    ->text()
                    .contains(strings::get("bookmarks.remove_pinned_description")));
    QVERIFY(capture(fixture, name + "-pinned-bookmark-remove"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks"), beforeRemoval);
    QVERIFY(fixture.press("keepBookmark"));
    QTRY_VERIFY(!fixture.visible("removeBookmark"));
    QVERIFY(page->bookmarked);
    QVERIFY(!fixture.visible("bookmarkList"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks"), beforeRemoval);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.visible("removeBookmark"));
    QVERIFY(fixture.press("confirmRemoveBookmark"));
    QTRY_VERIFY(!fixture.visible("removeBookmark"));
    QTRY_VERIFY(!page->bookmarked);
    QVERIFY(!fixture.visible("bookmarkList"));
    auto remaining = beforeRemoval;
    for (int i = 0; i < remaining.size(); ++i)
        if (remaining[i].toObject()["position"].toString() == firstPosition) {
            remaining.removeAt(i);
            break;
        }
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks"), remaining);

    // Recreate the reader with Stats saved as the default, rather than
    // relying only on a tab switch in an already initialized reader.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_menu_view"] = "stats";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    const int openingCount = opened.count();
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), openingCount + 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    checkStatsPins(fixture, 7);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.widget("pinnedBookmark0")->isEnabled(), 10000);
    const auto statsOrigin = fixture.state().value("position");
    const auto destination = fixture.widget("pinnedBookmark0")->property("bookmark_position");
    QVERIFY(fixture.press("pinnedBookmark0"));
    QVERIFY(waitForPosition(destination.toString(), 30000));
    QVERIFY(!fixture.visible("pinnedBookmarks"));
    QVERIFY(fixture.press("readingPage"));
    checkStatsPins(fixture, 7);
    QTRY_VERIFY(fixture.visible("navigationLinkReturn"));
    QVERIFY(fixture.visible("navigationLinkStay"));
    QVERIFY(fixture.widget("chapterGraph")->geometry().bottom()
            < fixture.widget("bottomNavigation")->y());
    // After reopening the book, the pins can be ready before the word count.
    if (!captureDirectory.isEmpty())
        QTRY_VERIFY_WITH_TIMEOUT(!labelText(fixture, "graphBookWords").isEmpty(), 10000);
    QVERIFY(capture(fixture, name + "-pinned-bookmark-stats-default"));
    if (preset == 1)
        QVERIFY(fixture.visible("pinnedBookmark1"));
    if (fixture.visible("pinnedBookmark1")) {
        const auto second = fixture.widget("pinnedBookmark1")->property("bookmark_position");
        QVERIFY(fixture.press("pinnedBookmark1"));
        QVERIFY(waitForPosition(second.toString()));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationLinkReturn"));
    }
    QVERIFY(fixture.press("navigationLinkReturn"));
    QVERIFY(waitForPosition(statsOrigin));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QVERIFY(!fixture.visible("navigationLinkReturn"));
    // The graph can appear before Hybrid resolves the pin's page after Return.
    QTRY_VERIFY(fixture.visible("pinnedBookmark0")
                && fixture.widget("pinnedBookmark0")->isEnabled());
    QVERIFY(fixture.press("pinnedBookmark0"));
    QVERIFY(waitForPosition(destination.toString()));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLinkStay"));
    QVERIFY(fixture.press("navigationLinkStay"));
    QTRY_VERIFY(!fixture.visible("navigationLinkReturn"));
    QVERIFY(fixture.visible("chapterGraph"));
    QCOMPARE(fixture.state().value("position").toString(), destination.toString());
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("pageScrubber"));
    QVERIFY(!fixture.visible("pinnedBookmarks"));
    auto *scrubber = static_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QTRY_VERIFY(scrubber->previewReady());
    // The default view has no tab; closing Navigate restores Stats.
    QVERIFY(fixture.press("navigationSeek"));
    checkStatsPins(fixture, 7);
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmarkList"));
    QVERIFY(!fixture.visible("pinnedBookmarks"));
    QVERIFY(fixture.press("bookmarkListClose"));
    checkStatsPins(fixture, 7);
    // Rotation runs through resize/reflow with a previously narrowed Stats
    // panel. Returning must not retain the other orientation's pin capacity.
    const int rotated = preset == 3 ? 5 : preset == 5 ? 3 : preset == 4 ? 1 : 4;
    selectPreview(fixture, rotated);
    QTRY_COMPARE(fixture.window.readerWindow()->size(), screenshotSize(rotated));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    checkStatsPins(fixture, 7);
    selectPreview(fixture, preset);
    QTRY_COMPARE(fixture.window.readerWindow()->size(), screenshotSize(preset));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    checkStatsPins(fixture, 7);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("default_menu_view").toString(),
             QString("stats"));
}
} // namespace desktop_tests
