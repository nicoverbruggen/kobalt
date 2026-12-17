#include "library_session.h"
#include "ui/style/widget_theme.h"
#include "ui/style/scale.h"
#include "hosts/kobo/display/screen_density.h"
#include "hosts/standalone/library_progress.h"
#include "hosts/standalone/start_screen.h"
#include "hosts/standalone/canvas.h"
#include "library/book_metadata.h"
#include "app/library/library_view.h"
#include "book_protection.h"
#include "native_cover_cache.h"
#include "local_book_path.h"
#include "native_lifecycle.h"
#include "orientation.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "platform/api/reader_root.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include <QApplication>
#include <QScreen>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QThread>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

namespace kobalt {
namespace nickel {
namespace {
const QString onboard = QStringLiteral("/mnt/onboard");

// Nickel's ContentID of a sideloaded book: a literal file URL. Both modes then
// name a book the same way.
QString contentId(const QString &path)
{
    return QStringLiteral("file://") + path;
}

// Keep each read-only connection on its worker thread.
class NickelDatabase
{
public:
    NickelDatabase()
        : name(QStringLiteral("kobalt-library-%1").arg(quintptr(QThread::currentThreadId()), 0, 16))
    {
        auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        database.setDatabaseName(onboard + QStringLiteral("/.kobo/KoboReader.sqlite"));
        database.setConnectOptions(
                QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=100"));
        database.open();
    }

    ~NickelDatabase() { QSqlDatabase::removeDatabase(name); }

    QSqlDatabase connection() const { return QSqlDatabase::database(name, false); }

    BookProtection protection(const QString &identity)
    {
        return bookProtection(connection(), identity, schema);
    }

private:
    QString name;
    BookProtectionSchema schema;
};

// Kobalt reads only books without DRM. Kobo's DRM shows only in Nickel's
// database, which holds the content keys, so the files themselves cannot tell.
bool protectedBook(const QString &path)
{
    thread_local NickelDatabase database;
    const auto protection = database.protection(contentId(path));
    return protection != BookProtection::None && protection != BookProtection::Unavailable;
}

std::shared_ptr<library::LocalSource> bookSource()
{
    library::LocalSource::Options options;
    options.excluded = protectedBook;
    return std::make_shared<library::LocalSource>(std::move(options));
}
} // namespace

LibrarySession::LibrarySession(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                               std::function<ReaderHostServices()> services, QString root)
    : QWidget(nullptr),
      // A book rotates as a book opened from Nickel does.
      controller(paths, std::move(fonts), std::move(placeholder), services, turnReaderScreen,
                 nativeOrientationSensor(), ownReaderRotation, NativeLifecycle::pinScreenActive),
      store(paths.directory, bookSource()),
      root(QFileInfo(root).absoluteFilePath())
{
    // Standalone Mode skips the Nickel book opening that normally sets both
    // the UI and reading density. Set them before building Library controls.
    ui::setDensity(currentScreenDensity());
    store.recentCovers = [](library::Store::CheckedBooks &books,
                            const std::atomic_bool &cancelled) {
        NickelDatabase database;
        for (auto &entry : books) {
            if (cancelled)
                break;
            const auto path = libraryGridCover(database.connection(), contentId(entry.first));
            if (!path.isEmpty() && QFileInfo(path).size() <= 128 * 1024)
                entry.second = library::readShelfCover(path);
        }
    };
    store.setFixedFolder({ this->root, QFileInfo(this->root).fileName() },
                         this->root + "/.adds/kobalt/books");
    setObjectName("kobaltLibrarySession");
    // Kobalt's Qt 5 touch filter turns taps into clicks in Kobalt's widgets,
    // and the refresh hooks and panels find the Library's hints here.
    setProperty("kobalt_touch_window", true);
    platform::markReaderRoot(this);
    controller.setIdentity(contentId);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    stack = new QStackedWidget(this);
    layout->addWidget(stack, 1);
    const auto hostServices = services();
    start = new standalone::StartScreen(hostServices.display.presentation, store,
                                        hostServices.display.textScale, stack, this->root,
                                        QGraphicsItem::NoCache);
    connect(start, &standalone::StartScreen::booksChanged, this, &LibrarySession::booksChanged);
    start->setLibraryExitAction([this] { finish([this] { emit exited(); }); });
    // The Library is embedded in a graphics proxy. Keep Nickel's keys on the
    // canvas itself so Nickel can paint them and receive touches directly.
    auto *canvas = start->libraryCanvas();
    start->setKeyboardFactory(
            [canvas, keyboard = hostServices.integrations.keyboard](QWidget *, QWidget *editor) {
                return keyboard(canvas, editor);
            });
    start->applyLibraryTheme(controller.preferences(), controller.fontSources());
    if (controller.idle())
        controller.prepareReaderControls(QGuiApplication::primaryScreen()->size());
    stack->addWidget(start);

    connect(start, &standalone::StartScreen::bookRequested, this,
            [this](const QString &key) { openBook(key); });
    connect(start, &standalone::StartScreen::passageRequested, this, &LibrarySession::openBook);
    connect(start, &standalone::StartScreen::exitRequested, &controller,
            &standalone::ReaderController::close);
    connect(start, &standalone::StartScreen::removeBookRequested, &store,
            &library::Store::removeBook);
    connect(start, &standalone::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(&controller, &standalone::ReaderController::openingProgress, start,
            &standalone::StartScreen::setProgress);
    connect(&controller, &standalone::ReaderController::reopeningBook, start,
            &standalone::StartScreen::setReopening);
    connect(&controller, &standalone::ReaderController::exitRequested, &controller,
            &standalone::ReaderController::close);
    connect(&controller, &standalone::ReaderController::opened, this, [this] {
        // A book chosen while the last one drained opens without a close in
        // between. The last book's progress is saved by now.
        standalone::recordLibraryProgress(controller, store, openedKey);
        returnedEarly = false;
        const auto &path = controller.path();
        if (store.index().books.contains(path)) {
            openedKey = path;
            store.setOpened(openedKey);
        }
        controller.enableRecentBooks(store);
        auto *window = controller.window();
        start->releaseOpening();
        window->ensurePolished();
        // The reader replaces the Library inside the session, so Nickel never
        // shows between the Library and the book.
        if (stack->indexOf(window) < 0)
            stack->addWidget(window);
        stack->setCurrentWidget(window);
        window->show();
        // Finish deferred widget paints, as the coordinator does after its show.
        for (auto *widget : window->findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(window, QEvent::UpdateLater);
        // Qt posts the frame request to the top-level window: Nickel's.
        QCoreApplication::sendPostedEvents(window->window(), QEvent::UpdateRequest);
        // No checkpoint here, unlike desktop and Kindle: the book takes input
        // now, and the main thread must not write storage then. The reader
        // saves at the usual moments, as for a Nickel book.
        if (asleep) {
            window->sleepReader();
            window->sleepViewReady();
        }
    });
    connect(&controller, &standalone::ReaderController::failed, this, [this](const QString &error) {
        // A book chosen while the last one drained can fail to open. The
        // last book's progress is saved by now.
        standalone::recordLibraryProgress(controller, store, openedKey);
        returnedEarly = false;
        failed = true;
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
    });
    connect(&controller, &standalone::ReaderController::retiring, this, [this] {
        auto *window = controller.window();
        if (asleep || afterClose || controller.switchingBooks() || !window || !window->isVisible())
            return;
        // The reader closes before its engine has drained. Show the Library
        // at once: a book chosen meanwhile opens once the drain ends.
        returnToLibrary();
        returnedEarly = true;
    });
    connect(&controller, &standalone::ReaderController::closed, this, &LibrarySession::closed);

    QTimer::singleShot(0, this, [this] { store.scan(true); });
}

QString LibrarySession::bookIdentity() const
{
    return controller.idle() ? QString() : contentId(controller.path());
}

QString LibrarySession::lastBookIdentity() const
{
    if (!controller.idle())
        return bookIdentity();
    const library::Book *latest = nullptr;
    for (const auto &book : store.index().books)
        if (book.opened > 0 && (!latest || book.opened > latest->opened))
            latest = &book;
    return latest ? contentId(latest->key) : QString();
}

const library::Book *LibrarySession::bookFor(const QString &identity) const
{
    const auto &books = store.index().books;
    const auto found = books.constFind(localReaderBookPath(identity));
    return found == books.constEnd() ? nullptr : &found.value();
}

bool LibrarySession::bookDetails(const QString &identity, QString *title, QString *author,
                                 int *percent) const
{
    const auto *book = bookFor(identity);
    if (!book)
        return false;
    *title = book->title;
    *author = book->author;
    *percent = book->finished ? 100 : book->percent;
    return true;
}

QImage LibrarySession::cover(const QString &identity, QSize screen) const
{
    const auto *book = bookFor(identity);
    QFile file(book ? book->key : QString());
    if (!book || !file.open(QIODevice::ReadOnly))
        return {};
    return library::readBookMetadata(file, screen).cover;
}

QImage LibrarySession::screen()
{
    return isVisible() ? grab().toImage().convertToFormat(QImage::Format_RGB32) : QImage();
}

LibrarySession::~LibrarySession()
{
    // The start screen's destructor disconnects Store callbacks.
    delete stack;
}

void LibrarySession::openBook(const QString &path, const QString &position)
{
    // While a closed book drains, the Library already shows, and the
    // controller opens the chosen book once the drain ends.
    if ((!controller.idle() && !returnedEarly) || afterClose)
        return;
    const auto absolute = QFileInfo(path).absoluteFilePath();
    if (!store.index().books.contains(absolute))
        return;
    failed = false;
    start->showOpening(absolute);
    stack->setCurrentWidget(start);
    layout()->activate();
    controller.open(absolute, stack->size(), {}, false, position, start->openingThumbnail());
}

void LibrarySession::closed()
{
    // The book's progress is saved once its engine has drained. The Library
    // updates the book's tile then, if it already shows.
    standalone::recordLibraryProgress(controller, store, openedKey);
    const auto recent = controller.takeRecentBook(store);
    if (!asleep && !afterClose && !recent.isEmpty()) {
        start->applyLibraryTheme(controller.preferences(), controller.fontSources());
        ui::WidgetTheme::set(this, ui::WidgetTheme::local(start));
        keepWindowActive();
        claimRefresh();
        openBook(recent);
        return;
    }
    if (auto done = std::exchange(afterClose, {})) {
        showLibrary();
        {
            mainthread::AllowBlocking allow("library save");
            store.finishScan();
        }
        store.save();
        done();
        return;
    }
    if (!std::exchange(returnedEarly, false)) {
        returnToLibrary();
        controller.prepareReaderControls(stack->size());
        return;
    }
    controller.prepareReaderControls(stack->size());
    // The book's widgets went with the drain.
    keepWindowActive();
}

void LibrarySession::showLibrary()
{
    start->applyLibraryTheme(controller.preferences(), controller.fontSources());
    // The theme can have changed in the book.
    ui::WidgetTheme::set(this, ui::WidgetTheme::local(start));
    if (!failed)
        start->showLibrary();
    stack->setCurrentWidget(start);
}

void LibrarySession::keepWindowActive()
{
    // The book held the focus. When it hides or goes, Qt can leave no window
    // active, and firmware 4 then sends touches to the window that has the
    // focus: the hidden native window of the Library's embedded list, not
    // Nickel's window. Nickel's dialogs over the Library would miss every tap.
    if (!QApplication::activeWindow())
        window()->activateWindow();
}

void LibrarySession::returnToLibrary()
{
    showLibrary();
    keepWindowActive();
    claimRefresh();
    if (!asleep) {
        // The book's last frame is still on screen.
        platform::requestScreenCleanup(this);
        update();
    }
}

void LibrarySession::claimRefresh()
{
    // Registering again resets the hooks' page policy, so only take over.
    if (platform::readerRefreshWindow() != this)
        platform::setReaderRefreshWindow(this);
}

void LibrarySession::finish(std::function<void()> done, CloseReason reason)
{
    if (afterClose) {
        // A second request joins the first: both finish when the book closes.
        afterClose = [first = std::move(afterClose), done = std::move(done)] {
            first();
            done();
        };
        if (reason != CloseReason::Interactive)
            controller.requestClose(reason);
        return;
    }
    if (controller.idle()) {
        // The Library closes, for Exit Kobalt, USB export or shutdown. After
        // the last two nothing may read or write the storage, including the
        // scan of /mnt/onboard.
        {
            mainthread::AllowBlocking allow("library save");
            store.finishScan();
        }
        store.save();
        done();
        return;
    }
    afterClose = std::move(done);
    controller.requestClose(reason);
}

void LibrarySession::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    ui::WidgetTheme::set(this, ui::WidgetTheme::local(start));
    // An open book keeps its own refresh policy. Nickel shows the page again
    // at every wake and when its own views go.
    if (controller.reading())
        return;
    claimRefresh();
    // Nickel's platform picks each update's waveform from the widgets that
    // paint it. The reader marks its widgets for text without a flash; mark
    // the Library's the same way. Its pages paint through their canvas
    // viewports, which are widgets of this window.
    platform::textRefresh(this);
    for (auto *widget : findChildren<QWidget *>())
        platform::textRefresh(widget);
}

void LibrarySession::sleep()
{
    asleep = true;
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->sleepReader();
}

// A book keeps the reader's own sleep handling. Without a book, Nickel's
// power view covers the Library's page, and the coordinator draws Kobalt's
// sleep frame into it, as on Home.
void LibrarySession::sleepViewReady()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->sleepViewReady();
}

void LibrarySession::prepareWake()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->prepareWake();
}

void LibrarySession::cancelWake()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->cancelWake();
}

// Nickel shows the page again when its sleep view goes. The coordinator
// gives that page one clean refresh.
void LibrarySession::wake()
{
    asleep = false;
    if (afterClose)
        return;
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->wakeReader();
}
} // namespace nickel
} // namespace kobalt
