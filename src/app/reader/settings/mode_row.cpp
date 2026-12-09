#include "mode_row.h"
#include "engine/bold_reading.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QResizeEvent>

namespace kobalt::reader {
namespace metrics = ui::metrics;

ModeCell::ModeCell(const QString &name, const QString &subtitle, ui::ControlIcon icon,
                   ui::ControlIcon filledIcon, QWidget *parent)
    : QCheckBox(name, parent), subtitle(subtitle), icon(int(icon)), filledIcon(int(filledIcon))
{
    setAccessibleDescription(subtitle);
}

void ModeCell::setTitleLabel(QLabel *label)
{
    titleLabel = label;
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    placeTitleLabel();
    label->show();
    updateGeometry();
    update();
}

void ModeCell::setBoldReadingTitle(bool enabled)
{
    titleBold = enabled ? boldReadingRanges(text()) : QVector<QPair<int, int>>();
    update();
}

ui::ControlIcon ModeCell::shownIcon() const
{
    return ui::ControlIcon(isChecked() ? filledIcon : icon);
}

QFont ModeCell::nameFont() const
{
    QFont result = font();
    result.setPixelSize(metrics::chrome::labelText);
    result.setWeight(QFont::Normal);
    result.setItalic(false);
    return result;
}

QFont ModeCell::subtitleFont() const
{
    QFont result = nameFont();
    result.setPixelSize(metrics::chrome::descriptionText);
    return result;
}

int ModeCell::textWidth(int width) const
{
    return qMax(1, width - 2 * int(metrics::settings::descriptionPadding));
}

int ModeCell::nameHeight() const
{
    return qMax(ui::interfaceLineHeight(nameFont()),
                titleLabel ? titleLabel->sizeHint().height() : 0);
}

int ModeCell::heightForWidth(int width) const
{
    // Before polishing, font() is the host's font, which wraps differently.
    ensurePolished();
    return metrics::settings::rowGap + metrics::settings::modeIcon + metrics::settings::modeIconGap
            + nameHeight() + metrics::settings::modeSubtitleGap
            + ui::wrappedInterfaceTextHeight(subtitle, subtitleFont(), textWidth(width))
            + metrics::settings::rowGap;
}

void ModeCell::placeTitleLabel()
{
    if (!titleLabel)
        return;
    // Placed here, never while painting: a move during a paint asks for a
    // second paint, which is a second screen update on e-ink.
    const int top = metrics::settings::rowGap + metrics::settings::modeIcon
            + metrics::settings::modeIconGap;
    const auto size = titleLabel->sizeHint();
    const QRect bounds((width() - size.width()) / 2, top + (nameHeight() - size.height()) / 2,
                       size.width(), size.height());
    if (titleLabel->geometry() != bounds)
        titleLabel->setGeometry(bounds);
}

void ModeCell::resizeEvent(QResizeEvent *event)
{
    QCheckBox::resizeEvent(event);
    placeTitleLabel();
}

bool ModeCell::event(QEvent *event)
{
    const bool handled = QCheckBox::event(event);
    // A font or theme change can resize the badge without resizing the cell.
    switch (event->type()) {
    case QEvent::LayoutRequest:
    case QEvent::FontChange:
    case QEvent::StyleChange:
    case QEvent::Polish:
        placeTitleLabel();
        break;
    default:
        break;
    }
    return handled;
}

bool ModeCell::hitButton(const QPoint &position) const
{
    return rect().contains(position);
}

void ModeCell::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = ui::themeColors(this);
    const auto ink = palette().color(QPalette::WindowText);
    const auto paper = palette().color(QPalette::Window);
    // The pressed gray of the Settings rows.
    painter.fillRect(rect(), isEnabled() && isDown() ? colors.pressedPaper : paper);
    if (!isEnabled())
        painter.setOpacity(.45);
    painter.setRenderHint(QPainter::Antialiasing);
    const int size = metrics::settings::modeIcon;
    const QRect iconBounds((width() - size) / 2, metrics::settings::rowGap, size, size);
    ui::controlIcon(shownIcon(), ink).paint(&painter, iconBounds);
    if (isChecked()) {
        // A tick in a disc on the icon's top-right corner. A paper ring keeps
        // it apart from the icon.
        const qreal radius = metrics::settings::modeBadge / 2.0;
        const QPointF center(iconBounds.right() + 1 - radius / 2, iconBounds.top() + radius / 2);
        painter.setPen(Qt::NoPen);
        painter.setBrush(paper);
        painter.drawEllipse(center, radius + metrics::control::border,
                            radius + metrics::control::border);
        painter.setBrush(ink);
        painter.drawEllipse(center, radius, radius);
        painter.setPen(QPen(paper, ui::px(3), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        // The Settings check box's tick, scaled to the disc.
        const qreal unit = radius * 2 / 48;
        QPolygonF tick;
        tick << center + QPointF(-13 * unit, 0) << center + QPointF(-4 * unit, 9 * unit)
             << center + QPointF(13 * unit, -9 * unit);
        painter.drawPolyline(tick);
    }
    const int nameTop = iconBounds.bottom() + 1 + metrics::settings::modeIconGap;
    const QRect nameLine(metrics::settings::descriptionPadding, nameTop, textWidth(width()),
                         nameHeight());
    painter.setPen(ink);
    if (!titleLabel) {
        painter.setFont(nameFont());
        ui::drawInterfaceText(painter, nameLine, text(), Qt::AlignHCenter | Qt::AlignVCenter, -1,
                              titleBold);
    }
    const auto font = subtitleFont();
    painter.setFont(font);
    painter.setPen(colors.secondaryInk);
    const int width = textWidth(this->width());
    if (width != balancedWidth || font != balancedFont) {
        balancedSubtitle = ui::balancedInterfaceText(subtitle, font, width);
        balancedFont = font;
        balancedWidth = width;
    }
    const int subtitleTop = nameLine.bottom() + 1 + metrics::settings::modeSubtitleGap;
    ui::drawWrappedInterfaceText(painter,
                                 QRect(nameLine.left(), subtitleTop, width, height() - subtitleTop),
                                 balancedSubtitle, Qt::AlignHCenter | Qt::AlignTop);
}

ModeRow::ModeRow(QWidget *parent) : QWidget(parent)
{
    // The height follows the width, as the Settings rows' does. The page's
    // stretch, not the row, takes spare height.
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void ModeRow::add(ModeCell *cell)
{
    cell->setParent(this);
    cells.append(cell);
    placeCells();
    updateGeometry();
}

int ModeRow::heightForWidth(int width) const
{
    const int rule = metrics::control::border;
    const int count = qMax(1, int(cells.size()));
    const int cellWidth = (width - (count - 1) * rule) / count;
    int height = 0;
    for (const auto *cell : cells)
        height = qMax(height, cell->heightForWidth(cellWidth));
    return height + rule;
}

QSize ModeRow::sizeHint() const
{
    // The layout asks heightForWidth for the height at its width. A hint
    // from an earlier, narrower width would hold the page too tall.
    return { 0, heightForWidth(width()) };
}

QSize ModeRow::minimumSizeHint() const
{
    return { 0, 0 };
}

void ModeRow::placeCells()
{
    if (cells.isEmpty())
        return;
    // Every cell takes the row's height, so a subtitle that wraps keeps the
    // row even. The rules fill the gaps between the cells and the strip below.
    const int rule = metrics::control::border;
    const int count = cells.size();
    const int room = width() - (count - 1) * rule;
    int left = 0;
    for (int i = 0; i < count; ++i) {
        const int right = room * (i + 1) / count + i * rule;
        const QRect bounds(left, 0, right - left, height() - rule);
        if (cells[i]->geometry() != bounds)
            cells[i]->setGeometry(bounds);
        left = right + rule;
    }
}

void ModeRow::resizeEvent(QResizeEvent *)
{
    placeCells();
}

void ModeRow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), ui::dividerColor(this));
}
} // namespace kobalt::reader
