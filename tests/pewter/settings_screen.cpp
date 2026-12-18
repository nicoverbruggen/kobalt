// Qt 5.2's moc cannot parse the nested namespace in strings.h.
#ifndef Q_MOC_RUN
#  include "nickel.h"
#  include "support/strings.h"
#endif
#include "hosts/kobo/common/kobalt_settings.h"
#include "hosts/kobo/common/nickel_controller.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPointer>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>

// Fake Nickel settings classes under the names and signatures that
// kobalt_settings.cpp resolves. The executable exports them (ENABLE_EXPORTS).
Device *Device::getCurrentDevice()
{
    static Device device;
    return &device;
}

bool Device::isTolino() const
{
    return qApp->property("tolino").toBool();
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

// Give each group its own page. Nickel decides how many groups fit together.
class PagingContainer : public QStackedWidget
{
    Q_OBJECT
public:
    explicit PagingContainer(QWidget *parent);
    void addWidget(QWidget *row);
    void setGestureDelegate(QObject *delegate);
    QObject *gestureDelegate = nullptr;
    void setPage(int index);

    void nextPage();
    void prevPage();

signals:
    void pagesCounted(int count);
    void pageChanged(int index);
};

PagingContainer::PagingContainer(QWidget *parent) : QStackedWidget(parent) { }

void PagingContainer::addWidget(QWidget *row)
{
    QStackedWidget::addWidget(row);
    emit pagesCounted(count());
    emit pageChanged(currentIndex());
}

void PagingContainer::setPage(int index)
{
    setCurrentIndex(index);
    emit pageChanged(currentIndex());
}

void PagingContainer::nextPage()
{
    setPage(currentIndex() + 1);
}

void PagingContainer::prevPage()
{
    setPage(currentIndex() - 1);
}

class N3Dialog : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
    void setTitle(const QString &title);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void setLargeTitle(const QString &title, const QString &spoken);
#else
    void setLargeTitle(const QString &title);
#endif
    void enableBackButton(bool enabled);
    int page = 0, pages = 0;

public slots:

    void setTotalPages(int count) { pages = count; }

    void setCurrentPage(int current) { page = current; }

signals:
    void backTapped();
    void closeTapped();
    void nextPage();
    void prevPage();
    void goToPage(int page);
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

void PagingContainer::setGestureDelegate(QObject *delegate)
{
    gestureDelegate = delegate;
}

class N3DialogFactory
{
public:
    static N3Dialog *getDialog(QWidget *content, bool);
};

N3Dialog *N3DialogFactory::getDialog(QWidget *content, bool paged)
{
    check(paged, "the dialog has a page controller before it receives a page count");
    auto *dialog = new N3Dialog;
    dialog->setObjectName("N3Dialog");
    auto *column = new QVBoxLayout(dialog);
    column->setContentsMargins(0, 0, 0, 0);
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
    Q_OBJECT
public:
    using QLabel::QLabel;
signals:
    void tapped(bool);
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

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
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
    auto *stack = new QWidget(list);
    stack->setObjectName("pagingStack");
    stack->setFixedWidth(944);
    auto *rows = new QVBoxLayout(list);
    auto *about = new RegularTouchLabelVPadded("About Kobo Clara Colour", list);
    about->setObjectName("about");
    rows->addWidget(about);
    column->addWidget(list);
    root.show();

    bool automatic = true, saveFails = false;
    kobalt::nickel::KobaltSettingsBindings bindings;
    bool savedMode = false;
    bindings.standaloneMode = [&savedMode] { return savedMode; };
    bindings.automaticOpening = [&automatic] { return automatic; };
    bindings.setAutomaticOpening = [&automatic, &saveFails](bool on) {
        if (saveFails)
            return false;
        automatic = on;
        return true;
    };
    kobalt::nickel::installKobaltSettings(list, bindings);
    QWidget unsupported;
    auto *plain = new QLabel("About", &unsupported);
    plain->setObjectName("about");
    kobalt::nickel::installKobaltSettings(&unsupported, bindings);
    check(plain->text() == QStringLiteral("About"),
          "a row without Nickel's tap signal stays the About row");
    check(about->text() == kobalt::strings::get("native_ui.manage_kobalt"),
          "the About row reads Manage Kobalt");
    about->setText("About Kobo Clara Colour");
    kobalt::nickel::installKobaltSettings(list, bindings);
    check(about->text() == kobalt::strings::get("native_ui.manage_kobalt"),
          "installing again names the row again");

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
    check(largeTitle == kobalt::strings::get("native_ui.manage_kobalt"),
          "the dialog is titled Manage Kobalt");
    check(backEnabled, "the dialog has a back button");
    check(createdDialog && createdDialog->windowTitle() == QStringLiteral("Settings"),
          "the dialog keeps the Settings title");
    check(createdDialog && createdDialog->parentWidget() == &root,
          "the dialog lies over the Settings list");
    auto *standalone =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltStandaloneMode") : nullptr;
    auto *opening = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening")
                                  : nullptr;
    check(createdDialog && !standalone
                  && !createdDialog->findChild<QWidget *>("kobaltStandaloneTable"),
          "Manage Kobalt does not offer a second opt-in on Kobo");
    check(opening && opening->isChecked(), "Open books in Kobalt shows the saved choice");

    if (opening) {
        opening->setChecked(false);
        check(!automatic, "Open books in Kobalt saves the choice");
    }
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    // A user with no books cannot reach the reader's Debug tab.
    savedMode = true;
    createdDialog = nullptr;
    emit about->tapped(true);
    standalone =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltStandaloneMode") : nullptr;
    check(standalone && standalone->isChecked(), "Kobo keeps a way to leave Standalone Mode");
    if (standalone) {
        standalone->click();
        check(createdConfirmation
                      && confirmationTitle
                              == kobalt::strings::get("settings.standalone_mode_off_title"),
              "Kobo asks before returning to integrated mode");
        if (createdConfirmation)
            createdConfirmation->reject();
        check(standalone->isChecked(), "cancel keeps Standalone Mode on");
    }
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    createdConfirmation = nullptr;
    savedMode = false;
    app.setProperty("tolino", true);
    createdDialog = nullptr;
    emit about->tapped(true);
    standalone =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltStandaloneMode") : nullptr;
    check(standalone && !standalone->isChecked(),
          "Tolino keeps Standalone Mode and its saved choice");
    if (standalone) {
        standalone->setChecked(true);
        check(createdConfirmation, "Standalone Mode asks before it changes");
        check(confirmationTitle == kobalt::strings::get("settings.standalone_mode_on_title"),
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

    // Leave room for Nickel's title and margins. Kobo's Qt applies Large Print
    // to the Settings row before Manage Kobalt copies its font.
    settings->setGeometry(0, 0, 944, 1120);
    app.setStyleSheet("QCheckBox { font-size: 32px; min-width: 154px; }"
                      "QCheckBox::indicator { width: 36px; height: 36px; }"
                      "RegularLabelVPadded { padding: 14px 0; }");
    for (float scale : { 1.0f, 1.25f, 1.5f, 2.0f }) {
        if (scale > 1)
            app.setProperty("fontScale", scale);
        about->setStyleSheet("font-size: 36px;");
        check(about->font().pixelSize() == qRound(36 * scale), "Nickel scales the Settings row");
        createdDialog = nullptr;
        emit about->tapped(true);
        check(createdDialog, "Manage Kobalt reopens after a size change");
        if (!createdDialog)
            return EXIT_FAILURE;
        auto *table = createdDialog->findChild<QWidget *>("kobaltStandaloneTable");
        auto *dialog = static_cast<N3Dialog *>(createdDialog);
        auto *pager = dialog->findChild<PagingContainer *>();
        auto *qt = createdDialog->findChild<QWidget *>("kobaltQtRow");
        auto *content = createdDialog->findChild<QWidget *>("kobaltSettingsContent");
        auto *toggle = createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening");
        auto *error = createdDialog->findChild<QLabel *>("kobaltSettingsError");
        if (!table || !pager || !qt || !content || !toggle || !error)
            return EXIT_FAILURE;
        check(toggle->isVisible() && dialog->page == 1, "the first page shows the switch");
        check(dialog->pages == pager->count() && pager->gestureDelegate == dialog,
              "the dialog knows the page count and accepts swipes");
        for (auto *box : content->findChildren<QCheckBox *>()) {
            check(box->style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, box)
                          == qRound(36 * scale),
                  "the checkbox grows with the label");
        }
        if (scale == 2) {
            saveFails = true;
            toggle->click();
            check(error->isVisible() && !toggle->isChecked(), "a failed save shows the error");
            saveFails = false;
            toggle->click();
            check(!error->isVisible() && toggle->isChecked(), "a successful retry hides the error");
        }
        bool sawTable = false;

        const auto labels = content->findChildren<QLabel *>();
        for (int page = 1; page <= pager->count(); ++page) {
            if (page > 1)
                emit dialog->nextPage();
            check(dialog->page == page, "the dialog numbers each page from one");
            sawTable |= table->isVisible();
            for (auto *cell : labels) {
                if (!cell->isVisible() || cell->text().isEmpty())
                    continue;
                if (table->isAncestorOf(cell) || cell->inherits("RegularLabelVPadded"))
                    check(cell->font().pixelSize() == about->font().pixelSize(),
                          "text matches Nickel's Settings row");
                const int needed = cell->wordWrap() ? cell->heightForWidth(cell->width())
                                                    : cell->sizeHint().height();
                check(cell->height() >= needed && cell->width() >= cell->minimumSizeHint().width(),
                      "each label fits its text");
                const QRect bounds(cell->mapTo(content, QPoint()), cell->size());
                check(content->rect().contains(bounds), "each label is inside the page");
            }
        }
        check(sawTable && qt->isVisible(), "table and version information are reachable");
        emit dialog->prevPage();
        check(dialog->page == dialog->pages - 1, "Back one page updates the count");
        emit dialog->goToPage(1);
        check(toggle->isVisible() && dialog->page == 1,
              "the page picker returns to the first page");
        emit dialog->backTapped();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        check(scale == 1 ? !app.property("fontScale").isValid()
                         : app.property("fontScale").toFloat() == scale,
              "Back leaves Nickel its own scale");
    }
    if (failures) {
        std::fprintf(stderr, "%d Kobalt settings checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Kobalt settings checks passed\n");
    return EXIT_SUCCESS;
}

#include "settings_screen.moc"
