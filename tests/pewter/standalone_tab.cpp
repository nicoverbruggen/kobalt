#include "hosts/kobo/common/nickel_controller.h"
#include "hosts/kobo/common/standalone_entry.h"
#ifndef Q_MOC_RUN
#  include "app/library/library_view.h"
#  include "tests/support/reader_inputs.h"
#  include "support/main_thread.h"
#  include "storage/reader_storage.h"
#  include "hosts/kobo/common/library_session.h"
#  include "hosts/kobo/common/nickel_page.h"
#  include "hosts/kobo/common/reader_host_services.h"
#  include "hosts/standalone/start_screen.h"
#endif
#include <QAbstractButton>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QStringList>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>

// Fake Nickel navigation classes under the names and signatures that
// standalone_entry.cpp resolves. The executable exports them (ENABLE_EXPORTS).
namespace {
QStringList calls;
} // namespace

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Nickel's status bar: a child of its window that lies over the top of the
// page stack.
class StatusBarView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};
#endif

// NativeLifecycle treats an unavailable power API as suspended, which
// correctly prevents the reader from taking page turns on a sleeping Kobo.
class N3PowerWorkflowManager
{
public:
    static N3PowerWorkflowManager *sharedInstance();
    bool sleeping() const;
    bool sleepViewVisible() const;
    bool pinCodeInputDialogVisible() const;

    bool asleep = false;
};

N3PowerWorkflowManager *N3PowerWorkflowManager::sharedInstance()
{
    static N3PowerWorkflowManager power;
    return &power;
}

bool N3PowerWorkflowManager::sleeping() const
{
    return asleep;
}

bool N3PowerWorkflowManager::sleepViewVisible() const
{
    return asleep;
}

bool N3PowerWorkflowManager::pinCodeInputDialogVisible() const
{
    return false;
}

class MainNavView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class MainNavButton : public QWidget
{
    Q_OBJECT
public:
    explicit MainNavButton(QWidget *parent);
    void setText(const QString &text);
    void setActive(bool active);
signals:
    void tapped();
};

// Nickel's button has an icon label named pixmap and a text label named label.
MainNavButton::MainNavButton(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    auto *icon = new QLabel(this);
    icon->setObjectName("pixmap");
    auto *label = new QLabel(this);
    label->setObjectName("label");
    column->addWidget(icon);
    column->addWidget(label);
}

void MainNavButton::setText(const QString &text)
{
    calls << QStringLiteral("setText(%1)").arg(text);
    findChild<QLabel *>("label")->setText(text);
}

void MainNavButton::setActive(bool active)
{
    calls << QStringLiteral("%1.setActive(%2)").arg(objectName()).arg(int(active));
}

// Nickel's view stack, as far as the tab uses it: push loads a controller's
// view and shows it as the current page, pop removes and deletes it and
// shows the page before. See doc/nickel-views.md.
class MainWindowController
{
public:
    static MainWindowController *sharedInstance();
    void push(AbstractController *controller, bool flag);
    void pop(AbstractController *controller);

    QWidget *currentView() const;
    QStackedWidget *pages = nullptr;
    QList<AbstractController *> controllers;
    QList<QWidget *> history;
};

MainWindowController *MainWindowController::sharedInstance()
{
    static MainWindowController controller;
    return &controller;
}

QWidget *MainWindowController::currentView() const
{
    return pages->currentWidget();
}

namespace {
QWidget *loadedView(AbstractController *controller)
{
    struct Access : AbstractController
    {
        static QWidget *viewOf(AbstractController *controller)
        {
            return static_cast<Access *>(controller)->view;
        }
    };

    if (!Access::viewOf(controller))
        controller->loadView();
    QWidget *view = Access::viewOf(controller);
    if (auto *object = dynamic_cast<QObject *>(controller))
        object->setParent(view);
    return view;
}
} // namespace

void MainWindowController::push(AbstractController *controller, bool)
{
    QWidget *view = loadedView(controller);
    calls << QStringLiteral("push(%1, section %2, status bar %3%4%5)")
                     .arg(view->objectName())
                     .arg(controller->navSection())
                     .arg(int(view->property("showTitle").toBool()))
                     .arg(int(view->property("showIndicators").toBool()))
                     .arg(int(view->property("showStatusBottomLine").toBool()));
    history.append(pages->currentWidget());
    controllers.append(controller);
    pages->addWidget(view);
    pages->setCurrentWidget(view);
    controller->viewWillAppear();
}

void MainWindowController::pop(AbstractController *controller)
{
    QWidget *view = loadedView(controller);
    calls << QStringLiteral("pop(%1)").arg(view->objectName());
    controller->viewWillDisappear();
    controller->viewWillBeDestroyed();
    controllers.removeOne(controller);
    if (!history.isEmpty())
        pages->setCurrentWidget(history.takeLast());
    pages->removeWidget(view);
    view->hide();
    view->deleteLater();
}

namespace {
int failures = 0;

void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

} // namespace

// The production archive reaches the display hooks through the Library that
// the tab opens. This test never installs hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    check(false, "the tab test attempted to install a loader hook");
    return nullptr;
}

namespace {
void require(bool condition, const char *message)
{
    if (!condition) {
        check(false, message);
        std::fflush(stderr);
        std::_Exit(EXIT_FAILURE);
    }
}

template <typename Predicate>
void waitFor(Predicate ready, const char *message)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready()) {
        require(timer.elapsed() < 30000, message);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
    }
}

// Without a power manager the restart fails. The reader reloads the saved
// choice as soon as the failure callback runs.
void checkRestartRefused()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "temporary restart profile");
    const auto path = directory.path() + "/config.json";
    QJsonObject config;
    config["enabled"] = false;
    for (bool previous : { false, true }) {
        config["standalone_mode"] = previous;
        require(storage::writeJson(path, config), "seed Standalone choice");
        bool complete = false;
        standalone::saveInBackgroundAt(path, !previous, [&](bool ok) {
            check(!ok && QThread::currentThread() == qApp->thread(),
                  "restart refusal reaches the UI thread");
            check(storage::readJson(path) == config,
                  "the reader sees the restored choice on failure");
            complete = true;
        });
        require(QThreadPool::globalInstance()->waitForDone(10000), "write the requested choice");
        require(storage::readJson(path).value("standalone_mode").toBool(previous) != previous,
                "the requested choice reached disk before restart");
        QCoreApplication::sendPostedEvents(qApp, QEvent::MetaCall);
        check(!complete, "the restart refusal waits for the rollback worker");
        waitFor([&] { return complete; }, "finish Standalone rollback");
    }
}

void checkLibrary(const QString &fixtures, bool usb)
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "temporary Standalone profile");
    storage::Paths paths;
    paths.directory = directory.path() + "/profile";
    require(QDir().mkpath(paths.directory), "create the Standalone profile");
    // Hybrid's initial estimate can change at the same anchor. Use a
    // complete page count to compare the reader, checkpoint and Library.
    {
        mainthread::AllowBlocking allow("pewter: seed the temporary profile");
        QJsonObject preferences;
        preferences["schema"] = 1;
        preferences["rendering_mode"] = QStringLiteral("accurate");
        require(storage::writePreferences(paths.preferences(), preferences), "set Accurate mode");
    }
    const QString root = directory.path() + "/books";
    const QString first = root + "/first.kepub.epub";
    const QString second = root + "/second.kepub.epub";
    require(QDir().mkpath(root) && QFile::copy(fixtures + "/kobalt-benchmark.kepub.epub", first)
                    && QFile::copy(fixtures + "/trevelyans-type-tester.kepub.epub", second),
            "copy the two Standalone books");
    require(test::readerAssets().available(), "staged Standalone reader assets");
    nickel::LibrarySession session(paths, test::readerFonts(), test::readerPlaceholder(),
                                   nickel::readerHostServices, root);
    nickel::NickelPage page;
    auto *panel = MainWindowController::sharedInstance()->currentView();
    bool exited = false;
    QObject::connect(&session, &nickel::LibrarySession::exited, &session, [&] {
        exited = true;
        page.pop();
    });
    require(page.push(&session, {}), "push the Library over the tab panel");
    auto *start = session.findChild<standalone::StartScreen *>();
    require(start && start->library(), "Standalone Library screen");
    const auto identity = [](const QString &path) { return "file://" + path; };
    const auto percent = [&](const QString &path) {
        QString title, author;
        int progress = 0;
        return session.bookDetails(identity(path), &title, &author, &progress) ? progress : -1;
    };
    waitFor(
            [&] {
                return start->isVisible() && !start->library()->isScanning() && percent(first) >= 0
                        && percent(second) >= 0;
            },
            "scan both Standalone books");
    const auto reading = [&](const QString &path) {
        if (session.idle() && start->library()->findChild<QWidget *>("libraryNoticeOk")) {
            for (auto *label : start->library()->findChildren<QLabel *>())
                if (label->isVisible() && !label->text().isEmpty())
                    qWarning() << label->text();
            require(false, "Standalone opening failed");
        }
        return session.reading() && session.bookIdentity() == identity(path)
                && session.reader()->readyForPresentation()
                && !session.reader()->automation().busy();
    };
    start->library()->openBook(first);
    waitFor([&] { return reading(first); }, "present the first book");
    const auto state = [&] { return session.reader()->automation().inspect(); };
    require(!state().contains("book_fraction"), "the reader has an accurate page count");
    require(!nickel::readerHostServices().lifecycle.suspended(), "Nickel accepts reader input");
    // The cover and front matter can all report zero percent. Wait for each
    // new position before turning again, up to the start of the main text.
    auto position = state().value("position").toString();
    int savedPercent = 0;
    for (int turn = 0; turn < 12 && savedPercent == 0; ++turn) {
        if (turn == 0)
            session.reader()->pageButton(1);
        else
            session.reader()->automation().scriptedPageButton(1);
        waitFor(
                [&] {
                    if (!reading(first))
                        return false;
                    const auto next = state().value("position").toString();
                    return !next.isEmpty() && next != position;
                },
                "advance to the next page of the first book");
        const auto report = state();
        position = report.value("position").toString();
        savedPercent = report.value("percent").toInt();
    }
    require(savedPercent > 0, "reach nonzero reading progress past the cover");

    const auto checkCheckpoint = [&] {
        mainthread::AllowBlocking allow("pewter: inspect closed book");
        const auto stored = storage::readBookState(paths, identity(first)).object;
        check(stored.value("book").toString() == identity(first)
                      && stored.value("position").toString() == position
                      && stored.value("percent").toInt() == savedPercent,
              "the checkpoint preserves identity, position and progress");
    };
    if (usb) {
        bool finished = false;
        session.finish(
                [&] {
                    page.pop();
                    finished = true;
                },
                nickel::LibrarySession::CloseReason::Usb);
        waitFor([&] { return finished; }, "finish the Standalone reader for USB");
        checkCheckpoint();
        check(!exited && session.idle() && !page.content() && percent(first) == savedPercent
                      && MainWindowController::sharedInstance()->currentView() == panel,
              "USB closes the reader and saves progress before returning the page");
        return;
    }

    N3PowerWorkflowManager::sharedInstance()->asleep = true;
    session.sleep();
    session.sleepViewReady();
    check(session.sleeping() && session.reader()->asleep(), "the active book sleeps");
    N3PowerWorkflowManager::sharedInstance()->asleep = false;
    session.prepareWake();
    session.wake();
    waitFor([&] { return reading(first) && !session.reader()->asleep(); }, "wake the same book");
    check(!session.sleeping() && state().value("position").toString() == position,
          "wake preserves the page");

    // The Library returns before the engine drains. Choose the next book at
    // window destruction so this exercises the pending opening on both SDKs.
    QObject::connect(session.reader(), &QObject::destroyed, &session, [&] {
        require(start->isVisible() && !session.idle(), "the Library returns before the drain");
        start->library()->openBook(second);
    });
    session.reader()->close();
    waitFor([&] { return reading(second); }, "open the queued second book");
    check(percent(first) == savedPercent, "the switch updates the first Library entry");
    check(page.shown() && !start->isVisible(), "the second book stays in the same Nickel page");
    session.reader()->close();
    waitFor([&] { return session.idle() && start->isVisible(); }, "return from the second book");
    checkCheckpoint();
    start->library()->openBook(first);
    waitFor([&] { return reading(first); }, "reopen the first book");
    check(state().value("position").toString() == position
                  && state().value("percent").toInt() == savedPercent,
          "restore the first book's position and progress");
    session.reader()->close();
    waitFor([&] { return session.idle() && start->isVisible(); }, "return to the Library");

    auto *view = start->library();
    auto *more = view->findChild<QAbstractButton *>("libraryMore");
    require(more && more->isVisible(), "Library More button");
    more->click();
    auto *exit = view->findChild<QAbstractButton *>("libraryMoreExit");
    require(exit && exit->isVisible(), "Library Exit Kobalt action");
    exit->click();
    waitFor([&] { return exited; }, "finish the Library session");
    check(session.idle() && !page.content()
                  && MainWindowController::sharedInstance()->currentView() == panel
                  && panel->isVisible(),
          "Exit Kobalt returns to the tab panel");
}

MainNavButton *button(QWidget *parent, QHBoxLayout *row, const char *name)
{
    auto *created = new MainNavButton(parent);
    created->setObjectName(name);
    row->addWidget(created, 1);
    return created;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkRestartRefused();
    // Nickel's main window on firmware 4: a content widget holds the page
    // stack and, below it, the navigation bar.
    QWidget window;
    window.setObjectName("MainWindow");
    window.resize(1072, 1448);
    auto *windowColumn = new QVBoxLayout(&window);
    windowColumn->setContentsMargins(0, 0, 0, 0);
    auto *content = new QWidget(&window);
    windowColumn->addWidget(content);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 0);
    auto *pages = new QStackedWidget(content);
    auto *home = new QWidget(pages);
    home->setObjectName("HomePageView");
    home->setProperty("showTitle", false);
    home->setProperty("showIndicators", true);
    home->setProperty("showStatusBottomLine", true);
    pages->addWidget(home);
    auto *otherPage = new QWidget(pages);
    otherPage->setObjectName("SettingsView");
    pages->addWidget(otherPage);
    pages->setCurrentWidget(home);
    column->addWidget(pages, 1);
    MainWindowController::sharedInstance()->pages = pages;
    auto *navigation = new MainNavView(content);
    auto *row = new QHBoxLayout(navigation);
    auto *books = button(navigation, row, "booksButton");
    button(navigation, row, "activityButton");
    auto *more = button(navigation, row, "moreButton");
    column->addWidget(navigation);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    auto *statusBar = new StatusBarView(&window);
    statusBar->setGeometry(0, 0, 1072, 108);
#endif
    window.show();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    statusBar->raise();
#endif

    int libraryOpens = 0;
    require(argc == 2, "expected fixture directory");
    const auto openLibrary = [&] {
        ++libraryOpens;
        checkLibrary(QString::fromLocal8Bit(argv[1]), libraryOpens == 2);
    };
    kobalt::standalone::watchNavigation(false, openLibrary);
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::standalone::enabled()
                  && !kobalt::standalone::requested(),
          "turning Standalone Mode off leaves the bar and opening mode alone");

    kobalt::standalone::watchNavigation(true, openLibrary);
    check(kobalt::standalone::requested() && !kobalt::standalone::enabled(),
          "a pending tab skips startup preload but keeps Nickel book opening");
    QCoreApplication::processEvents();
    auto *tab = navigation->findChild<MainNavButton *>("kobaltButton");
    check(tab, "the Kobalt tab is added to an existing bar without NickelMenu");
    if (!tab)
        return EXIT_FAILURE;
    check(kobalt::standalone::enabled(), "a registered tab activates Standalone Mode");
    check(row->indexOf(tab) == row->indexOf(more) - 1, "the Kobalt tab comes before More");
    check(row->stretch(row->indexOf(tab)) == row->stretch(row->indexOf(more)),
          "the Kobalt tab has the width of the other tabs");
    check(calls.contains(QStringLiteral("setText(Kobalt)")), "Nickel's setText names the tab");
    auto *icon = tab->findChild<QLabel *>("pixmap");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    check(icon && !icon->pixmap().isNull(), "the tab draws Kobalt's mark");
#else
    check(icon && icon->pixmap() && !icon->pixmap()->isNull(), "the tab draws Kobalt's mark");
#endif
    emit tab->tapped();
    QPointer<QWidget> panel = window.findChild<QWidget *>("kobaltStandalonePanel");
    check(calls.contains(
                  QStringLiteral("push(kobaltStandalonePanelPage, section 7, status bar 011)")),
          "a tap on the tab pushes the panel with Nickel's bars as Home has them, and no Nickel tab");
    check(panel && pages->currentWidget() == panel->parentWidget() && panel->isVisible(),
          "the panel is Nickel's current view");
    if (auto *open = panel ? panel->findChild<QPushButton *>("kobaltStandaloneOpen") : nullptr)
        open->click();
    check(libraryOpens == 1, "the panel opens the Library");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Let the panel lay out again after it moved its content off the status bar.
    QCoreApplication::processEvents();
    const auto placed = [&window, &panel](const char *name) {
        auto *widget = panel ? panel->findChild<QWidget *>(name) : nullptr;
        return widget ? QRect(widget->mapTo(&window, QPoint()), widget->size()) : QRect();
    };
    const int markTop = placed("kobaltStandaloneMark").top();
    const int openBottom = placed("kobaltStandaloneOpen").bottom() + 1;
    const int panelBottom = panel ? panel->mapTo(&window, QPoint()).y() + panel->height() : 0;
    check(markTop >= 108, "the panel's content starts below Nickel's status bar");
    check(qAbs((markTop - 108) - (panelBottom - openBottom)) <= 2,
          "the panel's content is centred in the part of the page below the status bar");
#endif
    check(calls.contains(QStringLiteral("kobaltButton.setActive(1)"))
                  && calls.contains(QStringLiteral("booksButton.setActive(0)")),
          "the tab is the active tab");

    // Nickel shows its own views as pages, so they cover the panel, and the
    // panel returns when Nickel goes back to it.
    QWidget *panelPage = panel ? panel->parentWidget() : nullptr;
    pages->setCurrentWidget(otherPage);
    check(panel && !panel->isVisible(), "Nickel's own view covers the panel");
    pages->setCurrentWidget(panelPage);
    check(panel && panel->isVisible(), "the panel returns with its page");

    // The fake Nickel does not replace the view for its tabs, as Nickel does
    // not when its page under the panel already is that tab's: the tab then
    // pops the panel itself.
    emit books->tapped();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(calls.contains(QStringLiteral("pop(kobaltStandalonePanelPage)")) && !panel
                  && pages->currentWidget() == home,
          "a tap on another tab removes the panel and shows Nickel's page again");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(0)")),
          "the Kobalt tab is no longer active");

    // Nickel rebuilds the bar on USB remount. A layout without a usable stock
    // anchor must leave opening through Nickel available.
    delete navigation;
    navigation = new MainNavView(content);
    row = new QHBoxLayout(navigation);
    column->addWidget(navigation);
    navigation->show();
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::standalone::enabled()
                  && kobalt::standalone::requested(),
          "failed registration keeps the startup request and allows Nickel book opening");

    // Model NickelMenu's indexed customization, with its own tab optional.
    // Finish customization before the queued registration runs.
    for (bool menuEnabled : { false, true }) {
        delete navigation;
        navigation = new MainNavView(content);
        row = new QHBoxLayout(navigation);
        auto *homeTab = button(navigation, row, "homeButton");
        books = button(navigation, row, "booksButton");
        auto *stats = button(navigation, row, "activityButton");
        more = button(navigation, row, "moreButton");
        stats->hide();
        column->addWidget(navigation);
        navigation->show();
        check(row->count() == 4 && !navigation->findChild<QWidget *>("kobaltButton"),
              "constructor-time customization sees the stock tab positions");

        row->itemAt(0)->widget()->hide();
        static_cast<MainNavButton *>(row->itemAt(1)->widget())->setText("Books");
        auto *activity = static_cast<MainNavButton *>(row->itemAt(2)->widget());
        activity->setText("Stats");
        activity->show();
        row->itemAt(3)->widget()->hide();
        auto *menu = menuEnabled ? button(navigation, row, "nmButton") : nullptr;
        if (menu)
            menu->setText("Shortcuts");
        QCoreApplication::processEvents();

        tab = navigation->findChild<MainNavButton *>("kobaltButton");
        check(tab && tab->isVisible() && kobalt::standalone::enabled(),
              "the Kobalt tab registers in a rebuilt, customized bar with More hidden");
        if (!tab)
            return EXIT_FAILURE;
        check(row->indexOf(homeTab) == 0 && row->indexOf(books) == 1 && row->indexOf(stats) == 2
                      && row->indexOf(tab) == 3 && row->indexOf(more) == 4
                      && (!menu || row->indexOf(menu) == 5),
              "registration preserves the order of the existing tabs");
        const auto label = [](QWidget *widget) {
            return widget->findChild<QLabel *>("label")->text();
        };
        check(homeTab->isHidden() && more->isHidden() && books->isVisible() && stats->isVisible()
                      && label(books) == "Books" && label(stats) == "Stats"
                      && label(tab) == "Kobalt"
                      && (!menu || (menu->isVisible() && label(menu) == "Shortcuts")),
              "registration preserves renamed, enabled, hidden and custom tabs");

        navigation->hide();
        check(kobalt::standalone::enabled(), "a hidden footer does not deactivate Standalone Mode");
        navigation->show();
        QCoreApplication::processEvents();
        check(navigation->findChildren<MainNavButton *>("kobaltButton").size() == 1,
              "showing the bar again does not add a duplicate tab");
        if (menu) {
            emit tab->tapped();
            panel = window.findChild<QWidget *>("kobaltStandalonePanel");
            if (auto *open =
                        panel ? panel->findChild<QPushButton *>("kobaltStandaloneOpen") : nullptr)
                open->click();
            check(libraryOpens == 2, "the customized bar still opens the Library");
            emit menu->tapped();
            QCoreApplication::processEvents();
            check(panel && panel->isVisible(), "the NickelMenu shortcut leaves the panel open");
            emit stats->tapped();
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            check(!panel, "the re-enabled Stats tab still leaves the Kobalt panel");
        }
    }

    // The engine worker joins on aboutToQuit.
    QTimer::singleShot(0, &app, SLOT(quit()));
    const int result = app.exec();
    if (failures) {
        std::fprintf(stderr, "%d standalone tab checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("standalone tab checks passed\n");
    return result;
}

#include "standalone_tab.moc"
