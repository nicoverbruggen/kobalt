#include <QStyle>
#include "private_text_label.h"
#include "ui/controls/text.h"
#include "ui/style/theme.h"
#include "render/highlight_paint.h"
#include <QPainter>

namespace kobalt::ui {
int PrivateTextLabel::textWidth(const QString &value) const
{
    return interfaceTextWidth(value, font());
}

QString PrivateTextLabel::elidedText(const QString &value, int width) const
{
    return elideInterfaceText(value, font(), width);
}

QSize PrivateTextLabel::sizeHint() const
{
    return needsPrivateText(text(), font()) ? measurePrivateTextSize(text(), font())
                                            : QLabel::sizeHint();
}

QSize PrivateTextLabel::minimumSizeHint() const
{
    return needsPrivateText(text(), font()) ? QSize() : QLabel::minimumSizeHint();
}

void PrivateTextLabel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (!needsPrivateText(text(), font()) && !(wordWrap() && maximumLines > 0)) {
        paintLabelText(painter, this);
        return;
    }
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    const auto visual = QStyle::visualAlignment(
            text().isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight, alignment());
    if (wordWrap()) {
        QVector<QRect> rectangles;
        drawWrappedInterfaceText(painter, rect(), text(), visual, maximumLines, lineSpacing,
                                 highlightStyle.isEmpty() ? nullptr : &rectangles);
        QRegion region;
        for (const auto &rectangle : rectangles)
            region += rectangle;
        if (!highlightStyle.isEmpty())
            render::paintHighlightMark(painter, rectangles, region, highlightColor, highlightStyle,
                                       darkTheme(this));
    } else
        drawInterfaceText(painter, rect(), text(), visual);
}
} // namespace kobalt::ui
