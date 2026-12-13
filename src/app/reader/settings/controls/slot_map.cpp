#include "ui/controls/buttons/button.h"
#include "slot_map.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"

#include <QPainter>
#include <QResizeEvent>
#include <QtMath>
#include <QVBoxLayout>

#include "app/reader/settings/header_footer_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;
using headerfooter::Content;
using headerfooter::Field;
using headerfooter::Layout;
using headerfooter::Preset;
using ui::px;

namespace {
QFont valueFont()
{
    QFont font = ui::headerFooterFont(headerFooterMetrics::valueText);
    font.setLetterSpacing(QFont::AbsoluteSpacing, metrics::chrome::captionSpacing);
    return font;
}

// The text and battery of one slot, elided to `bounds` and aligned in it.
// Page counts keep the strip's half-width spaces while they fit.
void paintValue(QPainter &painter, const QRect &bounds, const Content &content, const QColor &ink,
                const QColor &paper, Qt::Alignment align, bool halfSpaces)
{
    const QFont font = painter.font();
    const qreal body = qRound(font.pixelSize() * .75);
    const auto textFont = content.batteryIcon && !content.text.isEmpty()
            ? ui::batteryTextFont(font, body, ui::headerFooterTextWeight())
            : font;
    painter.save();
    painter.setClipRect(bounds, Qt::IntersectClip);
    painter.setFont(textFont);
    const int icon = content.batteryIcon ? qCeil(ui::batteryWidth(body)) : 0;
    const int gap =
            content.batteryIcon && !content.text.isEmpty() ? int(metrics::reading::batteryGap) : 0;
    const int room = qMax(0, bounds.width() - icon - gap);
    QString text = content.text;
    int textWidth = text.isEmpty() ? 0
            : halfSpaces           ? qCeil(ui::halfSpacedWidth(textFont, text, stripDigits))
                                   : ui::interfaceTextWidth(text, textFont, stripDigits);
    if (textWidth > room) {
        halfSpaces = false;
        text = ui::headerFooterText(content, textFont, room);
        textWidth = ui::interfaceTextWidth(text, textFont, stripDigits);
    }
    const int total = textWidth + gap + icon;
    const int x = align & Qt::AlignLeft ? bounds.x()
            : align & Qt::AlignRight    ? bounds.right() + 1 - total
                                        : bounds.x() + (bounds.width() - total) / 2;
    if (!text.isEmpty() && content.batteryIcon)
        ui::drawOpticalPrivateText(painter, QRect(x, bounds.y(), textWidth, bounds.height()), text,
                                   Qt::AlignLeft, ui::headerFooterTextWeight(), {}, stripDigits);
    else if (!text.isEmpty() && halfSpaces)
        ui::drawHalfSpaced(painter, x, bounds, text, ui::headerFooterTextWeight(), stripDigits);
    else if (!text.isEmpty())
        ui::drawInterfaceText(painter, QRect(x, bounds.y(), textWidth, bounds.height()), text,
                              Qt::AlignLeft | Qt::AlignVCenter, ui::headerFooterTextWeight(), {},
                              stripDigits);
    if (content.batteryIcon) {
        const qreal width = body * int(metrics::panel::batteryBodyWidth)
                / int(metrics::panel::batteryBodyHeight);
        ui::paintBattery(painter,
                         QRectF(x + textWidth + gap, bounds.y() + (bounds.height() - body) / 2.0,
                                width, body),
                         content.battery, content.charging, ink, paper);
    }
    painter.restore();
}

} // namespace

namespace {
// What the page's progress bar keeps between its edge and the strip's text.
int progressSpace()
{
    return metrics::reading::progressHeight;
}

// A dashed outline on whole pixels, drawn as filled dashes so every density
// keeps the same crisp border width.
void paintDashes(QPainter &painter, const QRect &box, const QColor &color)
{
    const int border = metrics::control::border, dash = headerFooterMetrics::slotDash;
    for (int x = box.left(); x <= box.right(); x += 2 * dash) {
        const int length = qMin(dash, box.right() + 1 - x);
        painter.fillRect(x, box.top(), length, border, color);
        painter.fillRect(x, box.bottom() + 1 - border, length, border, color);
    }
    for (int y = box.top(); y <= box.bottom(); y += 2 * dash) {
        const int length = qMin(dash, box.bottom() + 1 - y);
        painter.fillRect(box.left(), y, border, length, color);
        painter.fillRect(box.right() + 1 - border, y, border, length, color);
    }
}
} // namespace

class SlotMap::Cell final : public ui::Button
{
public:
    Cell(QWidget *parent, int slot, bool editable)
        : ui::Button(parent), slot(slot), editable(editable)
    {
        setObjectName(
                QString(editable ? "headerFooterSlot%1" : "headerFooterPresetSlot%1").arg(slot));
        setFocusPolicy(Qt::NoFocus);
        setEnabled(editable);
    }

    void setContent(Field shownField, const Content &next, headerfooter::BarEdge bar,
                    int textPixels, int strip)
    {
        const bool sample = needsBatteryWarningSample(shownField, next);
        const auto shown = sample ? batteryWarningSample() : next;
        if (field == shownField && content == shown && showingBatterySample == sample
            && progressBar == bar && pixels == textPixels && stripHeight == strip)
            return;
        field = shownField;
        content = shown;
        showingBatterySample = sample;
        progressBar = bar;
        pixels = textPixels;
        stripHeight = strip;
        const auto value = content.empty() ? strings::get("header_footer.empty") : content.text;
        setAccessibleName(
                strings::get("header_footer.slot_value")
                        .arg(headerfooter::slotLabel(slot), value.isEmpty() ? "" : value));
        update();
    }

    void setAppearance(int margin, bool grey)
    {
        if (margin == sideMargin && grey == greyscale)
            return;
        sideMargin = margin;
        greyscale = grey;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const bool pressed = isDown();
        const auto ink = palette().color(pressed ? QPalette::Window : QPalette::WindowText);
        const auto paper = palette().color(pressed ? QPalette::WindowText : QPalette::Window);
        // The strip's own font and size, so Small, Medium and Large show as on the page.
        painter.setFont(ui::headerFooterFont(pixels));
        // Header slots keep the top edge and footer slots the bottom edge,
        // inside the progress bar when it is on their edge, as on the page.
        const bool footer = headerfooter::footerSlot(slot);
        const auto barEdge = footer ? headerfooter::BarEdge::Bottom : headerfooter::BarEdge::Top;
        const int bar = progressBar == barEdge ? progressSpace() : 0;
        const int stripTop = footer ? height() - bar - stripHeight : bar;
        const int boxInset = qMax(1, int(metrics::control::border) / 2);
        const int column = slot % 3;
        const int sideGap = 2 * metrics::control::border;
        const QRect box(sideGap, stripTop + boxInset, width() - 2 * sideGap,
                        stripHeight - 2 * boxInset);
        if (pressed)
            painter.fillRect(box, paper);
        else
            paintDashes(painter, box, ui::dividerColor(this));
        const int inset = metrics::list::lineInset;
        const int side = sideMargin < 0 ? int(metrics::reading::headerSide) : sideMargin;
        const int textLeft = column == 0 ? side : inset;
        const int textRight = column == 2 ? side : inset;
        const QRect bounds(textLeft, stripTop, qMax(0, width() - textLeft - textRight),
                           stripHeight);
        // Each column aligns its text as the strip does: left, centre, right.
        const Qt::Alignment align = column == 0 ? Qt::AlignLeft
                : column == 2                   ? Qt::AlignRight
                                                : Qt::AlignHCenter;
        if (content.empty()) {
            if (!editable)
                return;
            QFont font = valueFont();
            font.setPixelSize(headerFooterMetrics::emptyText);
            painter.setFont(font);
            painter.setPen(pressed ? ink : ui::noteColor(this));
            ui::drawInterfaceText(painter, bounds, strings::get("header_footer.empty"),
                                  align | Qt::AlignVCenter);
            return;
        }
        painter.setPen(ink);
        painter.setOpacity(previewOpacity(showingBatterySample, greyscale));
        paintValue(painter, bounds, content, ink, paper, align, headerfooter::pageCount(field));
    }

private:
    int slot;
    bool editable;
    bool greyscale = false;
    bool showingBatterySample = false;
    int sideMargin = -1;
    headerfooter::BarEdge progressBar = headerfooter::BarEdge::None;
    int pixels = 0, stripHeight = 0;
    Field field = Field::Nothing;
    Content content;
};

SlotMap::SlotMap(QWidget *parent, bool editable) : QWidget(parent)
{
    setObjectName(editable ? "headerFooterCustomMap" : "headerFooterPresetMap");
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        cells[slot] = new Cell(this, slot, editable);
        connect(cells[slot], &QPushButton::clicked, this, [this, slot] {
            if (chosen)
                chosen(slot);
        });
    }
}

QPushButton *SlotMap::cell(int slot) const
{
    return slot >= 0 && slot < headerfooter::slotCount ? cells[slot] : nullptr;
}

void SlotMap::setSlots(const Layout &next, const SlotContents &contents)
{
    layout = next;
    for (int slot = 0; slot < headerfooter::slotCount; ++slot)
        setSlot(slot, contents[slot]);
    updateSlotAppearance();
    update();
}

void SlotMap::setBodyLayout(const ReadingPage::ReflowLayout &body)
{
    if (bodyLayout.margins == body.margins && bodyLayout.fontPixels == body.fontPixels
        && bodyLayout.lineSpacing == body.lineSpacing && bodyLayout.columns == body.columns
        && bodyLayout.columnSpacing == body.columnSpacing)
        return;
    bodyLayout = body;
    updateSlotAppearance();
    update();
}

void SlotMap::updateSlotAppearance()
{
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const int margin = slot % 3 == 0 ? bodyLayout.margins.left() : bodyLayout.margins.right();
        cells[slot]->setAppearance(layout.alignToMargin[slot] ? margin : -1,
                                   layout.greyscale[slot]);
    }
}

void SlotMap::setProgress(qreal fraction, const QVector<double> &chapterTicks)
{
    fraction = qBound(0.0, fraction, 1.0);
    if (qFuzzyCompare(1 + progress, 1 + fraction) && ticks == chapterTicks)
        return;
    progress = fraction;
    ticks = chapterTicks;
    if (layout.progressBar)
        update();
}

void SlotMap::setSlot(int slot, const Content &content)
{
    const bool footer = headerfooter::footerSlot(slot);
    const int size = footer ? layout.footerSize : layout.headerSize;
    const bool enabled = footer ? layout.footerEnabled : layout.headerEnabled;
    cells[slot]->setVisible(enabled);
    if (!enabled)
        return;
    cells[slot]->setContent(layout.slotFields[slot], content, headerfooter::progressEdge(layout),
                            metrics::reading::textPixels(size, footer),
                            metrics::reading::stripHeight(size, layout.stripPadding));
}

void SlotMap::updateBattery(const headerfooter::Values &values)
{
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const auto field = layout.slotFields[slot];
        if (headerfooter::batteryField(field))
            setSlot(slot, headerfooter::content(field, values, layout.uppercase[slot]));
    }
}

QSize SlotMap::sizeHint() const
{
    // Room for the largest strips and the bar, whatever the layout shows, so
    // the sheet keeps its height when a preset or size changes. Smaller
    // strips leave more page between them, as they do on the reader.
    const int strips = 2
                    * metrics::reading::stripHeight(headerfooter::maximumSize,
                                                    headerfooter::maximumExtraHeight)
            + progressSpace();
    const int body = headerFooterMetrics::minimumBodyHeight;
    return { headerFooterMetrics::mapRowHeight * 4,
             qMax(2 * int(headerFooterMetrics::mapRowHeight), strips + body)
                     + 2 * int(metrics::control::border) };
}

void SlotMap::resizeEvent(QResizeEvent *)
{
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const int column = slot % 3;
        const int left = width() * column / 3, right = width() * (column + 1) / 3;
        const bool footer = headerfooter::footerSlot(slot);
        // Either row leaves room for the bar, which can be on either edge.
        const int rowHeight = qMin(height() / 2,
                                   metrics::reading::stripHeight(headerfooter::maximumSize,
                                                                 headerfooter::maximumExtraHeight)
                                           + progressSpace() + metrics::spacing::row);
        const int top = footer ? height() - rowHeight : 0;
        cells[slot]->setGeometry(left, top, right - left, rowHeight);
    }
}

void SlotMap::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto ink = palette().color(QPalette::WindowText);
    const int border = metrics::control::border;
    painter.fillRect(rect(), palette().color(QPalette::Window));
    const auto bar = headerfooter::progressEdge(layout);
    const int topBar = bar == headerfooter::BarEdge::Top ? progressSpace() : 0;
    const int bottomBar = bar == headerfooter::BarEdge::Bottom ? progressSpace() : 0;
    const int headerStrip = layout.headerEnabled
            ? metrics::reading::stripHeight(layout.headerSize, layout.stripPadding)
            : 0;
    const int footerStrip = layout.footerEnabled
            ? metrics::reading::stripHeight(layout.footerSize, layout.stripPadding)
            : 0;
    const int header = topBar + (layout.header() ? headerStrip : 0);
    const int footer = bottomBar + (layout.footer() ? footerStrip : 0);
    const auto bandPaper = ui::themeColors(this).overviewPaper;
    painter.fillRect(0, 0, width(), header, bandPaper);
    painter.fillRect(0, height() - footer, width(), footer, bandPaper);
    ui::paintEdges(painter, rect(), ui::Edges(Qt::TopEdge) | Qt::BottomEdge, ink, border);
    painter.setPen(QPen(ui::dividerColor(this), border, Qt::DotLine, Qt::FlatCap));
    if (header)
        painter.drawLine(0, header - border / 2, width(), header - border / 2);
    if (footer)
        painter.drawLine(0, height() - footer + border / 2, width(),
                         height() - footer + border / 2);

    // Enabled strips reserve space for their buttons even when all three slots are empty.
    const int topBand = topBar + headerStrip, bottomBand = bottomBar + footerStrip;
    // Compress the page margins when the short preview would otherwise lose its text.
    const int marginRoom =
            qMax(0, height() - topBand - bottomBand - headerFooterMetrics::minimumBodyHeight);
    const auto &margins = bodyLayout.margins;
    const int marginSum = margins.top() + margins.bottom();
    const int topMargin =
            marginSum > marginRoom ? marginRoom * margins.top() / marginSum : margins.top();
    const int bottomMargin = marginSum > marginRoom ? marginRoom - topMargin : margins.bottom();
    const int top = topBand + topMargin, bottom = height() - bottomBand - bottomMargin;
    const int columns = qBound(1, bodyLayout.columns, 2);
    const int gap = bodyLayout.columnSpacing;
    const int span =
            (width() - bodyLayout.margins.left() - bodyLayout.margins.right() - (columns - 1) * gap)
            / columns;
    const int pitch = qMax(1, bodyLayout.lineHeight() / 2);
    const int thickness = qMax(border, bodyLayout.fontPixels / 10);
    const int rows = qBound(1, (bottom - top + pitch / 2) / pitch, 6);
    if (span > 0 && bottom - top >= thickness) {
        const auto lines = ui::sectionColor(this);
        const int step = (bottom - top) / rows;
        for (int column = 0; column < columns; ++column) {
            const int left = bodyLayout.margins.left() + column * (span + gap);
            for (int row = 0; row < rows; ++row)
                painter.fillRect(left, top + row * step + (step - thickness) / 2,
                                 row == rows - 1 ? span / 2 : span, thickness, lines);
        }
    }
    if (bar != headerfooter::BarEdge::None) {
        // Where the page draws it, inside the top or bottom edge.
        const bool atTop = bar == headerfooter::BarEdge::Top;
        const int edge = atTop ? border + int(metrics::reading::progressRuleEdge)
                               : height() - border - int(metrics::reading::progressRuleEdge);
        paintProgressBar(painter, 0, width(), edge, atTop, progress,
                         layout.progressTicks ? ticks : QVector<double>{},
                         { ink, ui::themeColors(this).outline, bandPaper });
    }
}
} // namespace kobalt::reader
