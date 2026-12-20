#include "support/strings.h"
#include "support/reading_density.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "app/reader/window/opening.h"
#include "hosts/pocketbook/launch_frame.h"
#include "host_presentation.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QFontInfo>
#include <QJsonObject>
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include <QProgressBar>
#include "check.h"

static void checkPocketBookLaunch()
{
    using namespace kobalt::pocketbook;
    QWidget reader;
    reader.resize(1264, 1680);
    reader.setAutoFillBackground(true);
    auto palette = reader.palette();
    palette.setColor(QPalette::Window, Qt::black);
    reader.setPalette(palette);
    QWidget page(&reader);
    page.setGeometry(reader.rect());
    reader.show();
    const auto frame = [&](LaunchFrame mode) {
        QImage image(reader.size(), QImage::Format_Grayscale8);
        image.fill(Qt::black);
        QPainter painter(&image);
        paintLaunchFrame(painter, image.rect(), mode);
        painter.end();
        return image;
    };
    const auto cold = frame(LaunchFrame::Starting);
    const auto warm = frame(LaunchFrame::Book);
    const auto dark = frame(LaunchFrame::DarkBook);
    require(dark.pixelColor(2, 2) == Qt::black && dark != warm,
            "A dark book switch must keep dark paper");
    const QRect logo(0, 0, reader.width(), reader.height() * 4 / 5);
    require(cold != warm && cold.copy(logo) == warm.copy(logo),
            "The startup caption must disappear without moving the logo");
    const QPoint corner(2, 2);
    {
        QWidget finishPrompt(&reader);
        finishPrompt.setGeometry(reader.rect());
        finishPrompt.show();
        ReplacementSplash splash(&page);
        require(reader.childAt(corner) == &finishPrompt,
                "A book switch hid the pending last-page prompt");
        finishPrompt.hide();
        require(reader.childAt(corner) == &splash
                        && reader.grab().toImage().pixelColor(corner) == Qt::white,
                "The old page must be covered before closing the book");
        reader.resize(1680, 1264);
        page.setGeometry(reader.rect());
        require(splash.geometry() == reader.rect(), "Rotation exposed the old page");
        QWidget prompt(&reader);
        prompt.setGeometry(reader.rect());
        prompt.show();
        require(reader.childAt(corner) == &prompt, "The splash blocked a close prompt");
    }
    require(reader.grab().toImage().pixelColor(corner) == Qt::black,
            "Cancelling the close must uncover the live page");
}

void checkOpening(QApplication &app)
{
    checkPocketBookLaunch();
    const int openingDensity = kobalt::ui::density();

    struct OpeningScreen
    {
        int width, height, ppi;
    };

    // Reader widgets use physical pixels, including the desktop canvas.
    for (const auto &screen : { OpeningScreen{ 420, 500, 150 }, OpeningScreen{ 840, 1000, 300 },
                                OpeningScreen{ 800, 600, 212 }, OpeningScreen{ 1072, 1448, 300 } })
        for (bool dark : { false, true }) {
            kobalt::ui::setDensity(screen.ppi);
            QJsonObject preferences;
            preferences["dark_mode"] = dark;
            QWidget background;
            background.resize(screen.width, screen.height);
            background.show();
            auto view = kobalt::createOpening(&background, preferences,
                                              kobalt::test::makeHostPresentation);
            auto *window = view->window();
            window->resize(screen.width, screen.height);
            window->show();
            app.processEvents();
            auto *progress = window->findChild<QProgressBar *>("openingProgress");
            auto *label = window->findChild<QLabel *>("openingLabel");
            auto *hint = window->findChild<QLabel *>("openingHint");
            require(progress && progress->isVisible() && label, "normal opening has progress");
            require(!window->findChild<QWidget *>("openingFailure"),
                    "normal opening builds no failure card");
            view->showFallback(kobalt::OpeningFallback::Protected);
            app.processEvents();
            require(progress->isVisible() && progress->value() == 100
                            && !window->findChild<QWidget *>("openingFailure"),
                    "handoff keeps a completed progress bar without confirmation");
            require(label->text() == kobalt::strings::get("opening.native"), "handoff caption");
            view->showFallback(kobalt::OpeningFallback::Remembered);
            app.processEvents();
            require(hint->text() == kobalt::strings::get("opening.remembered").toUpper()
                            && !window->findChild<QWidget *>("openingFailure"),
                    "remembered failure uses neutral automatic handoff");
            view->showFallback(kobalt::OpeningFallback::Failure);
            app.processEvents();
            auto *failure = window->findChild<QWidget *>("openingFailure");
            auto *retry = window->findChild<QPushButton *>("openingNative");
            auto *back = window->findChild<QPushButton *>("openingBack");
            require(failure && retry && back, "failure builds its card");
            auto *failureTitle = failure->findChild<QLabel *>("modalTitle");
            auto *failureBody = failure->findChild<QLabel *>("modalDescription");
            require(retry->isVisible() && back->isVisible() && failureBody->isVisible(),
                    "failure has two actions and explanation");
            require(failureTitle->text() == kobalt::strings::get("opening.failed"),
                    "failure caption");
            require(failureTitle->font().pixelSize() == int(kobalt::ui::metrics::notice::titleText),
                    "failure uses the modal title size");
            for (auto *widget :
                 { static_cast<QWidget *>(failureTitle), static_cast<QWidget *>(failureBody),
                   static_cast<QWidget *>(retry), static_cast<QWidget *>(back) })
                require(QFontInfo(widget->font()).family() == kobalt::ui::interfaceFontFamily(),
                        "failure uses the shared interface font");
            require(failureTitle->geometry().bottom() < failureBody->geometry().top()
                            && failureBody->geometry().bottom() < retry->geometry().top(),
                    "failure content does not overlap");
            require(failure->rect().contains(
                            failure->findChild<QWidget *>("modalCard")->geometry()),
                    "failure card fits");
            int accepted = 0, rejected = 0;
            QObject::connect(window, &QDialog::accepted, [&] {
                ++accepted;
                require(!window->isVisible(), "native continuation must not have a modal splash");
            });
            QObject::connect(window, &QDialog::rejected, [&] { ++rejected; });
            retry->click();
            require(accepted == 1 && rejected == 0, "native action accepts");
            window->show();
            back->click();
            require(rejected == 1, "back action rejects");
        }
    kobalt::ui::setDensity(openingDensity);
}
