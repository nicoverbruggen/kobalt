#include "eliding_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>
#include <QStyle>
#include <QStyleOptionButton>

namespace kobalt::ui {
QSize ElidingButton::sizeHint() const
{
    if (!needsPrivateText(text(), font())) {
        return Button::sizeHint();
    }
    QStyleOptionButton option;
    initStyleOption(&option);
    option.text.clear();
    option.icon = QIcon();
    const auto measured = measurePrivateTextSize(text(), font());
    const int iconWidth =
            icon().isNull() ? 0 : iconSize().width() + metrics::control::elidingIconGap;
    return sizeForContents(
            QSize(measured.width() + iconWidth, qMax(measured.height(), iconSize().height())),
            option);
}

void ElidingButton::paintEvent(QPaintEvent *)
{
    QStyleOptionButton option;
    initStyleOption(&option);
    option.text.clear();
    option.icon = QIcon();
    QPainter painter(this);
    drawPushButton(painter, option);
    auto contents = labelRect(option);
    if (!icon().isNull()) {
        const QRect target(contents.left(), contents.center().y() - iconSize().height() / 2,
                           iconSize().width(), iconSize().height());
        if (isEnabled())
            icon().paint(&painter, target, Qt::AlignCenter, QIcon::Normal);
        else
            paintTintedIcon(painter, icon(), target, labelInk(this));
        contents.setLeft(target.right() + 1 + metrics::control::elidingIconGap);
    }
    painter.setPen(labelInk(this));
    painter.setFont(font());
    drawInterfaceText(painter, contents,
                      elideInterfaceText(text(), font(), qMax(0, contents.width())),
                      Qt::AlignLeft | Qt::AlignVCenter);
}
} // namespace kobalt::ui
