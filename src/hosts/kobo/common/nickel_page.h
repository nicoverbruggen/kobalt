#pragma once
#include <QPointer>
#include <QWidget>
#include <functional>
#include <memory>

// Classic nested namespaces: Qt 5.2's moc reads this header.
namespace kobalt {
namespace nickel {
class PageController;

// Shows a Kobalt widget as a page of Nickel's view stack, the way Nickel shows
// its own reader: through a controller that MainWindowController pushes and
// pops. Nickel then hides its status bar and nav footer, lays its own views
// (sleep, power-off, low battery, USB) and dialogs over the page, and tells
// the page when that happens. See doc/nickel-views.md.
//
// Nickel owns the page from the push on. It deletes the page, and the
// controller with it, when Kobalt pops it and when Nickel clears its stack,
// as it does at USB connect. After retire(), Kobalt owns the page again. The
// page is a plain container: the content widget that Kobalt pushes stays
// Kobalt's. It leaves the page, hidden and without a parent, before the page
// goes.
class NickelPage final
{
public:
    struct Events
    {
        // Nickel shows the page: after the push, and again when a view of
        // Nickel's own that covered it goes, such as the sleep view at wake.
        std::function<void()> appearing;
        // A view of Nickel's own covers the page, or the page is leaving.
        std::function<void()> disappearing;
        // Nickel clears its stack, or Kobalt pops the page while it is not the
        // top one. A pop of the top page only calls `disappearing`. The content
        // has already left the page.
        std::function<void()> leaving;
    };

    // Whether Nickel's status bar and nav footer show with the page.
    enum class Bars {
        // Full screen, as Nickel's reader.
        Hidden,
        // Below the status bar and above the nav footer, as the page of a
        // tab. Nickel marks none of its own tabs for the page.
        Kept,
    };

    NickelPage() = default;
    ~NickelPage();
    NickelPage(const NickelPage &) = delete;
    NickelPage &operator=(const NickelPage &) = delete;

    // Whether this firmware has the controller functions. Resolves symbols
    // only, so it is safe while Nickel starts.
    static bool supported();
    // Whether the controller functions exist and Nickel's window is there.
    static bool available();

    // Shows `content` in a new page. Returns false, and leaves `content` as it
    // was, when Nickel's functions are missing or a page is already pushed.
    bool push(QWidget *content, Events events, Bars bars = Bars::Hidden);
    // Reserve a hidden child without adding it to Nickel's history.
    // open() will push it only if the stack is still the same.
    QWidget *prepare();
    // Pushes the prepared page or a new empty page. Give its child to
    // `place` so it keeps the same parent and style sheets. Returns null
    // when Nickel's functions are missing or a page is already pushed.
    QWidget *open(Events events, Bars bars = Bars::Hidden);
    // Puts content that was created as a child of the opened page into it.
    // The content stays hidden until its owner shows it. Returns false for
    // content that is not a child of the page.
    bool place(QWidget *content);
    // Install the shelf in a new page or in the page of a closed book.
    bool showLibrary(QWidget *library);
    // Keep the last frame on the page while the book or shelf closes.
    // A parked reader can stay here until the next place() or a stack clear.
    bool holdForSwitch();

    // Pops the page but keeps it, with its hidden content, as the prepared page
    // of the returned object. The content keeps its parent, so Qt does not
    // style all of its widgets again. Only when canRetire().
    bool canRetire() const;
    std::unique_ptr<NickelPage> retire();

    // On cancellation, move the reset reader off the page Nickel will delete.
    std::unique_ptr<NickelPage> parkHeldReader();

    QWidget *heldPage() const { return heldFrame ? page.data() : nullptr; }

    void reveal();
    // Takes the content out and removes the page from Nickel's stack. Nickel
    // calls `disappearing`, deletes the page, and shows its view underneath
    // again.
    void pop();

    // The content, while it is in the page.
    QWidget *content() const;
    // Between `appearing` and `disappearing`: the page is Nickel's current view.
    bool shown() const;

private:
    QPointer<QWidget> pending;
    QPointer<QWidget> page, content_;
    QPointer<QWidget> heldFrame, heldReader;
    // The content of an opened page, for Nickel's removal of that page.
    std::shared_ptr<QPointer<QWidget>> placed;
    QPointer<PageController> controller;
};
} // namespace nickel
} // namespace kobalt
