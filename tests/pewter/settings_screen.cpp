// Qt 5.2's moc cannot parse the nested namespace in strings.h.
#ifndef Q_MOC_RUN
#  include "nickel.h"
#  include "app/library/transfer_dialog.h"
#  include "support/strings.h"
#  include "ui/style/metrics.h"
#  include "ui/style/scale.h"
#endif
#include "hosts/kobo/common/kobalt_settings.h"
#include "hosts/kobo/common/library_tab.h"
#include "hosts/kobo/common/nickel_controller.h"
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <cstdio>
#include <cstdlib>
#include <utility>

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
QString largeTitle;
bool backEnabled = false;
} // namespace

class TouchCheckBox : public QCheckBox
{
public:
    explicit TouchCheckBox(QWidget *parent);
};

TouchCheckBox::TouchCheckBox(QWidget *parent) : QCheckBox(parent) { }

class WirelessManager : public QObject
{
    Q_OBJECT
public:
    static WirelessManager *sharedInstance();
    bool up() const;
signals:
    void wifiEnabled(bool);
    void networkConnected();
    void networkDisconnected();
    void linkQualityForConnectedNetwork(double);
};

WirelessManager *WirelessManager::sharedInstance()
{
    static WirelessManager instance;
    return &instance;
}

bool WirelessManager::up() const
{
    return true;
}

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

// The Library tab requires Nickel's view stack. The test only checks availability.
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
    std::function<void(bool)> pending;
    bool deferSave = true;
    kobalt::nickel::KobaltSettingsBindings bindings;
    bool showLibrary = false;
    bindings.showKobaltLibrary = [&showLibrary] { return showLibrary; };
    bindings.setShowKobaltLibrary = [&](bool on, std::function<void(bool)> done) {
        pending = [&, on, done](bool saved) {
            if (saved)
                showLibrary = on;
            done(saved);
        };
    };
    bindings.automaticOpening = [&automatic] { return automatic; };
    bindings.setAutomaticOpening = [&](bool on, std::function<void(bool)> done) {
        if (deferSave) {
            pending = std::move(done);
            return;
        }
        if (!saveFails)
            automatic = on;
        done(!saveFails);
    };
    // A settings list without the color display capability keeps its original
    // controls, even when a profile from a color reader is present.
    {
        QWidget monoList(settings);
        auto *row = new RegularTouchLabelVPadded("About", &monoList);
        row->setObjectName("about");
        kobalt::nickel::installKobaltSettings(&monoList, bindings);
        emit row->tapped(true);
        check(createdDialog && !createdDialog->findChild<QCheckBox *>("kobaltSystemGrayscale"),
              "Manage Kobalt omits Grayscale without the display capability");
        if (createdDialog)
            emit static_cast<N3Dialog *>(createdDialog)->backTapped();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        createdDialog = nullptr;
    }
    bool connected = true;
    bindings.transferAvailable = [&] { return connected; };
    bindings.transferBooks = [](QWidget *owner) {
        auto *dialog = new kobalt::library::TransferDialog(owner, false);
        dialog->show();
        return dialog;
    };
    bool grayscale = false, confirmed = false;
    bindings.systemGrayscale = [&] { return grayscale; };
    bindings.grayscaleConfirmed = [&] { return confirmed; };
    bindings.setSystemGrayscale = [&](bool on, std::function<void(bool)> done) {
        pending = [&, on, done](bool saved) {
            if (saved && on)
                confirmed = true;
            if (saved)
                grayscale = on;
            done(saved);
        };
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
    auto *librarySwitch =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltShowLibrary") : nullptr;
    auto *opening = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening")
                                  : nullptr;
    check(librarySwitch && !librarySwitch->isChecked() && librarySwitch->isEnabled(),
          "Manage Kobalt offers the Library on Kobo");
    auto *transfer = createdDialog ? createdDialog->findChild<QPushButton *>("kobaltTransferBooks")
                                   : nullptr;
    check(transfer && transfer->isEnabled(), "Transfer books works with the Library disabled");
    if (transfer) {
        emit static_cast<N3Dialog *>(createdDialog)->nextPage();
        check(transfer->isVisible(), "Transfer books is reachable on the next page");
        emit WirelessManager::sharedInstance() -> networkDisconnected();
        check(!transfer->isEnabled() && transfer->isVisible(), "Disconnect disables in place");
        emit WirelessManager::sharedInstance() -> networkConnected();
        check(transfer->isEnabled() && transfer->isVisible(), "Reconnect restores the action");
        transfer->click();
        auto *dialog = createdDialog->findChild<QWidget *>("transferBooks");
        check(dialog && dialog->isVisible() && dialog->property("kobalt_touch_window").toBool(),
              "Transfer books opens a touch-enabled dialog inside Manage Kobalt");
        delete dialog;
        emit static_cast<N3Dialog *>(createdDialog)->prevPage();
    }
    check(opening && opening->isChecked(), "Open books in Kobalt shows the saved choice");
    auto *gray = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltSystemGrayscale")
                               : nullptr;
    check(gray && !gray->isChecked(), "Grayscale starts off on a color Kobo");
    if (gray) {
        auto *error = createdDialog->findChild<QLabel *>("kobaltSettingsError");
        gray->click();
        auto *prompt = createdDialog->findChild<QWidget *>("kobaltGrayscaleConfirmation");
        auto *cancel = createdDialog->findChild<QPushButton *>("kobaltKeepColors");
        auto *accept = createdDialog->findChild<QPushButton *>("kobaltConfirmGrayscale");
        if (!prompt || !cancel || !accept)
            return EXIT_FAILURE;
        check(prompt->isVisible() && !pending && !gray->isChecked(),
              "the first request needs confirmation before saving");
        cancel->click();
        check(!prompt->isVisible() && !pending && !gray->isChecked(), "Cancel keeps color");
        gray->click();
        accept->click();
        check(pending && !gray->isEnabled() && !grayscale && !prompt->isVisible(),
              "the switch waits for the profile writer after confirmation");
        if (pending)
            pending(false);
        check(gray->isEnabled() && !gray->isChecked() && error && error->isVisible(),
              "a failed save restores the display choice");
        pending = {};
        gray->click();
        check(!confirmed && prompt->isVisible(), "a failed write does not confirm grayscale");
        accept->click();
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        createdDialog = nullptr;
        emit about->tapped(true);
        if (!createdDialog)
            return EXIT_FAILURE;
        gray = createdDialog->findChild<QCheckBox *>("kobaltSystemGrayscale");
        opening = createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening");
        librarySwitch = createdDialog->findChild<QCheckBox *>("kobaltShowLibrary");
        check(gray && !gray->isEnabled(), "reopening the page waits for a pending save");
        if (pending)
            pending(true);
        check(gray && gray->isEnabled() && gray->isChecked() && grayscale,
              "the reopened page shows the result of the pending save");
        pending = {};
    }

    if (opening) {
        opening->setChecked(false);
        check(pending && !opening->isEnabled() && librarySwitch && librarySwitch->isEnabled(),
              "only the pending switch is disabled");
    }
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    // Completing a save after Back must not access the old page.
    deferSave = false;
    automatic = false;
    if (pending)
        pending(true);
    pending = {};
    // Changing the visibility of the Library does not change automatic opening.
    showLibrary = true;
    connected = false;
    createdDialog = nullptr;
    emit about->tapped(true);
    transfer = createdDialog ? createdDialog->findChild<QPushButton *>("kobaltTransferBooks")
                             : nullptr;
    check(transfer && !transfer->isEnabled(), "Offline transfers are disabled");
    connected = true;
    librarySwitch =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltShowLibrary") : nullptr;
    check(librarySwitch && librarySwitch->isChecked(), "Kobo shows the saved Library choice");
    gray = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltSystemGrayscale") : nullptr;
    check(gray && gray->isChecked(), "reopening the page shows the current grayscale choice");
    if (gray) {
        for (bool on : { false, true }) {
            gray->click();
            check(pending && !createdDialog->findChild<QWidget *>("kobaltGrayscaleConfirmation"),
                  "disabling and later enabling need no confirmation");
            if (pending)
                pending(true);
            pending = {};
            check(gray->isChecked() == on, "the saved grayscale state follows the switch");
        }
    }
    opening = createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening")
                            : nullptr;
    check(opening && opening->isEnabled() && !opening->isChecked(),
          "My Books keeps its saved default with the Library visible");
    if (librarySwitch && opening) {
        auto *error = createdDialog->findChild<QLabel *>("kobaltSettingsError");
        librarySwitch->click();
        check(pending && !librarySwitch->isEnabled() && !librarySwitch->isChecked()
                      && opening->isEnabled() && !opening->isChecked(),
              "hiding the Library leaves the default reader available");
        if (pending)
            pending(false);
        check(librarySwitch->isEnabled() && librarySwitch->isChecked() && showLibrary && error
                      && error->isVisible(),
              "a failed save restores the Library switch and shows the error");
        pending = {};
        librarySwitch->click();
        if (pending)
            pending(true);
        check(!showLibrary && !librarySwitch->isChecked() && librarySwitch->isEnabled()
                      && !automatic && error && !error->isVisible(),
              "retry hides the Library and clears the error");
    }
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    pending = {};
    app.setProperty("tolino", true);
    createdDialog = nullptr;
    emit about->tapped(true);
    librarySwitch =
            createdDialog ? createdDialog->findChild<QCheckBox *>("kobaltShowLibrary") : nullptr;
    check(librarySwitch && !librarySwitch->isChecked(), "Tolino shows the saved Library choice");
    if (librarySwitch) {
        librarySwitch->click();
        check(pending && librarySwitch->isChecked() && !librarySwitch->isEnabled(),
              "the Library switch shows the requested state during a save");
        if (pending)
            pending(true);
        check(showLibrary && librarySwitch->isChecked() && librarySwitch->isEnabled() && !automatic,
              "Tolino shows the Library without changing automatic opening");
    }

    QPointer<QWidget> shown = createdDialog;
    if (createdDialog)
        emit static_cast<N3Dialog *>(createdDialog)->backTapped();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(!shown, "Back closes Kobalt's screen");
    app.setProperty("tolino", false);
    pending = {};
    grayscale = false; // Changed in the reader while Manage Kobalt was closed.

    // Leave room for Nickel's title and margins. Kobo's Qt applies Large Print
    // to the Settings row before Manage Kobalt copies its font.
    settings->setGeometry(0, 0, 944, 1120);
    app.setStyleSheet("* { background-color: white; font-family: serif; }"
                      "QCheckBox { font-size: 32px; min-width: 154px; }"
                      "QCheckBox::indicator { width: 36px; height: 36px; }"
                      "RegularLabelVPadded { padding: 14px 0; }");
    // Change Nickel's scale without reopening the reader or changing its own choice.
    kobalt::ui::setInterfaceTextSize(110);
    for (float scale : { 1.0f, 1.25f, 1.5f, 2.0f, 1.0f }) {
        app.setProperty("fontScale", scale > 1 ? QVariant(scale) : QVariant());
        about->setStyleSheet("font-size: 36px;");
        check(about->font().pixelSize() == qRound(36 * scale), "Nickel scales the Settings row");
        createdDialog = nullptr;
        emit about->tapped(true);
        check(createdDialog, "Manage Kobalt reopens after a size change");
        if (!createdDialog)
            return EXIT_FAILURE;
        auto *library = createdDialog->findChild<QCheckBox *>("kobaltShowLibrary");
        auto *dialog = static_cast<N3Dialog *>(createdDialog);
        auto *pager = dialog->findChild<PagingContainer *>();
        auto *qt = createdDialog->findChild<QWidget *>("kobaltQtRow");
        auto *content = createdDialog->findChild<QWidget *>("kobaltSettingsContent");
        auto *toggle = createdDialog->findChild<QCheckBox *>("kobaltAutomaticOpening");
        gray = createdDialog->findChild<QCheckBox *>("kobaltSystemGrayscale");
        check(gray && !gray->isChecked(), "the switch follows changes made in the reader");
        auto *error = createdDialog->findChild<QLabel *>("kobaltSettingsError");
        if (!library || !pager || !qt || !content || !toggle || !error)
            return EXIT_FAILURE;
        check(library->isChecked(), "reopening the page restores the saved Library choice");
        check(toggle->isVisible() && library->isVisible() && dialog->page == 1,
              "the first page shows both switches");
        check(toggle->mapTo(content, QPoint()).y() < library->mapTo(content, QPoint()).y(),
              "the Library switch follows the default reader");
        check(dialog->pages == pager->count() && pager->gestureDelegate == dialog,
              "the dialog knows the page count and accepts swipes");
        confirmed = false;
        if (!gray)
            return EXIT_FAILURE;
        gray->click();
        auto *prompt = dialog->findChild<QWidget *>("kobaltGrayscaleConfirmation");
        auto *cancel = dialog->findChild<QPushButton *>("kobaltKeepColors");
        auto *accept = dialog->findChild<QPushButton *>("kobaltConfirmGrayscale");
        if (!prompt || !cancel || !accept)
            return EXIT_FAILURE;
        check(prompt->palette().color(QPalette::Window).alpha() == 0,
              "the hatch leaves Manage Kobalt visible under the confirmation");
        const auto sans = kobalt::libraryTab::systemFonts(list->font().family()).sans;
        auto *heading = prompt->findChild<QLabel *>("modalTitle");
        auto *description = prompt->findChild<QLabel *>("modalDescription");
        check(heading && description && heading->font().family() == sans
                      && description->font().family() == sans && cancel->font().family() == sans
                      && accept->font().family() == sans,
              "the confirmation uses the Settings sans face despite the host's serif font");
        const auto scalePixels = [scale](kobalt::ui::TextPx size) {
            return qRound(kobalt::ui::px(size.design()) * kobalt::ui::largeTextScale(scale));
        };
        namespace metrics = kobalt::ui::metrics;
        check(heading && description
                      && heading->font().pixelSize() == scalePixels(metrics::notice::titleText)
                      && description->font().pixelSize()
                              == scalePixels(metrics::notice::descriptionText)
                      && accept->font().pixelSize() == scalePixels(metrics::chrome::labelText),
              "the prompt follows the current Large Print setting without a restart");
        check(kobalt::ui::interfaceTextSize() == 110 && kobalt::ui::textPx(100) == 110,
              "the confirmation leaves the reader's text size alone");
        for (auto *button : { cancel, accept }) {
            const QRect bounds(button->mapTo(dialog, QPoint()), button->size());
            check(button->isVisible() && dialog->rect().contains(bounds),
                  "the confirmation actions are visible and reachable");
        }
        cancel->click();
        check(!gray->isChecked() && !pending, "dismissal does not queue a write");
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
            check(!error->isVisible() && toggle->isChecked() && automatic,
                  "a successful retry saves the choice and hides the error");
        }

        const auto labels = content->findChildren<QLabel *>();
        for (int page = 1; page <= pager->count(); ++page) {
            if (page > 1)
                emit dialog->nextPage();
            check(dialog->page == page, "the dialog numbers each page from one");
            if (page == 1)
                check(gray && gray->isVisible(), "Grayscale is reachable in System Integration");
            for (auto *cell : labels) {
                if (!cell->isVisible() || cell->text().isEmpty())
                    continue;
                if (cell->inherits("RegularLabelVPadded"))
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
        check(qt->isVisible(), "version information is reachable");
        if (scale == 1) {
            auto *version = dialog->findChild<QWidget *>("kobaltVersionRow");
            auto *build = dialog->findChild<QWidget *>("kobaltBuildRow");
            check(version && build && version->height() == qt->height()
                          && build->height() == qt->height(),
                  "single-line About values use the same height as the Qt row");
        }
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
