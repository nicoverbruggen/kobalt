#include "interface_label.h"
#include "ui/style/rich_text.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/font_data.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "model/header_footer_content.h"
#include "support/strings.h"
#include <QPainter>
#include <QTextDocument>
#include <QtMath>
#include <limits>
#include "ui/controls/text.h"

namespace kobalt::ui {
void InterfaceLabel::setBalancedWrapping(bool enabled)
{
    if (balancedWrapping == enabled)
        return;
    balancedWrapping = enabled;
    updateGeometry();
    update();
}

bool InterfaceLabel::usesBalancedWrapping() const
{
    return balancedWrapping && wordWrap() && (alignment() & Qt::AlignHCenter)
            && !(textInteractionFlags()
                 & (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard))
            && textFormat() != Qt::RichText
            && !(textFormat() == Qt::AutoText && Qt::mightBeRichText(text()));
}

QString InterfaceLabel::layoutText(int width) const
{
    if (!usesBalancedWrapping())
        return text();
    if (balancedWidth != width || balancedSource != text() || balancedFont != font()) {
        balancedWidth = width;
        balancedSource = text();
        balancedFont = font();
        balancedText = balancedInterfaceText(text(), font(), width);
    }
    return balancedText;
}

int InterfaceLabel::heightForWidth(int width) const
{
    if (!wordWrap() || (!usesBalancedWrapping() && !needsPrivateText(text(), font())))
        return QLabel::heightForWidth(width);
    const auto margins = contentsMargins();
    const int available = qMax(1, width - margins.left() - margins.right() - 2 * margin());
    int height;
    if (textFormat() == Qt::RichText
        || (textFormat() == Qt::AutoText && Qt::mightBeRichText(text()))) {
        PrivateRichText document;
        document.setFont(font());
        document.setHtml(text());
        document.layout(available);
        height = document.height();
    } else
        height = wrappedInterfaceTextHeight(layoutText(available), font(), available);
    return height + margins.top() + margins.bottom() + 2 * margin();
}

QSize InterfaceLabel::sizeHint() const
{
    if (!needsPrivateText(text(), font()))
        return QLabel::sizeHint();
    const auto margins = contentsMargins();
    QSize size;
    if (textFormat() == Qt::RichText
        || (textFormat() == Qt::AutoText && Qt::mightBeRichText(text()))) {
        PrivateRichText document;
        document.setFont(font());
        document.setHtml(text());
        document.layout(32768);
        size = QSize(document.naturalWidth(), document.height());
    } else
        size = measurePrivateTextSize(text(), font());
    size += QSize(margins.left() + margins.right() + 2 * margin(),
                  margins.top() + margins.bottom() + 2 * margin());
    return size;
}

bool InterfaceLabel::event(QEvent *event)
{
    // A new parent or style makes QFrame set its contents margins again from
    // its contents rectangle. Before the first layout a label keeps Qt's
    // default size, and margins at a large interface scale can exceed it.
    // QFrame then finds no valid rectangle and drops them.
    const auto margins = contentsMargins();
    const bool exceeded = margins.left() + margins.right() >= width()
            || margins.top() + margins.bottom() >= height();
    const bool handled = QLabel::event(event);
    if (exceeded && contentsMargins() != margins)
        setContentsMargins(margins);
    return handled;
}

void InterfaceLabel::setSecondaryInk(bool enabled)
{
    if (secondaryInk == enabled)
        return;
    secondaryInk = enabled;
    update();
}

void InterfaceLabel::setCentering(Centering value)
{
    if (centering == value)
        return;
    centering = value;
    update();
}

void InterfaceLabel::paintEvent(QPaintEvent *event)
{
    if ((!usesBalancedWrapping() && !needsPrivateText(text(), font())) || text().isEmpty()) {
        // Qt paints a pixmap, which takes no text color from a sheet, and the
        // selection of selectable text. Labels are selectable only on hosts
        // without an application sheet; see WebsiteDialog.
        if (text().isEmpty()
            || textInteractionFlags()
                    & (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard)) {
            QLabel::paintEvent(event);
            return;
        }
        QPainter painter(this);
        paintLabelText(painter, this);
        return;
    }
    QPainter painter(this);
    painter.setFont(font());
    painter.setPen(!isEnabled()           ? labelInk(this)
                           : secondaryInk ? themeColors(this).secondaryInk
                                          : palette().color(QPalette::WindowText));
    const QRect bounds = contentsRect().adjusted(margin(), margin(), -margin(), -margin());
    if (textFormat() == Qt::RichText
        || (textFormat() == Qt::AutoText && Qt::mightBeRichText(text()))) {
        PrivateRichText document;
        document.setFont(font());
        document.setHtml(text());
        document.layout(bounds.width());
        const int offset =
                alignment() & Qt::AlignVCenter ? (bounds.height() - document.height()) / 2 : 0;
        painter.translate(bounds.x(), bounds.y() + offset);
        document.draw(painter, QRectF(0, -offset, bounds.width(), bounds.height()), palette());
        return;
    }
    if (wordWrap())
        drawWrappedInterfaceText(painter, bounds, layoutText(bounds.width()), alignment());
    else if (centering == Centering::Optical)
        drawOpticalPrivateText(painter, bounds, text(), alignment() & Qt::AlignHorizontal_Mask);
    else if (centering == Centering::Line)
        drawLineCenteredText(painter, bounds, text(), alignment());
    else
        drawInterfaceText(painter, bounds, text(), alignment());
}
} // namespace kobalt::ui
