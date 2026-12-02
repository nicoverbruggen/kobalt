#include "library_session.h"
#include "platforms/standalone/start_screen.h"
#include "library/book_metadata.h"
#include "app/library/library_view.h"
#include "book_protection.h"
#include "local_book_path.h"
#include "native_lifecycle.h"
#include "orientation.h"
#include "window_presentation.h"
#include "platform/api/display_refresh.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include <QApplication>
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
const QString storeBooks = onboard + QStringLiteral("/.kobo/kepub");

// Nickel's ContentID: the store book's ID for a downloaded store book, and a
// literal file URL otherwise. Both modes then name a book the same way.
QString contentId(const QString &path)
{
    if (path.startsWith(storeBooks + '/'))
        return QFileInfo(path).fileName();
    return QStringLiteral("file://") + path;
}

// A read-only connection to Nickel's database for the scan thread, closed
// when that thread ends.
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

    QSqlDatabase get() const { return QSqlDatabase::database(name, false); }

private:
    QString name;
};

// Kobalt reads only books without DRM. Kobo's DRM shows only in Nickel's
// database, which holds the content keys, so the files themselves cannot tell.
// A store book whose state is unknown stays out.
bool protectedBook(const QString &path)
{
    thread_local NickelDatabase database;
    const auto protection = bookProtection(database.get(), contentId(path));
    if (protection == BookProtection::Unavailable)
        return path.startsWith(storeBooks + '/');
    return protection != BookProtection::None;
}

std::shared_ptr<library::LocalSource> bookSource()
{
    library::LocalSource::Options options;
    options.unnamedBooks = true;
    // Kobalt's own data, other modifications and Nickel's caches sit in
    // hidden folders and are not books. Kobalt's books folder and Nickel's
    // store books are.
    options.kept = { onboard + "/.adds/kobalt/books", storeBooks };
    options.excluded = protectedBook;
    return std::make_shared<library::LocalSource>(std::move(options));
}
} // namespace

LibrarySession::LibrarySession(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                               std::function<ReaderHostServices()> services, QString root)
    : QWidget(nullptr, Qt::FramelessWindowHint),
      // A book rotates as a book opened from Nickel does.
      controller(paths, std::move(fonts), std::move(placeholder), services, turnReaderScreen,
                 nativeOrientationSensor(), ownReaderRotation, NativeLifecycle::pinScreenActive),
      store(paths.directory, bookSource()),
      root(QFileInfo(root).absoluteFilePath())
{
    setObjectName("kobaltLibrarySession");
    presentation = makeWindowPresentation(this, false);
    controller.setIdentity(contentId);
    // The Qt 5 touch filter turns taps into clicks only in Kobalt's windows.
    setProperty("kobalt_touch_window", true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    stack = new QStackedWidget(this);
    layout->addWidget(stack, 1);
    const auto host = services();
    start = new standalone::StartScreen(host.presentation, store, host.textScale, stack,
                                        this->root);
    start->setLibraryExitAction([this] { finish([this] { emit exited(); }); });
    start->setKeyboardFactory(host.keyboard);
    start->applyLibraryTheme(controller.preferences(), controller.fontSources());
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
    connect(&controller, &standalone::ReaderController::openingCover, start,
            &standalone::StartScreen::setCover);
    connect(&controller, &standalone::ReaderController::exitRequested, &controller,
            &standalone::ReaderController::close);
    connect(&controller, &standalone::ReaderController::opened, this, [this] {
        const auto &path = controller.path();
        if (store.index().books.contains(path)) {
            openedKey = path;
            store.setOpened(openedKey);
        }
        auto *window = controller.window();
        // Kobo's flush hook recognizes the reader by its own native window,
        // so the reader is a full-screen window above the Library, as in the
        // coordinator, not a page of this stack.
        window->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        // The controller makes its window non-modal for embedding. On Kobo the
        // flush hook gives the screen only to the active modal reader.
        window->setWindowModality(Qt::ApplicationModal);
        window->setProperty("kobalt_touch_window", true);
        start->releaseOpening();
        // The reader's own presentation pauses Nickel while the book is open.
        presentation->resumeBackground();
        window->ensurePolished();
        window->showFullScreen();
        window->raise();
        // Finish deferred widget paints, as the coordinator does after its show.
        for (auto *widget : window->findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(window, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(window, QEvent::UpdateRequest);
        // Nickel's platform plugin can keep an older full-screen window on
        // top, so the Library leaves the screen to the reader until it closes.
        hide();
        window->checkpoint();
        if (asleep) {
            window->sleepReader();
            window->sleepViewReady();
        }
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
    });
    connect(&controller, &standalone::ReaderController::failed, this, [this](const QString &error) {
        failed = true;
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
    });
    connect(&controller, &standalone::ReaderController::retiring, this, [this] {
        auto *window = controller.window();
        if (asleep || afterClose || !window || !window->isVisible())
            return;
        // The reader closes before its engine has drained, and the Library
        // returns only then. Show the plain Kobalt splash in between, or
        // Nickel's screen underneath shows for a moment.
        start->showReturning();
        stack->setCurrentWidget(start);
        showFullScreen();
        raise();
    });
    connect(&controller, &standalone::ReaderController::closed, this, &LibrarySession::closed);

    QTimer::singleShot(0, this, [this] {
        bool known = false;
        for (const auto &folder : store.index().folders)
            known = known || folder.key == this->root;
        if (!known)
            store.addFolder({ this->root, QFileInfo(this->root).fileName() });
        else if (store.index().settings.checkAtStart)
            store.scan();
    });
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
    for (const auto &book : store.index().books)
        if (contentId(book.key) == identity)
            return &book;
    return nullptr;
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
    if (!controller.idle() || afterClose)
        return;
    const auto absolute = QFileInfo(path).absoluteFilePath();
    if (!store.index().books.contains(absolute))
        store.addBook(absolute);
    failed = false;
    start->showOpening(absolute, controller.preferences().value("show_opening_cover").toBool(true));
    stack->setCurrentWidget(start);
    layout()->activate();
    controller.open(absolute, stack->size(), {}, false, position);
}

void LibrarySession::recordProgress()
{
    if (openedKey.isEmpty())
        return;
    const auto progress = library::savedProgress(controller.savedState(openedKey));
    store.setProgress(std::exchange(openedKey, {}), progress.percent, progress.finished);
}

void LibrarySession::closed()
{
    recordProgress();
    start->applyLibraryTheme(controller.preferences(), controller.fontSources());
    if (!failed)
        start->showLibrary();
    stack->setCurrentWidget(start);
    if (auto done = std::exchange(afterClose, {})) {
        {
            mainthread::AllowBlocking allow("library save");
            store.finishScan();
        }
        store.save();
        uncoverNickel();
        done();
        return;
    }
    if (!asleep) {
        showFullScreen();
        raise();
        // The Library showed again while the reader still held Nickel paused,
        // and the reader resumed it when it closed. Hold Nickel again, or the
        // next sleep shows Nickel's own screen before the sleep frame.
        presentation->pauseBackground(false);
    }
    platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
}

void LibrarySession::finish(std::function<void()> done)
{
    if (afterClose) {
        // A second request joins the first: both finish when the book closes.
        afterClose = [first = std::move(afterClose), done = std::move(done)] {
            first();
            done();
        };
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
        uncoverNickel();
        done();
        return;
    }
    afterClose = std::move(done);
    controller.close();
}

// While the Library shows, Nickel's own sleep screen shows, as on Home. A
// book keeps the reader's own sleep handling.
// Without a book, the Library stays on screen until Nickel's sleep view holds
// Kobalt's sleep frame, and returns before that view goes away. Hiding it any
// earlier, or showing it any later, shows Nickel's own screen for a frame.
void LibrarySession::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // Returning from sleep, PIN and USB windows must stay able to draw.
    if (!controller.reading())
        presentation->pauseBackground(asleep);
}

void LibrarySession::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    presentation->resumeBackground();
}

void LibrarySession::sleep()
{
    asleep = true;
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->sleepReader();
}

void LibrarySession::sleepViewReady()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr) {
        window->sleepViewReady();
        return;
    }
    if (!asleep || isHidden())
        return;
    uncoverNickel();
}

// As the reader does at sleep: hiding a top-level window submits the backing
// store under it at once. Nickel's store holds what it showed when the Library
// paused it, such as its sleep view after a wake. Paint Nickel's current
// screen into it first, with the refresh hook holding its flushes back, then
// uncover it.
void LibrarySession::uncoverNickel()
{
    platform::setReaderRefreshWindow(this);
    setProperty("reader_preparing_handoff", true);
    presentation->resumeAndRepaintBackground();
    setProperty("reader_preparing_handoff", false);
    hide();
    platform::setReaderRefreshWindow(nullptr);
}

void LibrarySession::prepareWake()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr) {
        window->prepareWake();
    } else if (asleep && !afterClose) {
        showFullScreen();
        raise();
    }
}

void LibrarySession::cancelWake()
{
    if (auto *window = controller.reading() ? controller.window() : nullptr)
        window->cancelWake();
    else if (asleep)
        uncoverNickel();
}

void LibrarySession::wake()
{
    asleep = false;
    if (afterClose)
        return;
    if (auto *window = controller.reading() ? controller.window() : nullptr) {
        window->wakeReader();
        return;
    }
    showFullScreen();
    raise();
    platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
}
} // namespace nickel
} // namespace kobalt
