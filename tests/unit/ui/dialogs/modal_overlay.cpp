#include "platform/api/keyboard_state.h"
#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/popup_window.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "app/reader/controllers/overlay_manager.h"
#include <QLabel>
#include "ui/style/look.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include <QKeyEvent>
#include "check.h"

void checkModalOverlay(QApplication &app, const QPalette &originalPalette)
{
    for (const bool dark : { false, true }) {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        QPalette colors = originalPalette;
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(colors);
        kobalt::ui::styleRoot(&host);
        QLabel passage("Reading page", &host);
        passage.setGeometry(20, 20, 400, 80);
        kobalt::ui::Button outside("Underlying control", &host);
        outside.setGeometry(20, 680, 400, 80);
        QLabel colorPatch(&host);
        colorPatch.setGeometry(450, 20, 100, 80);
        colorPatch.setStyleSheet("background:#347abd;");
        // Qt5 draws a dotted focus outline on the first child button. Keep
        // focus on the host so the backdrop check compares the same state.
        host.setFocusPolicy(Qt::StrongFocus);
        host.show();
        host.setFocus();
        app.processEvents();
        const auto page = host.grab().toImage();
        kobalt::ui::ModalOverlay overlay(&host);
        overlay.setGeometry(host.rect());
        auto *card = overlay.card();
        auto *rows = card->rows();
        auto *label = new QLabel("Synced progress", card);
        rows->addWidget(label);
        auto *keep = new kobalt::ui::Button("Keep reading here", card);
        rows->addWidget(keep);
        auto *go = new kobalt::ui::Button("Go to synced position", card);
        rows->addWidget(go);
        card->setFixedSize(450, 320);
        overlay.centerCard();
        overlay.show();
        overlay.setFocus();
        app.processEvents();
        require(!overlay.isWindow() && overlay.window() == &host,
                "Progress overlay has a separate backing store/theme");
        const auto shown = host.grab().toImage();
        const auto paper = dark ? QColor(Qt::black) : QColor(Qt::white);
        const QPoint gutter = card->pos() + QPoint(4, 4);
        require(QColor::fromRgba(shown.pixel(gutter)) == paper,
                "Progress card gutter has the wrong theme");
        for (int y = 0; y < page.height(); ++y)
            for (int x = 0; x < page.width(); ++x)
                if (!card->geometry().contains(x, y))
                    require(shown.pixel(x, y) == page.pixel(x, y),
                            "Modal changed pixels outside its card");
        overlay.setDimmed(true);
        const auto patterned = host.grab().toImage();
        int stripedPixels = 0, paperPixels = 0;
        for (int y = 110; y < 180; ++y) {
            for (int x = 0; x < 60; ++x) {
                const auto value = QColor::fromRgba(patterned.pixel(x, y));
                stripedPixels += value != paper;
                paperPixels += value == paper;
            }
        }
        require(stripedPixels > 0 && paperPixels > 0,
                "Modal backdrop is missing its diagonal pattern");
        require(patterned.pixel(500, 50) != page.pixel(500, 50),
                "Modal backdrop did not fade background content");
        for (int y = card->y(); y < card->geometry().bottom(); ++y)
            for (int x = card->x(); x < card->geometry().right(); ++x)
                require(patterned.pixel(x, y) == shown.pixel(x, y),
                        "Modal pattern changed the foreground card");
        overlay.setInputBarrier(false);
        const auto nonblocking = host.grab().toImage();
        require(nonblocking.pixel(500, 50) == page.pixel(500, 50),
                "A nonblocking modal painted a backdrop");
        overlay.setInputBarrier(true);
        overlay.setDimmed(false);
        for (int n = 0; n < 6; ++n) {
            QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
            QApplication::sendEvent(host.focusWidget(), &tab);
            require(overlay.isAncestorOf(host.focusWidget()),
                    "Modal keyboard focus escaped to underlying controls");
        }
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&overlay, &escape);
        require(overlay.isVisible(), "Escape silently dismissed a progress choice");
        host.resize(800, 600);
        app.processEvents();
        require(card->geometry().center() == overlay.rect().center(),
                "Modal card did not follow reader geometry");
        host.resize(600, 800);
        overlay.hide();
        host.setFocus();
        app.processEvents();
        require(host.grab().toImage() == page,
                "Dismissed backdrop did not restore the page exactly");
        kobalt::ui::PopupWindow opening(&host, dark);
        opening.setGeometry(host.geometry());
        auto *openingCard = opening.card();
        openingCard->message("Loading book…");
        auto *bar = new kobalt::ui::ProgressBar(openingCard);
        bar->setValue(50);
        openingCard->rows()->addWidget(bar);
        openingCard->fitToWidth(450);
        opening.show();
        app.processEvents();
        auto image = opening.grab().toImage();
        require(openingCard->geometry().center() == opening.rect().center(),
                "Opening card is not centered");
        require(QColor::fromRgba(image.pixel(openingCard->pos() + QPoint(4, 4))) == paper,
                "Opening popup did not use the shared theme");
        for (int y = 0; y < page.height(); ++y)
            for (int x = 0; x < page.width(); ++x)
                if (!openingCard->geometry().contains(x, y))
                    require(image.pixel(x, y) == page.pixel(x, y),
                            "Opening popup changed its captured background");
        opening.hide();
        app.processEvents();
        require(host.grab().toImage() == page, "Closing the opening popup damaged its parent");
        host.hide();
    }
}
