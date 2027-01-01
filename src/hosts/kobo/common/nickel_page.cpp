#include "nickel_page.h"
#include "native_font_scale.h"
#include "nickel_controller.h"
#include "native_symbol.h"
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QLabel>
#include <QObject>
#include <QVariant>
#include <QStackedLayout>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::nickel {
namespace {
struct Stack
{
    void *(*instance)() = symbol<void *(*)()>("_ZN20MainWindowController14sharedInstanceEv");
    void (*push)(void *, AbstractController *, bool) =
            symbol<void (*)(void *, AbstractController *, bool)>(
                    "_ZN20MainWindowController4pushEP18AbstractControllerb");
    void (*pop)(void *, AbstractController *) = symbol<void (*)(void *, AbstractController *)>(
            "_ZN20MainWindowController3popEP18AbstractController");
    QWidget *(*current)(const void *) =
            symbol<QWidget *(*)(const void *)>("_ZNK20MainWindowController11currentViewEv");

    bool valid() const { return instance && push && pop; }
};

const Stack &stack()
{
    static const Stack functions;
    return functions;
}
} // namespace

// QObject first and AbstractController second, as Nickel's own controllers:
// Nickel finds the QObject with dynamic_cast and watches its destroyed signal.
// Nickel makes the controller a child of its page, so deleting the page
// deletes the controller.
class PageController final : public QObject, public AbstractController
{
public:
    PageController(QWidget *page, NickelPage::Events events, NickelPage::Bars bars)
        : page(page), events(std::move(events)), bars(bars)
    {
        // Nickel's prepareView shows its status bar for a view only while one
        // of these is true. A page with Nickel's bars takes the state of the
        // view it covers, which keeps the bar as it is.
        const QWidget *covered = nullptr;
        if (bars == NickelPage::Bars::Kept && stack().current)
            covered = stack().current(stack().instance());
        for (const char *name : { "showTitle", "showIndicators", "showStatusBottomLine" }) {
            bool visible = false;
            if (bars == NickelPage::Bars::Kept) {
                const QVariant value = covered ? covered->property(name) : QVariant();
                visible = !value.isValid() || value.toBool();
            }
            page->setProperty(name, visible);
        }
    }

    bool shown = false;
    // Nickel is removing the page, so popping it again would re-enter Nickel.
    bool removing = false;

    void loadView() override { view = page; }

    // Firmware 6 calls this before it loads the view.
    void viewWillAppear() override
    {
        diagnostic("nickel-page-appearing", { { "visible", page && page->isVisible() } }, false);
        shown = true;
        if (events.appearing)
            events.appearing();
    }

    void viewWillDisappear() override
    {
        diagnostic("nickel-page-disappearing", { { "visible", page && page->isVisible() } }, false);
        shown = false;
        if (events.disappearing)
            events.disappearing();
    }

    // Nickel removes the page. Firmware 4 does not call viewWillDisappear
    // first when the page is not the top view.
    void viewWillBeDestroyed() override
    {
        diagnostic("nickel-page-leaving", { { "visible", page && page->isVisible() } }, false);
        shown = false;
        removing = true;
        if (events.leaving)
            events.leaving();
    }

    // Kobalt's full-screen pages follow the screen. A page with Nickel's bars
    // keeps Nickel's default, as its tabs do.
    int allowedOrientations() const override
    {
        return bars == NickelPage::Bars::Hidden ? 0xf : AbstractController::allowedOrientations();
    }

    // 0 hides the nav footer. Nickel's sections are 1 to 6 on firmware 4 and
    // 6, and MainNavController::setActiveSection marks no tab for another value.
    int navSection() const override { return bars == NickelPage::Bars::Hidden ? 0 : tabSection; }

private:
    static constexpr int tabSection = 7;
    QPointer<QWidget> page;
    NickelPage::Events events;
    NickelPage::Bars bars;
};

NickelPage::~NickelPage()
{
    pop();
    delete pending.data();
}

bool NickelPage::supported()
{
    return stack().valid();
}

bool NickelPage::available()
{
    return stack().valid() && stack().instance();
}

namespace {
// The content leaves the page before Nickel deletes it.
void release(QWidget *content, QWidget *page)
{
    if (content && page && content->parentWidget() == page) {
        content->hide();
        content->setParent(nullptr);
    }
}
} // namespace

namespace {
const char keptProperty[] = "kobaltKeptPage";

// Nickel's request does not delete a page that was kept before. Delete such a
// page when that request would have run.
void deleteKeptPage(QWidget *page)
{
    if (!page || !page->property(keptProperty).toBool())
        return;

    struct Deleter : QObject
    {
        QPointer<QWidget> page;

        ~Deleter() override { delete page.data(); }
    };

    auto *deleter = new Deleter;
    deleter->page = page;
    deleter->deleteLater();
}
} // namespace

bool NickelPage::push(QWidget *content, Events events, Bars bars)
{
    if (!content || controller || !available()) {
        diagnostic("nickel-page-push-refused",
                   { { "content", bool(content) },
                     { "pushed", bool(controller) },
                     { "available", available() } },
                   DiagnosticSeverity::Warning);
        return false;
    }
    page = new QWidget;
    page->setObjectName(content->objectName() + QStringLiteral("Page"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    // Each new parent makes Qt work out the style sheets of every widget in
    // the content again, about 400 ms for the reader on a Clara BW. Move it in
    // one step: setWindowFlags and then addWidget would do that work twice.
    content->setParent(page, Qt::Widget);
    content->setWindowModality(Qt::NonModal);
    layout->addWidget(content);
    content->show();
    content_ = content;
    QPointer<QWidget> shownPage = page, shownContent = content;
    auto leaving = std::move(events.leaving);
    events.leaving = [shownPage, shownContent, leaving] {
        release(shownContent, shownPage);
        if (leaving)
            leaving();
    };
    controller = new PageController(page, std::move(events), bars);
    stack().push(stack().instance(), controller.data(), false);
    diagnostic("nickel-page-pushed",
               { { "page", page->objectName() },
                 { "title", page->property("showTitle").toBool() },
                 { "indicators", page->property("showIndicators").toBool() },
                 { "line", page->property("showStatusBottomLine").toBool() } });
    return true;
}

namespace {
QWidget *stackParent()
{
    if (!NickelPage::available() || !stack().current)
        return nullptr;
    auto *current = stack().current(stack().instance());
    auto *parent = current ? current->parentWidget() : nullptr;
    auto *layout = parent ? qobject_cast<QStackedLayout *>(parent->layout()) : nullptr;
    return layout && layout->currentWidget() == current ? parent : nullptr;
}
} // namespace

QWidget *NickelPage::prepare()
{
    if (controller)
        return nullptr;
    auto *parent = stackParent();
    if (pending && pending->parentWidget() != parent)
        delete pending.data();
    if (parent && !pending) {
        pending = new QWidget(parent);
        pending->hide();
    }
    return pending;
}

QWidget *NickelPage::open(Events events, Bars bars)
{
    if (controller || !available()) {
        diagnostic("nickel-page-push-refused",
                   { { "content", false },
                     { "pushed", bool(controller) },
                     { "available", available() } },
                   DiagnosticSeverity::Warning);
        return nullptr;
    }
    if (pending && pending->parentWidget() != stackParent())
        delete pending.data();
    page = pending ? pending.data() : new QWidget;
    pending.clear();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    content_.clear();
    placed = std::make_shared<QPointer<QWidget>>();
    QPointer<QWidget> shownPage = page;
    auto held = placed;
    auto leaving = std::move(events.leaving);
    events.leaving = [shownPage, held, leaving] {
        release(*held, shownPage);
        deleteKeptPage(shownPage);
        if (leaving)
            leaving();
    };
    controller = new PageController(page, std::move(events), bars);
    stack().push(stack().instance(), controller.data(), false);
    diagnostic("nickel-page-opened",
               { { "title", page->property("showTitle").toBool() },
                 { "indicators", page->property("showIndicators").toBool() },
                 { "line", page->property("showStatusBottomLine").toBool() } });
    return page;
}

bool NickelPage::place(QWidget *content)
{
    if (!page || !placed || !content || content->parentWidget() != page || content_)
        return false;
    page->setObjectName(content->objectName() + QStringLiteral("Page"));
    content_ = content;
    *placed = content;
    // Hidden by request, so that the content does not show with its page
    // when Nickel shows the page after the content was built.
    content->hide();
    page->layout()->addWidget(content);
    return true;
}

bool NickelPage::showLibrary(QWidget *library)
{
    if (!page || !placed || content_ || !library)
        return false;
    library->setParent(page, Qt::Widget);
    if (!place(library))
        return false;
    library->show();
    reveal();
    return true;
}

bool NickelPage::holdForSwitch()
{
    if (!shown() || !placed || !content() || heldFrame)
        return false;
    const auto frame = content_->grab();
    if (frame.isNull())
        return false;
    content_->hide();
    page->layout()->removeWidget(content_);
    heldReader = content_;
    content_.clear();
    placed->clear();
    auto *cover = new QLabel(page);
    cover->setObjectName("recentBookFrame");
    cover->setGeometry(page->rect());
    cover->setPixmap(frame);
    cover->show();
    heldFrame = cover;
    return true;
}

std::unique_ptr<NickelPage> NickelPage::parkHeldReader()
{
    if (!shown() || !heldPage() || content_ || !heldReader || !heldReader->isHidden()
        || heldReader->parentWidget() != page)
        return {};
    auto next = std::make_unique<NickelPage>();
    auto *host = next->prepare();
    if (!host)
        return {};
    // The reader is already hidden, so its visible-window hold has ended.
    NativeFontScaleScope parking;
    heldReader->setParent(host);
    heldReader.clear();
    return next;
}

bool NickelPage::canRetire() const
{
    return !QCoreApplication::closingDown() && shown() && !controller->removing && placed
            && !heldFrame && content() && page->parentWidget() == stackParent();
}

std::unique_ptr<NickelPage> NickelPage::retire()
{
    if (!canRetire())
        return {};
    auto next = std::make_unique<NickelPage>();
    content_->hide();
    page->layout()->removeWidget(content_);
    content_.clear();
    // Nickel's removal of the page must leave the content in it.
    placed->clear();
    auto *old = controller.data();
    controller.clear();
    page->setProperty(keptProperty, false);
    stack().pop(stack().instance(), old);
    // Nickel hides the page, takes it off its stack and queues its deletion.
    // Take that back before the event loop runs. The controller goes alone.
    QCoreApplication::removePostedEvents(page, QEvent::DeferredDelete);
    delete old;
    delete page->layout();
    page->setObjectName(QString());
    page->setProperty(keptProperty, true);
    next->pending = page;
    page.clear();
    placed.reset();
    diagnostic("nickel-page-kept");
    return next;
}

void NickelPage::reveal()
{
    heldReader.clear();
    delete heldFrame.data();
}

void NickelPage::pop()
{
    // QApplication can delete the owner after it has shut down the widget
    // system. Reparenting the content then would create a top-level window.
    if (QCoreApplication::closingDown() || !controller || controller->removing)
        return;
    release(content_, page);
    // Nickel deletes the page, and the controller with it, after the pop.
    AbstractController *pushed = controller.data();
    controller.clear();
    stack().pop(stack().instance(), pushed);
    // Nickel does not announce the removal of its top view, so no leaving
    // event has done this.
    deleteKeptPage(page);
    diagnostic("nickel-page-popped");
}

QWidget *NickelPage::content() const
{
    return content_ && page && content_->parentWidget() == page ? content_.data() : nullptr;
}

bool NickelPage::shown() const
{
    return controller && controller->shown;
}
} // namespace kobalt::nickel
