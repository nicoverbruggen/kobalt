#pragma once
#include "book_menu.h"
#include "reading_cpus.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "library/library_store.h"
#include <QWidget>
#include <functional>
#include <memory>
#include <utility>

class QStackedWidget;

namespace kobalt {
namespace shell {
class StartScreen;
}

namespace nickel {
// A local book can be the first book after startup or USB. The opening
// worker prepares the same dictionaries as a book opened through Nickel.
struct LibraryDictionaries
{
    QString directory;
    std::function<void()> prepared;

    void bind(ReaderLifecycleController &controller) const
    {
        if (directory.isEmpty())
            return;
        controller.setUserDictionaryDirectory(directory);
        // A cancelled or failed opening must leave the next one eligible.
        QObject::connect(&controller, &ReaderLifecycleController::opened, &controller,
                         [&controller, done = prepared]() mutable {
                             controller.setUserDictionaryDirectory({});
                             if (done)
                                 std::exchange(done, {})();
                         });
    }
};

// The Library is a page in Nickel's view stack. Local documents open inside
// the page. A book from My Books must go through Nickel's own opening action.
class LibrarySession final : public QWidget
{
    Q_OBJECT
public:
    LibrarySession(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                   std::function<ReaderHostServices()> services, QString root,
                   library::Scanner::Catalogue catalogue = {},
                   LibraryDictionaries dictionaries = {});
    ~LibrarySession() override;

    std::function<bool(const QString &identity)> canOpenLockedBook;
    std::function<bool(const QString &identity, LibraryOpening opening)> openNativeBook;

    ReaderWindow *reader() const { return controller.window(); }

    // A book is open and reading. The reader window also exists while a book
    // opens or closes; those moments sleep like the Library without a book.
    bool reading() const { return controller.reading(); }

    bool idle() const { return controller.idle(); }

    // A Nickel book reset saved data but no reader could show it.
    void showRecoveryNotice(ReaderNotice notice);

    std::function<void()> documentFallback;
    // A local document selected in My Books can arrive before the first scan.
    void openDocument(const QString &path, const QString &position = {},
                      const QString &fingerprint = {});

    // Between Nickel's sleep and wake.
    bool sleeping() const { return asleep; }

    // The open book's ContentID, or empty.
    QString bookIdentity() const;
    // For the sleep and power-off screen outside a book: the open or most
    // recently opened book, its Library details and its full-size cover.
    QString lastBookIdentity() const;
    bool bookDetails(const QString &identity, QString *title, QString *author, int *percent) const;
    QImage cover(const QString &identity, QSize screen) const;
    // What the Library shows, or a null image while it is hidden.
    QImage screen();

    // Nickel's lifecycle, routed here by the coordinator while the session exists.
    void sleep();
    void sleepViewReady();
    void prepareWake();
    void cancelWake();
    void wake();
    // Closes an open book and saves the library, then runs `done`. Used for
    // Exit Kobalt, USB and shutdown.
    using CloseReason = ReaderLifecycleController::CloseReason;
    void finish(std::function<void()> done, CloseReason reason = CloseReason::Interactive);

signals:
    // The session finished and can be deleted.
    void exited();
    void booksChanged();

protected:
    void showEvent(QShowEvent *event) override;

private:
    ReadingCpus cpus;
    ReaderLifecycleController controller;
    library::Store store;
    QString root, openedKey;
    QStackedWidget *stack = nullptr;
    shell::StartScreen *start = nullptr;
    QWidget *switchFrame = nullptr;
    std::function<void()> afterClose;
    std::function<bool()> libraryEnabled;
    bool failed = false, asleep = false;
    // The Library returned when the book hid, before its engine drained.
    bool returnedEarly = false;
    bool openBook(const QString &path, const QString &position = {},
                  const QString &fingerprint = {});
    void closed();
    // Shows the Library in the session's stack, in the book's theme.
    void showLibrary();
    // Shows the Library after a book, with one clean refresh.
    void returnToLibrary();
    void keepWindowActive();
    // Kobalt's refresh rules apply to the Library while no book is open.
    void claimRefresh();
    const library::Book *bookFor(const QString &identity) const;
};
} // namespace nickel
} // namespace kobalt
