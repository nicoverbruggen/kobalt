#pragma once
#include "platforms/standalone/reader.h"
#include "library/library_store.h"
#include <QWidget>
#include <functional>
#include <memory>

class QStackedWidget;

namespace kobalt {
class WindowPresentation;

namespace standalone {
class StartScreen;
}

namespace nickel {
// Standalone Mode's full-screen Library over Nickel. It opens book files
// directly, like the standalone apps: no Nickel volume, no Nickel progress
// and no reading sessions in Nickel's database. It shares Kobalt's profile, so
// settings, positions and annotations stay the same in both modes.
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

    // Between Nickel's sleep and wake, also while the Library still covers the screen.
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
    // Closes an open book, saves the library and hides the session, then runs
    // `done`. Used for Exit Kobalt, USB and shutdown.
    void finish(std::function<void()> done);

signals:
    // The session finished and can be deleted.
    void exited();

protected:
    // While the Library shows without a book, Nickel's windows are paused
    // and its dialogs, such as the USB question, open above the Library.
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    // Hides the Library after Nickel's window has repainted under it.
    void uncoverNickel();
    standalone::ReaderController controller;
    library::Store store;
    QString root, openedKey;
    QStackedWidget *stack = nullptr;
    standalone::StartScreen *start = nullptr;
    std::function<void()> afterClose;
    std::unique_ptr<WindowPresentation> presentation;
    bool failed = false, asleep = false;
    void openBook(const QString &path, const QString &position = {});
    void recordProgress();
    void closed();
    const library::Book *bookFor(const QString &identity) const;
};
} // namespace nickel
} // namespace kobalt
