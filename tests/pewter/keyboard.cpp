#include "hosts/kobo/common/native_keyboard.h"
#ifndef Q_MOC_RUN
#  include "platform/api/keyboard_state.h"
#  include "support/reading_density.h"
#  include "hosts/kobo/common/library_session.h"
#  include "hosts/kobo/common/home_sleep_screen.h"
#  include "library/book_metadata.h"
#  include "assets/font_catalog.h"
#  include "hosts/kobo/common/reader_host_services.h"
#  include "hosts/shared/start_screen.h"
#  include "hosts/shared/canvas.h"
#  include "app/library/library_view.h"
#endif
#include <QPushButton>
#include <QTemporaryDir>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFile>
#include <QApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTextEdit>
#include <QMetaType>
#include <QVariant>
#include <cstdio>
#include <cstdlib>

enum KeyboardScript : int { Latin, Symbols };

// These synthetic widgets model the adapter's ownership contract, not Nickel's layout.
class KeyboardReceiver final : public QObject
{
    Q_OBJECT
public:
    KeyboardReceiver(QLineEdit *editor, bool password);
    KeyboardReceiver(QTextEdit *editor, bool password);
    char padding[36 - sizeof(QObject)];
};

KeyboardReceiver::KeyboardReceiver(QLineEdit *editor, bool password) : QObject(editor)
{
    setProperty("password", password);
}

KeyboardReceiver::KeyboardReceiver(QTextEdit *editor, bool password) : QObject(editor)
{
    setProperty("password", password);
    setProperty("text", true);
}

class SearchKeyboardController final : public QObject
{
    Q_OBJECT
public:
    explicit SearchKeyboardController(QWidget *view) : QObject(view) { }

    void setReceiver(KeyboardReceiver *value, bool owned);
    void setGoText(const QString &text);
    QPointer<KeyboardReceiver> receiver;
signals:
    void commitRequested();
    void returnPressed();
    void languageChanged(KeyboardScript script);
};

void SearchKeyboardController::setReceiver(KeyboardReceiver *value, bool owned)
{
    receiver = value;
    setProperty("owned", owned);
}

void SearchKeyboardController::setGoText(const QString &text)
{
    setProperty("caption", text);
}

class KeyboardFrame final : public QWidget
{
    Q_OBJECT
public:
    explicit KeyboardFrame(QWidget *parent);
    ~KeyboardFrame() override;
    QObject *createKeyboard(KeyboardScript script, const QLocale &locale);

    QSize sizeHint() const override { return QSize(600, 240); }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    char padding[40 - sizeof(QWidget)];
#else
    char padding[28 - sizeof(QWidget)];
#endif
};

KeyboardFrame::KeyboardFrame(QWidget *parent) : QWidget(parent) { }

KeyboardFrame::~KeyboardFrame() = default;

QObject *KeyboardFrame::createKeyboard(KeyboardScript script, const QLocale &)
{
    if (auto *previous = findChild<QWidget *>("fakeKeyboardView"))
        delete previous;
    setProperty("script", int(script));
    auto *view = new QWidget(this);
    view->setObjectName("fakeKeyboardView");
    return new SearchKeyboardController(view);
}

static void require(bool value, const char *message)
{
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

// The production archive can reference the loader through shared UI objects.
// This keyboard test must never install process-wide hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    require(false, "keyboard test attempted to install a loader hook");
    return nullptr;
}

// Exercise the real Library session and its replaceable view with no native book selected.
void librarySleep()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "temporary Library sleep profile");
    storage::Paths paths;
    paths.directory = directory.path();
    library::Index seed;
    require(seed.loadDatabase(directory.path()), "open Library sleep profile");
    seed.addFolder({ directory.path(), "Books" });
    for (int i = 0; i < 18; ++i) {
        QFile file(directory.path() + '/' + QString::number(i) + ".epub");
        require(file.open(QIODevice::WriteOnly), "create Library scan entry");
        file.close();
        // Two unchanged catalogue entries, followed by new unreadable books.
        if (i < 2) {
            library::Book book;
            book.folder = directory.path();
            book.key = file.fileName();
            book.name = QFileInfo(file).fileName();
            book.modified = QFileInfo(file).lastModified().toMSecsSinceEpoch();
            book.metadata = library::metadataVersion;
            book.opened = i + 1;
            seed.books.insert(book.key, book);
        }
    }
    require(seed.saveDatabase(directory.path()), "save Library sleep profile");
    const auto recent = directory.path() + "/1.epub";
    const auto previous = "file://" + directory.path() + "/0.epub";
    nickel::LibrarySession session(paths, {}, {}, nickel::readerHostServices, directory.path());
    auto *start = session.findChild<shell::StartScreen *>();
    nickel::HomeSleepScreen sleep(paths, nullptr);
    nickel::LibrarySleepSource source;
    int selections = 0;
    source.identity = [&] {
        ++selections;
        return session.lastBookIdentity();
    };
    sleep.setLibrarySource(source);
    selections = 0;
    QObject::connect(&session, &nickel::LibrarySession::booksChanged, &sleep,
                     &nickel::HomeSleepScreen::refreshBook);
    QElapsedTimer elapsed;
    elapsed.start();
    const auto ready = [&](const QString &identity) {
        while ((!sleep.bookReady(identity) || start->library()->isScanning())
               && elapsed.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        return sleep.bookReady(identity) && !start->library()->isScanning();
    };
    require(ready("file://" + recent), "last opened Library book not ready for sleep");
    std::printf("Library sleep scan: selections=%d us=%lld\n", selections,
                static_cast<long long>(elapsed.nsecsElapsed() / 1000));
    require(selections == 1, "new Library books caused repeated sleep selection");
    auto *first = start->library();
    QJsonObject preferences;
    preferences["interface_text_size"] = 125;
    start->applyLibraryTheme(preferences, {});
    require(first != start->library(), "interface text size did not replace Library view");
    start->removeBookRequested(recent);
    require(session.lastBookIdentity() == previous, "removal left a stale Library selection");
    require(!sleep.bookReady("file://" + recent), "text size change lost sleep notification");
    elapsed.restart();
    require(ready(previous), "second Library book did not load before sleep");
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Export the same metatype interfaces that the adapter checks before allocation.
    require(QMetaType::fromType<KeyboardFrame>().sizeOf() == 40, "frame ABI size");
    require(QMetaType::fromType<KeyboardReceiver>().sizeOf() == 36, "receiver ABI size");
#endif
    QWidget host;
    host.resize(600, 800);
    QLineEdit editor(&host);
    host.show();
    kobalt::NativeKeyboard keyboard(&host, &editor);
    keyboard.setSubmitText(QStringLiteral("Find"));
    require(keyboard.show(), "native keyboard did not open");
    auto *frame = host.findChild<KeyboardFrame *>("searchKeyboard");
    require(frame && frame->isVisible(), "native frame is missing");
    require(frame->geometry() == QRect(0, 560, 600, 240), "keyboard placement");
    require(kobalt::platform::ownsKeyboardBounds(&host, frame)
                    && kobalt::platform::nativeKeyboardEditor(&editor),
            "Native keyboard did not claim the frame and editor");
    require(kobalt::platform::keyboardBounds(&host) == frame->geometry(), "keyboard bounds");
    require(kobalt::platform::keyboardEditorBounds(&host).isEmpty(),
            "native keyboard inherited custom refresh bounds");
    auto *controller = frame->findChild<SearchKeyboardController *>();
    require(controller && controller->receiver, "receiver was not attached");
    require(controller->receiver->parent() == &editor, "receiver ownership");
    require(controller->property("owned").toBool(), "receiver attach mode");
    require(controller->property("caption").toString() == QStringLiteral("Find"), "submit caption");
    int submitted = 0;
    keyboard.submitted = [&] {
        ++submitted;
        keyboard.hide();
    };
    emit controller->commitRequested();
    emit controller->returnPressed();
    require(submitted == 1, "duplicate submission");
    require(!kobalt::platform::ownsKeyboardBounds(&host, frame)
                    && !kobalt::platform::nativeKeyboardEditor(&editor),
            "Dismissal left the native frame or editor active");
    require(kobalt::platform::keyboardBounds(&host).isEmpty(), "hidden bounds remained");
    require(keyboard.show(), "keyboard did not reopen");
    emit controller->languageChanged(Symbols);
    QCoreApplication::processEvents();
    require(frame->property("script").toInt() == Symbols,
            "language change did not rebuild keyboard");
    require(frame->isVisible(), "language change hid keyboard");
    controller = frame->findChild<SearchKeyboardController *>();
    emit controller->languageChanged(Latin);
    editor.clearFocus();
    keyboard.hide();
    QCoreApplication::processEvents();
    require(!frame->isVisible(), "a queued language change reopened a dismissed keyboard");
    require(keyboard.show(), "the dismissed keyboard did not reopen explicitly");
    require(frame->property("script").toInt() == Latin,
            "explicit reopening lost the pending language choice");
    keyboard.hide();
    {
        kobalt::NativeKeyboard temporary(&host, &editor);
        require(temporary.show(), "temporary keyboard did not open");
    }
    require(kobalt::platform::keyboardBounds(&host).isEmpty(),
            "destroyed keyboard bounds remained");
    auto *nested = new QWidget(&host);
    auto *nestedEditor = new QLineEdit(nested);
    auto *nestedKeyboard = new kobalt::NativeKeyboard(nested, nestedEditor);
    nested->show();
    require(nestedKeyboard->show(), "nested keyboard did not open");
    delete nested;
    require(kobalt::platform::keyboardBounds(&host).isEmpty(), "host destruction retained bounds");
    {
        // A note uses Nickel's receiver for a text box of several lines.
        QTextEdit text(&host);
        text.show();
        kobalt::NativeKeyboard textKeyboard(&host, &text);
        require(textKeyboard.show(), "text box keyboard did not open");
        // The first keyboard's frame is still a child of the host.
        SearchKeyboardController *textController = nullptr;
        for (auto *frame : host.findChildren<KeyboardFrame *>("searchKeyboard"))
            for (auto *controller : frame->findChildren<SearchKeyboardController *>())
                if (controller->receiver && controller->receiver->parent() == &text)
                    textController = controller;
        require(textController, "text box receiver was not attached");
        require(textController->receiver->property("text").toBool(),
                "text box used the single-line receiver");
        // Waking shows the keyboard with its parent, without a new focus event.
        const QRect bounds = kobalt::platform::keyboardBounds(&host);
        require(!bounds.isEmpty(), "text box did not reserve keyboard space");
        host.hide();
        require(kobalt::platform::keyboardBounds(&host).isEmpty(), "hidden frame kept bounds");
        host.show();
        require(kobalt::platform::keyboardBounds(&host) == bounds
                        && kobalt::platform::nativeKeyboardEditor(&text),
                "waking did not restore the note keyboard bounds");
        textKeyboard.hide();
        host.hide();
        host.show();
        require(kobalt::platform::keyboardBounds(&host).isEmpty(),
                "waking reopened a dismissed keyboard");
    }
    {
        QTemporaryDir directory;
        require(directory.isValid(), "temporary Library profile");
        kobalt::storage::Paths paths;
        paths.directory = directory.path();
        // A Touch opens the Library before any Nickel book has set the density.
        qputenv("PRODUCT", "trilogy");
        kobalt::nickel::LibrarySession session(paths, {}, {}, kobalt::nickel::readerHostServices,
                                               directory.path());
        auto *start = session.findChild<kobalt::shell::StartScreen *>();
        auto *view = start->library();
        auto *query = view->findChild<QLineEdit *>("librarySearchQuery");
        session.resize(600, 800);
        session.show();
        session.activateWindow();
        QCoreApplication::processEvents();
        auto *search = view->findChild<QPushButton *>("librarySearch");
        auto *grid = view->findChild<QPushButton *>("libraryViewGrid");
        require(grid && grid->width() == 58 && search && search->width() == 66,
                "Touch Library controls must use 167 ppi before the first book opens");
        require(kobalt::readingPpi.load() == 167, "Touch book layout must use the panel density");
        search->click();
        auto *frame = start->libraryCanvas()->findChild<KeyboardFrame *>(
                "searchKeyboard", Qt::FindDirectChildrenOnly);
        require(frame && frame->isVisible(), "Library keyboard must be on the canvas");
        auto *controller = frame->findChild<SearchKeyboardController *>();
        require(query && controller && controller->receiver
                        && controller->receiver->parent() == query,
                "Library keyboard must type into the embedded search field");
        query->setText("book");
        emit controller->commitRequested();
        require(!frame->isVisible(), "submitting the Library query must hide the keyboard");
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(query, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(5, 5), QPointF(5, 5),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(query, &release);
        QCoreApplication::processEvents();
        require(frame->isVisible(), "tapping the submitted query must reopen the keyboard");
        // After sleep, Qt can report no focus for the field that the reader taps.
        emit controller->commitRequested();
        query->clearFocus();
        QCoreApplication::processEvents();
        require(!frame->isVisible(), "the submitted query must keep the keyboard hidden");
        QApplication::sendEvent(query, &release);
        QCoreApplication::processEvents();
        require(frame->isVisible(), "tapping a query without focus must open the keyboard");
        view->findChild<QPushButton *>("librarySort")->click();
        require(!frame->isVisible() && query->text() == "book",
                "sort must preserve the query and hide the keyboard");
    }
    librarySleep();
    std::puts("PASS: native keyboard construction, ownership, submission, language, text box and "
              "cleanup");
}

#include "keyboard.moc"
