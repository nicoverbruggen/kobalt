#include "library_session.h"
#include "ui/style/widget_theme.h"
#include "ui/style/scale.h"
#include "hosts/kobo/display/screen_density.h"
#include "hosts/shared/library_progress.h"
#include "hosts/shared/start_screen.h"
#include "hosts/shared/canvas.h"
#include "library/book_metadata.h"
#include "library/transfer_server.h"
#include "app/library/library_view.h"
#include "library_catalogue.h"
#include "local_book_path.h"
#include "native_lifecycle.h"
#include "native_network_state.h"
#include "orientation.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "platform/api/reader_root.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include <QApplication>
#include <QScreen>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <utility>

namespace kobalt {
namespace nickel {
namespace {
constexpr auto controlsOnly = ReaderLifecycleController::Preparation::ControlsOnly;

// Nickel's ContentID of a sideloaded book is a literal file URL.
QString contentId(const QString &path)
{
    return QStringLiteral("file://") + path;
}

bool excludedBook(const QString &path)
{
    // Nickel's converted text books need its own chapter paths.
    if (path.endsWith(QLatin1String(".txt.epub"), Qt::CaseInsensitive))
        return true;
    const auto protection = libraryDatabase().protection(contentId(path));
    return protection != BookProtection::None && protection != BookProtection::Unavailable;
}

std::shared_ptr<library::LocalSource> bookSource()
{
    library::LocalSource::Options options;
    options.excluded = excludedBook;
    return std::make_shared<library::LocalSource>(std::move(options));
}
} // namespace

library::TransferCatalog LibrarySession::transferIndex(const LibrarySession *shelf,
                                                       const QString &directory, bool privateShelf)
{
    const auto root = privateShelf ? directory : directory.section('/', 0, -2);
    auto index = shelf ? library::transferCatalog(shelf->store, root) : library::TransferCatalog{};
    if (privateShelf)
        return index;
    index.booksDirectory = root;
    // Manage Kobalt can start without the Library. Open the read-only
    // connection lazily and release it on the worker before a USB handoff.
    index.lookup = [db = std::shared_ptr<NickelDatabase>()](
                           const QString &path, library::TransferCatalog::Entry &book) mutable {
        if (!book.title.isEmpty() && !book.author.isEmpty() && !book.cover.isEmpty())
            return;
        if (!db)
            db = std::make_shared<NickelDatabase>();
        const auto connection = db->connection();
        if (!connection.isOpen())
            return;
        QSqlQuery query(connection);
        const auto id = contentId(path);
        if (!query.prepare("SELECT Title,Attribution,ImageId FROM content WHERE ContentID=? "
                           "AND ContentType=6 AND COALESCE(Accessibility,0)<>6 "
                           "AND COALESCE(adobe_location,'')=''"))
            return;
        query.addBindValue(id);
        if (!query.exec() || !query.next() || db->protection(id) != BookProtection::None)
            return;
        if (book.title.isEmpty())
            book.title = query.value(0).toString().trimmed();
        if (book.author.isEmpty())
            book.author = query.value(1).toString().trimmed();
        if (book.cover.isEmpty())
            book.cover =
                    nativeCoverPath(query.value(2).toString(), QStringLiteral("N3_LIBRARY_GRID"));
    };
    return index;
}

LibrarySession::LibrarySession(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                               std::function<ReaderHostServices()> services, QString root,
                               library::Scanner::Catalogue catalogue)
    : QWidget(nullptr),
      // A book rotates as a book opened from Nickel does.
      controller(paths, std::move(fonts), std::move(placeholder), services, turnReaderScreen,
                 nativeOrientationSensor(), ownReaderRotation, NativeLifecycle::pinScreenActive),
      store(paths.directory, bookSource()),
      root(QFileInfo(root).absoluteFilePath())
{
    // The Library can open before the first book has set the screen density.
    ui::setDensity(currentScreenDensity());
    store.setFixedFolder({ this->root, QFileInfo(this->root).fileName() },
                         this->root + "/.adds/kobalt/books");
    if (catalogue)
        store.setHostCatalogue(std::move(catalogue));
    else
        configureLibraryCatalogue(store);
    // The first frame must show a scan until the worker has checked which
    // folder Nickel may show. An empty index here says nothing about the shelf.
    store.scan(true);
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
    libraryEnabled = hostServices.integrations.showKobaltLibrary;
    start = new shell::StartScreen(hostServices.display.presentation, store,
                                   hostServices.display.textScale, stack, this->root,
                                   QGraphicsItem::NoCache, hostServices.integrations.providerIds);
    if (hostServices.integrations.otaTrial) {
        UpdateChannelPreference preference;
        preference.trial = true;
        start->setUpdates({}, preference);
    }
    connect(start, &shell::StartScreen::booksChanged, this, &LibrarySession::booksChanged);
    start->setLibraryExitAction([this] { finish([this] { emit exited(); }); });
    // The Library is embedded in a graphics proxy. Keep Nickel's keys on the
    // canvas itself so Nickel can paint them and receive touches directly.
    auto *canvas = start->libraryCanvas();
    start->setKeyboardFactory(
            [canvas, keyboard = hostServices.integrations.keyboard](QWidget *, QWidget *editor) {
                return keyboard(canvas, editor);
            });
    start->applyLibraryTheme(controller.preferences(), controller.fontInputs());
    if (controller.idle())
        controller.prepareReaderControls(QGuiApplication::primaryScreen()->size(), controlsOnly);
    stack->addWidget(start);

    connect(start, &shell::StartScreen::bookRequested, this,
            [this](const QString &key) { openBook(key); });
    connect(start, &shell::StartScreen::passageRequested, this, &LibrarySession::openBook);
    start->bindOpening(controller);
    connect(start, &shell::StartScreen::openingPresented, this, [this] {
        if (switchFrame) {
            stack->setCurrentWidget(start);
            delete std::exchange(switchFrame, nullptr);
        }
    });
    connect(start, &shell::StartScreen::removeBookRequested, &store, &library::Store::removeBook);
    connect(start, &shell::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        const auto &books = store.index().books;
        const auto book = books.constFind(key);
        if (book == books.constEnd() || !book->nativeId.isEmpty())
            return;
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(&controller, &ReaderLifecycleController::exitRequested, &controller,
            &ReaderLifecycleController::close);
    connect(&controller, &ReaderLifecycleController::opened, this, [this] {
        // A book chosen while the last one drained opens without a close in
        // between. The last book's progress is saved by now.
        documentFallback = {};
        shell::recordLibraryProgress(controller, store, openedKey);
        returnedEarly = false;
        openedKey = controller.path();
        store.setOpened(openedKey);
        controller.enableRecentBooks(store, canOpenLockedBook);
        auto *window = controller.window();
        start->releaseOpening();
        window->ensurePolished();
        // The reader replaces the Library inside the session, so Nickel never
        // shows between the Library and the book.
        if (stack->indexOf(window) < 0)
            stack->addWidget(window);
        stack->setCurrentWidget(window);
        delete std::exchange(switchFrame, nullptr);
        window->show();
        // Finish deferred widget paints, as the coordinator does after its show.
        for (auto *widget : window->findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(window, QEvent::UpdateLater);
        // Qt posts the frame request to the top-level window: Nickel's.
        QCoreApplication::sendPostedEvents(window->window(), QEvent::UpdateRequest);
        // The reader queues its first checkpoint after painting.
        if (asleep) {
            window->sleepReader();
            window->sleepViewReady();
        }
    });
    connect(&controller, &ReaderLifecycleController::failed, this, [this](const QString &error) {
        // A book chosen while the last one drained can fail to open. The
        // last book's progress is saved by now.
        shell::recordLibraryProgress(controller, store, openedKey);
        returnedEarly = false;
        failed = true;
        if (documentFallback || (libraryEnabled && !libraryEnabled()))
            return;
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
        delete std::exchange(switchFrame, nullptr);
    });
    connect(&controller, &ReaderLifecycleController::retiring, this, [this] {
        auto *window = controller.window();
        if (asleep || afterClose || !window || !window->isVisible())
            return;
        if (controller.switchingBooks() || (libraryEnabled && !libraryEnabled())) {
            // Keep the last page until the next reader or Nickel takes over.
            auto *frame = new QLabel(stack);
            frame->setPixmap(window->grab());
            stack->addWidget(frame);
            stack->setCurrentWidget(frame);
            switchFrame = frame;
            return;
        }
        // The reader closes before its engine has drained. Show the Library
        // at once: a book chosen meanwhile opens once the drain ends.
        returnToLibrary();
        returnedEarly = true;
    });
    connect(&controller, &ReaderLifecycleController::closed, this, &LibrarySession::closed);
}

void LibrarySession::setTransferAction(
        std::function<library::TransferDialog *(QWidget *, const QString &)> show,
        std::function<bool()> available)
{
    observeTransferWifi(start, [this](bool connected) {
        if (start->libraryShown())
            start->library()->refreshTransferAvailability(connected);
    });
    start->setTransferAction({ [this, show](QWidget *parent) {
                                  return show(parent, store.index().restrictedFolder);
                              },
                               [this, available] {
                                   if (!store.fixedFolderSelected())
                                       return strings::get("transfer.checking");
                                   return available() ? QString()
                                                      : strings::get("transfer.offline");
                               } });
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
    if (!latest)
        return {};
    return latest->nativeId.isEmpty() ? contentId(latest->key) : latest->nativeId;
}

const library::Book *LibrarySession::bookFor(const QString &identity) const
{
    const auto &books = store.index().books;
    const auto local = localReaderBookPath(identity);
    const auto found =
            books.constFind(local.isEmpty() ? downloadedReaderBookPath(identity) : local);
    if (found == books.constEnd()
        || (found->nativeId.isEmpty() ? local.isEmpty() : found->nativeId != identity))
        return nullptr;
    return &found.value();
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
    if (!book)
        return {};
    if (!book->nativeId.isEmpty()) {
        const auto full = nativeCoverPath(book->nativeImageId, QStringLiteral("N3_FULL"));
        return librarySleepCover(full, store.coverPath(book->cover), screen);
    }
    QFile file(book->key);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return library::readBookMetadata(file, book->name, screen).cover;
}

QImage LibrarySession::screen()
{
    // The power screen takes its image before sleep(). Never capture account details.
    if (!isVisible() || !start->library()->canCaptureForSleep())
        return {};
    return grab().toImage().convertToFormat(QImage::Format_RGB32);
}

LibrarySession::~LibrarySession()
{
    // The start screen's destructor disconnects Store callbacks.
    delete stack;
}

void LibrarySession::showRecoveryNotice(ReaderNotice notice)
{
    if (!controller.recoveryNotice().message.isEmpty())
        return;
    controller.setRecoveryNotice(std::move(notice));
    start->showRecoveryNotice();
}

bool LibrarySession::openBook(const QString &path, const QString &position,
                              const QString &fingerprint)
{
    // While a closed book drains, the Library already shows, and the
    // controller opens the chosen book once the drain ends.
    if ((!controller.idle() && !returnedEarly) || afterClose)
        return false;
    const auto absolute = QFileInfo(path).absoluteFilePath();
    const auto &books = store.index().books;
    const auto found = books.constFind(absolute);
    if (found == books.constEnd() || found->hidden)
        return false;
    if (!found->nativeId.isEmpty()) {
        // Never retry a failed or unavailable Nickel action as a local file.
        const auto id = found->nativeId;
        const bool fromLibrary = !libraryEnabled || libraryEnabled();
        if (openNativeBook && openNativeBook(id, { fromLibrary, position, fingerprint }))
            return true;
        if (fromLibrary) {
            failed = true;
            start->showLibraryError(strings::get("error.the_book_is_no_longer_available"));
        }
        return false;
    }
    openDocument(absolute, position, fingerprint);
    return true;
}

void LibrarySession::openDocument(const QString &absolute, const QString &position,
                                  const QString &fingerprint)
{
    const bool restart = store.localBookFinished(absolute);
    cpus.acquire();
    failed = false;
    returnedEarly = false;
    using Origin = shell::StartScreen::Origin;
    start->showOpening(absolute, switchFrame ? Origin::HeldFrame : Origin::Direct);
    if (!switchFrame)
        stack->setCurrentWidget(start);
    layout()->activate();
    // Keep literal #, ? and % in the file name when saving a word's source.
    controller.open(absolute, stack->size(), absolute, restart, position, start->openingThumbnail(),
                    fingerprint);
}

void LibrarySession::closed()
{
    cpus.release();
    // The book's progress is saved once its engine has drained. The Library
    // updates the book's tile then, if it already shows.
    shell::recordLibraryProgress(controller, store, openedKey);
    const auto recent = controller.takeRecentBook(store);
    if (!asleep && !afterClose && !recent.isEmpty()) {
        start->applyLibraryTheme(controller.preferences(), controller.fontInputs());
        ui::WidgetTheme::set(this, ui::WidgetTheme::local(start));
        keepWindowActive();
        claimRefresh();
        const auto &locked = store.index().recentOnly;
        const auto entry = locked.constFind(recent);
        LibraryOpening opening{ !libraryEnabled || libraryEnabled() };
        opening.reader = RecentReader::Nickel;
        const bool dispatched = entry == locked.cend()
                ? openBook(recent)
                : openNativeBook && openNativeBook(entry->nativeId, opening);
        if (dispatched) {
            // A local opening keeps the captured page until its delayed loader
            // or the new reader is visible. Nickel has already taken its copy.
            if (controller.idle())
                delete std::exchange(switchFrame, nullptr);
            return;
        }
        // A refused switch uses the current return destination.
    }
    std::unique_ptr<QWidget> frame(std::exchange(switchFrame, nullptr));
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
    // A pending My Books request belongs to Nickel until the document opens.
    // Cancel uncovers the original view. Only a failure retries the book there.
    auto fallback = std::exchange(documentFallback, {});
    if (fallback || (libraryEnabled && !libraryEnabled())) {
        if (!failed)
            fallback = {};
        finish([this, fallback] {
            emit exited();
            if (fallback)
                fallback();
        });
        return;
    }
    if (!std::exchange(returnedEarly, false)) {
        returnToLibrary();
        controller.prepareReaderControls(stack->size(), controlsOnly);
        return;
    }
    controller.prepareReaderControls(stack->size(), controlsOnly);
    // The book's widgets went with the drain.
    keepWindowActive();
}

void LibrarySession::showLibrary()
{
    start->applyLibraryTheme(controller.preferences(), controller.fontInputs());
    // The theme can have changed in the book.
    ui::WidgetTheme::set(this, ui::WidgetTheme::local(start));
    if (!failed)
        start->showLibrary();
    stack->setCurrentWidget(start);
    // USB also returns here before removing the page. After a Recent Books
    // switch, the next Library would otherwise open with no active window.
    keepWindowActive();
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
    start->library()->prepareForSleep();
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
