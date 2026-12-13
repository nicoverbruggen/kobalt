#include "button_diagram.h"
#include "ui/controls/buttons/button.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/buttons/caption_button.h"
#include "app/reader/settings/settings_panel.h"
#include "support/strings.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QScreen>
#include <QPainter>
#include <memory>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

class ButtonDiagram::DiagramButton final : public ui::Button
{
public:
    using ui::Button::Button;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto &colors = ui::themeColors(this);
        painter.setPen(QPen(colors.ink, ui::px(2)));
        painter.setBrush(isDown() ? colors.pressedPaper : colors.paper);
        const auto radius = qMin(width(), height()) / 3.;
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius, radius);
        if (!text().isEmpty()) {
            auto marker = font();
            marker.setPixelSize(qRound(qMin(width(), height()) * .85));
            painter.setFont(marker);
            painter.drawText(rect(), Qt::AlignCenter, text());
        }
    }
};

ButtonDiagram::ButtonDiagram(QWidget *parent, const pageButtons::Buttons &buttons, int width,
                             int turns, std::function<void(int)> choose)
    : QWidget(parent),
      volume(buttons.first().id.startsWith("volume_")),
      bottom(buttons.first().id == "page_left")
{
    const QRectF outline(0, 0, 260, 350);
    QTransform rotation;
    rotation.rotate(turns * 90);
    const auto bounds = rotation.mapRect(outline);
    const qreal scale = width / 260.;
    transform.scale(scale, scale);
    transform.translate(-bounds.x(), -bounds.y());
    transform.rotate(turns * 90);
    setFixedSize((bounds.size() * scale).toSize());
    for (int i = 0; i < buttons.size(); ++i) {
        auto *button = new DiagramButton(this);
        button->setObjectName("buttonDiagram_" + buttons[i].id);
        button->setAccessibleName(strings::get(buttons[i].labelKey.toUtf8().constData()));
        const int position = volume ? int(buttons[i].key == Qt::Key_VolumeDown)
                                    : int(buttons[i].key == Qt::Key_F24);
        if (!volume)
            button->setText(QString::number(i + 1));
        const QRectF key = bottom ? QRectF(62 + position * 78, 291, 54, 30)
                                  : QRectF(volume ? 211 : 201, 100 + position * 82,
                                           volume ? 10 : 24, volume ? 52 : 64);
        button->setGeometry(transform.mapRect(key).toRect());
        keys.append(button);
        ui::setTreeLook(
                button,
                ui::Look().minimumWidth(0).minimumHeight(0).padded(0).unedged().transparent());
        connect(button, &QPushButton::clicked, this, [choose, i] { choose(i); });
    }
}

void ButtonDiagram::swapKeyPositions()
{
    const auto first = keys[0]->geometry();
    keys[0]->setGeometry(keys[1]->geometry());
    keys[1]->setGeometry(first);
}

void ButtonDiagram::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setTransform(transform);
    const auto &colors = ui::themeColors(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colors.ink, 2));
    p.setBrush(colors.paper);
    if (volume) {
        p.drawRoundedRect(QRect(42, 8, 172, 330), 24, 24);
        p.setPen(QPen(colors.ink, 1));
        p.drawRoundedRect(QRect(54, 26, 148, 285), 10, 10);
        p.setBrush(colors.ink);
        p.drawEllipse(QPointF(128, 17), 3, 3);
        p.drawLine(110, 325, 146, 325);
    } else {
        p.drawRoundedRect(QRect(12, 8, 224, 330), 16, 16);
        p.setPen(QPen(colors.ink, 1));
        p.drawRect(bottom ? QRect(29, 25, 190, 248) : QRect(29, 25, 158, 296));
    }
    if (!volume) {
        // The page text stays upright when the reader rotates.
        const auto screen =
                transform.mapRect(bottom ? QRectF(29, 25, 190, 248) : QRectF(29, 25, 158, 296));
        p.resetTransform();
        p.translate(screen.center());
        p.scale(screen.width() / 158., screen.height() / 296.);
        p.translate(-108, -173);
    }
    p.setPen(QPen(colors.secondaryInk, 1));
    for (int line = 0; line < 5; ++line)
        p.drawLine(volume ? 74 : 57, 134 + 17 * line,
                   line == 4 ? (volume ? 124 : 112) : (volume ? 176 : 158), 134 + 17 * line);
}
} // namespace kobalt::reader
