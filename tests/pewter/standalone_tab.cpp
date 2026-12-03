#include "platforms/kobo/common/nickel_controller.h"
#include "platforms/kobo/common/standalone_entry.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QStackedWidget>
#include <QStringList>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>

// Fake Nickel navigation classes under the names and signatures that
// standalone_entry.cpp resolves. The executable exports them (ENABLE_EXPORTS).
// Only the Qt6 test runs moc, so only it has the tapped() signal and class
// names: Qt 5.2's moc cannot read the C++17 nested namespaces in Kobalt's headers.
namespace {
QStringList calls;
} // namespace

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Nickel's status bar: a child of its window that lies over the top of the
// page stack.
class StatusBarView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};
#endif

class MainNavButton : public QWidget
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    Q_OBJECT
#endif
public:
    explicit MainNavButton(QWidget *parent);
    void setText(const QString &text);
    void setActive(bool active);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
signals:
    void tapped();
#endif
};

// Nickel's button has an icon label named pixmap and a text label named label.
MainNavButton::MainNavButton(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    auto *icon = new QLabel(this);
    icon->setObjectName("pixmap");
    auto *label = new QLabel(this);
    label->setObjectName("label");
    column->addWidget(icon);
    column->addWidget(label);
}

void MainNavButton::setText(const QString &text)
{
    calls << QStringLiteral("setText(%1)").arg(text);
    findChild<QLabel *>("label")->setText(text);
}

void MainNavButton::setActive(bool active)
{
    calls << QStringLiteral("%1.setActive(%2)").arg(objectName()).arg(int(active));
}

// Nickel's view stack, as far as the tab uses it: push loads a controller's
// view and shows it as the current page, pop removes and deletes it and
// shows the page before. See doc/nickel-views.md.
class MainWindowController
{
public:
    static MainWindowController *sharedInstance();
    void push(AbstractController *controller, bool flag);
    void pop(AbstractController *controller);

    QWidget *currentView() const;
    QStackedWidget *pages = nullptr;
    QList<AbstractController *> controllers;
    QList<QWidget *> history;
};

MainWindowController *MainWindowController::sharedInstance()
{
    static MainWindowController controller;
    return &controller;
}

QWidget *MainWindowController::currentView() const
{
    return pages->currentWidget();
}

namespace {
QWidget *loadedView(AbstractController *controller)
{
    struct Access : AbstractController
    {
        static QWidget *viewOf(AbstractController *controller)
        {
            return static_cast<Access *>(controller)->view;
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

void MainWindowController::push(AbstractController *controller, bool)
{
    QWidget *view = loadedView(controller);
    calls << QStringLiteral("push(%1, section %2, status bar %3%4%5)")
                     .arg(view->objectName())
                     .arg(controller->navSection())
                     .arg(int(view->property("showTitle").toBool()))
                     .arg(int(view->property("showIndicators").toBool()))
                     .arg(int(view->property("showStatusBottomLine").toBool()));
    history.append(pages->currentWidget());
    controllers.append(controller);
    pages->addWidget(view);
    pages->setCurrentWidget(view);
    controller->viewWillAppear();
}

void MainWindowController::pop(AbstractController *controller)
{
    QWidget *view = loadedView(controller);
    calls << QStringLiteral("pop(%1)").arg(view->objectName());
    controller->viewWillDisappear();
    controller->viewWillBeDestroyed();
    controllers.removeOne(controller);
    if (!history.isEmpty())
        pages->setCurrentWidget(history.takeLast());
    pages->removeWidget(view);
    view->hide();
    view->deleteLater();
}

namespace {
int failures = 0;

void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

} // namespace

// The production archive reaches the display hooks through the Library that
// the tab opens. This test never installs hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    check(false, "the tab test attempted to install a loader hook");
    return nullptr;
}

namespace {
MainNavButton *button(QWidget *parent, QHBoxLayout *row, const char *name)
{
    auto *created = new MainNavButton(parent);
    created->setObjectName(name);
    row->addWidget(created, 1);
    return created;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    // Nickel's main window on firmware 4: a content widget holds the page
    // stack and, below it, the navigation bar.
    QWidget window;
    window.setObjectName("MainWindow");
    window.resize(1072, 1448);
    auto *windowColumn = new QVBoxLayout(&window);
    windowColumn->setContentsMargins(0, 0, 0, 0);
    auto *content = new QWidget(&window);
    windowColumn->addWidget(content);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 0);
    auto *pages = new QStackedWidget(content);
    auto *home = new QWidget(pages);
    home->setObjectName("HomePageView");
    home->setProperty("showTitle", false);
    home->setProperty("showIndicators", true);
    home->setProperty("showStatusBottomLine", true);
    pages->addWidget(home);
    auto *otherPage = new QWidget(pages);
    otherPage->setObjectName("SettingsView");
    pages->addWidget(otherPage);
    pages->setCurrentWidget(home);
    column->addWidget(pages, 1);
    MainWindowController::sharedInstance()->pages = pages;
    auto *navigation = new QWidget(content);
    navigation->setObjectName("MainNavView");
    auto *row = new QHBoxLayout(navigation);
    auto *books = button(navigation, row, "booksButton");
    button(navigation, row, "activityButton");
    auto *more = button(navigation, row, "moreButton");
    column->addWidget(navigation);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    auto *statusBar = new StatusBarView(&window);
    statusBar->setGeometry(0, 0, 1072, 108);
#endif
    window.show();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    statusBar->raise();
#endif

    kobalt::standalone::addTab(navigation);
    auto *tab = navigation->findChild<QWidget *>("kobaltButton");
    check(tab, "the Kobalt tab is added");
    check(row->indexOf(tab) == row->indexOf(more) - 1, "the Kobalt tab comes before More");
    check(row->stretch(row->indexOf(tab)) == row->stretch(row->indexOf(more)),
          "the Kobalt tab has the width of the other tabs");
    check(calls.contains(QStringLiteral("setText(Kobalt)")), "Nickel's setText names the tab");
    auto *icon = tab ? tab->findChild<QLabel *>("pixmap") : nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    check(icon && !icon->pixmap().isNull(), "the tab draws Kobalt's mark");
    auto *nickelTab = static_cast<MainNavButton *>(tab);
    emit nickelTab->tapped();
    QPointer<QWidget> panel = window.findChild<QWidget *>("kobaltStandalonePanel");
    check(calls.contains(
                  QStringLiteral("push(kobaltStandalonePanelPage, section 7, status bar 011)")),
          "a tap on the tab pushes the panel with Nickel's bars as Home has them, and no Nickel tab");
    check(panel && pages->currentWidget() == panel->parentWidget() && panel->isVisible(),
          "the panel is Nickel's current view");
    // Let the panel lay out again after it moved its content off the status bar.
    QCoreApplication::processEvents();
    const auto placed = [&window, &panel](const char *name) {
        auto *widget = panel ? panel->findChild<QWidget *>(name) : nullptr;
        return widget ? QRect(widget->mapTo(&window, QPoint()), widget->size()) : QRect();
    };
    const int markTop = placed("kobaltStandaloneMark").top();
    const int openBottom = placed("kobaltStandaloneOpen").bottom() + 1;
    const int panelBottom = panel ? panel->mapTo(&window, QPoint()).y() + panel->height() : 0;
    check(markTop >= 108, "the panel's content starts below Nickel's status bar");
    check(qAbs((markTop - 108) - (panelBottom - openBottom)) <= 2,
          "the panel's content is centred in the part of the page below the status bar");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(1)"))
                  && calls.contains(QStringLiteral("booksButton.setActive(0)")),
          "the tab is the active tab");

    // Nickel shows its own views as pages, so they cover the panel, and the
    // panel returns when Nickel goes back to it.
    QWidget *panelPage = panel ? panel->parentWidget() : nullptr;
    pages->setCurrentWidget(otherPage);
    check(panel && !panel->isVisible(), "Nickel's own view covers the panel");
    pages->setCurrentWidget(panelPage);
    check(panel && panel->isVisible(), "the panel returns with its page");

    // The fake Nickel does not replace the view for its tabs, as Nickel does
    // not when its page under the panel already is that tab's: the tab then
    // pops the panel itself.
    emit books->tapped();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(calls.contains(QStringLiteral("pop(kobaltStandalonePanelPage)")) && !panel
                  && pages->currentWidget() == home,
          "a tap on another tab removes the panel and shows Nickel's page again");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(0)")),
          "the Kobalt tab is no longer active");
#else
    Q_UNUSED(icon);
    Q_UNUSED(books);
    Q_UNUSED(home);
    Q_UNUSED(otherPage);
#endif
    if (failures) {
        std::fprintf(stderr, "%d standalone tab checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("standalone tab checks passed\n");
    return EXIT_SUCCESS;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include "standalone_tab.moc"
#endif
