#include "hosts/kobo/common/nickel_controller.h"
#include "hosts/kobo/common/library_tab.h"
#ifndef Q_MOC_RUN
#  include "app/library/library_view.h"
#  include "tests/support/reader_inputs.h"
#  include "support/main_thread.h"
#  include "storage/reader_storage.h"
#  include "storage/saved_words.h"
#  include "storage/record_writer.h"
#  include "hosts/kobo/common/library_session.h"
#  include "hosts/kobo/common/nickel_page.h"
#  include "hosts/kobo/common/reader_host_services.h"
#  include "hosts/shared/canvas.h"
#  include "hosts/shared/start_screen.h"
#endif
#include <QAbstractButton>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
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
// library_tab.cpp resolves. The executable exports them (ENABLE_EXPORTS).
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
            return controller->*(&Access::view);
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

// The fake firmware has no restart API. The tab must update in the running process.
void checkLiveVisibility()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "temporary Library profile");
    const auto path = directory.path() + "/config.json";
    QJsonObject config;
    config["custom"] = QStringLiteral("unchanged");
    for (bool on : { false, true }) {
        config["enabled"] = !on;
        config["standalone_mode"] = !on;
        require(storage::writeJson(path, config), "seed the saved Library choice");
        bool complete = false;
        libraryTab::saveInBackgroundAt(path, on, [&](bool ok) {
            check(ok && QThread::currentThread() == qApp->thread(),
                  "the saved change reaches the UI thread");
            check(libraryTab::enabled() == on && libraryTab::requested() == on,
                  "the existing navigation bar applies the saved choice");
            complete = true;
        });
        require(storage::drainWriterThread(), "write the requested choice");
        config["standalone_mode"] = on;
        check(storage::readJson(path) == config, "changing the tab preserves the default reader");
        check(!complete && libraryTab::enabled() != on, "the worker cannot change the tab");
        waitFor([&] { return complete; }, "finish the Library update");
    }
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write("{") == 1, "seed a damaged config");
    file.close();
    bool complete = false;
    libraryTab::saveInBackgroundAt(path, false, [&](bool ok) {
        check(!ok && libraryTab::enabled(), "a damaged config leaves the current tab alone");
        complete = true;
    });
    waitFor([&] { return complete; }, "report a damaged config");
    check(file.open(QIODevice::ReadOnly) && file.readAll() == "{", "preserve a damaged config");
}

// A catalogue record owns the opening even if its file is a readable local
// EPUB. A refused action must leave the Library in place.
void checkCatalogueOpening(kobalt::nickel::LibrarySession &session,
                           kobalt::shell::StartScreen &start, const QString &path)
{
    using namespace kobalt;
    const auto id = "file://" + path;
    QString selected;
    LibraryOpening request;
    session.openNativeBook = [&](const QString &identity, LibraryOpening opening) {
        selected = identity;
        request = opening;
        return false;
    };
    auto *view = start.library();
    view->openBook(path);
    require(session.idle() && !session.reader() && selected == id && request.fromLibrary
                    && request.passage.isEmpty(),
            "A refused Nickel action must not try the application reader");
    require(start.dismissModal(), "dismiss the unavailable book notice");
    SavedWord word;
    word.identity = id;
    word.sourceKey = path;
    word.position = "chapter";
    word.fingerprint = "edition";
    require(view->bookFor(word) == path, "The catalogue identity selects a saved word's book");
    view->openPassage(path, word);
    require(session.idle() && selected == id && request.passage == word.position
                    && request.fingerprint == word.fingerprint,
            "A saved passage follows Nickel's opening and keeps the edition to check");
    require(start.dismissModal(), "dismiss the unavailable passage notice");
    word.identity = id + ".other";
    require(view->bookFor(word).isEmpty(), "A path alone must not match another native book");
    session.openNativeBook = {};
}

enum class DisableLibrary { No, BeforeShared, BeforePurchase };

void checkLibrary(const QString &fixtures, bool usb, DisableLibrary disable = DisableLibrary::No)
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "temporary Library profile");
    storage::Paths paths;
    paths.directory = directory.path() + "/profile";
    paths.preferencesFile = QStringLiteral("settings.json");
    require(QDir().mkpath(paths.directory), "create the Library profile");
    // Hybrid's initial estimate can change at the same anchor. Use a
    // complete page count to compare the reader, checkpoint and Library.
    {
        mainthread::AllowBlocking allow("pewter: seed the temporary profile");
        QJsonObject preferences;
        preferences["schema"] = 1;
        preferences["rendering_mode"] = QStringLiteral("accurate");
        require(storage::writePreferences(paths.preferences(), preferences), "set Accurate mode");
    }
    const QString root = QDir(directory.path()).absoluteFilePath("books");
    const QString first = root + "/first #1%20.kepub.epub";
    const QString second = root + "/second.kepub.epub";
    require(QDir().mkpath(root) && QFile::copy(fixtures + "/kobalt-benchmark.kepub.epub", first)
                    && QFile::copy(fixtures + "/trevelyans-type-tester.kepub.epub", second),
            "copy the two Local books");
    require(test::readerAssets().available(), "staged Kobalt reader assets");
    const auto shared = root + "/book#2%20.epub";
    const auto converted = root + "/converted.TXT.EPUB";
    require(QFile::copy(first, shared) && QFile::copy(first, converted),
            "copy a shared EPUB and a Nickel text conversion");
    const auto locked = root + "/purchased-book";
    require(QFile::copy(first, locked), "copy the downloaded purchase fixture");
    const auto catalogue = [root, shared, locked](const std::atomic_bool &) {
        library::Scanner::HostBook entry;
        entry.book.key = shared;
        entry.book.folder = root;
        entry.book.name = QFileInfo(shared).fileName();
        entry.book.nativeId = "file://" + shared;
        entry.book.opened = 1;
        entry.book.percent = 43;
        auto purchase = entry;
        purchase.book.key = locked;
        purchase.book.nativeId = "store-id";
        purchase.book.name = "Purchased book";
        purchase.supported = [] { return false; };
        purchase.allowSystemReader = true;
        return QVector<library::Scanner::HostBook>{ entry, purchase };
    };
    bool libraryEnabled = true;
    const auto services = [&] {
        auto host = nickel::readerHostServices();
        host.integrations.showKobaltLibrary = [&] { return libraryEnabled; };
        host.integrations.setShowKobaltLibrary = [&](bool enabled, std::function<void(bool)> done) {
            libraryEnabled = enabled;
            done(true);
        };
        return host;
    };
    QStringList destinations;
    nickel::LibrarySession session(paths, test::readerFonts(), test::readerPlaceholder(), services,
                                   root, catalogue);
    nickel::NickelPage page;
    auto *panel = MainWindowController::sharedInstance()->currentView();
    bool exited = false;
    QObject::connect(&session, &nickel::LibrarySession::exited, &session, [&] {
        exited = true;
        page.pop();
    });
    require(page.open({}) && page.showLibrary(&session), "open the Library over the tab panel");
    auto *start = session.findChild<shell::StartScreen *>();
    require(start && start->library(), "Kobalt Library screen");
    auto *empty = start->library()->findChild<QWidget *>("libraryEmpty");
    require(empty && !empty->isVisible(), "Do not offer to add the first book before scanning");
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
            "scan both Local books");
    if (percent(shared) != 43 || session.lastBookIdentity() != identity(shared)
        || percent(converted) != -1)
        qWarning() << "Shared book:" << identity(shared) << percent(shared)
                   << "last:" << session.lastBookIdentity() << "converted:" << percent(converted);
    require(percent(shared) == 43, "The Library uses Nickel's progress for a shared book");
    require(session.lastBookIdentity() == identity(shared),
            "The latest book keeps its exact identity");
    require(percent(converted) == -1, "The Library excludes converted text books");
    if (!usb && disable == DisableLibrary::No) {
        const auto click = [start](const char *name) {
            auto *button = start->library()->findChild<QAbstractButton *>(name);
            require(button && button->isVisible() && button->isEnabled(), name);
            button->click();
        };
        session.setTransferAction(
                [&](QWidget *owner, const QString &folder) -> library::TransferDialog * {
                    require(owner == start->library(), "Transfer uses the current Library view");
                    destinations.append(folder);
                    return nullptr;
                },
                [] { return true; });
        click("libraryMore");
        click("libraryMoreTransfer");
        require(destinations.size() == 1 && destinations.last().isEmpty(),
                "The normal shelf receives books on public storage");
        const auto folder = root + "/.adds/kobalt/books";
        const auto hiddenBook = folder + "/private.epub";
        require(QDir().mkpath(folder) && QFile::copy(first, hiddenBook), "seed a private shelf");
        session.rescanBooks();
        waitFor([&] { return !start->library()->isScanning() && percent(hiddenBook) >= 0; },
                "select the private shelf");
        click("libraryMore");
        click("libraryMoreTransfer");
        require(destinations.size() == 2 && destinations.last() == folder,
                "The private shelf receives books in its own folder");
        require(QFile::remove(hiddenBook), "remove the last private book");
        session.rescanBooks();
        waitFor([&] { return !start->library()->isScanning() && percent(shared) == 43; },
                "return to the normal shelf");
        click("libraryMore");
        click("libraryMoreSettings");
        click("settingsDisplay");
        click("settingsDarkMode");
        click("settingsClose");
        waitFor([&] { return !start->library()->findChild<QWidget *>("librarySettings"); },
                "save Library Settings before opening a book");
        mainthread::AllowBlocking allow("pewter: verify the packaged reader preferences");
        const auto saved = storage::readPreferencesOnly(paths.preferences()).object;
        require(saved.value("dark_mode").toBool(), "Library writes the reader's settings file");
        require(saved.value("rendering_mode").toString() == QLatin1String("accurate"),
                "Library preserves the saved reader mode");
    }
    checkCatalogueOpening(session, *start, shared);
    const auto reading = [&](const QString &path) {
        if (session.idle() && start->library()->findChild<QWidget *>("libraryNoticeOk")) {
            for (auto *label : start->library()->findChildren<QLabel *>())
                if (label->isVisible() && !label->text().isEmpty())
                    qWarning() << label->text();
            require(false, "Library opening failed");
        }
        return session.reading() && session.bookIdentity() == identity(path)
                && session.reader()->readyForPresentation()
                && !session.reader()->automation().busy();
    };
    bool authorized = false;
    session.canOpenLockedBook = [&](const QString &id) {
        require(id == "store-id", "check the exact purchase before closing");
        return authorized;
    };
    start->library()->openBook(first);
    waitFor([&] { return reading(first); }, "present the first book");
    const auto offerShared = [&] {
        bool offered = false, purchase = false;
        session.reader()->recentBooks(5, [&](const auto &books) {
            for (const auto &book : books) {
                if (book.key == shared && !book.opensInNickel)
                    offered = true;
                if (book.key == locked && book.opensInNickel)
                    purchase = true;
            }
        });
        waitFor([&] { return offered && purchase; }, "only the protected title has a lock");
    };
    if (disable != DisableLibrary::No) {
        libraryEnabled = false;
        bool shelfShown = false;
        QObject::connect(session.reader(), &QObject::destroyed, &session,
                         [&] { shelfShown = start->isVisible(); });
        offerShared();
        const bool purchase = disable == DisableLibrary::BeforePurchase;
        bool refused = false;
        session.reader()->recentBookUnavailable = [&] { refused = true; };
        require(session.reader()->openRecentBook(locked), "select the unavailable purchase");
        waitFor([&] { return refused && reading(first); }, "keep reading after a failed check");
        authorized = true;
        refused = false;
        offerShared();
        session.openNativeBook = [&](const QString &id, LibraryOpening opening) {
            refused = true;
            check(id == (purchase ? QStringLiteral("store-id") : identity(shared))
                          && opening.reader
                                  == (purchase ? RecentReader::Nickel : RecentReader::Kobalt)
                          && !opening.fromLibrary && !start->isVisible(),
                  "the disabled Library stays hidden during a switch");
            return false;
        };
        require(session.reader()->openRecentBook(purchase ? locked : shared),
                "switch after disabling the Library");
        waitFor([&] { return exited && refused; }, "exit after a refused My Books switch");
        check(!shelfShown && session.idle() && !page.content()
                      && MainWindowController::sharedInstance()->currentView() == panel,
              "disabling the Library returns directly to Nickel");
        return;
    }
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
        waitFor([&] { return finished; }, "finish the Kobalt reader for USB");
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
    // A book marked as finished on the shelf opens at the start.
    session.reader()->close();
    waitFor([&] { return session.idle() && start->isVisible(); }, "return from the first book");
    start->library()->markBook(first, library::Book::Mark::Finished);
    start->library()->openBook(first);
    waitFor([&] { return reading(first); }, "reopen the finished book");
    check(state().value("percent").toInt() == 0, "a finished book starts again");
    // A fast local Recent switch goes straight to the next reader.
    bool localOffered = false;
    session.reader()->recentBooks(5, [&](const auto &books) {
        for (const auto &book : books)
            if (book.key == second)
                localOffered = true;
    });
    waitFor([&] { return localOffered; }, "offer the second local book");
    const auto previousPage = session.grab().toImage();
    auto *stack = qobject_cast<QStackedWidget *>(start->parentWidget());
    require(stack, "Library stack");
    bool held = false, presented = false, showedStart = false;
    const auto changed =
            QObject::connect(stack, &QStackedWidget::currentChanged, &session, [&](int) {
                if (stack->currentWidget() == start)
                    showedStart = true;
                if (qobject_cast<QLabel *>(stack->currentWidget()))
                    held = session.grab().toImage() == previousPage;
            });
    const auto delayed = QObject::connect(start, &shell::StartScreen::openingPresented, &session,
                                          [&] { presented = true; });
    require(session.reader()->openRecentBook(second), "switch between two local books");
    waitFor([&] { return reading(second); }, "present the local Recent selection");
    QObject::disconnect(changed);
    QObject::disconnect(delayed);
    check(held && (!showedStart || presented), "hold the page until the delayed loader or reader");

    // A My Books target takes over only after the local book has drained.
    // Refuse the action to check that the shelf can then show the error.
    offerShared();
    const auto lastPage = session.grab().toImage();
    bool requested = false;
    session.openNativeBook = [&](const QString &id, LibraryOpening) {
        requested = true;
        check(id == identity(shared) && !session.reader() && !start->isVisible()
                      && session.grab().toImage() == lastPage,
              "the last local page stays visible until Nickel takes over");
        return false;
    };
    require(session.reader()->openRecentBook(shared), "switch to the My Books title");
    waitFor([&] { return requested && session.idle() && start->isVisible(); },
            "return to the Library after refusal");
    require(start->dismissModal(), "dismiss the unavailable recent book notice");
    session.openNativeBook = {};

    // A My Books entry can reach the document reader before the scan sees it.
    const auto textPath = root + "/new #1.txt";
    QFile text(textPath);
    require(text.open(QIODevice::WriteOnly)
                    && text.write(QByteArray("New plain text book.\n\n").repeated(150)) > 0,
            "Create an unindexed local document");
    text.close();
    session.documentFallback = [] { require(false, "Do not reopen a cancelled book"); };
    session.openDocument(textPath);
    auto *cancel = start->openingCanvas()->content->findChild<QPushButton *>("openingCancel");
    require(cancel && cancel->isVisible(), "Cancel is available during a My Books opening");
    cancel->click();
    waitFor([&] { return session.idle(); }, "cancel a My Books opening");
    require(exited && !page.content() && !start->libraryShown()
                    && MainWindowController::sharedInstance()->currentView() == panel,
            "Cancel returns directly to the previous Nickel view with the Library enabled");
    require(!session.documentFallback, "A later shelf failure cannot open the cancelled book");
    exited = false;
    require(page.open({}) && page.showLibrary(&session), "open the My Books document again");
    session.documentFallback = [] { require(false, "Do not reopen a successfully read book"); };
    session.openDocument(textPath);
    waitFor([&] { return reading(textPath); }, "open the original text with its local identity");
    session.reader()->close();
    waitFor([&] { return session.idle() && start->isVisible(); }, "return from My Books text");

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

    require(text.open(QIODevice::WriteOnly) && text.write("\xff", 1) == 1,
            "Replace the test document with invalid UTF-8");
    text.close();
    bool fallback = false;
    exited = false;
    require(page.open({}) && page.showLibrary(&session), "reopen with the Library tab enabled");
    session.documentFallback = [&] { fallback = exited && !page.content(); };
    session.openDocument(textPath);
    waitFor([&] { return fallback; }, "return unreadable My Books text to Nickel after exit");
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
        if (libraryOpens == 1)
            for (auto mode : { DisableLibrary::BeforeShared, DisableLibrary::BeforePurchase })
                checkLibrary(QString::fromLocal8Bit(argv[1]), false, mode);
        checkLibrary(QString::fromLocal8Bit(argv[1]), libraryOpens == 2);
    };
    kobalt::libraryTab::watchNavigation(false, openLibrary);
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::libraryTab::enabled()
                  && !kobalt::libraryTab::requested(),
          "hiding the Kobalt tab leaves the bar alone");

    kobalt::libraryTab::watchNavigation(true, openLibrary);
    check(kobalt::libraryTab::requested() && !kobalt::libraryTab::enabled(),
          "the tab waits for the navigation bar");
    kobalt::libraryTab::watchNavigation(false, openLibrary);
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton"),
          "a queued registration respects a newer choice");
    navigation->hide();
    kobalt::libraryTab::watchNavigation(true, openLibrary);
    QCoreApplication::processEvents();
    check(!kobalt::libraryTab::enabled(), "a hidden footer can wait until the reader closes");
    navigation->show();
    QCoreApplication::processEvents();
    auto *tab = navigation->findChild<MainNavButton *>("kobaltButton");
    check(tab, "the Kobalt tab is added to an existing bar without NickelMenu");
    if (!tab)
        return EXIT_FAILURE;
    check(kobalt::libraryTab::enabled(), "the Kobalt tab is registered");
    checkLiveVisibility();
    check(navigation->findChildren<MainNavButton *>("kobaltButton").size() == 1 && tab->isVisible(),
          "toggling reuses the tab");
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
    QPointer<QWidget> panel = window.findChild<QWidget *>("kobaltLibraryTabPanel");
    check(calls.contains(
                  QStringLiteral("push(kobaltLibraryTabPanelPage, section 7, status bar 011)")),
          "a tap on the tab pushes the panel with Nickel's bars as Home has them, and no Nickel tab");
    check(panel && pages->currentWidget() == panel->parentWidget() && panel->isVisible(),
          "the panel is Nickel's current view");
    if (auto *open = panel ? panel->findChild<QPushButton *>("kobaltLibraryTabOpen") : nullptr)
        open->click();
    check(libraryOpens == 1, "the panel opens the Library");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Let the panel lay out again after it moved its content off the status bar.
    QCoreApplication::processEvents();
    const auto placed = [&window, &panel](const char *name) {
        auto *widget = panel ? panel->findChild<QWidget *>(name) : nullptr;
        return widget ? QRect(widget->mapTo(&window, QPoint()), widget->size()) : QRect();
    };
    const int markTop = placed("kobaltLibraryTabMark").top();
    const int openBottom = placed("kobaltLibraryTabOpen").bottom() + 1;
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
    check(calls.contains(QStringLiteral("pop(kobaltLibraryTabPanelPage)")) && !panel
                  && pages->currentWidget() == home,
          "a tap on another tab removes the panel and shows Nickel's page again");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(0)")),
          "the Kobalt tab is no longer active");

    // A book covers the panel when the setting changes. Nickel must finish
    // returning from the book before the panel can leave the stack.
    emit tab->tapped();
    panel = window.findChild<QWidget *>("kobaltLibraryTabPanel");
    require(panel && !MainWindowController::sharedInstance()->controllers.isEmpty(),
            "open the panel for the covered-page check");
    auto *entry = MainWindowController::sharedInstance()->controllers.last();
    entry->viewWillDisappear();
    pages->setCurrentWidget(otherPage);
    kobalt::libraryTab::watchNavigation(false, openLibrary);
    QCoreApplication::processEvents();
    require(panel && pages->currentWidget() == otherPage && tab->isHidden()
                    && kobalt::libraryTab::allowsLocalLookup(),
            "hiding the tab leaves a covered page and local reader alone");
    pages->setCurrentWidget(panel->parentWidget());
    entry->viewWillAppear();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(!panel && pages->currentWidget() == home && !kobalt::libraryTab::allowsLocalLookup(),
          "the retired panel returns to Nickel when the reader closes");
    kobalt::libraryTab::watchNavigation(true, openLibrary);
    check(tab->isVisible(), "show the tab again after returning from a book");

    // Nickel rebuilds the bar on USB remount. A layout without a usable stock
    // anchor must leave opening through Nickel available.
    delete navigation;
    navigation = new MainNavView(content);
    row = new QHBoxLayout(navigation);
    column->addWidget(navigation);
    navigation->show();
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::libraryTab::enabled()
                  && kobalt::libraryTab::requested(),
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
        check(tab && tab->isVisible() && kobalt::libraryTab::enabled(),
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
        check(kobalt::libraryTab::enabled(), "a hidden footer keeps the Kobalt tab registered");
        navigation->show();
        QCoreApplication::processEvents();
        check(navigation->findChildren<MainNavButton *>("kobaltButton").size() == 1,
              "showing the bar again does not add a duplicate tab");
        if (menu) {
            emit tab->tapped();
            panel = window.findChild<QWidget *>("kobaltLibraryTabPanel");
            if (auto *open =
                        panel ? panel->findChild<QPushButton *>("kobaltLibraryTabOpen") : nullptr)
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
        std::fprintf(stderr, "%d Library tab checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Library tab checks passed\n");
    return result;
}

#include "library_tab.moc"
