#include "options.h"
#include "icons.h"
#include "ui/style/metrics.h"
#include "ui/style/styles.h"
#include "ui/style/fonts.h"
#include "support/qt_font.h"
#include "support/strings.h"
#include "ui/style/private_text.h"
#include "panels.h"
#include "text.h"
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QtMath>
#include <QMouseEvent>
#include <QPointer>

namespace kobalt::ui {
void DescribedOption::mouseReleaseEvent(QMouseEvent *event)
{
    // Batch Qt's released-state paint with the changes made by clicked.
    const bool enabled = updatesEnabled();
    if (enabled)
        setUpdatesEnabled(false);
    QPointer<DescribedOption> alive(this);
    QPointer<QWidget> parent = parentWidget();
    const QRect oldGeometry = geometry();
    const bool visible = isVisible();
    QCheckBox::mouseReleaseEvent(event);
    if (alive && enabled)
        alive->setUpdatesEnabled(true);
    if (enabled && visible && parent && (!alive || !alive->isVisible()))
        parent->update(oldGeometry);
}

DescribedOption::Presentation::Presentation()
    : labelPixels(metrics::text::body),
      descriptionPixels(metrics::text::secondary),
      descriptionPadding(metrics::settings::descriptionPadding),
      indicatorSize(metrics::settings::toggleWidth, metrics::settings::toggleHeight)
{
}

bool DescribedOption::Presentation::operator==(const Presentation &other) const
{
    return indicator == other.indicator && dividers == other.dividers
            && horizontalInset == other.horizontalInset
            && minimumRowHeight == other.minimumRowHeight && labelPixels == other.labelPixels
            && descriptionPixels == other.descriptionPixels
            && descriptionPadding == other.descriptionPadding
            && indicatorSize == other.indicatorSize && pressedFill == other.pressedFill
            && leadingIndicator == other.leadingIndicator && opticalLabel == other.opticalLabel
            && valueBelowLabel == other.valueBelowLabel && wrapLabel == other.wrapLabel;
}

void DescribedOption::setPresentation(const Presentation &value)
{
    if (appearance == value)
        return;
    appearance = value;
    setMinimumHeight(appearance.minimumRowHeight);
    updateGeometry();
    placeTitleLabel();
    update();
}

void DescribedOption::setValue(const QString &next)
{
    setValue(next, ValueStyle());
}

void DescribedOption::setDescription(const QString &text)
{
    if (description == text)
        return;
    description = text;
    setAccessibleDescription(text);
    updateGeometry();
    placeTitleLabel();
    update();
}

void DescribedOption::setValue(const QString &next, const ValueStyle &style)
{
    if (value == next && valueStyle == style)
        return;
    value = next;
    valueStyle = style;
    placeTitleLabel();
    update();
}

DescribedOption::DescribedOption(const QString &text, const QString &description, QWidget *parent)
    : QCheckBox(text, parent), description(description)
{
    setAccessibleDescription(description);
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    appearance.minimumRowHeight =
            description.isEmpty() ? metrics::control::stepSize : metrics::settings::optionHeight;
    setMinimumHeight(appearance.minimumRowHeight);
    setFocusPolicy(Qt::NoFocus);
}

void DescribedOption::setPreview(QWidget *widget, QSize size)
{
    if (preview != widget)
        delete preview;
    preview = widget;
    previewSize = size;
    preview->setParent(this);
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    placePreview();
    preview->show();
    updateGeometry();
    placeTitleLabel();
    update();
}

void DescribedOption::setTitleLabel(QLabel *label)
{
    titleLabel = label;
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    placeTitleLabel();
    label->show();
    update();
}

void DescribedOption::setLeadingIcon(ControlIcon icon, IconBranch branch)
{
    leadingIcon = int(icon);
    iconBranch = branch;
    updateGeometry();
    placeTitleLabel();
    update();
}

int DescribedOption::iconSpace() const
{
    if (leadingIcon < 0)
        return 0;
    const int indent = iconBranch == IconBranch::Child ? int(metrics::chrome::cellIcon) : 0;
    return int(metrics::chrome::cellIcon) + px(20) + indent;
}

int DescribedOption::labelHeight(int textWidth) const
{
    if (appearance.wrapLabel && textWidth > 0
        && interfaceTextWidth(text(), labelFont()) > textWidth)
        return wrappedInterfaceTextHeight(text(), labelFont(), textWidth);
    // The line grows only by what large text adds, so standard text keeps
    // the checkbox's line.
    if (textScale() == 1)
        return metrics::settings::checkboxSize;
    QFont labelFont = font(), standard = font();
    labelFont.setPixelSize(appearance.labelPixels);
    standard.setPixelSize(qRound(appearance.labelPixels / textScale()));
    return metrics::settings::checkboxSize
            + qMax(0, interfaceLineHeight(labelFont) - interfaceLineHeight(standard));
}

int DescribedOption::labelRaise(const QFont &labelFont) const
{
    // Interface text is centered by its ink, which includes descenders, so
    // the capitals of a label sit below the middle of its line, most of all
    // in a word without descenders. A label that stands alone beside its
    // indicator is raised by that distance, so its capitals center on the
    // indicator at every text size. A label with a description moves with
    // its block.
    if (!description.isEmpty() || appearance.opticalLabel || text().isEmpty())
        return 0;
    const auto ink = interfaceInkBounds(text(), labelFont);
    const int top = qMin(ink.top(), -labelFont.pixelSize()), bottom = qMax(ink.bottom() + 1, 0);
    // The ink of a capital H is the cap height; Qt 5.2 has no capHeight().
    const int capital = interfaceInkBounds(QStringLiteral("H"), labelFont).height();
    const qreal capitalsBelowMiddle = -top - (bottom - top) / 2.0 - capital / 2.0;
    return qMax(0, qRound(capitalsBelowMiddle));
}

int DescribedOption::descriptionTop(int textWidth) const
{
    return metrics::settings::descriptionTop + labelHeight(textWidth)
            - metrics::settings::checkboxSize;
}

int DescribedOption::valueHeight() const
{
    if (!appearance.valueBelowLabel || (value.isEmpty() && !valueStyle.battery))
        return 0;
    const auto font = valueStyle.sampleWeight >= 0 ? valueStyle.sampleFont
                                                   : chromeFont(metrics::control::captionValueText);
    return interfaceLineHeight(font) + px(8);
}

int DescribedOption::heightForWidth(int width) const
{
    // Callers often fix a row's height right after creating it. Until the row
    // is polished, font() is the host application's font, not the interface
    // font from the style sheet. On Kobo that is Nickel's font, which wraps
    // the description differently and left the row too short.
    ensurePolished();
    if (description.isEmpty() && !preview) {
        const int extra = valueHeight();
        return extra ? qMax<int>(appearance.minimumRowHeight,
                                 qMax(int(metrics::control::stepSize) + extra,
                                      metrics::settings::checkboxTop + labelHeight() + extra
                                              + metrics::settings::descriptionBottom))
                     : qMax<int>(appearance.minimumRowHeight, metrics::control::stepSize);
    }
    QFont descriptionFont = font();
    descriptionFont.setPixelSize(appearance.descriptionPixels);
    descriptionFont.setWeight(QFont::Normal);
    descriptionFont.setItalic(false);
    const int textWidth = qMax(
            1,
            width - 2 * appearance.horizontalInset - metrics::settings::labelLeft
                    - appearance.indicatorSize.width() - metrics::settings::toggleGap - iconSpace()
                    - (preview ? previewSize.width() + metrics::settings::toggleGap : 0));
    const int textHeight = description.isEmpty() ? int(metrics::control::stepSize)
                                                 : descriptionTop(textWidth) + valueHeight()
                    + wrappedInterfaceTextHeight(description, descriptionFont, textWidth)
                    + metrics::settings::descriptionBottom + 2 * appearance.descriptionPadding;
    return qMax(qMax(appearance.minimumRowHeight, textHeight),
                preview ? previewSize.height() + px(24) : 0);
}

void DescribedOption::resizeEvent(QResizeEvent *event)
{
    QCheckBox::resizeEvent(event);
    setMinimumHeight(heightForWidth(event->size().width()));
    placePreview();
    placeTitleLabel();
}

void DescribedOption::placePreview()
{
    if (preview)
        preview->setGeometry(width() - appearance.horizontalInset - previewSize.width(),
                             (height() - previewSize.height()) / 2, previewSize.width(),
                             previewSize.height());
}

bool DescribedOption::hitButton(const QPoint &position) const
{
    return !changing && rect().contains(position);
}

void DescribedOption::setBusy(bool value)
{
    if (changing == value)
        return;
    changing = value;
    // A tap that started before the change began must not finish it.
    if (changing)
        setDown(false);
    update();
}

QRect DescribedOption::labelLine() const
{
    QFont descriptionFont = font();
    descriptionFont.setPixelSize(appearance.descriptionPixels);
    descriptionFont.setWeight(QFont::Normal);
    descriptionFont.setItalic(false);
    const int textWidth = qMax(
            1,
            width() - 2 * appearance.horizontalInset - metrics::settings::labelLeft
                    - appearance.indicatorSize.width() - metrics::settings::toggleGap - iconSpace()
                    - (preview ? previewSize.width() + metrics::settings::toggleGap : 0));
    const int textBottom = description.isEmpty() ? metrics::settings::checkboxTop + labelHeight()
                                                 : descriptionTop(textWidth)
                    + wrappedInterfaceTextHeight(description, descriptionFont, textWidth);
    const int textOffset =
            (height() - (textBottom + valueHeight() - metrics::settings::checkboxTop)) / 2
            - metrics::settings::checkboxTop;
    const int textLeft =
            (appearance.leadingIndicator
                     ? appearance.horizontalInset + metrics::settings::labelLeft
                             + appearance.indicatorSize.width() + metrics::settings::toggleGap
                     : appearance.horizontalInset + metrics::settings::labelLeft)
            + iconSpace();
    return QRect(textLeft, metrics::settings::checkboxTop + textOffset, textWidth,
                 labelHeight(textWidth));
}

QFont DescribedOption::labelFont() const
{
    QFont labelFont = font();
    labelFont.setPixelSize(appearance.labelPixels);
    labelFont.setWeight(QFont::Normal);
    labelFont.setItalic(false);
    return labelFont;
}

void DescribedOption::placeTitleLabel()
{
    if (!titleLabel)
        return;
    // Placed here, never while painting: a move during a paint asks for a
    // second paint, which is a second screen update on e-ink.
    const auto line = labelLine().translated(0, -labelRaise(labelFont()));
    const auto size = titleLabel->sizeHint();
    const QRect bounds(line.left(), line.top() + (line.height() - size.height()) / 2, size.width(),
                       size.height());
    if (titleLabel->geometry() != bounds)
        titleLabel->setGeometry(bounds);
}

bool DescribedOption::event(QEvent *event)
{
    const bool handled = QCheckBox::event(event);
    // A font or theme change can resize the title without resizing the row.
    // The title posts LayoutRequest here when its own size hint changes.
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

void DescribedOption::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto ink = palette().color(QPalette::WindowText);
    const auto paper = palette().color(QPalette::Window);
    const QRect labelLine = this->labelLine();
    const int textWidth = labelLine.width(), textLeft = labelLine.left();
    const int textOffset = labelLine.top() - metrics::settings::checkboxTop;
    const int boxTop = (height() - appearance.indicatorSize.height()) / 2;
    const int boxLeft = appearance.leadingIndicator
            ? appearance.horizontalInset + metrics::settings::labelLeft
            : width() - appearance.horizontalInset - appearance.indicatorSize.width();
    const QRect box(boxLeft, boxTop, appearance.indicatorSize.width(),
                    appearance.indicatorSize.height());
    const bool held = appearance.pressedFill && isEnabled() && isDown();
    // The pressed gray of list rows such as Chapters.
    painter.fillRect(rect(), held ? themeColors(this).pressedPaper : paper);
    if (appearance.dividers) {
        auto edges = appearance.dividers;
        if (iconBranch == IconBranch::Parent && (edges & Qt::BottomEdge)) {
            // Leave the gutter open for the line down to the child.
            paintEdges(painter, rect().adjusted(textLeft, 0, 0, 0), Qt::BottomEdge,
                       dividerColor(this));
            edges &= ~Edges(Qt::BottomEdge);
        }
        paintEdges(painter, rect(), edges, dividerColor(this));
    }
    if (!isEnabled())
        painter.setOpacity(.45);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF track = QRectF(box).adjusted(1, 1, -1, -1);
    if (appearance.indicator == Indicator::Radio) {
        painter.setPen(QPen(ink, px(2)));
        painter.setBrush(paper);
        painter.drawEllipse(track);
        if (isChecked() || held) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            const qreal inset = track.width() / 4;
            painter.drawEllipse(track.adjusted(inset, inset, -inset, -inset));
        }
    } else if (appearance.indicator == Indicator::Square) {
        painter.setPen(QPen(ink, px(2)));
        painter.setBrush(isChecked() ? ink : paper);
        painter.drawRect(track);
        if (isChecked()) {
            painter.setPen(QPen(paper, px(4), Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            QPolygonF check;
            // The tick is drawn for a 48 pixel box and scales with it.
            check << QPointF(box.left() + px(11), box.top() + px(24))
                  << QPointF(box.left() + px(21), box.top() + px(34))
                  << QPointF(box.left() + px(37), box.top() + px(14));
            painter.drawPolyline(check);
        }
    } else {
        const qreal inset = int(metrics::control::border) / 2.0;
        const QRectF roundedTrack = QRectF(box).adjusted(inset, inset, -inset, -inset);
        const qreal radius = roundedTrack.height() / 2;
        const int thumbInset = px(6), diameter = box.height() - 2 * thumbInset;
        const int thumbX =
                isChecked() ? box.right() - thumbInset - diameter + 1 : box.left() + thumbInset;
        const QRect thumb(thumbX, box.top() + thumbInset, diameter, diameter);
        if (changing) {
            // The same diagonal lines and pitch as a dimmed backdrop.
            QPainterPath shape;
            shape.addRoundedRect(roundedTrack, radius, radius);
            painter.setPen(Qt::NoPen);
            painter.setBrush(paper);
            painter.drawPath(shape);
            painter.save();
            painter.setClipPath(shape);
            painter.setRenderHint(QPainter::Antialiasing, false);
            painter.setPen(QPen(ink, 1));
            const int pitch = qMax(1, int(metrics::notice::backdropPitch) / 2);
            for (int x = box.left() - box.height(); x < box.right(); x += pitch)
                painter.drawLine(x, box.top(), x + box.height(), box.bottom());
            painter.restore();
            painter.setPen(QPen(ink, metrics::control::border));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(shape);
            painter.setBrush(paper);
            painter.drawEllipse(QRectF(thumb).adjusted(inset, inset, -inset, -inset));
        } else {
            painter.setPen(QPen(ink, metrics::control::border));
            painter.setBrush(isChecked() ? ink : paper);
            painter.drawRoundedRect(roundedTrack, radius, radius);
            painter.setPen(Qt::NoPen);
            painter.setBrush(isChecked() ? paper : ink);
            painter.drawEllipse(thumb);
        }
    }
    if (leadingIcon >= 0) {
        // The same place as a list action row's icon, balancing its bearings.
        const int size = metrics::chrome::cellIcon;
        const QRect bounds(textLeft - size - px(20) - px(7), (height() - size) / 2 + px(1), size,
                           size);
        if (iconBranch != IconBranch::None) {
            const int x = bounds.center().x(), y = bounds.center().y();
            painter.save();
            painter.setOpacity(1);
            painter.setPen(QPen(dividerColor(this), metrics::control::border));
            if (iconBranch == IconBranch::Parent)
                painter.drawLine(x, bounds.bottom() + px(6), x, height());
            else {
                painter.drawLine(x - size, 0, x - size, y);
                painter.drawLine(x - size, y, bounds.left() - px(6), y);
            }
            painter.restore();
        }
        const auto icon = controlIcon(ControlIcon(leadingIcon), ink);
        // Annotate uses the same custom painter as the navigation tabs.
        if (icon.isNull())
            paintOpeningIcon(painter, ControlIcon(leadingIcon), bounds, ink);
        else
            icon.paint(&painter, bounds);
    }
    painter.setPen(ink);
    QFont labelFont = this->labelFont();
    painter.setFont(labelFont);
    // Only the label is raised; a value on the same line keeps its place.
    QRect labelBounds = labelLine.translated(0, -labelRaise(labelFont));
    if (!value.isEmpty() || valueStyle.battery) {
        // The value keeps the right of the line; the label keeps at least three fifths.
        const int labelWidth = appearance.valueBelowLabel
                ? 0
                : qMin(interfaceTextWidth(text(), labelFont), labelLine.width() * 3 / 5);
        if (!appearance.valueBelowLabel)
            labelBounds.setWidth(labelWidth);
        const QRect valueLine = appearance.valueBelowLabel
                ? QRect(textLeft, labelLine.bottom() + 1 + px(8), textWidth, valueHeight() - px(8))
                : labelLine;
        QFont valueFont = valueStyle.sampleWeight >= 0
                ? valueStyle.sampleFont
                : chromeFont(metrics::control::captionValueText);
        if (valueStyle.sampleWeight < 0)
            valueFont.setLetterSpacing(QFont::AbsoluteSpacing, metrics::chrome::captionSpacing);
        painter.save();
        painter.setOpacity(painter.opacity() * valueStyle.opacity);
        // The battery keeps the right edge and the text ends before it.
        const qreal body = qRound(valueFont.pixelSize() * .75);
        if (valueStyle.battery)
            valueFont = batteryTextFont(valueFont, body, valueStyle.sampleWeight);
        painter.setFont(valueFont);
        const int icon = valueStyle.battery ? qCeil(batteryWidth(body)) : 0;
        const int gap =
                valueStyle.battery && !value.isEmpty() ? int(metrics::reading::batteryGap) : 0;
        const int room =
                qMax(0, valueLine.width() - labelWidth - metrics::settings::toggleGap - icon - gap);
        const int textRight = valueLine.right() + 1 - icon - gap;
        const auto digits = valueStyle.digits;
        const qreal halfSpaced =
                valueStyle.halfSpaces ? halfSpacedWidth(valueFont, value, digits) : 0;
        if (valueStyle.battery)
            drawOpticalPrivateText(painter,
                                   QRect(textRight - room, valueLine.y(), room, valueLine.height()),
                                   elideInterfaceText(value, valueFont, room, digits),
                                   Qt::AlignRight, valueStyle.sampleWeight, {}, digits);
        else if (valueStyle.halfSpaces && halfSpaced <= room)
            drawHalfSpaced(painter, textRight - halfSpaced, valueLine, value,
                           valueStyle.sampleWeight, digits);
        else {
            const auto shown = digits == TextDigits::Tabular
                    ? elideInterfaceText(value, valueFont, room, digits)
                    : qt::textWidth(painter.fontMetrics(), value) > room
                    ? painter.fontMetrics().elidedText(value, Qt::ElideRight, room)
                    : value;
            drawInterfaceText(
                    painter, QRect(textRight - room, valueLine.y(), room, valueLine.height()),
                    shown, Qt::AlignRight | Qt::AlignVCenter, valueStyle.sampleWeight, {}, digits);
        }
        if (valueStyle.battery) {
            const qreal width = body * int(metrics::panel::batteryBodyWidth)
                    / int(metrics::panel::batteryBodyHeight);
            paintBattery(painter,
                         QRectF(valueLine.right() + 1 - icon,
                                valueLine.y() + (valueLine.height() - body) / 2.0, width, body),
                         valueStyle.percent, valueStyle.charging,
                         palette().color(QPalette::WindowText), palette().color(QPalette::Window));
        }
        painter.restore();
    }
    if (appearance.wrapLabel && interfaceTextWidth(text(), labelFont) > labelBounds.width())
        drawWrappedInterfaceText(painter, labelBounds, text());
    else if (!titleLabel) {
        const auto label = interfaceTextWidth(text(), labelFont) > labelBounds.width()
                ? elideInterfaceText(text(), labelFont, labelBounds.width())
                : text();
        if (drawFontPreview(painter, labelBounds, text(), fontPreview,
                            metrics::choices::sampleInkHeight)) {
            // The bitmap has already been aligned within the label bounds.
        } else if (appearance.opticalLabel)
            drawOpticalText(painter, labelBounds, text());
        else
            drawInterfaceText(painter, labelBounds, label, Qt::AlignLeft | Qt::AlignVCenter);
    }
    labelFont.setPixelSize(appearance.descriptionPixels);
    labelFont.setItalic(false);
    painter.setFont(labelFont);
    painter.setPen(themeColors(this).secondaryInk);
    drawWrappedInterfaceText(
            painter,
            QRect(textLeft, descriptionTop(textWidth) + valueHeight() + textOffset, textWidth,
                  height() - descriptionTop(textWidth) - valueHeight() - textOffset),
            description);
}

RadioList::RadioList(QWidget *parent) : QWidget(parent)
{
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

DescribedOption *RadioList::add(const QString &name, const QString &label,
                                const QString &description)
{
    auto *option = new DescribedOption(label, description, this);
    option->setObjectName(name);
    option->setAutoExclusive(true);
    auto look = option->presentation();
    look.indicator = DescribedOption::Indicator::Radio;
    look.horizontalInset = metrics::chrome::inset;
    look.labelPixels = metrics::chrome::labelText;
    look.descriptionPixels = metrics::chrome::descriptionText;
    look.indicatorSize = { metrics::chrome::checkSize, metrics::chrome::checkSize };
    look.minimumRowHeight = minimum;
    look.pressedFill = true;
    look.leadingIndicator = true;
    option->setPresentation(look);
    const int index = rows.size();
    QObject::connect(option, &QCheckBox::clicked, this, [this, index] {
        // A choice can dismiss or reopen its list and replace the callback.
        if (const auto callback = chosen)
            callback(index);
    });
    rows.append(option);
    if (count == 0)
        option->hide();
    else
        arrange();
    updateGeometry();
    return option;
}

void RadioList::setCurrent(int index)
{
    for (int row = 0; row < rows.size(); ++row)
        if (row == index)
            rows[row]->setChecked(true);
    // Auto-exclusive buttons cannot all be unchecked; clear them together.
    if (index < 0 || index >= rows.size()) {
        for (auto *row : rows)
            row->setAutoExclusive(false);
        for (auto *row : rows)
            row->setChecked(false);
        for (auto *row : rows)
            row->setAutoExclusive(true);
    }
}

void RadioList::setMinimumRowHeight(int pixels)
{
    minimum = pixels;
    for (auto *row : rows) {
        auto look = row->presentation();
        look.minimumRowHeight = pixels;
        row->setPresentation(look);
    }
    arrange();
    updateGeometry();
}

void RadioList::setTopDivider(bool shown)
{
    if (topDivider == shown)
        return;
    topDivider = shown;
    arrange();
}

void RadioList::setUniformRows(bool uniform)
{
    uniformRows = uniform;
    arrange();
    updateGeometry();
}

void RadioList::setTwoColumns(bool enabled)
{
    if (twoColumns == enabled)
        return;
    twoColumns = enabled;
    arrange();
    updateGeometry();
}

int RadioList::rowHeight(int index, int width) const
{
    if (index >= 0 && index < leftOut.size() && leftOut[index])
        return 0;
    if (uniformRows || index < 0 || index >= rows.size())
        return rowHeight(width);
    return qMax(minimum, rows[index]->heightForWidth(width));
}

int RadioList::rowHeight(int width) const
{
    int height = minimum;
    for (const auto *row : rows)
        height = qMax(height, row->heightForWidth(width));
    return height;
}

QVector<int> RadioList::rowHeights(int width) const
{
    const int commonHeight = uniformRows ? rowHeight(width) : 0;
    QVector<int> heights(rows.size());
    for (int index = 0; index < rows.size(); ++index)
        if (index >= leftOut.size() || !leftOut[index])
            heights[index] = uniformRows ? commonHeight : rowHeight(index, width);
    return heights;
}

int RadioList::heightForWidth(int width) const
{
    const int last = count < 0 ? int(rows.size()) : qMin(int(rows.size()), first + count);
    if (twoColumns || uniformRows) {
        int visible = 0;
        for (int index = first; index < last; ++index)
            if (index >= leftOut.size() || !leftOut[index])
                ++visible;
        if (visible == 0)
            return 0;
        return twoColumns ? ((visible + 1) / 2) * rowHeight(width / 2) : visible * rowHeight(width);
    }
    int height = 0;
    for (int index = first; index < last; ++index)
        height += rowHeight(index, width);
    return height;
}

QSize RadioList::sizeHint() const
{
    return { width(), heightForWidth(width()) };
}

void RadioList::showRows(int from, int number)
{
    first = qMax(0, from);
    count = number;
    arrange();
    updateGeometry();
}

void RadioList::setLeftOut(int index, bool value)
{
    if (index < 0 || index >= rows.size())
        return;
    leftOut.resize(rows.size());
    if (leftOut[index] == value)
        return;
    leftOut[index] = value;
    arrange();
    updateGeometry();
}

void RadioList::resizeEvent(QResizeEvent *)
{
    arrange();
}

void RadioList::arrange()
{
    int last = count < 0 ? int(rows.size()) : qMin(int(rows.size()), first + count);
    while (last > first && last <= leftOut.size() && leftOut[last - 1])
        --last;
    const int cellWidth = twoColumns ? width() / 2 : width();
    const int uniformHeight = uniformRows || twoColumns ? rowHeight(cellWidth) : 0;
    int top = 0, visible = 0;
    for (int index = 0; index < rows.size(); ++index) {
        auto *row = rows[index];
        const bool shown =
                index >= first && index < last && !(index < leftOut.size() && leftOut[index]);
        if (!shown) {
            row->hide();
            continue;
        }
        const bool right = twoColumns && visible % 2 == 1;
        auto look = row->presentation();
        look.dividers = Edges(Qt::BottomEdge)
                | (topDivider && visible < (twoColumns ? 2 : 1) ? Edges(Qt::TopEdge) : Edges{});
        if (right)
            look.dividers |= Qt::LeftEdge;
        row->setPresentation(look);
        const int height = uniformRows || twoColumns ? uniformHeight : rowHeight(index, width());
        // Replace the minimum measured at the old width before Qt constrains the new geometry.
        row->setMinimumHeight(height);
        const int left = right ? cellWidth : 0;
        const int rightEdge = right || index + 1 == last ? width() : cellWidth;
        row->setGeometry(left, top, rightEdge - left, height);
        row->show();
        if (!twoColumns || right)
            top += height;
        ++visible;
    }
}
} // namespace kobalt::ui
