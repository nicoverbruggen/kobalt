#include "zen_stats_panel.h"
#include "navigation_zen.h"
#include "navigation.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QStringList>
#include <QVariant>
#include <QtMath>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

ZenStatsPanel::ZenStatsPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName("zenStatsPanel");
}

void ZenStatsPanel::setFigures(const QVector<Figure> &next)
{
    if (figures == next)
        return;
    figures = next;
    setAccessibleName(text());
    update();
}

QString ZenStatsPanel::text() const
{
    QStringList out;
    for (const auto &figure : figures) {
        QStringList number;
        for (const auto &part : figure.parts)
            number << part.first + (part.second.isEmpty() ? QString() : " " + part.second);
        out << (figure.approximate ? QStringLiteral("≈ ") : QString()) + number.join(' ') + " "
                        + figure.caption;
    }
    return out.join(", ");
}

void ZenStatsPanel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    painter.setPen(palette().color(QPalette::WindowText));
    const int column = figures.isEmpty() ? 0 : width() / figures.size();
    // Large text or a long value can be wider than a column. All figures
    // then shrink together, so they keep one size.
    auto numberFont = ui::interfaceFont(chrome::zenStatText);
    auto unitFont = ui::interfaceFont(chrome::zenStatUnit);
    auto approximateFont = ui::interfaceFont(chrome::zenStatApproximate);
    auto captionFont = ui::captionFont();
    // Each figure as tokens: the ≈ of an estimate, then each number with
    // its unit in the smaller size.
    const auto tokens = [&](const Figure &figure) {
        QVector<QPair<QString, const QFont *>> out;
        if (figure.approximate)
            out.append({ QStringLiteral("≈"), &approximateFont });
        for (const auto &part : figure.parts) {
            out.append({ part.first, &numberFont });
            if (!part.second.isEmpty())
                out.append({ part.second, &unitFont });
        }
        return out;
    };
    const int gap = ui::px(6), captionGap = ui::textPx(20), margin = ui::px(12);
    const auto figureWidth = [&](const Figure &figure) {
        const auto parts = tokens(figure);
        int total = 0;
        for (int t = 0; t < parts.size(); ++t)
            total += ui::interfaceTextWidth(parts[t].first, *parts[t].second)
                    + (t + 1 < parts.size() ? gap : 0);
        return total;
    };
    qreal scale = 1;
    for (const auto &figure : figures) {
        const int widest = qMax(figureWidth(figure),
                                ui::interfaceTextWidth(figure.caption.toUpper(), captionFont));
        if (widest > column - 2 * margin)
            scale = qMin(scale, qreal(column - 2 * margin) / widest);
    }
    if (scale < 1) {
        for (auto *font : { &numberFont, &unitFont, &approximateFont, &captionFont })
            font->setPixelSize(qMax(1, int(font->pixelSize() * scale)));
    }
    const QFontMetrics numbers(numberFont), captions(captionFont);
    const int block = numbers.ascent() + captionGap + captions.height();
    const int baseline = (height() - block) / 2 + numbers.ascent();
    for (int i = 0; i < figures.size(); ++i) {
        const auto &figure = figures[i];
        const auto parts = tokens(figure);
        const int total = figureWidth(figure);
        int x = i * column + (column - total) / 2;
        for (const auto &token : parts) {
            painter.setFont(*token.second);
            painter.drawText(x, baseline, token.first);
            x += ui::interfaceTextWidth(token.first, *token.second) + gap;
        }
        painter.setFont(captionFont);
        painter.drawText(QRect(i * column, baseline + captionGap, column, captions.height()),
                         Qt::AlignHCenter | Qt::AlignTop, figure.caption.toUpper());
    }
}
} // namespace kobalt::reader
