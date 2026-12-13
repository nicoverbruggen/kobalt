#pragma once
#include "hosts/standalone/reader.h"
#include "library/library_store.h"
#include <QWidget>
#include <functional>
#include <memory>

class QStackedWidget;

namespace kobalt {
namespace standalone {
class StartScreen;
}

namespace nickel {
// Standalone Mode's Library, shown as a page of Nickel's view stack. It opens
// book files directly, like the standalone apps: no Nickel volume, no Nickel
// progress and no reading sessions in Nickel's database. It shares Kobalt's
// profile, so settings, positions and annotations stay the same in both
// modes. A book's reader replaces the Library inside the session, as it does
// in the standalone apps' windows.
class LibrarySession final : public QWidget
{
    Q_OBJECT
public:
    LibrarySession(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                   std::function<ReaderHostServices()> services, QString root);
    ~LibrarySession() override;

    ReaderWindow *reader() const { return controller.window(); }

    // A book is open and reading. The reader window also exists while a book
    // opens or closes; those moments sleep like the Library without a book.
    bool reading() const { return controller.reading(); }

    bool idle() const { return controller.idle(); }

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
    using CloseReason = standalone::ReaderController::CloseReason;
    void finish(std::function<void()> done, CloseReason reason = CloseReason::Interactive);

signals:
    // The session finished and can be deleted.
    void exited();
    void booksChanged();

protected:
    void showEvent(QShowEvent *event) override;

private:
    standalone::ReaderController controller;
    library::Store store;
    QString root, openedKey;
    QStackedWidget *stack = nullptr;
    standalone::StartScreen *start = nullptr;
    std::function<void()> afterClose;
    bool failed = false, asleep = false;
    // The Library returned when the book hid, before its engine drained.
    bool returnedEarly = false;
    void openBook(const QString &path, const QString &position = {});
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
