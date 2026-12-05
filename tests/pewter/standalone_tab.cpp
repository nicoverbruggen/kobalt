#include "platforms/kobo/common/nickel_controller.h"
#include "platforms/kobo/common/standalone_entry.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QStringList>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>

// Fake Nickel navigation classes under the names and signatures that
// standalone_entry.cpp resolves. The executable exports them (ENABLE_EXPORTS).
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

class MainNavView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class MainNavButton : public QWidget
{
    Q_OBJECT
public:
    explicit MainNavButton(QWidget *parent);
    void setText(const QString &text);
    void setActive(bool active);
signals:
    void tapped();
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
    auto *navigation = new MainNavView(content);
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

    int libraryOpens = 0;
    const auto openLibrary = [&libraryOpens] { ++libraryOpens; };
    kobalt::standalone::watchNavigation(false, openLibrary);
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::standalone::enabled()
                  && !kobalt::standalone::requested(),
          "turning Standalone Mode off leaves the bar and opening mode alone");

    kobalt::standalone::watchNavigation(true, openLibrary);
    check(kobalt::standalone::requested() && !kobalt::standalone::enabled(),
          "a pending tab skips startup preload but keeps Nickel book opening");
    QCoreApplication::processEvents();
    auto *tab = navigation->findChild<MainNavButton *>("kobaltButton");
    check(tab, "the Kobalt tab is added to an existing bar without NickelMenu");
    if (!tab)
        return EXIT_FAILURE;
    check(kobalt::standalone::enabled(), "a registered tab activates Standalone Mode");
    check(row->indexOf(tab) == row->indexOf(more) - 1, "the Kobalt tab comes before More");
    check(row->stretch(row->indexOf(tab)) == row->stretch(row->indexOf(more)),
          "the Kobalt tab has the width of the other tabs");
    check(calls.contains(QStringLiteral("setText(Kobalt)")), "Nickel's setText names the tab");
    auto *icon = tab->findChild<QLabel *>("pixmap");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    check(icon && !icon->pixmap().isNull(), "the tab draws Kobalt's mark");
#else
    check(icon && icon->pixmap() && !icon->pixmap()->isNull(), "the tab draws Kobalt's mark");
#endif
    emit tab->tapped();
    QPointer<QWidget> panel = window.findChild<QWidget *>("kobaltStandalonePanel");
    check(calls.contains(
                  QStringLiteral("push(kobaltStandalonePanelPage, section 7, status bar 011)")),
          "a tap on the tab pushes the panel with Nickel's bars as Home has them, and no Nickel tab");
    check(panel && pages->currentWidget() == panel->parentWidget() && panel->isVisible(),
          "the panel is Nickel's current view");
    if (auto *open = panel ? panel->findChild<QPushButton *>("kobaltStandaloneOpen") : nullptr)
        open->click();
    check(libraryOpens == 1, "the panel opens the Library");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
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
#endif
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

    // Nickel rebuilds the bar on USB remount. A layout without a usable stock
    // anchor must leave opening through Nickel available.
    delete navigation;
    navigation = new MainNavView(content);
    row = new QHBoxLayout(navigation);
    column->addWidget(navigation);
    navigation->show();
    QCoreApplication::processEvents();
    check(!navigation->findChild<QWidget *>("kobaltButton") && !kobalt::standalone::enabled()
                  && kobalt::standalone::requested(),
          "failed registration keeps the startup request and allows Nickel book opening");

    // Model NickelMenu's indexed customization, with its own tab optional.
    // Finish customization before the queued registration runs.
    for (bool menuEnabled : { false, true }) {
        delete navigation;
        navigation = new MainNavView(content);
        row = new QHBoxLayout(navigation);
        auto *homeTab = button(navigation, row, "homeButton");
        books = button(navigation, row, "booksButton");
        auto *stats = button(navigation, row, "activityButton");
        more = button(navigation, row, "moreButton");
        stats->hide();
        column->addWidget(navigation);
        navigation->show();
        check(row->count() == 4 && !navigation->findChild<QWidget *>("kobaltButton"),
              "constructor-time customization sees the stock tab positions");

        row->itemAt(0)->widget()->hide();
        static_cast<MainNavButton *>(row->itemAt(1)->widget())->setText("Books");
        auto *activity = static_cast<MainNavButton *>(row->itemAt(2)->widget());
        activity->setText("Stats");
        activity->show();
        row->itemAt(3)->widget()->hide();
        auto *menu = menuEnabled ? button(navigation, row, "nmButton") : nullptr;
        if (menu)
            menu->setText("Shortcuts");
        QCoreApplication::processEvents();

        tab = navigation->findChild<MainNavButton *>("kobaltButton");
        check(tab && tab->isVisible() && kobalt::standalone::enabled(),
              "the Kobalt tab registers in a rebuilt, customized bar with More hidden");
        if (!tab)
            return EXIT_FAILURE;
        check(row->indexOf(homeTab) == 0 && row->indexOf(books) == 1 && row->indexOf(stats) == 2
                      && row->indexOf(tab) == 3 && row->indexOf(more) == 4
                      && (!menu || row->indexOf(menu) == 5),
              "registration preserves the order of the existing tabs");
        const auto label = [](QWidget *widget) {
            return widget->findChild<QLabel *>("label")->text();
        };
        check(homeTab->isHidden() && more->isHidden() && books->isVisible() && stats->isVisible()
                      && label(books) == "Books" && label(stats) == "Stats"
                      && label(tab) == "Kobalt"
                      && (!menu || (menu->isVisible() && label(menu) == "Shortcuts")),
              "registration preserves renamed, enabled, hidden and custom tabs");

        navigation->hide();
        check(kobalt::standalone::enabled(), "a hidden footer does not deactivate Standalone Mode");
        navigation->show();
        QCoreApplication::processEvents();
        check(navigation->findChildren<MainNavButton *>("kobaltButton").size() == 1,
              "showing the bar again does not add a duplicate tab");
        if (menu) {
            emit tab->tapped();
            panel = window.findChild<QWidget *>("kobaltStandalonePanel");
            if (auto *open =
                        panel ? panel->findChild<QPushButton *>("kobaltStandaloneOpen") : nullptr)
                open->click();
            check(libraryOpens == 2, "the customized bar still opens the Library");
            emit menu->tapped();
            QCoreApplication::processEvents();
            check(panel && panel->isVisible(), "the NickelMenu shortcut leaves the panel open");
            emit stats->tapped();
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            check(!panel, "the re-enabled Stats tab still leaves the Kobalt panel");
        }
    }

    if (failures) {
        std::fprintf(stderr, "%d standalone tab checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("standalone tab checks passed\n");
    return EXIT_SUCCESS;
}

#include "standalone_tab.moc"
