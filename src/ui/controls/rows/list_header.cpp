#include "ui/style/theme.h"
#include "list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/qt_font.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include <QPainter>
#include <QResizeEvent>

namespace kobalt::ui {
ListHeader::ListHeader(QWidget *parent) : QWidget(parent)
{
    left = new ui::InterfaceLabel(this);
    right = new ui::InterfaceLabel(this);
    ui::captionLabel(left);
    ui::captionLabel(right);
    right->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
}

void ListHeader::setCaptions(const QString &a, const QString &b)
{
    left->setText(a);
    right->setText(b);
    QResizeEvent event(size(), size());
    resizeEvent(&event);
}

QSize ListHeader::sizeHint() const
{
    return { 0, int(metrics::list::headerHeight) };
}

void ListHeader::setTrailingInset(int pixels)
{
    trailingInset = qMax(0, pixels);
    QResizeEvent event(size(), size());
    resizeEvent(&event);
}

void ListHeader::resizeEvent(QResizeEvent *)
{
    const int available = qMax(0, width() - 2 * metrics::list::inset - trailingInset);
    const int side = right->text().isEmpty()
            ? 0
            : qMin(available, interfaceTextWidth(right->text(), right->font()));
    left->setGeometry(metrics::list::inset, 0,
                      qMax(0, available - side - (side ? int(metrics::list::gap) : 0)),
                      height() - metrics::control::border);
    right->setGeometry(width() - metrics::list::inset - trailingInset - side, 0, side,
                       height() - metrics::control::border);
}

void ListHeader::setShaded(bool value)
{
    if (shaded == value)
        return;
    shaded = value;
    update();
}

void ListHeader::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    // Styles can replace Midlight when a list creates headers after theme replay.
    const auto background = shaded ? sectionColor(this) : palette().color(QPalette::Window);
    painter.fillRect(rect(), background);
    if (topDivider)
        painter.fillRect(0, 0, width(), metrics::control::border, dividerColor(this));
    painter.fillRect(0, height() - metrics::control::border, width(), metrics::control::border,
                     dividerColor(this));
}
} // namespace kobalt::ui
