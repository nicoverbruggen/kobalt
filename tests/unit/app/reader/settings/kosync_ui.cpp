#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/notice_modal.h"
#include "app/reader/settings/settings_panel.h"
#include "platform/api/keyboard_state.h"
#include "app/reader/settings/dialogs/kosync_schedule_editor.h"
#include "app/reader/settings/dialogs/kosync_schedule_sheet.h"
#include "app/reader/views/kosync_notice.h"
#include "check.h"
#include "support/strings.h"
#include "reader_inputs.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "ui/style/private_text.h"
#include <QLabel>
#include "ui/controls/keyboard.h"
#include "ui/controls/text_field.h"
#include <QApplication>
#include <QCheckBox>
#include <QLineEdit>
#include <QLocale>
#include <QFontInfo>
#include <QKeyEvent>
#include <QElapsedTimer>
#include <QVariant>
#include <QStyleFactory>
#include <QDir>
#include <QImage>
#include <QTest>

using namespace kobalt;

namespace {
class Keyboard final : public KeyboardController
{
public:
    explicit Keyboard(int &destroyed, QWidget *host) : destroyed_(destroyed), host_(host) { }

    ~Keyboard() override { ++destroyed_; }

    bool show() override
    {
        place();
        return true;
    }

    void hide() override { kobalt::platform::setKeyboardBounds(host_->window(), QRect()); }

    void place() override
    {
        kobalt::platform::setKeyboardBounds(
                host_->window(),
                QRect(host_->mapTo(host_->window(), QPoint(0, host_->height() / 2)),
                      QSize(host_->width(), host_->height() - host_->height() / 2)));
    }

    void setSubmitText(const QString &text) override { submitText = text; }

    QString submitText;

private:
    int &destroyed_;
    QWidget *host_;
};

void checkKeyboardInputStaysInEditor()
{
    const int savedDensity = ui::density();
    for (int ppi : { 212, 300 })
        for (bool dark : { false, true }) {
            ui::setDensity(ppi);
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.resize(ui::px(800), ui::px(1136));
            host.setFont(ui::interfaceFont());
            ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
            ui::styleRoot(&host);
            reader::KosyncScheduleEditor schedule;
            reader::KosyncPage page(&host, &host, ui::makeWidgetKeyboard, schedule);
            page.resize(host.size());
            host.show();
            page.show();
            QApplication::processEvents();
            for (const char *name : { "kosyncLogin", "kosyncNow", "kosyncLogout" }) {
                page.setAccount("https://sync.example", "reader", QString(name) != "kosyncLogin",
                                kosync::Mode::Automatic);
                if (QString(name) == "kosyncLogout")
                    page.findChild<QPushButton *>("kosyncAccount")->click();
                QApplication::processEvents();
                auto *action = page.findChild<QPushButton *>(name);
                require(action && action->isVisible() && action->isEnabled(),
                        "Sync action is available for contrast check");
                const auto normal = action->grab().toImage();
                QTest::mousePress(action, Qt::LeftButton);
                require(action->isDown(), "Sync contrast check delivered a press");
                const auto held = action->grab().toImage();
                const auto colors = ui::themeColors(dark);
                require(held.pixelColor(ui::px(4), ui::px(4)) == colors.pressedPaper,
                        "Sync action uses the list pressed fill");
                int ink = 0;
                for (int y = ui::px(4); y < held.height() - ui::px(4); ++y)
                    for (int x = ui::px(24); x < held.width() - ui::px(24); ++x)
                        ink += held.pixelColor(x, y) == colors.ink;
                require(ink > 10, "Sync action retains contrasting label ink while pressed");
                QTest::mouseRelease(action, Qt::LeftButton, Qt::NoModifier, QPoint(-1, -1));
                require(action->grab().toImage() == normal,
                        "Cancelled Sync action restores its appearance");
            }
            page.setAccount({}, {}, false, kosync::Mode::Automatic);
            for (const auto *field : { "kosyncServer", "kosyncUsername", "kosyncPassword" }) {
                page.findChild<QPushButton *>(field)->click();
                QApplication::processEvents();
                auto *dialog = page.editorDialog.data();
                auto *input = dialog->findChild<QLineEdit *>("kosyncInput");
                auto *panel = dialog->findChild<QWidget *>("widgetKeyboard");
                auto *first = panel->findChild<QPushButton *>("widgetKey1_0");
                auto *second = panel->findChild<QPushButton *>("widgetKey1_1");
                // The server field starts with its required scheme.
                const QString prefix = QString(field) == "kosyncServer" ? "https://" : "";
                for (int i = 0; i < 3; ++i)
                    QTest::mouseClick(first, Qt::LeftButton);
                require(input->text() == prefix + "qqq", "real keyboard enters the account draft");

                const auto left = first->mapTo(panel, QPoint(first->width(), first->height() / 2));
                const auto right = second->mapTo(panel, QPoint(0, second->height() / 2));
                require(right.x() > left.x(),
                        "keyboard regression targets an actual gap between keys");
                const auto gap = (left + right) / 2;
                auto *gapTarget = panel->childAt(gap);
                if (!gapTarget)
                    gapTarget = panel;
                QTest::mouseClick(gapTarget, Qt::LeftButton, Qt::NoModifier,
                                  gapTarget->mapFrom(panel, gap));
                require(page.editorDialog && input->text() == prefix + "qqq",
                        "a key gap does not dismiss the account draft");
                QTest::mouseClick(panel, Qt::LeftButton, Qt::NoModifier, QPoint(1, 1));
                require(page.editorDialog, "keyboard padding does not dismiss the editor");

                QTest::mousePress(first, Qt::LeftButton);
                QTest::mouseRelease(first, Qt::LeftButton, Qt::NoModifier, QPoint(-1, -1));
                require(page.editorDialog && input->text() == prefix + "qqq",
                        "releasing outside a key keeps the draft open");
                QTest::mousePress(first, Qt::LeftButton);
                QEvent cancel(QEvent::TouchCancel);
                QApplication::sendEvent(first, &cancel);
                QTest::mouseRelease(first, Qt::LeftButton, Qt::NoModifier, QPoint(-1, -1));
                require(page.editorDialog && input->text() == prefix + "qqq",
                        "a cancelled key release keeps the draft open");

                QTest::mousePress(first, Qt::LeftButton);
                QTest::mousePress(second, Qt::LeftButton);
                QTest::mouseRelease(first, Qt::LeftButton);
                require(page.editorDialog, "overlapping key presses do not dismiss the editor");
                QTest::mouseRelease(second, Qt::LeftButton);
                require(input->text() == prefix + "qqqw",
                        "the remaining pressed key still enters its character");
                for (int i = 0; i < 100; ++i)
                    QTest::mouseClick(first, Qt::LeftButton);
                require(page.editorDialog
                                && input->text() == prefix + "qqqw" + QString(100, QChar('q')),
                        "rapid key clicks continue editing after gaps and cancelled presses");
                if (QString(field) == "kosyncPassword") {
                    input->clear();
                    auto *shift = panel->findChild<QPushButton *>("widgetKeyboardShift");
                    auto *reveal = dialog->findChild<QPushButton *>("kosyncPasswordReveal");
                    QTest::mouseClick(shift, Qt::LeftButton);
                    QTest::mouseClick(first, Qt::LeftButton);
                    QTest::mouseClick(second, Qt::LeftButton);
                    require(input->text() == "Qw" && input->echoMode() == QLineEdit::Password
                                    && !shift->isChecked(),
                            "masked passwords consume Shift after one letter");
                    reveal->click();
                    require(input->displayText() == "Qw",
                            "Show reveals the exact mixed-case draft");
                    shift->click();
                    shift->click();
                    const auto lockedIcon = shift->icon().cacheKey();
                    require(shift->accessibleName() == strings::get("keyboard.caps_lock"),
                            "locked Shift has an explicit accessible name");
                    QTest::mouseClick(first, Qt::LeftButton);
                    QTest::mouseClick(second, Qt::LeftButton);
                    reveal->click();
                    require(input->text() == "QwQW" && input->echoMode() == QLineEdit::Password
                                    && shift->isChecked(),
                            "Caps Lock remains active through password reveal and hiding");
                    require(shift->icon().cacheKey() == lockedIcon,
                            "typing while locked keeps the lock icon");
                    dialog->findChild<QPushButton *>("kosyncEditSave")->click();
                    QApplication::processEvents();
                    require(page.password() == "QwQW",
                            "saving passes the exact mixed-case password to the account owner");
                    page.findChild<QPushButton *>(field)->click();
                    dialog = page.editorDialog.data();
                    shift = dialog->findChild<QPushButton *>("widgetKeyboardShift");
                    require(!shift->isChecked(), "a new password editor starts in lowercase");
                }
                dialog->findChild<QPushButton *>("kosyncEditCancel")->click();
                require(!page.editorDialog, "Cancel still closes the account editor");
                QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            }
        }
    ui::setDensity(savedDensity);
}
} // namespace

namespace {
void checkPhoneSettings()
{
    const int savedDensity = ui::density();
    for (int ppi : { 212, 300 }) {
        ui::setDensity(ppi);
        for (bool dark : { false, true }) {
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.setPalette(ui::readerPalette(host.palette(), dark));
            ui::styleRoot(&host);
            host.resize(ui::px(720), ui::px(1600));
            reader::SettingsPanel panel(&host, {});
            auto *settingsStack = panel.findChild<QStackedWidget *>("settingsPages");
            require(settingsStack, "Missing Settings page stack");
            panel.refitRequested = [&] { panel.fitContent(host.size()); };
            panel.resize(host.size());
            panel.fitContent(host.size());
            host.show();
            panel.show();
            QApplication::processEvents();
            auto *title = panel.findChild<QLabel *>("settingsTitle");
            require(title, "Settings has a title");
            const auto inkBounds = [](const QImage &image, QColor paper) {
                QRect bounds;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = 0; x < image.width(); ++x)
                        if (image.pixelColor(x, y).alpha() && image.pixelColor(x, y) != paper)
                            bounds |= QRect(x, y, 1, 1);
                return bounds;
            };
            const auto baseline = [&] {
                const auto shape = ui::renderPrivateText(title->text(), title->font());
                QRect ink;
                for (int y = 0; y < shape.image.height(); ++y)
                    for (int x = 0; x < shape.image.width(); ++x)
                        if (qAlpha(shape.image.pixel(x, y)))
                            ink |= QRect(x, y, 1, 1);
                const auto shown = inkBounds(title->grab().toImage(), ui::themeColors(dark).paper);
                return shown.top() - ink.top() - shape.origin.y();
            };
            const int reference = baseline();
            const auto position = title->mapTo(&panel, title->contentsRect().topLeft());
            for (const char *name :
                 { "settingsDisplay", "settingsControls", "settingsDefaults", "settingsStyling",
                   "settingsDictionaries", "settingsSystem", "settingsAbout", "settingsKosync" }) {
                auto *row = panel.findChild<QPushButton *>(name);
                require(row && row->isVisible(), "Phone Settings section row is visible");
                require(row->height() == int(ui::metrics::chrome::listActionHeight),
                        "The Settings divider must fit inside the section row");
                const auto idle = row->grab().toImage();
                row->setDown(true);
                const auto held = row->grab().toImage();
                require(held.pixelColor(5, 5) == ui::themeColors(dark).pressedPaper,
                        "Phone Settings section rows use the shared pressed gray");
                const auto countInk = [&](QRect area) {
                    int count = 0;
                    for (int y = area.top(); y <= area.bottom(); ++y)
                        for (int x = area.left(); x <= area.right(); ++x)
                            count += qAbs(qGray(held.pixel(x, y))
                                          - qGray(ui::themeColors(dark).ink.rgb()))
                                    < 64;
                    return count;
                };
                require(countInk(QRect(0, 4, held.width() / 2, held.height() - 8)) > 30,
                        "Pressed settings rows keep visible label and icon ink");
                auto *chevron = row->findChild<QWidget *>("settingsSectionChevron");
                require(chevron && countInk(chevron->geometry()) > 5,
                        "Pressed settings rows keep a visible chevron");
                require(held.pixelColor(chevron->x(), chevron->y())
                                == ui::themeColors(dark).pressedPaper,
                        "Settings chevrons do not cover the pressed gray with a paper rectangle");
                const auto directory = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
                const auto out = directory.isEmpty()
                        ? QString()
                        : directory + "/" + QString::number(ppi) + "-" + name;
                if (!out.isEmpty())
                    require(panel.grab().save(out + (dark ? "-held-dark.png" : "-held-light.png")),
                            "save held Settings row");
                row->setDown(false);
                require(row->grab().toImage() == idle,
                        "Releasing the settings row restores its original appearance");
                row->click();
                panel.fitContent(host.size());
                QApplication::processEvents();
                // The close cell sits on the right; an open section puts its
                // back cell on the left, and the title follows it at the same
                // distance as it keeps from the edge in the list.
                auto *back = panel.findChild<QPushButton *>("settingsBack");
                require(back && back->isVisible(), "Settings submenus show a back cell");
                const auto origin = title->mapTo(&panel, title->contentsRect().topLeft());
                require(origin.y() == position.y()
                                && origin.x()
                                        == back->mapTo(&panel, QPoint(back->width(), 0)).x()
                                                + position.x(),
                        "Settings submenu titles follow the back cell at the list's inset");
                require(baseline() == reference,
                        "Settings submenu titles keep the Settings baseline");
                if (row->objectName() == "settingsKosync") {
                    auto *page = dynamic_cast<reader::KosyncPage *>(settingsStack->currentWidget());
                    require(page, "The Sync section did not open the account page");
                    auto *serverField = dynamic_cast<ui::CaptionButton *>(
                            page->findChild<QPushButton *>("kosyncServer"));
                    auto *type = page->findChild<QPushButton *>("kosyncServerType");
                    require(serverField && type && serverField->accessibleDescription().isEmpty(),
                            "the server URL row has no system detail before classification");
                    const int initialHeight = serverField->height();
                    const auto system = strings::get("kosync.system_cwng");
                    page->setAccount("https://books.example.com/kosync", "reader", true,
                                     kosync::Mode::Automatic, system);
                    page->findChild<QPushButton *>("kosyncAccount")->click();
                    panel.fitContent(host.size());
                    require(serverField->accessibleDescription() == system
                                    && serverField->height() > initialHeight
                                    && serverField->height()
                                            >= serverField->heightForWidth(serverField->width())
                                    && serverField->geometry().bottom() + 1
                                            == type->geometry().top(),
                            "the server URL row fits the detected system above its divider");
                    require(serverField->heightForWidth(serverField->width() / 2)
                                    > serverField->heightForWidth(serverField->width()),
                            "the system detail wraps at narrow widths");
                    if (!out.isEmpty())
                        require(panel.grab().save(
                                        out
                                        + (dark ? "-detected-dark.png" : "-detected-light.png")),
                                "save detected server row");
                    page->setAccount({}, {}, false, kosync::Mode::Automatic);
                    panel.fitContent(host.size());
                    require(serverField->accessibleDescription().isEmpty()
                                    && serverField->height() == initialHeight,
                            "clearing the system restores the original server URL row height");
                }
                if (!out.isEmpty())
                    require(panel.grab().save(out + (dark ? "-dark.png" : "-light.png")),
                            "save Settings submenu");
                panel.findChild<QPushButton *>("settingsBack")->click();
                panel.fitContent(host.size());
                QApplication::processEvents();
            }
        }
    }
    ui::setDensity(savedDensity);
}
} // namespace

// Checks the KOSync Settings tab: account editors and keyboard, matching, Kobo-managed books, the Sync mode sheet and the sync notice.
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    app.setStyle(QStyleFactory::create("Fusion"));
    app.setPalette(ui::readerPalette(app.palette(), false));
    ui::setInterfaceWeight(ui::heavierTextSteps);
    require(ui::initializeInterfaceFonts(test::readerAssets()),
            "load the production interface fonts");
    checkPhoneSettings();
    checkKeyboardInputStaysInEditor();
    {
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        reader::KosyncNotice notice(&host);
        notice.show();
        notice.fitCard();
        require(notice.primaryButton()->isVisible(), "in-flight sync offers cancellation");
        int completions = 0;
        notice.completed = [&] {
            ++completions;
            notice.hide();
        };
        auto *dismissal = notice.findChild<QTimer *>("kosyncSuccessTimer");
        require(dismissal, "the success notice owns its dismissal timer");
        notice.complete();
        require(notice.completing(), "success has a pending automatic dismissal");
        require(notice.findChild<QLabel *>("modalTitle")->text() == strings::get("kosync.completed")
                        && notice.descriptionLabel()->text() == strings::get("kosync.up_to_date")
                        && !notice.primaryButton()->isVisible(),
                "successful sync shows confirmation without a button");
        // Check the timer instead of waiting for it: the interval is the delay.
        require(dismissal->isActive() && dismissal->isSingleShot() && dismissal->interval() >= 1500,
                "success automatically dismisses after at least 1.5 seconds");
        QCoreApplication::processEvents();
        require(notice.isVisible() && completions == 0, "success does not disappear immediately");
        host.hide();
        host.show();
        require(notice.isVisible() && dismissal->isActive(),
                "a restored parent keeps the success notice dismissal armed");
        dismissal->stop();
        QMetaObject::invokeMethod(dismissal, "timeout", Qt::DirectConnection);
        require(completions == 1 && !notice.isVisible(),
                "the dismissal timer closes the success notice");
        notice.show();
        notice.complete();
        require(dismissal->isActive(), "a shown notice can confirm success again");
        notice.hide();
        require(!notice.completing(), "hidden notices release their pending confirmation");
        QCoreApplication::processEvents();
        require(completions == 1, "hiding the success notice cancels its dismissal timer");
    }
    {
        const int savedDensity = ui::density();
        for (int ppi : { 212, 300 })
            for (bool dark : { false, true }) {
                ui::setDensity(ppi);
                QWidget host;
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                host.setFont(ui::interfaceFont());
                ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
                ui::styleRoot(&host);
                int destroyed = 0;
                reader::KosyncScheduleEditor schedule;
                reader::KosyncPage page(
                        &host, &host,
                        [&](QWidget *parent, QWidget *) {
                            return std::make_unique<Keyboard>(destroyed, parent);
                        },
                        schedule);
                host.resize(ui::px(800), ui::px(2000));
                page.resize(host.size());
                host.show();
                page.show();
                for (const auto *name : { "kosyncLogin", "kosyncNow", "kosyncLogout" }) {
                    auto *action = page.findChild<QPushButton *>(name);
                    require(action, "Sync action is missing");
                    page.setAccount("https://sync.example", "reader",
                                    QString(name) != "kosyncLogin", kosync::Mode::Automatic);
                    if (QString(name) == "kosyncLogout")
                        page.findChild<QPushButton *>("kosyncAccount")->click();
                    require(action->isVisible() && action->isEnabled(), "Sync button is visible");
                    QApplication::processEvents();
                    action->ensurePolished();
                    QImage image(action->size(), QImage::Format_RGB32);
                    image.fill(dark ? Qt::black : Qt::white);
                    action->render(&image);
                    const bool primary = QString(name) != "kosyncLogout";
                    const auto colors = ui::themeColors(dark);
                    const auto fill = primary ? colors.ink : colors.paper;
                    const auto label = primary ? colors.paper : colors.ink;
                    require(image.pixelColor(ui::px(5), ui::px(5)) == fill,
                            "Sync button has the expected fill");
                    QRect ink;
                    for (int y = ui::px(4); y < image.height() - ui::px(4); ++y)
                        for (int x = ui::px(4); x < image.width() - ui::px(4); ++x)
                            if (image.pixelColor(x, y) == label)
                                ink |= QRect(x, y, 1, 1);
                    require(!ink.isEmpty()
                                    && (primary ? qAbs(ink.center().x() - image.rect().center().x())
                                                        <= ui::px(10)
                                                : ink.left() <= ui::px(52)
                                                        && ink.right() < image.width() / 2)
                                    && qAbs(ink.center().y() - image.rect().center().y())
                                            <= ui::px(10),
                            "Primary actions center their text and Sign out aligns with the account rows");
                    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
                    if (!output.isEmpty()) {
                        require(QDir().mkpath(output), "Cannot create Sync capture directory");
                        require(image.save(output
                                           + QString("/%1-%2-%3.png")
                                                     .arg(name)
                                                     .arg(ppi)
                                                     .arg(dark ? "dark" : "light")),
                                "Cannot save Sync action capture");
                    }
                }
                page.setServerSystem(strings::get("crosspoint.system"));
                auto *type = static_cast<ui::CaptionButton *>(
                        page.findChild<QPushButton *>("kosyncServerType"));
                require(type->isVisible()
                                && type->caption().contains(strings::get("crosspoint.system")),
                        "Account shows the detected CrossPoint server with its type");
                page.findChild<QPushButton *>("kosyncBack")->click();
                page.setScheduleFeatures(true, true);
                auto *preview = page.findChild<QPushButton *>("kosyncScheduleRow");
                QApplication::processEvents();
                const auto enabled = preview->grab().toImage();
                kosync::Schedule partial;
                partial.onSleepWake = false;
                page.setSchedule(partial);
                const auto disabled = preview->grab().toImage();
                require(!enabled.isNull() && enabled.size() == disabled.size()
                                && enabled != disabled,
                        "Turning off sleep sync updates the preview without resizing the row");
                const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
                if (!output.isEmpty())
                    require(disabled.save(output
                                          + QString("/kosyncPreview-%1-%2.png")
                                                    .arg(ppi)
                                                    .arg(dark ? "dark" : "light")),
                            "Cannot save Sync preview capture");
                page.setAccount("https://sync.example", "reader", true, kosync::Mode::Automatic,
                                strings::get("crosspoint.system"), true);
                page.setSchedule({});
                auto *identity = page.findChild<QPushButton *>("kosyncIdentity");
                auto *mode = static_cast<ui::CaptionButton *>(
                        page.findChild<QPushButton *>("kosyncAutomatic"));
                require(identity->isVisible()
                                && identity->accessibleDescription().contains("reader")
                                && mode->caption().contains("15"),
                        "Setup shows the signed-in account and the current interval");
                require(identity->text() == strings::get("kosync.change"),
                        "The setup header offers a separate Change button");
                QTest::mouseClick(page.findChild<QWidget *>("kosyncSignedInIcon"), Qt::LeftButton);
                require(page.reviewingSetup(), "Tapping the account details keeps setup open");
                QTest::mouseClick(identity, Qt::LeftButton);
                require(page.findChild<QPushButton *>("kosyncLogin")->isVisible()
                                && !identity->isVisible(),
                        "Change returns to the sign-in form");
                page.setAccount({}, {}, false, kosync::Mode::Automatic);
                page.findChild<QPushButton *>("kosyncPassword")->click();
                auto *reveal = page.editorDialog->findChild<QPushButton *>("kosyncPasswordReveal");
                auto *input = page.editorDialog->findChild<QLineEdit *>("kosyncInput");
                input->setText("sample-password");
                for (const auto size : { QSize(800, 1136), QSize(1136, 800) }) {
                    host.resize(ui::px(size.width()), ui::px(size.height()));
                    page.resize(host.size());
                    QApplication::processEvents();
                    for (bool shown : { false, true }) {
                        reveal->setChecked(shown);
                        QApplication::processEvents();
                        const auto *card = page.editorDialog->card();
                        require(card->geometry().bottom() < host.height() / 2,
                                "password editor fits above the keyboard in both themes, densities and orientations");
                        require(input->width() > ui::px(100)
                                        && input->geometry().right() < reveal->geometry().left(),
                                "reveal control leaves room for password input");
                        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
                        if (!output.isEmpty())
                            require(host.grab().save(output
                                                     + QString("/password-%1-%2-%3-%4.png")
                                                               .arg(ppi)
                                                               .arg(dark ? "dark" : "light")
                                                               .arg(size.width())
                                                               .arg(shown ? "shown" : "masked")),
                                    "save password editor capture");
                    }
                }
            }
        ui::setDensity(savedDensity);
    }
    QWidget window;
    window.setFont(ui::interfaceFont());
    window.resize(800, 1136);
    // Nickel applies its own button constraints before Kobalt opens.
    ui::ChildLooks nickelButtons;
    nickelButtons.buttons.fixedHeight(60);
    ui::styleRoot(&window, nickelButtons);
    int destroyed = 0;
    Keyboard *keyboard = nullptr;
    reader::SettingsPanelInputs inputs;
    inputs.keyboard = [&](QWidget *host, QWidget *) {
        auto controller = std::make_unique<Keyboard>(destroyed, host);
        keyboard = controller.get();
        return controller;
    };
    reader::SettingsPanel panel(&window, inputs);
    auto *settingsStack = panel.findChild<QStackedWidget *>("settingsPages");
    require(settingsStack, "Missing Settings page stack");
    panel.resize(window.size());
    auto *tab = panel.findChild<QPushButton *>("settingsKosync");
    require(tab, "Sync has a Settings tab on desktop");
    panel.show();
    window.show();
    tab->click();
    auto *page = dynamic_cast<reader::KosyncPage *>(settingsStack->currentWidget());
    require(page, "Sync has its own Settings page on desktop");
    panel.fitContent(window.size());
    QApplication::processEvents();
    // A narrow panel lists its sections without a selection; the rail checks the open one.
    require(int(panel.currentPage()) == int(reader::SettingsPage::Kosync)
                    && (tab->isChecked() || !tab->isCheckable()),
            "Sync tab selects its page and check state");
    auto *about = panel.findChild<QPushButton *>("settingsAbout");
    require(about && tab->mapTo(&panel, QPoint()).y() < about->mapTo(&panel, QPoint()).y(),
            "Sync appears above About in the Settings rail");
    page->setDeviceName({}, "Kobo Clara BW (Kobalt)");
    auto *server = page->findChild<QPushButton *>("kosyncServer");
    auto *password = page->findChild<QPushButton *>("kosyncPassword");
    auto *login = page->findChild<QPushButton *>("kosyncLogin");
    auto *automatic =
            static_cast<ui::CaptionButton *>(page->findChild<QPushButton *>("kosyncAutomatic"));
    auto *sync = page->findChild<QPushButton *>("kosyncNow");
    auto *logout = page->findChild<QPushButton *>("kosyncLogout");
    require(server && password && login && automatic && sync && logout, "all sync controls exist");
    require(server->height() == ui::metrics::chrome::actionHeight
                    && password->height() == ui::metrics::chrome::actionHeight
                    && login->height() == ui::px(104) && sync->height() == ui::px(118),
            "Nickel preserves the account rows and the larger dashboard action");
    page->setServerSystem(strings::get("kosync.system_cwng"));
    panel.fitContent(window.size());
    require(server->height() > ui::metrics::chrome::actionHeight,
            "Nickel's button limits allow the server row to grow for its system detail");
    page->setServerSystem({});
    panel.fitContent(window.size());
    require(server->height() == ui::metrics::chrome::actionHeight,
            "clearing the system restores the server row height under Nickel's stylesheet");
    require(!automatic->isEnabled() && !sync->isEnabled() && !logout->isEnabled(),
            "signed-out actions are disabled");
    require(page->server().isEmpty(), "fresh account has no prefilled server");
    server->click();
    require(page->editorDialog && keyboard, "server editor uses the host keyboard");
    require(keyboard->submitText == "OK",
            "account editor labels native submission as OK rather than Search");
    auto *editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    require(editor, "server editor is accessible");
    require(editor->text() == "https://" && editor->cursorPosition() == editor->text().size(),
            "empty server field starts with the required scheme and the cursor after it");
    // Native keys fall back to their nearest ancestor with click focus.
    page->editorDialog->setFocus(Qt::MouseFocusReason);
    QApplication::processEvents();
    require(editor->hasFocus(),
            "a native key's ancestor focus fallback keeps the server input focused");
    require(QFontInfo(editor->font()).family() == ui::interfaceFont().family(),
            "input inherits the production UI font rather than the system font");
    ui::ChoiceModal reference(&window, { "A regular alert.", "Alert", {} },
                              { "Cancel", "referenceCancel" }, { "OK", "referenceOK" });
    reference.fitCard();
    reference.card()->rows()->activate();
    auto *card = page->editorDialog->card();
    auto *cancel = card->findChild<QPushButton *>("kosyncEditCancel");
    auto *save = card->findChild<QPushButton *>("kosyncEditSave");
    require(QFontInfo(save->font()).family() == ui::interfaceFont().family()
                    && QFontInfo(card->findChild<QLabel *>("modalTitle")->font()).family()
                            == ui::interfaceFont().family(),
            "dialog title and actions inherit the production UI font");
    require(card->rows()->contentsMargins() == reference.card()->rows()->contentsMargins()
                    && card->rows()->spacing() == reference.card()->rows()->spacing(),
            "input dialog uses the regular alert frame margins and row spacing");
    require(cancel->geometry().left() == reference.secondaryButton()->geometry().left()
                    && save->geometry().right() == reference.primaryButton()->geometry().right()
                    && cancel->geometry().bottom() == card->height() - 3,
            "Cancel and OK dividers meet the alert frame without outer padding");
    // Every field uses the bordered, inset input of the password field.
    auto *inputRow = card->findChild<QWidget *>("kosyncInputRow");
    require(inputRow && editor->parentWidget() == inputRow && inputRow->x() == cancel->x()
                    && inputRow->width() == cancel->width() + save->width()
                    && editor->x() == ui::metrics::notice::cardMargins.left()
                    && editor->geometry().right()
                            == inputRow->width() - 1 - ui::metrics::notice::cardMargins.right()
                    && ui::ownLook(editor).borders.left() == int(ui::metrics::control::border),
            "input sits in a bordered box inset within the alert content band");
    if (argc > 1) {
        reference.show();
        reference.raise();
        require(window.grab().save(QString::fromLocal8Bit(argv[1]) + "-alert.png"),
                "save regular alert reference");
        reference.hide();
    }
    require(page->editorDialog->card()->geometry().bottom() < window.height() / 2,
            "entire text entry card stays above the Kobo keyboard");
    if (argc > 1)
        require(window.grab().save(QString::fromLocal8Bit(argv[1]) + "-editor.png"),
                "save editor capture");
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072), QSize(800, 1136) }) {
        window.resize(size);
        panel.resize(size);
        panel.fitContent(size);
        QApplication::processEvents();
        require(page->editorDialog->card()->geometry().bottom() < size.height() / 2,
                "text entry remains above keyboard after Clara portrait and landscape resizes");
    }
    editor->setText("https://sync.example/prefix");

    keyboard->submitted();
    require(destroyed == 0, "keyboard survives its own submission callback");
    QApplication::processEvents();
    require(!page->editorDialog && destroyed == 1
                    && page->server() == "https://sync.example/prefix",
            "server edit commits and releases keyboard after submission");
    password->click();
    editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    page->editorDialog->setFocus(Qt::MouseFocusReason);
    QApplication::processEvents();
    require(editor->hasFocus(),
            "recreated password editor keeps the native keyboard's focus fallback");
    require(editor->echoMode() == QLineEdit::Password
                    && editor->inputMethodHints().testFlag(Qt::ImhHiddenText)
                    && editor->inputMethodHints().testFlag(Qt::ImhSensitiveData),
            "password entry hides characters and disables keyboard learning");
    editor->setText("private-test-password");
    auto *reveal = page->editorDialog->findChild<QPushButton *>("kosyncPasswordReveal");
    require(reveal && !reveal->isChecked() && reveal->text() == strings::get("kosync.show_password")
                    && reveal->accessibleName() == strings::get("kosync.show_password_accessible"),
            "password reveal is explicit and masked by default");
    const auto *originalKeyboard = keyboard;
    editor->setSelection(3, 5);
    const int cursor = editor->cursorPosition();
    const int selection = editor->selectionStart();
    const auto inputBounds = editor->geometry();
    const auto revealBounds = reveal->geometry();
    QTest::mouseClick(reveal, Qt::LeftButton);
    QApplication::processEvents();
    require(reveal->isChecked() && reveal->text() == strings::get("kosync.hide_password")
                    && reveal->accessibleName() == strings::get("kosync.hide_password_accessible")
                    && editor->displayText() == editor->text(),
            "Show reveals the existing password and updates its action");
    require(editor->hasFocus() && keyboard == originalKeyboard && destroyed == 1
                    && editor->cursorPosition() == cursor && editor->selectionStart() == selection
                    && editor->selectedText() == "vate-",
            "tapping Show preserves focus, keyboard, cursor and selection");
    require(editor->geometry() == inputBounds && reveal->geometry() == revealBounds,
            "changing Show to Hide does not move or resize the input");
    require(editor->inputMethodHints().testFlag(Qt::ImhSensitiveData)
                    && editor->inputMethodHints().testFlag(Qt::ImhNoPredictiveText)
                    && editor->inputMethodHints().testFlag(Qt::ImhNoAutoUppercase),
            "revealed passwords retain sensitive input hints");
    QTest::mouseClick(reveal, Qt::LeftButton);
    require(editor->echoMode() == QLineEdit::Password
                    && editor->inputMethodHints().testFlag(Qt::ImhHiddenText)
                    && editor->text() == "private-test-password",
            "Hide masks the same password without changing it");
    reveal->click();
    QTest::keyClicks(editor, "x");
    require(editor->text() == "prixtest-password",
            "typing after revealing replaces the retained selection");
    editor->setText("private-test-password");
    QMetaObject::invokeMethod(qApp, "applicationStateChanged", Qt::DirectConnection,
                              Q_ARG(Qt::ApplicationState, Qt::ApplicationInactive));
    require(editor->echoMode() == QLineEdit::Password && !reveal->isChecked(),
            "backgrounding masks the password");
    reveal->click();
    page->editorDialog->hide();
    require(editor->echoMode() == QLineEdit::Password && !reveal->isChecked(),
            "hiding the editor masks the password");
    page->editorDialog->show();
    reveal->click();
    keyboard->submitted();
    require(editor->echoMode() == QLineEdit::Password,
            "submission masks before deferred editor deletion");
    QApplication::processEvents();
    password->click();
    editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    reveal = page->editorDialog->findChild<QPushButton *>("kosyncPasswordReveal");
    require(editor->echoMode() == QLineEdit::Password && !reveal->isChecked()
                    && static_cast<ui::TextField *>(editor)->shownText()
                            == QString(editor->text().size(), QChar(0x2022))
                    && editor->text() == "private-test-password",
            "reopening keeps the saved input masked");
    reveal->click();
    editor->setText("cancelled-password");
    page->editorDialog->findChild<QPushButton *>("kosyncEditCancel")->click();
    QApplication::processEvents();
    auto *headers = page->findChild<QPushButton *>("kosyncHeaders");
    require(headers && headers->isVisible() && headers->text() == strings::get("kosync.advanced")
                    && headers->accessibleDescription()
                            == strings::get("kosync.advanced_description"),
            "Advanced describes HTTP headers before login");
    headers->click();
    auto *headerBack = page->findChild<QPushButton *>("kosyncBack");
    require(headerBack->isVisible() && !server->isVisible() && !login->isVisible()
                    && !headers->isVisible(),
            "Advanced opens a separate submenu");
    auto *suggestion = page->findChild<QPushButton *>("kosyncCloudflare");
    require(suggestion && suggestion->isVisible(), "empty settings offer Cloudflare Access");
    suggestion->click();
    require(page->headers()[0].name == "CF-Access-Client-Id"
                    && page->headers()[1].name == "CF-Access-Client-Secret"
                    && page->headers()[0].value.isEmpty() && page->headers()[1].value.isEmpty()
                    && !suggestion->isVisible(),
            "suggestion fills only the names once");
    page->findChild<QPushButton *>("kosyncHeaderName1")->click();
    editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    editor->setText("X-Custom-Id");
    keyboard->submitted();
    QApplication::processEvents();
    require(page->headers()[0].name == "X-Custom-Id" && suggestion->isVisible(),
            "a suggested name remains editable and is never replaced automatically");
    for (const auto *name : { "kosyncHeaderValue1", "kosyncHeaderValue2" }) {
        auto *button = dynamic_cast<ui::CaptionButton *>(page->findChild<QPushButton *>(name));
        require(button && button->isVisible(), "header value is editable in Advanced");
        button->click();
        editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
        editor->setText("private-token");
        require(editor->echoMode() == QLineEdit::Password
                        && editor->inputMethodHints().testFlag(Qt::ImhHiddenText)
                        && !editor->displayText().contains("private-token")
                        && !page->editorDialog->findChild<QPushButton *>("kosyncPasswordReveal"),
                "header editor stays masked");
        keyboard->submitted();
        QApplication::processEvents();
        require(button->caption() == QStringLiteral("••••••••"), "header caption stays masked");
    }
    suggestion->click();
    require(page->headers().size() == 3 && page->headers()[2].name == "CF-Access-Client-Id"
                    && page->headers()[0].name == "X-Custom-Id"
                    && page->headers()[1].value == "private-token",
            "the shortcut adds only missing names and preserves existing values");
    auto *addHeader = page->findChild<QPushButton *>("kosyncAddHeader");
    addHeader->click();
    page->editorDialog->findChild<QLineEdit *>("kosyncInput")->setText("X-Fourth");
    keyboard->submitted();
    QApplication::processEvents();
    require(page->headers().size() == 4 && page->headers().last().name == "X-Fourth",
            "manual headers can be added alongside the shortcut");
    page->findChild<QPushButton *>("kosyncHeaderName3")->click();
    page->editorDialog->findChild<QLineEdit *>("kosyncInput")->clear();
    keyboard->submitted();
    QApplication::processEvents();
    require(page->headers().size() == 3 && page->headers()[2].name == "X-Fourth"
                    && !page->findChild<QPushButton *>("kosyncHeaderName4"),
            "clearing a name removes its pair");
    headerBack->click();
    require(server->isVisible() && login->isVisible()
                    && page->headers()[1].value == "private-token",
            "returning to sign-in retains the draft headers");
    server->click();
    page->editorDialog->findChild<QLineEdit *>("kosyncInput")->setText("https://other.example");
    keyboard->submitted();
    QApplication::processEvents();
    require(page->headers().isEmpty(), "server change clears all headers");
    QString submitted;
    page->loginRequested = [&] { submitted = page->password(); };
    login->click();
    require(submitted == "private-test-password" && page->password() == submitted,
            "sign-in reads the exact password and leaves the draft for a retry");
    page->clearPassword();
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Automatic);
    require(automatic->isEnabled() && sync->isEnabled() && logout->isEnabled(),
            "signed-in account enables sync controls");
    auto *lastSync = page->findChild<QLabel *>("kosyncLastSync");
    auto *description = page->findChild<QLabel *>("kosyncDescription");
    require(lastSync && !lastSync->isVisible() && description && description->isVisible()
                    && description->text() == strings::get("kosync.no_sync_yet"),
            "new account clearly has no recorded sync");
    const auto today = QDateTime::currentDateTime();
    page->setLastSync(today);
    require(lastSync->isVisible() && !description->isVisible()
                    && lastSync->text()
                            == strings::get("kosync.last_synced")
                                       .arg(strings::get("kosync.today_at")
                                                    .arg(QLocale().toString(today.time(),
                                                                            QLocale::ShortFormat))),
            "a sync from today shows the local time");
    const auto syncTime = today.addDays(-4).toUTC();
    page->setLastSync(syncTime);
    require(lastSync->text()
                    == strings::get("kosync.last_synced")
                               .arg(QLocale().toString(syncTime.toLocalTime(),
                                                       QLocale::ShortFormat)),
            "successful sync has a local date and time");
    auto *headline = page->findChild<QLabel *>("kosyncHeadline");
    require(headline, "Sync dashboard has a headline");
    for (auto *key :
         { "kosync.skipped", "kosync.kept_local", "kosync.jump_pending", "kosync.retry_later" }) {
        page->setStatus(strings::get(key), false);
        require(headline->text() == strings::get("kosync.title"),
                "Normal outcomes do not show a warning");
    }
    page->setStatus(strings::get("kosync.syncing"), true);
    require(headline->text() == strings::get("kosync.running"), "Background sync shows progress");
    page->setStatus(strings::get("kosync.auth_error"), false);
    require(headline->text() == strings::get("kosync.attention"), "A failed sync needs attention");
    page->setStatus({}, false);
    auto *deviceOptions = page->findChild<QPushButton *>("kosyncDeviceOptions");
    auto *account = page->findChild<QPushButton *>("kosyncAccount");
    auto *up = page->findChild<QPushButton *>("kosyncBack");
    require(deviceOptions && account && up && !server->isVisible(),
            "Sync dashboard separates account and device");
    deviceOptions->click();
    auto *deviceName = page->findChild<QPushButton *>("kosyncDeviceName");
    require(deviceName && deviceName->isVisible(), "sync device name is editable");
    QString renamed;
    page->deviceNameChanged = [&](const QString &value) { renamed = value; };
    deviceName->click();
    editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    require(editor->placeholderText() == "Kobo Clara BW (Kobalt)" && editor->maxLength() == 128
                    && page->editorDialog->card()->geometry().bottom() < window.height() / 2,
            "device name editor shows its default and stays above the keyboard");
    editor->setText("Living room Kobo");
    keyboard->submitted();
    QApplication::processEvents();
    require(renamed == "Living room Kobo" && automatic->isEnabled() && !login->isVisible(),
            "renaming reaches the owner without requiring account authentication");
    deviceName->click();
    page->editorDialog->findChild<QLineEdit *>("kosyncInput")->clear();
    keyboard->submitted();
    QApplication::processEvents();
    require(renamed.isEmpty(), "empty device name requests the automatic default");
    up->click();
    account->click();
    headers->click();
    require(headerBack->text() == strings::get("kosync.account") && !logout->isVisible(),
            "Advanced links back to Account when signed in");
    headerBack->click();
    require(logout->isVisible() && headers->isVisible(), "Back restores Account");
    auto *type = page->findChild<QPushButton *>("kosyncServerType");
    require(type && page->serverType() == kosync::ServerType::Automatic,
            "server discovery is the default");
    type->click();
    auto *picker =
            dynamic_cast<ui::NoticeModal *>(window.findChild<QWidget *>("kosyncServerTypeDialog"));
    require(picker && picker->isVisible() && window.rect().contains(picker->card()->geometry()),
            "the server type picker fits on the reader");
    if (argc > 1)
        require(window.grab().save(QString::fromLocal8Bit(argv[1]) + "-server-type.png"),
                "save server type selector");
    picker->primaryButton()->click();
    up->click();
    deviceOptions->click();
    auto *matching =
            dynamic_cast<ui::CaptionButton *>(page->findChild<QPushButton *>("kosyncMatching"));
    require(matching && matching->caption() == strings::get("kosync.match_binary"),
            "matching defaults to Binary");
    int matchingChanges = 0;
    page->filenameMatchingChanged = [&](bool filename) {
        ++matchingChanges;
        page->setFilenameMatching(filename);
    };
    matching->click();
    auto *matchingDialog = dynamic_cast<ui::NoticeModal *>(
            window.findChildren<QWidget *>("kosyncMatchingDialog").last());
    require(matchingDialog && matchingDialog->isVisible()
                    && window.rect().contains(matchingDialog->card()->geometry()),
            "matching selector fits on the Kobo screen");
    if (argc > 1)
        require(window.grab().save(QString::fromLocal8Bit(argv[1]) + "-matching.png"),
                "save document matching selector");
    auto *filename = matchingDialog->findChild<QAbstractButton *>("kosyncFilename");
    require(filename, "filename option is available");
    filename->click();
    require(matchingChanges == 1 && matching->caption() == strings::get("kosync.match_filename")
                    && !matchingDialog->isVisible(),
            "filename selection reaches the owner");
    page->setStatus(strings::get("kosync.matching_changed"), false);
    panel.fitContent(window.size());
    QApplication::processEvents();
    // A small screen pages the Sync page. Turn to the first page, then forward
    // until the control is fully on screen.
    const auto turn = [&](const char *name) {
        auto *button = panel.findChild<QPushButton *>(name);
        if (!button || !button->isVisible() || !button->isEnabled())
            return false;
        button->click();
        QApplication::processEvents();
        return true;
    };
    const auto firstPage = [&] {
        for (int i = 0; i < 10 && turn("settingsOptionsPrevious"); ++i) { }
    };
    const auto reachable = [&](QWidget *control) {
        firstPage();
        for (int i = 0; i < 10; ++i) {
            if (control->isVisible() && control->visibleRegion().boundingRect() == control->rect())
                return true;
            if (!turn("settingsOptionsNext"))
                break;
        }
        return false;
    };
    require(reachable(matching), "matching remains visible after a matching change");
    firstPage();
    matching->click();
    matchingDialog = dynamic_cast<ui::NoticeModal *>(
            window.findChildren<QWidget *>("kosyncMatchingDialog").last());
    matchingDialog->primaryButton()->click();
    require(matchingChanges == 1 && matching->caption() == strings::get("kosync.match_filename"),
            "Cancel leaves matching unchanged");
    matching->click();
    matchingDialog = dynamic_cast<ui::NoticeModal *>(
            window.findChildren<QWidget *>("kosyncMatchingDialog").last());
    matchingDialog->findChild<QAbstractButton *>("kosyncBinary")->click();
    require(matchingChanges == 2 && matching->caption() == strings::get("kosync.match_binary"),
            "binary selection can be restored");
    // KOReader's opt-in metadata is a checkbox that starts off.
    auto *metadata = page->findChild<QCheckBox *>("kosyncMetadata");
    require(metadata && metadata->isVisible() && !metadata->isChecked()
                    && metadata->text() == strings::get("kosync.send_metadata"),
            "document metadata is an unchecked checkbox");
    QVector<bool> metadataChanges;
    page->sendMetadataChanged = [&](bool enabled) {
        metadataChanges.append(enabled);
        page->setSendMetadata(enabled);
    };
    metadata->click();
    require(metadataChanges == QVector<bool>{ true } && metadata->isChecked(),
            "checking document metadata reaches the owner");
    metadata->click();
    require(metadataChanges == (QVector<bool>{ true, false }) && !metadata->isChecked(),
            "unchecking document metadata reaches the owner");
    matching->click();
    QPointer<QWidget> dismissedMatching =
            window.findChildren<QWidget *>("kosyncMatchingDialog").last();
    page->dismissEditor();
    require(!dismissedMatching || !dismissedMatching->isVisible(),
            "sleep cleanup dismisses matching choices");
    page->setStatus("Syncing progress…", true);
    require(!login->isEnabled() && !server->isEnabled() && !automatic->isEnabled()
                    && !matching->isEnabled() && !metadata->isEnabled(),
            "busy state blocks overlapping edits");
    page->setStatus("Reading progress is up to date.", false);
    panel.fitContent(window.size());
    QApplication::processEvents();
    up->click();
    account->click();
    require(reachable(logout), "sign out is reachable from Account");
    up->click();
    require(!password->isVisible() && !login->isVisible(), "signed-in page hides sign-in controls");
    require(reachable(sync) && reachable(account), "signed-in controls can be reached");
    require(reachable(lastSync), "last sync can be reached on the signed-in page");
    firstPage();
    auto *status = page->findChild<QLabel *>("kosyncStatus");
    const auto noteInk = [](QWidget *label) { return ui::noteColor(label); };
    require(status->palette().color(QPalette::WindowText) == noteInk(status)
                    && lastSync->palette().color(QPalette::WindowText) == noteInk(lastSync),
            "sync status and last sync use the theme's note ink");
    if (argc > 1)
        require(window.grab().save(QString::fromLocal8Bit(argv[1])),
                "save account settings capture");
    page->setNativeCloudSync({ true, QStringLiteral("kosync.native_sync") }, ReaderBrand::Kobo);
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Automatic);
    page->setStatus("Reading progress is up to date.", false);
    panel.fitContent(window.size());
    QApplication::processEvents();
    auto *nativeIcon = page->findChild<QWidget *>("kosyncNativeIcon");
    auto *nativeTitle = page->findChild<QLabel *>("kosyncNativeTitle");
    auto *nativeStatus = page->findChild<QLabel *>("kosyncNativeStatus");
    auto *nativeDetail = page->findChild<QLabel *>("kosyncNativeDetail");
    require(!tab->isHidden() && nativeTitle && nativeTitle->isVisible()
                    && nativeTitle->text() == strings::get("kosync.native_sync_title")
                    && nativeStatus && nativeStatus->isVisible()
                    && nativeStatus->text() == strings::get("kosync.native_sync_disabled")
                    && !nativeStatus->font().italic() && nativeDetail && nativeDetail->isVisible()
                    && nativeDetail->font().italic()
                    && nativeDetail->text() == strings::get("kosync.kobo_local_data")
                    && !description->isVisible(),
            "Kobo Store books show the title and full explanation in the Sync tab");
    require(!page->findChild<QPushButton *>("kosyncLearnMore"),
            "Kobo Store books show the explanation without a Learn More button");
    for (const auto *control : { server, page->findChild<QPushButton *>("kosyncUsername"), password,
                                 login, static_cast<QPushButton *>(sync), logout, deviceName,
                                 static_cast<QPushButton *>(matching) })
        require(control && !control->isVisible(),
                "Kobo-managed books hide all account and sync actions");
    require(!metadata->isVisible(), "Kobo-managed books hide the document metadata choice");
    require(!automatic->isVisible() && !lastSync->isVisible()
                    && !page->findChild<QLabel *>("kosyncStatus")->isVisible(),
            "Kobo-managed books hide the sync mode and account status");
    const auto visible = [](QLabel *label) {
        return label->visibleRegion().boundingRect() == label->rect();
    };
    require(visible(nativeTitle) && visible(nativeDetail), "Kobo sync notice fits on one page");
    const auto narrowSize = window.size();
    panel.showDictionaries(false);
    panel.connectionsButton->setState({ true, true }, true, {});
    panel.setConnectionsShown(true);
    window.resize(1072, 1448);
    panel.resize(window.size());
    panel.fitContent(window.size());
    QApplication::processEvents();
    require(tab->isVisible() && tab->isChecked() && visible(nativeTitle) && visible(nativeDetail),
            "Kobo Store explanation fits next to the selected Sync tab on a six-inch reader");
    require(nativeIcon && nativeIcon->isVisible()
                    && nativeIcon->geometry().bottom() < nativeTitle->geometry().top(),
            "Kobo Store notice displays a sync icon above its title");
    const int top = nativeIcon->mapTo(page, QPoint()).y();
    const int left = nativeTitle->mapTo(page, QPoint()).x();
    const auto bottom = nativeDetail->mapTo(page, nativeDetail->rect().bottomRight());
    const auto center = QRect(QPoint(left, top), bottom).center();
    require((center - page->rect().center()).manhattanLength() <= 2,
            "Kobo Store notice is centered in the Sync pane");
    if (argc > 1)
        require(window.grab().save(QString::fromLocal8Bit(argv[1]) + "-kobo-managed.png"),
                "save Kobo-managed Sync settings on a six-inch reader");
    window.resize(narrowSize);
    panel.resize(narrowSize);
    panel.setConnectionsShown(false);
    panel.showDictionaries(true);
    page->setNativeCloudSync({ true, QStringLiteral("kosync.kobo_cloud") }, ReaderBrand::Kobo);
    panel.fitContent(window.size());
    QApplication::processEvents();
    require(visible(nativeTitle) && nativeTitle->text() == strings::get("kosync.kobo_cloud")
                    && visible(nativeStatus) && visible(nativeDetail)
                    && nativeDetail->text().contains(strings::get("kosync.kobo_local_data"))
                    && !sync->isVisible() && !automatic->isVisible(),
            "Kobo Cloud books explain why KOSync is unavailable");
    page->setNativeCloudSync({ true, QStringLiteral("kosync.native_sync") }, ReaderBrand::Tolino);
    require(nativeTitle->text() == strings::get("kosync.native_sync_title")
                    && nativeDetail->text().endsWith(strings::get("kosync.native_local_data")),
            "Tolino uses the device's sync description and explains which data stays local");
    page->setNativeCloudSync({}, ReaderBrand::Kobo);
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Automatic);
    require(account->isVisible() && sync->isVisible() && automatic->isVisible()
                    && !description->isVisible() && !nativeTitle->isVisible(),
            "sideloaded books retain normal KOsync controls");
    auto chosenMode = kosync::Mode::Automatic;
    kosync::Schedule chosenSchedule;
    int scheduleChanges = 0;
    panel.kosyncSchedule.modeChanged = [&](kosync::Mode mode) { chosenMode = mode; };
    panel.kosyncSchedule.scheduleChanged = [&](const kosync::Schedule &schedule) {
        chosenSchedule = schedule;
        ++scheduleChanges;
    };
    page->setScheduleFeatures(true, true);
    page->setSchedule({});
    require(page->modeCaption()
                    == strings::get("kosync.automatic_caption_wait")
                               .arg(strings::get("kosync.interval_15")),
            "the Sync mode row names the interval and the Wi-Fi choice");
    automatic->click();
    QApplication::processEvents();
    auto *pickerOnly = window.findChild<QWidget *>("kosyncAutomaticPopup");
    require(pickerOnly && !pickerOnly->findChild<QWidget *>("kosyncSchedule"),
            "Sync mode contains just the three choices");
    pickerOnly->findChild<QAbstractButton *>("kosyncManual")->click();
    require(chosenMode == kosync::Mode::Manual && !pickerOnly->isVisible(),
            "choosing a mode closes the picker");
    // Zen retains the combined mode and schedule sheet.
    panel.kosyncSchedule.open(&window, kosync::Mode::Automatic, {}, { true, true });
    QApplication::processEvents();
    auto *sheet = window.findChildren<QWidget *>("kosyncAutomaticPopup").last();
    require(sheet && sheet->isVisible(), "the Sync mode row opens the Sync mode sheet");
    auto *settings = sheet->findChild<QPushButton *>("kosyncSchedule");
    require(settings && settings->isVisible() && !sheet->findChild<QWidget *>("kosyncWhenReading"),
            "the picker defers automatic settings until requested");
    settings->click();
    auto *back = sheet->findChild<QPushButton *>("kosyncScheduleClose");
    auto *details = sheet->findChild<QWidget *>("kosyncWhenReading");
    require(back && back->isVisible() && !settings->isVisible(),
            "the schedule replaces the picker");
    auto *on = sheet->findChild<QAbstractButton *>("kosyncAutomaticOn");
    auto *manual = sheet->findChild<QAbstractButton *>("kosyncManual");
    auto *smart = sheet->findChild<QAbstractButton *>("kosyncManualSmartSync");
    auto *interval = sheet->findChild<QPushButton *>("kosyncInterval");
    auto *wait = sheet->findChild<QPushButton *>("kosyncWifiWait");
    auto *wake = sheet->findChild<QPushButton *>("kosyncWifiWake");
    auto *autoApply = sheet->findChild<QAbstractButton *>("kosyncAutoApplyForward");
    require(details && on && manual && smart && interval && wait && wake && autoApply,
            "the sheet has its mode, interval and Wi-Fi controls");
    require(on->isChecked() && details->isEnabled() && wait->isChecked() && !wake->isChecked()
                    && interval->text() == strings::get("kosync.interval_15"),
            "the sheet shows the saved choices");
    const char *moments[] = { "kosyncWhenReading", "kosyncOnOpenRow", "kosyncOnSleepWakeRow",
                              "kosyncOnCloseRow" };
    for (int index = 0; index < 4; ++index) {
        require(sheet->findChild<QWidget *>(moments[index]),
                "the sheet lists each moment Kobalt syncs");
        // A short window pages the card, so compare the rows' layout order.
        const auto order = [sheet](const char *name) {
            auto *row = sheet->findChild<QWidget *>(name);
            return row->parentWidget()->layout()->indexOf(row);
        };
        if (index)
            require(order(moments[index - 1]) < order(moments[index]),
                    "While you read comes first and closing the book last");
    }
    for (auto *name : { "kosyncOnOpen", "kosyncOnSleepWake", "kosyncOnClose" })
        require(sheet->findChild<QAbstractButton *>(name)->isChecked(),
                "each moment is on by default");
    auto *onClose = sheet->findChild<QAbstractButton *>("kosyncOnClose");
    QTest::mouseClick(sheet->findChild<QWidget *>("kosyncOnCloseRow"), Qt::LeftButton, {},
                      QPoint(ui::px(80), ui::px(30)));
    require(!onClose->isChecked() && scheduleChanges == 1 && !chosenSchedule.onClose
                    && chosenSchedule.onOpen && chosenSchedule.onSleepWake,
            "tapping a moment row toggles its switch");
    onClose->click();
    require(onClose->isChecked() && scheduleChanges == 2 && chosenSchedule.onClose,
            "the switch turns the moment on again");
    require(!autoApply->isChecked(), "automatic forward jumps are off by default");
    QTest::mouseClick(sheet->findChild<QWidget *>("kosyncAutoApplyForwardRow"), Qt::LeftButton, {},
                      QPoint(ui::px(80), ui::px(30)));
    require(autoApply->isChecked() && chosenSchedule.autoApplyForward,
            "tapping the row enables automatic forward jumps");
    auto *toolbar = sheet->findChild<QAbstractButton *>("kosyncAlwaysShowSyncButton");
    require(toolbar && !toolbar->isChecked(), "the automatic toolbar shortcut defaults off");
    QTest::mouseClick(sheet->findChild<QWidget *>("kosyncAlwaysShowSyncButtonRow"), Qt::LeftButton,
                      {}, QPoint(ui::px(80), ui::px(30)));
    require(toolbar->isChecked() && chosenSchedule.alwaysShowSyncButton
                    && chosenSchedule.autoApplyForward,
            "the toolbar row toggles independently of automatic jumps");
    scheduleChanges = 0;
    interval->click();
    QApplication::processEvents();
    auto *intervals = window.findChild<QWidget *>("kosyncIntervalPopup");
    require(intervals && intervals->isVisible(), "the interval opens the usual radio list");
    for (const int minutes : kosync::scheduleMinutes())
        require(intervals->findChild<QWidget *>(
                        "kosyncInterval_" + reader::KosyncScheduleSheet::intervalKey(minutes)),
                "each interval is listed");
    require(intervals->findChild<QWidget *>("kosyncInterval_never"), "the list offers Never");
    auto *thirty = intervals->findChild<QAbstractButton *>("kosyncInterval_30");
    thirty->click();
    QApplication::processEvents();
    require(scheduleChanges == 1 && chosenSchedule.minutes == 30 && !chosenSchedule.wakeWifi,
            "choosing an interval reaches the owner");
    require(!window.findChild<QWidget *>("kosyncIntervalPopup")
                    || !window.findChild<QWidget *>("kosyncIntervalPopup")->isVisible(),
            "choosing closes the list");
    require(interval->text() == strings::get("kosync.interval_30"),
            "the drop-down shows the new interval");
    wake->click();
    require(scheduleChanges == 2 && chosenSchedule.minutes == 30 && chosenSchedule.wakeWifi
                    && wake->isChecked() && !wait->isChecked(),
            "the Wi-Fi tiles choose whether background syncs turn on Wi-Fi");
    interval->click();
    QApplication::processEvents();
    window.findChild<QWidget *>("kosyncIntervalPopup")
            ->findChild<QAbstractButton *>("kosyncInterval_never")
            ->click();
    QApplication::processEvents();
    require(scheduleChanges == 3 && chosenSchedule.minutes == kosync::neverWhileReading
                    && !sheet->findChild<QWidget *>("kosyncWifiRow")->isEnabled()
                    && interval->text() == strings::get("kosync.interval_never"),
            "Never turns off periodic syncs and grays the Wi-Fi choice");
    page->setSchedule(chosenSchedule);
    require(page->modeCaption() == strings::get("kosync.automatic_caption_never"),
            "the Sync mode row names Never");
    chosenSchedule.minutes = 30;
    page->setSchedule(chosenSchedule);
    back->click();
    require(settings->isVisible() && !back->isVisible(),
            "closing the schedule returns to the picker");
    const auto wide = window.size();
    window.resize(700, 1000);
    QApplication::processEvents();
    const auto fits = [&window](QWidget *overlay) {
        return window.rect().contains(static_cast<ui::ModalOverlay *>(overlay)->card()->geometry());
    };
    require(fits(sheet), "the picker fits a window that became narrower");
    settings->click();
    window.resize(wide);
    QApplication::processEvents();
    window.resize(700, 1000);
    QApplication::processEvents();
    require(fits(window.findChildren<QWidget *>("kosyncSchedulePopup").last()),
            "the schedule fits a window that became narrower");
    back->click();
    window.resize(wide);
    QApplication::processEvents();
    manual->click();
    require(chosenMode == kosync::Mode::Manual && manual->isChecked() && !settings->isVisible()
                    && !details->isVisible() && autoApply->isChecked(),
            "Fully manual hides the schedule and keeps the saved opt-in");
    page->setSchedule(chosenSchedule);
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Manual);
    require(automatic->caption() == strings::get("kosync.manual_summary"),
            "the row shows fully manual sync");
    smart->click();
    require(chosenMode == kosync::Mode::ManualSmartSync && smart->isChecked() && !on->isChecked()
                    && !manual->isChecked() && !settings->isVisible(),
            "smart sync is a separate manual mode with no automatic syncs");
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::ManualSmartSync);
    require(automatic->caption() == strings::get("kosync.smart_summary"),
            "the row shows manual smart sync");
    on->click();
    require(settings->isVisible(), "choosing automatic makes its settings available again");
    settings->click();
    require(back->isVisible() && autoApply->isChecked() && wake->isChecked()
                    && interval->text() == strings::get("kosync.interval_30"),
            "returning from manual mode keeps the automatic schedule");
    back->click();
    auto *close = sheet->findChild<QPushButton *>("kosyncAutomaticClose");
    require(close, "the sheet has a close cell");
    close->click();
    QApplication::processEvents();
    require(!window.findChild<QWidget *>("kosyncAutomaticPopup")
                    || !window.findChild<QWidget *>("kosyncAutomaticPopup")->isVisible(),
            "Close dismisses the sheet");
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Automatic);
    require(page->modeCaption()
                    == strings::get("kosync.automatic_caption_wake")
                               .arg(strings::get("kosync.interval_30")),
            "the Sync mode row follows the saved schedule");
    // Desktop and Android have no device sleep and cannot turn on Wi-Fi.
    page->setScheduleFeatures(false, false);
    require(page->modeCaption() == strings::get("kosync.interval_30"),
            "without Wi-Fi control the row names only the interval");
    auto *scheduleRow = page->findChild<QPushButton *>("kosyncScheduleRow");
    require(scheduleRow && scheduleRow->isVisible(), "Automatic mode offers a single schedule row");
    require(scheduleRow->height() >= 2 * ui::metrics::chrome::actionHeight,
            "The schedule preview fits below the label even under Nickel's button limits");
    QTest::mouseClick(scheduleRow, Qt::LeftButton, Qt::NoModifier,
                      QPoint(scheduleRow->width() / 2, scheduleRow->height() - ui::px(24)));
    QApplication::processEvents();
    QWidget *plain = nullptr;
    for (auto *candidate : window.findChildren<QWidget *>("kosyncAutomaticPopup"))
        if (candidate->isVisible())
            plain = candidate;
    require(plain && plain->isVisible(), "the desktop picker opens");
    require(plain->findChild<QWidget *>("kosyncSchedulePopup")->isVisible(),
            "Tapping the preview opens the schedule directly");
    require(plain->findChild<QWidget *>("kosyncOnOpenRow")
                    && plain->findChild<QWidget *>("kosyncOnCloseRow")
                    && !plain->findChild<QWidget *>("kosyncOnSleepWakeRow")
                    && !plain->findChild<QWidget *>("kosyncWifiRow"),
            "a host without sleep or Wi-Fi control leaves those choices out");
    plain->findChild<QPushButton *>("kosyncScheduleClose")->click();
    require(!plain->isVisible(), "Closing the schedule returns to Sync");
    QApplication::processEvents();
    page->setAccount("https://sync.example/prefix", "reader", true, kosync::Mode::Manual);
    page->setStatus({}, true);
    require(!automatic->isEnabled() && !sync->isEnabled(), "busy sync blocks manual controls");
    page->setNativeCloudSync({ true, {} }, ReaderBrand::Kobo);
    require(!automatic->isVisible() && !sync->isVisible(),
            "Kobo-managed books hide manual sync controls");
    page->setNativeCloudSync({}, ReaderBrand::Kobo);
    page->setAccount({}, {}, false, kosync::Mode::Manual);
    panel.fitContent(window.size());
    QApplication::processEvents();
    password->click();
    require(page->editorDialog, "signed-out password editor opens");
    page->editorDialog->findChild<QLineEdit *>("kosyncInput")->setText("draft-password");
    keyboard->submitted();
    QApplication::processEvents();
    require(page->password() == "draft-password", "keeping a draft does not sign in");
    password->click();
    panel.selectPage(reader::SettingsPage::Display);
    require(!page->editorDialog && page->password().isEmpty(),
            "leaving Sync dismisses keyboard and clears secrets");
    tab->click();
    server->click();
    editor = page->editorDialog->findChild<QLineEdit *>("kosyncInput");
    require(editor->text() == "https://", "a cleared account prefills the server scheme again");
    const QPointer<QLineEdit> previous(editor);
    keyboard->submitted();
    require(page->server().isEmpty()
                    && dynamic_cast<ui::CaptionButton *>(server)->caption()
                            == strings::get("kosync.not_set"),
            "saving only the prefilled scheme leaves the server unset");
    // Select a different editor before the previous submission's deferred
    // dismissal runs, as can happen when returning to Sync.
    panel.selectPage(reader::SettingsPage::Display);
    tab->click();
    password->click();
    const auto replacement = page->editorDialog;
    require(replacement && replacement->isVisible(), "the replacement password editor opens");
    require(previous
                    && QMetaObject::invokeMethod(previous.data(), "returnPressed",
                                                 Qt::DirectConnection),
            "the previous editor can deliver a duplicate Return before deletion");
    require(replacement && replacement->isVisible(),
            "Return from the previous editor leaves its replacement open");
    QApplication::processEvents();
    require(replacement && page->editorDialog == replacement && replacement->isVisible(),
            "deferred dismissal of the server editor leaves its replacement open");
    replacement->findChild<QPushButton *>("kosyncEditCancel")->click();
    return 0;
}
