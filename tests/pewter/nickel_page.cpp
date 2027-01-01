#include "hosts/kobo/common/home_navigation.h"
#include "hosts/kobo/common/nickel_controller.h"
#include "hosts/kobo/common/nickel_page.h"
#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QStackedWidget>
#include <QStringList>
#include <cstdio>
#include <memory>

// Nickel's view stack as doc/nickel-views.md describes it, under the names and
// signatures that nickel_page.cpp resolves. The executable exports them.
namespace {
QStringList calls;
int failures = 0;

void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

// Runs the deleteLater calls that Nickel's popView makes.
void deliverDeletes()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
} // namespace

class MainWindowController
{
public:
    static MainWindowController *sharedInstance();
    void push(AbstractController *controller, bool flag);
    void pop(AbstractController *controller);
    QWidget *currentView() const;

    // Sleep and wake: Nickel's power view covers the top view and goes again.
    void coverTop();
    void uncoverTop();
    // A USB connect: every pushed controller goes.
    void clear();

    QStackedWidget *pages = nullptr;
    QList<AbstractController *> controllers;
    bool clearing = false;

private:
    void remove(AbstractController *controller, bool top);
};

MainWindowController *MainWindowController::sharedInstance()
{
    static MainWindowController controller;
    return &controller;
}

namespace {
QWidget *loadedView(AbstractController *controller)
{
    // As Nickel's ensureViewLoaded: load the view, and make the controller
    // a child of it.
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

QWidget *MainWindowController::currentView() const
{
    return pages->currentWidget();
}

namespace {
QString bars(const QWidget *view)
{
    QString state;
    for (const char *name : { "showTitle", "showIndicators", "showStatusBottomLine" })
        state += view->property(name).isValid() ? QString::number(view->property(name).toBool())
                                                : QStringLiteral("-");
    return QStringLiteral("bars(%1)").arg(state);
}
} // namespace

void MainWindowController::push(AbstractController *controller, bool flag)
{
    calls << QStringLiteral("push(%1)").arg(int(flag));
    check(dynamic_cast<QObject *>(controller) != nullptr, "the controller is a QObject");
    if (!controllers.isEmpty())
        controllers.last()->viewWillDisappear();
    controllers.append(controller);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Firmware 6 prepares the controller before it loads and pushes the view.
    controller->viewWillAppear();
    QWidget *view = loadedView(controller);
    pages->addWidget(view);
    pages->setCurrentWidget(view);
#else
    QWidget *view = loadedView(controller);
    pages->addWidget(view);
    pages->setCurrentWidget(view);
    controller->viewWillAppear();
#endif
    calls << QStringLiteral("navSection(%1)").arg(controller->navSection()) << bars(view);
}

void MainWindowController::remove(AbstractController *controller, bool top)
{
    if (top)
        controller->viewWillDisappear();
    // A pop of the top controller does not announce that its view goes.
    if (!top || clearing)
        controller->viewWillBeDestroyed();
    controllers.removeOne(controller);
    QWidget *view = loadedView(controller);
    view->setVisible(false);
    view->deleteLater();
    pages->removeWidget(view);
}

void MainWindowController::pop(AbstractController *controller)
{
    calls << QStringLiteral("pop");
    if (!pages)
        return;
    check(controllers.contains(controller), "pop gets a pushed controller");
    remove(controller, !controllers.isEmpty() && controllers.last() == controller);
    if (!controllers.isEmpty())
        controllers.last()->viewWillAppear();
}

void MainWindowController::coverTop()
{
    controllers.last()->viewWillDisappear();
}

void MainWindowController::uncoverTop()
{
    controllers.last()->viewWillAppear();
}

void MainWindowController::clear()
{
    calls << QStringLiteral("clear");
    clearing = true;
    while (!controllers.isEmpty())
        remove(controllers.last(), true);
    clearing = false;
}

using kobalt::nickel::NickelPage;

namespace {
struct Recorder
{
    QStringList events;

    NickelPage::Events events_for()
    {
        return { [this] { events << "appearing"; }, [this] { events << "disappearing"; },
                 [this] { events << "leaving"; } };
    }
};

QWidget *newPage()
{
    auto *page = new QWidget;
    page->setObjectName("kobaltPage");
    new QWidget(page);
    return page;
}

// Push, sleep and wake, then Kobalt's own pop.
void pushAndPop()
{
    Recorder recorder;
    NickelPage page;
    std::unique_ptr<QWidget> content(newPage());
    QPointer<QWidget> view = content.get();
    check(page.push(view, recorder.events_for()), "the page is pushed");
    check(calls.contains("navSection(0)"), "a full-screen page hides Nickel's nav footer");
    check(calls.contains("bars(000)"), "a full-screen page hides Nickel's status bar");
    QPointer<QWidget> container = view->parentWidget();
    check(container && container != view, "the content is in a page of its own");
    check(page.shown(), "the pushed page is shown");
    check(page.content() == view, "the content is in the page");
    std::unique_ptr<QWidget> second(newPage());
    check(!page.push(second.get(), {}), "a second page is refused while one is pushed");
    check(!second->parentWidget(), "a refused content stays as it was");
    deliverDeletes();

    auto *nickel = MainWindowController::sharedInstance();
    nickel->coverTop();
    check(!page.shown(), "the sleep view hides the page");
    nickel->uncoverTop();
    check(page.shown(), "the page shows again at wake");

    page.pop();
    check(!page.shown(), "the popped page is not shown");
    page.pop();
    deliverDeletes();
    check(!container, "Nickel deletes the popped page");
    check(view && !view->parentWidget() && view->isHidden(),
          "the content leaves the page, hidden, and stays Kobalt's");
    check(!page.content(), "a popped page has no content");
    check(recorder.events
                  == QStringList({ "appearing", "disappearing", "appearing", "disappearing" }),
          "Kobalt hears each step in Nickel's order");
    check(calls.count("pop") == 1, "a second pop does nothing");
}

// A USB connect clears the stack: the owner hears it, and its own pop and its
// destructor afterwards do nothing.
void clearedByNickel()
{
    calls.clear();
    Recorder recorder;
    std::unique_ptr<QWidget> content(newPage());
    QPointer<QWidget> view = content.get(), container;
    {
        NickelPage page;
        page.push(view, recorder.events_for());
        container = view->parentWidget();
        MainWindowController::sharedInstance()->clear();
        check(view && !view->parentWidget(), "the content leaves a cleared page");
        check(!page.shown(), "a cleared page is not shown");
        page.pop();
    }
    deliverDeletes();
    check(!container, "Nickel deletes the cleared page");
    check(view, "the content of a cleared page stays Kobalt's");
    check(recorder.events == QStringList({ "appearing", "disappearing", "leaving" }),
          "Kobalt hears the clear");
    check(!calls.contains("pop"), "Kobalt does not pop a page Nickel cleared");
}

// The owner may give up the page while Nickel removes it.
void ownerGoneWhileLeaving()
{
    calls.clear();
    auto page = std::make_unique<NickelPage>();
    std::unique_ptr<QWidget> content(newPage());
    QPointer<QWidget> view = content.get();
    page->push(view, { {}, {}, [&page] { page.reset(); } });
    QPointer<QWidget> container = view->parentWidget();
    MainWindowController::sharedInstance()->clear();
    deliverDeletes();
    check(!page, "the owner went during leaving");
    check(!container && view, "Nickel deletes the page, not the content");
    check(!calls.contains("pop"), "the owner's destructor does not re-enter Nickel");
}

// An owner that goes first takes its page out of Nickel's stack.
void ownerGoneFirst()
{
    calls.clear();
    std::unique_ptr<QWidget> content(newPage());
    QPointer<QWidget> view = content.get(), container;
    {
        NickelPage page;
        page.push(view, {});
        container = view->parentWidget();
    }
    deliverDeletes();
    check(calls.contains("pop"), "the owner pops its page when it goes");
    check(!container && view && !view->parentWidget(), "Nickel deletes the page, not the content");
    check(MainWindowController::sharedInstance()->controllers.isEmpty(), "no controller is left");
}

// A hidden page stays out of history and can only open in its original stack.
void prepareBeforeOpen()
{
    auto *nickel = MainWindowController::sharedInstance();
    auto *home = nickel->currentView();
    const int count = nickel->pages->count();
    QPointer<QWidget> unused;
    {
        NickelPage page;
        unused = page.prepare();
        check(unused && unused->isHidden() && unused->parentWidget() == nickel->pages,
              "the hidden page has its final parent");
        check(page.prepare() == unused && nickel->pages->count() == count
                      && nickel->currentView() == home && !page.shown(),
              "preparing twice leaves the history unchanged");
    }
    check(!unused, "discarding a pending page releases it");

    NickelPage page;
    QPointer<QWidget> prepared = page.prepare();
    QPointer<QWidget> child = new QWidget(prepared);
    child->hide();
    check(page.open({}) == prepared && page.shown(), "the prepared page is pushed");
    check(page.place(child) && child->isHidden(), "the prebuilt reader stays hidden");
    nickel->clear();
    deliverDeletes();
    check(!prepared && child && !child->parentWidget(), "the reader survives a clear");
    delete child.data();

    NickelPage stale;
    QPointer<QWidget> old = stale.prepare();
    QStackedWidget replacement;
    replacement.addWidget(new QWidget(&replacement));
    auto *original = nickel->pages;
    nickel->pages = &replacement;
    check(stale.open({}) && !old, "a different stack discards the old page");
    stale.pop();
    deliverDeletes();
    nickel->pages = original;
}

// Nickel owns the stack page. Popping it must leave the parked reader alone.
void reuseOnNextPage()
{
    NickelPage first, next;
    QPointer<QWidget> old = first.prepare();
    QPointer<QWidget> reader = new QWidget(old);
    check(first.open({}) == old && first.place(reader), "open the first book");
    auto *pending = next.prepare();
    check(pending && pending != old, "reserve the next page while the first is current");
    reader->hide();
    reader->setParent(pending);
    first.pop();
    deliverDeletes();
    check(!old && reader && reader->parentWidget() == pending, "the reader stays parked");
    check(next.open({}) == pending && next.place(reader), "use the same reader again");
    next.pop();
    deliverDeletes();
    check(reader && !reader->parentWidget(), "an ordinary pop still releases the reader");
    delete reader.data();
}

// A popped page can stay alive with the reader in it, for the next book.
void keepPoppedPage()
{
    auto *nickel = MainWindowController::sharedInstance();
    auto *home = nickel->currentView();
    const int count = nickel->pages->count();
    auto page = std::make_unique<NickelPage>();
    check(!page->canRetire() && !page->retire(), "a page that is not open cannot be kept");
    QPointer<QWidget> host = page->open({});
    QPointer<QWidget> reader = new QWidget(host);
    check(page->place(reader), "place the reader");
    for (int book = 0; book < 3; ++book) {
        reader->show();
        check(page->canRetire(), "an open page with a reader can be kept");
        auto next = page->retire();
        deliverDeletes();
        check(next && !page->shown() && nickel->currentView() == home
                      && nickel->pages->count() == count,
              "the kept page leaves Nickel's stack");
        check(host && host->isHidden() && reader && reader->isHidden()
                      && reader->parentWidget() == host,
              "the reader keeps its parent");
        page = std::move(next);
        check(page->open({}) == host && page->place(reader), "the next book uses the same page");
    }
    nickel->clear();
    deliverDeletes();
    check(!host, "a clear deletes the reused page");
    check(reader && !reader->parentWidget(), "the reader survives the clear");
    delete reader.data();

    // Nickel's request cannot delete a page that was kept before.
    host = page->open({});
    reader = new QWidget(host);
    check(page->place(reader), "place the reader again");
    page = page->retire();
    check(page->open({}) == host, "open the kept page");
    page->pop();
    deliverDeletes();
    check(!host && !reader, "a pop deletes the reused page with a reader left in it");
}

struct Parents : QObject
{
    int changes = 0;
    bool scaled = false;

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::ParentChange) {
            ++changes;
            scaled = qApp->property("fontScale").isValid();
        }
        return false;
    }
};

// Switching books keeps the same stack page through the save and open.
void switchInPlace()
{
    auto *nickel = MainWindowController::sharedInstance();
    for (const QString action :
         { "reuse", "rebuild", "cancel", "cancelToLibrary", "discard", "clear" }) {
        NickelPage page;
        QPointer<QWidget> host = page.open({});
        QPointer<QWidget> reader = new QWidget(host);
        check(page.place(reader), "place the first reader");
        reader->show();
        check(page.holdForSwitch() && !page.content() && page.heldPage() == host,
              "the old page stays on the stack without a live book");
        check(nickel->currentView() == host && host->findChild<QWidget *>("recentBookFrame"),
              "the previous frame covers the switch");
        const bool opening = action == "reuse" || action == "rebuild";
        if (opening) {
            if (action == "rebuild") {
                // Changing the interface size can prevent widget reuse.
                delete reader.data();
                reader = new QWidget(host);
            }
            check(page.place(reader), "bind the next reader");
            reader->show();
            page.reveal();
            check(!page.heldPage() && page.content() == reader && nickel->currentView() == host
                          && !host->findChild<QWidget *>("recentBookFrame"),
                  "reveal the next book without leaving the reader page");
            page.pop();
        } else if (action == "cancel") {
            Parents watcher;
            reader->installEventFilter(&watcher);
            const auto scale = qApp->property("fontScale");
            qApp->setProperty("fontScale", 1.5);
            auto next = page.parkHeldReader();
            check(watcher.changes == 1 && !watcher.scaled,
                  "cancel moves the reader without native font scaling");
            check(qApp->property("fontScale").toDouble() == 1.5,
                  "cancel restores Large Print immediately after the move");
            qApp->setProperty("fontScale", scale);
            check(next && reader && reader->isHidden() && reader->parentWidget() == next->prepare(),
                  "cancel keeps the hidden reader on the next page");
            check(!page.parkHeldReader(), "the hidden reader can only move once");
            page.pop();
            deliverDeletes();
            check(!host && reader && next->open({}) == reader->parentWidget()
                          && next->place(reader),
                  "the next book can reuse the reader after cancelling");
            next->pop();
        } else if (action == "cancelToLibrary") {
            check(page.place(reader) && reader->isHidden(), "prepare the next reader");
            delete reader.data();
            deliverDeletes();
            check(page.heldPage() == host && nickel->currentView() == host
                          && host->findChild<QWidget *>("recentBookFrame"),
                  "late cancellation keeps the previous frame while the reader drains");
            QWidget shelf;
            check(page.showLibrary(&shelf) && nickel->currentView() == host && !page.heldPage(),
                  "the Library replaces the cancelled reader on the same page");
            page.pop();
        } else if (action == "discard") {
            page.pop();
        } else {
            nickel->clear();
        }
        deliverDeletes();
        check(!host && bool(reader) == (opening || action == "cancel"),
              "only the rebound reader survives a pop or stack clear");
        delete reader.data();
    }
}

// The shelf can close for authorization and reopen without exposing the tab.
void libraryRoundTrip()
{
    calls.clear();
    auto *nickel = MainWindowController::sharedInstance();
    auto *tab = nickel->currentView();
    NickelPage page;
    QPointer<QWidget> host = page.prepare();
    QPointer<QWidget> reader = new QWidget(host);
    reader->hide();
    auto shelf = std::make_unique<QWidget>();
    check(page.open({}) == host && page.showLibrary(shelf.get()), "show the first shelf");
    check(reader->isHidden() && page.content() == shelf.get(), "the prepared reader stays hidden");
    check(page.holdForSwitch(), "hold the shelf during authorization");
    shelf.reset();
    deliverDeletes();
    check(page.heldPage() == host && nickel->currentView() == host && page.place(reader),
          "the prepared reader takes the shelf's page after its session is gone");
    reader->show();
    page.reveal();
    check(page.holdForSwitch(), "keep the reading frame during the close");
    shelf = std::make_unique<QWidget>();
    check(page.showLibrary(shelf.get()) && page.content() == shelf.get() && !page.heldPage()
                  && reader->isHidden() && reader->parentWidget() == host,
          "the new shelf replaces the frame and keeps the reader parked");
    check(nickel->currentView() == host && calls.count("push(0)") == 1 && !calls.contains("pop"),
          "Nickel never returns to the tab during the round trip");
    page.pop();
    deliverDeletes();
    check(!host && !reader && !shelf->parentWidget() && nickel->currentView() == tab,
          "only Exit returns to the tab and deletes the parked reader");
    calls.clear();
}

// Content that is built inside an opened page never changes its parent.
void openAndPlace()
{
    calls.clear();
    Recorder recorder;
    NickelPage page;
    QPointer<QWidget> host = page.open(recorder.events_for());
    check(host, "an empty page is opened");
    check(calls.contains("navSection(0)") && calls.contains("bars(000)"),
          "an opened page hides Nickel's bars");
    check(page.shown(), "the opened page is shown");
    check(!page.content(), "an opened page has no content yet");
    check(!page.open({}), "a second page is refused while one is opened");
    std::unique_ptr<QWidget> stranger(newPage());
    check(!page.place(stranger.get()) && !stranger->parentWidget(),
          "content from outside the page is refused and stays as it was");

    Parents parents;
    QPointer<QWidget> view = new QWidget(host);
    view->setObjectName("kobaltPage");
    view->installEventFilter(&parents);
    check(page.place(view), "content built in the page is placed");
    check(page.content() == view, "the placed content is in the page");
    check(view->isHidden(), "placed content stays hidden until its owner shows it");
    check(!page.place(view), "content is placed once");
    view->show();
    check(parents.changes == 0, "placed content never changed its parent");

    auto *nickel = MainWindowController::sharedInstance();
    nickel->coverTop();
    nickel->uncoverTop();
    page.pop();
    deliverDeletes();
    check(!host, "Nickel deletes the opened page");
    check(view && !view->parentWidget() && view->isHidden(),
          "placed content leaves the page, hidden, and stays Kobalt's");
    check(recorder.events
                  == QStringList({ "appearing", "disappearing", "appearing", "disappearing" }),
          "an opened page reports Nickel's steps in order");
    delete view.data();

    // Nickel clears its stack before the content exists, and after.
    {
        NickelPage early;
        QPointer<QWidget> cleared = early.open({});
        nickel->clear();
        deliverDeletes();
        check(!cleared && !early.shown(), "a cleared empty page is gone");
        std::unique_ptr<QWidget> late(newPage());
        check(!early.place(late.get()), "nothing is placed in a cleared page");
    }
    {
        NickelPage placedPage;
        QPointer<QWidget> cleared = placedPage.open({});
        QPointer<QWidget> content = new QWidget(cleared);
        placedPage.place(content);
        nickel->clear();
        deliverDeletes();
        check(!cleared && content && !content->parentWidget(),
              "placed content survives a clear of its page");
        delete content.data();
    }
    check(nickel->controllers.isEmpty(), "no controller is left after the opened pages");
}

// A page with Nickel's bars, such as the Kobalt tab's panel, keeps the status
// bar as the view it covers has it, keeps the nav footer, and marks none of
// Nickel's tabs (sections 1 to 6).
void pageWithBars()
{
    calls.clear();
    // The view underneath shows the status bar without a title, as a tab's page.
    QWidget *covered = MainWindowController::sharedInstance()->currentView();
    covered->setProperty("showTitle", false);
    covered->setProperty("showIndicators", true);
    covered->setProperty("showStatusBottomLine", true);
    std::unique_ptr<QWidget> content(newPage());
    NickelPage page;
    check(page.push(content.get(), {}, NickelPage::Bars::Kept), "the page with bars is pushed");
    check(calls.contains("navSection(7)"), "the page keeps the nav footer and marks no Nickel tab");
    check(calls.contains("bars(011)"), "the page keeps the status bar of the view it covers");
    page.pop();
    deliverDeletes();
    check(content && !content->parentWidget(), "the content leaves the page with bars");
}

void ownerGoneAtExit()
{
    struct Owner : QObject
    {
        NickelPage page;

        ~Owner() override
        {
            check(QCoreApplication::closingDown() && page.shown(),
                  "the owner still has a pushed controller during Qt teardown");
        }
    };

    calls.clear();
    auto *owner = new Owner;
    owner->setParent(qApp);
    auto *stack = MainWindowController::sharedInstance();
    if (!owner->page.open({}) || stack->controllers.size() != 1) {
        check(false, "one page is open at exit");
        return;
    }
    // Destroy the widgets before QApplication, but keep the controller alive
    // until after the owner's NickelPage member goes.
    if (auto *controller = dynamic_cast<QObject *>(stack->controllers.takeLast()))
        controller->setParent(owner);
    stack->pages = nullptr;
}

void homeAfterReaderClose()
{
    kobalt::nickel::HomeNavigation home;
    const auto goHome = [] { MainWindowController::sharedInstance()->clear(); };
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Home, Qt::NoModifier);
    QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier, {}, true);
    calls.clear();
    check(home.request(press, goHome), "Home starts a reader close");
    check(!home.request(press, goHome), "another Home press shares the close");
    home.cancel();
    check(!home.request(release, goHome) && !home.request(repeat, goHome),
          "releasing or holding Home does not restart a cancelled exit");
    home.finish(false);
    check(calls.isEmpty(), "after Keep reading, a menu exit preserves the previous page");

    check(home.request(press, goHome), "a new Home press starts another close");
    check(calls.isEmpty(), "Home waits for the book to close");
    home.finish(false);
    home.finish(false);
    check(calls.count("clear") == 1, "the saved close clears Nickel's stack once");
    check(home.request(press, goHome), "Home can close another book");
    home.finish(true);
    home.finish(false);
    check(calls.count("clear") == 1, "a blocked handoff cannot go Home later");
    calls.clear();
}

void runChecks(int argc, char **argv)
{
    QApplication app(argc, argv);
    QStackedWidget pages;
    pages.addWidget(new QWidget(&pages));
    MainWindowController::sharedInstance()->pages = &pages;
    check(NickelPage::available(), "the controller functions resolve");
    prepareBeforeOpen();
    reuseOnNextPage();
    keepPoppedPage();
    switchInPlace();
    libraryRoundTrip();
    homeAfterReaderClose();
    pushAndPop();
    clearedByNickel();
    ownerGoneWhileLeaving();
    ownerGoneFirst();
    openAndPlace();
    pageWithBars();
    ownerGoneAtExit();
}
} // namespace

int main(int argc, char **argv)
{
    runChecks(argc, argv);
    check(!calls.contains("pop"), "the owner leaves Nickel's stack alone during Qt teardown");
    if (failures)
        return 1;
    std::printf("nickel page checks passed\n");
    return 0;
}
