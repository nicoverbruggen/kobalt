#include "platforms/kobo/common/standalone_entry.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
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

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Nickel's sleep and power-off view, a child of its main window.
class AbstractPowerView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};
#endif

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
    QWidget window;
    window.setObjectName("MainWindow");
    window.resize(1072, 1448);
    auto *column = new QVBoxLayout(&window);
    column->setContentsMargins(0, 0, 0, 0);
    column->addStretch(1);
    auto *navigation = new QWidget(&window);
    navigation->setObjectName("MainNavView");
    auto *row = new QHBoxLayout(navigation);
    auto *books = button(navigation, row, "booksButton");
    button(navigation, row, "activityButton");
    auto *more = button(navigation, row, "moreButton");
    column->addWidget(navigation);
    window.show();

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
    auto *panel = window.findChild<QWidget *>("kobaltStandalonePanel");
    check(panel && panel->isVisible(), "a tap on the tab shows the panel");
    check(panel && panel->geometry().bottom() < navigation->geometry().top(),
          "the panel leaves the navigation bar uncovered");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(1)"))
                  && calls.contains(QStringLiteral("booksButton.setActive(0)")),
          "the tab is the active tab");

    // Nickel's sleep view must cover the panel, with Kobalt's sleep frame inside.
    AbstractPowerView power(&window);
    power.setGeometry(window.rect());
    power.show();
    const auto order = window.children();
    check(panel && order.indexOf(panel) < order.indexOf(&power),
          "the panel steps under Nickel's sleep view");
    power.hide();

    emit books->tapped();
    check(panel && !panel->isVisible(), "a tap on another tab hides the panel");
    check(calls.contains(QStringLiteral("kobaltButton.setActive(0)")),
          "the Kobalt tab is no longer active");
#else
    Q_UNUSED(icon);
    Q_UNUSED(books);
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
