#include "private_text_label.h"
#include "sample_label.h"
#include "ui/style/rich_text.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/font_data.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "model/header_footer_content.h"
#include "support/strings.h"
#include <QFontMetrics>
#include <QPainter>
#include <QtMath>
#include <limits>

namespace kobalt::ui {
void SampleLabel::paintEvent(QPaintEvent *event)
{
    if (!optical) {
        PrivateTextLabel::paintEvent(event);
        return;
    }
    QPainter painter(this);
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    if (drawFontPreview(painter, rect(), text(), previewSource, metrics::choices::sampleInkHeight,
                        appearance.weight, appearance.bionic == "bold",
                        alignment().testFlag(Qt::AlignHCenter), wordWrap()))
        return;
    if (needsPrivateText(text(), font())) {
        if (wordWrap() && interfaceTextWidth(text(), font()) > width()) {
            int split = -1, best = -1;
            for (int i = 1; i < text().size() - 1; ++i) {
                if (!text().at(i).isSpace()) {
                    continue;
                }
                const auto first = text().left(i).trimmed(), second = text().mid(i + 1).trimmed();
                const int widest =
                        qMax(interfaceTextWidth(first, font()), interfaceTextWidth(second, font()));
                if (best < 0 || widest < best) {
                    best = widest;
                    split = i;
                }
            }
            const auto sample = renderPrivateText(text() + QStringLiteral(" Hox"), font(), 0).image;
            int firstInk = sample.height(), lastInk = -1;
            for (int y = 0; y < sample.height(); ++y)
                for (int x = 0; x < sample.width(); ++x)
                    if (qAlpha(sample.pixel(x, y)) > 128) {
                        firstInk = qMin(firstInk, y);
                        lastInk = y;
                        break;
                    }
            const int lineHeight = qMax(1, lastInk - firstInk + 1) + px(5);
            if (split >= 0 && lineHeight * 2 <= height()) {
                const int top = (height() - lineHeight * 2) / 2;
                drawOpticalText(painter, QRectF(0, top, width(), lineHeight),
                                text().left(split).trimmed(),
                                alignment().testFlag(Qt::AlignHCenter), appearance);
                drawOpticalText(painter, QRectF(0, top + lineHeight, width(), lineHeight),
                                text().mid(split + 1).trimmed(),
                                alignment().testFlag(Qt::AlignHCenter), appearance);
                return;
            }
        }
        drawOpticalText(painter, rect(), text(), alignment().testFlag(Qt::AlignHCenter),
                        appearance);
        return;
    }
    if (wordWrap() && painter.fontMetrics().boundingRect(text()).width() > width()) {
        // Keep whole words together. Balance two lines before eliding a word
        // that cannot fit, using the same optical painter for weight previews.
        const QFontMetricsF metrics(font());
        int split = -1;
        qreal best = -1;
        for (int i = 1; i < text().size() - 1; ++i) {
            if (!text().at(i).isSpace())
                continue;
            const auto first = text().left(i).trimmed(), second = text().mid(i + 1).trimmed();
            if (first.isEmpty() || second.isEmpty())
                continue;
            const qreal widest =
                    qMax(metrics.boundingRect(first).width(), metrics.boundingRect(second).width());
            if (best < 0 || widest < best) {
                best = widest;
                split = i;
            }
        }
        const qreal lineHeight = qMax(metrics.tightBoundingRect(text()).height(),
                                      metrics.tightBoundingRect(QStringLiteral("Hox")).height())
                + px(5);
        if (split >= 0 && lineHeight * 2 <= height()) {
            const qreal top = (height() - lineHeight * 2) / 2;
            drawOpticalText(painter, QRectF(0, top, width(), lineHeight),
                            text().left(split).trimmed(), alignment().testFlag(Qt::AlignHCenter),
                            appearance);
            drawOpticalText(painter, QRectF(0, top + lineHeight, width(), lineHeight),
                            text().mid(split + 1).trimmed(), alignment().testFlag(Qt::AlignHCenter),
                            appearance);
            return;
        }
    }
    drawOpticalText(painter, rect(), text(), alignment().testFlag(Qt::AlignHCenter), appearance);
}
} // namespace kobalt::ui
