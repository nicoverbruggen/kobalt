#include "support/reading_density.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/check_cell_button.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/check_box_paint.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/paging.h"
#include "ui/controls/progress_bar.h"
#include "ui/controls/panel.h"
#include "app/reader/light/light_swipe_notice.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/popup_window.h"
#include "ui/style/theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include "check.h"

void checkCheckBox()
{
    using namespace kobalt::ui;
    const QColor ink(Qt::black), paper(Qt::red);
    const auto canvas = [] {
        QImage image(96, 96, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        return image;
    };
    for (const bool checked : { false, true }) {
        const QRect box(24, 24, px(48), px(48));
        auto shared = canvas(), previous = canvas();
        {
            QPainter painter(&shared);
            painter.setRenderHint(QPainter::Antialiasing);
            paintCheckBox(painter, box, checked, ink, paper);
        }
        {
            // The inline drawing in DescribedOption::paintEvent at 792bbcb8.
            QPainter painter(&previous);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRectF track = QRectF(box).adjusted(1, 1, -1, -1);
            painter.setPen(QPen(ink, px(2)));
            painter.setBrush(checked ? ink : paper);
            painter.drawRect(track);
            if (checked) {
                painter.setPen(QPen(paper, px(4), Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
                QPolygonF check;
                check << QPointF(box.left() + px(11), box.top() + px(24))
                      << QPointF(box.left() + px(21), box.top() + px(34))
                      << QPointF(box.left() + px(37), box.top() + px(14));
                painter.drawPolyline(check);
            }
        }
        require(shared == previous,
                checked ? "The shared check box changed the checked Settings box"
                        : "The shared check box changed the empty Settings box");
    }
    // The Modes cells draw a 36 pixel box. Nothing, the tick included, draws
    // outside it.
    const QRect box(30, 30, 36, 36);
    auto image = canvas();
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        paintCheckBox(painter, box, true, ink, paper);
    }
    bool redInside = false;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = image.pixel(x, y);
            if (box.contains(x, y))
                redInside = redInside || (qRed(pixel) > 200 && qGreen(pixel) < 60);
            else
                require(pixel == qRgb(255, 255, 255),
                        "The 36 pixel check box drew outside its box");
        }
    require(redInside, "The 36 pixel check box drew no tick");
}
