#include "platforms/kobo/common/kobalt_settings.h"
#include "platforms/kobo/common/nickel_controller.h"
#include "platforms/kobo/common/standalone_entry.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPointer>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>

// Fake Nickel settings classes under the names and signatures that
// kobalt_settings.cpp resolves. The executable exports them (ENABLE_EXPORTS).
// Only the Qt6 test runs moc, so only it has the signals: Qt 5.2's moc cannot
// read the C++17 nested namespaces in Kobalt's headers.
namespace {
int failures = 0;

void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

QWidget *createdDialog = nullptr;
QDialog *createdConfirmation = nullptr;
QString largeTitle, confirmationTitle;
bool backEnabled = false;
} // namespace

class TouchCheckBox : public QCheckBox
{
public:
    explicit TouchCheckBox(QWidget *parent);
};

TouchCheckBox::TouchCheckBox(QWidget *parent) : QCheckBox(parent) { }

class N3Dialog : public QWidget
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    Q_OBJECT
#endif
public:
    using QWidget::QWidget;
    void setTitle(const QString &title);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void setLargeTitle(const QString &title, const QString &spoken);
#else
    void setLargeTitle(const QString &title);
#endif
    void enableBackButton(bool enabled);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
signals:
    void backTapped();
    void closeTapped();
#endif
};

void N3Dialog::setTitle(const QString &title)
{
    setWindowTitle(title);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void N3Dialog::setLargeTitle(const QString &title, const QString &)
#else
void N3Dialog::setLargeTitle(const QString &title)
#endif
{
    largeTitle = title;
}

void N3Dialog::enableBackButton(bool enabled)
{
    backEnabled = enabled;
}

class N3DialogFactory
{
public:
    static N3Dialog *getDialog(QWidget *content, bool);
};

N3Dialog *N3DialogFactory::getDialog(QWidget *content, bool)
{
    auto *dialog = new N3Dialog;
    dialog->setObjectName("N3Dialog");
    auto *column = new QVBoxLayout(dialog);
    content->setParent(dialog);
    column->addWidget(content);
    createdDialog = dialog;
    return dialog;
}

class ConfirmationDialog : public QDialog
{
public:
    using QDialog::QDialog;
    void setTitle(const QString &title);
    void setText(const QString &text);
    void setAcceptButtonText(const QString &text);
    void setRejectButtonText(const QString &text);
};

void ConfirmationDialog::setTitle(const QString &title)
{
    confirmationTitle = title;
}

void ConfirmationDialog::setText(const QString &) { }

void ConfirmationDialog::setAcceptButtonText(const QString &) { }

void ConfirmationDialog::setRejectButtonText(const QString &) { }

class ConfirmationDialogFactory
{
public:
    static ConfirmationDialog *getConfirmationDialog(QWidget *parent);
};

ConfirmationDialog *ConfirmationDialogFactory::getConfirmationDialog(QWidget *parent)
{
    auto *dialog = new ConfirmationDialog(parent);
    createdConfirmation = dialog;
    return dialog;
}

// Nickel's settings rows signal tapped(bool).
class RegularTouchLabelVPadded : public QLabel
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    Q_OBJECT
#endif
public:
    using QLabel::QLabel;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
signals:
    void tapped(bool);
#endif
};

// The production archive reaches the display hooks through code that the
// settings screen links. This test never installs hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    check(false, "the settings test attempted to install a loader hook");
    return nullptr;
}

// Nickel's view stack functions, which Standalone Mode needs. Their presence
// makes the firmware support the mode; this test never calls them.
class MainWindowController
{
public:
    static MainWindowController *sharedInstance();
    void push(AbstractController *controller, bool flag);
    void pop(AbstractController *controller);
};

MainWindowController *MainWindowController::sharedInstance()
{
    return nullptr;
}

void MainWindowController::push(AbstractController *, bool) { }

void MainWindowController::pop(AbstractController *) { }

// Nickel's tab button, the way into the Library. This test never calls it.
class MainNavButton
{
public:
    explicit MainNavButton(QWidget *parent);
    void setText(const QString &text);
    void setActive(bool active);
};

MainNavButton::MainNavButton(QWidget *) { }

void MainNavButton::setText(const QString &) { }

void MainNavButton::setActive(bool) { }

void mainNavView(QWidget *, QWidget *) { }

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    // The tab hook that a firmware with Standalone Mode resolves.
    kobalt::standalone::nativeMainNavView = mainNavView;
    // Nickel's main window, and its Settings dialog with a title and the list.
    QWidget root;
    root.resize(1072, 1448);
    auto *settings = new QWidget(&root);
    settings->setObjectName("N3Dialog");
    settings->setGeometry(root.rect());
    auto *column = new QVBoxLayout(settings);
    auto *title = new QLabel("Settings", settings);
    title->setObjectName("title");
    column->addWidget(title);
    auto *list = new QWidget(settings);
    list->setObjectName("N3SettingsView");
    auto *rows = new QVBoxLayout(list);
    auto *about = new RegularTouchLabelVPadded("About Kobo Clara Colour", list);
    about->setObjectName("about");
    rows->addWidget(about);
    column->addWidget(list);
    root.show();

    bool automatic = true;
    kobalt::nickel::KobaltSettingsBindings bindings;
    bindings.automaticOpening = [&automatic] { return automatic; };
    bindings.setAutomaticOpening = [&automatic](bool on) {
        automatic = on;
        return true;
    };
    kobalt::nickel::installKobaltSettings(list, bindings);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    check(about->text() == QStringLiteral("Manage Kobalt"), "the About row reads Manage Kobalt");
    about->setText("About Kobo Clara Colour");
    kobalt::nickel::installKobaltSettings(list, bindings);
    check(about->text() == QStringLiteral("Manage Kobalt"), "installing again names the row again");
#else
    // Without moc, the fake row has no tapped(bool) signal.
    check(about->text() == QStringLiteral("About Kobo Clara Colour"),
          "a row without Nickel's tap signal stays the About row");
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    bool nativeAbout = false;
    // Installed before Kobalt's own connection, as Nickel's is.
    QWidget otherList;
    auto *otherAbout = new RegularTouchLabelVPadded("About", &otherList);
    otherAbout->setObjectName("about");
    QObject::connect(otherAbout, &RegularTouchLabelVPadded::tapped,
                     [&nativeAbout] { nativeAbout = true; });
    kobalt::nickel::installKobaltSettings(&otherList, bindings);
    emit otherAbout->tapped(true);
    check(!nativeAbout, "the row no longer opens Nickel's About page");

    emit about->tapped(true);
    check(createdDialog, "the row opens a Nickel settings dialog");
    check(largeTitle == QStringLiteral("Manage Kobalt"), "the dialog is titled Manage Kobalt");
    check(backEnabled, "the dialog has a back button");
    check(createdDialog && createdDialog->windowTitle() == QStringLiteral("Settings"),
          "the dialog keeps the Settings title");
    check(createdDialog && createdDialog->parentWidget() == &root,
          "the dialog lies over the Settings list");
    auto *standalone =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltStandaloneMode") : nullptr;
    auto *opening = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening")
                                  : nullptr;
    check(standalone && !standalone->isChecked(), "Standalone Mode shows the saved choice");
    check(opening && opening->isChecked(), "Open books in Kobalt shows the saved choice");

    if (opening) {
        opening->setChecked(false);
        check(!automatic, "Open books in Kobalt saves the choice");
    }
    if (standalone) {
        standalone->setChecked(true);
        check(createdConfirmation, "Standalone Mode asks before it changes");
        check(confirmationTitle == QStringLiteral("Turn on Standalone Mode?"),
              "the question names the change");
        check(!standalone->isChecked(), "the switch keeps the saved choice while it asks");
        if (createdConfirmation)
            createdConfirmation->reject();
    }

    QPointer<QWidget> shown = createdDialog;
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(!shown, "Back closes Kobalt's screen");
#endif
    if (failures) {
        std::fprintf(stderr, "%d Kobalt settings checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Kobalt settings checks passed\n");
    return EXIT_SUCCESS;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include "settings_screen.moc"
#endif
