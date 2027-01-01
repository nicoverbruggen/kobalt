#include "caption_button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>
#include <utility>

namespace kobalt::ui {
CaptionButton::CaptionButton(ControlIcon icon, QWidget *parent)
    : CaptionButton(Presentation::Caption, parent)
{
    glyph = icon;
}

CaptionButton::CaptionButton(Presentation presentation, QWidget *parent)
    : Button(parent),
      mode(presentation),
      chevron(presentation == Presentation::ListAction),
      iconVisible(presentation == Presentation::Caption)
{
}

void CaptionButton::setSample(QWidget *sample)
{
    delete rowSample;
    rowSample = sample;
    auto *box = layout();
    if (!box) {
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, metrics::chrome::actionRight, 0);
        row->addStretch();
        box = row;
    }
    rowSample->setAttribute(Qt::WA_TransparentForMouseEvents);
    box->addWidget(rowSample);
    rowSample->show();
    update();
}

void CaptionButton::setTypefacePreview(const QString &face)
{
    if (previewFace == face && previewDensity == density())
        return;
    previewFace = face;
    previewDensity = density();
    if (!face.isEmpty()) {
        previewFont = fontSample(face);
        previewFont.setPixelSize(qRound(previewFont.pixelSize() * qreal(metrics::chrome::cellIcon)
                                        / metrics::choices::sampleInkHeight));
    }
    updateGeometry();
    update();
}

QSize CaptionButton::sizeHint() const
{
    if (!description.isEmpty()) {
        const auto size = Button::sizeHint();
        return { size.width(), heightForWidth(size.width()) };
    }
    if (mode != Presentation::CompactAction) {
        return Button::sizeHint();
    }
    return { compactActionWidth(text()), metrics::scrubber::actionHeight };
}

int CaptionButton::compactActionWidth(const QString &label)
{
    const int gap = label.isEmpty() ? 0 : px(16);
    return interfaceTextWidth(label, interfaceFont(metrics::chrome::labelText))
            + int(metrics::chrome::cellIcon) + gap + px(32) + int(metrics::control::padding);
}

namespace {
constexpr Px descriptionIconSize{ 18 }, descriptionIconGap{ 8 };
} // namespace

void CaptionButton::setDescription(const QString &text, DescriptionStyle style)
{
    if (description == text && descriptionStyle == style)
        return;
    description = text;
    descriptionStyle = style;
    setAccessibleDescription(text);
    updateGeometry();
    update();
}

int CaptionButton::heightForWidth(int width) const
{
    if (description.isEmpty())
        return Button::heightForWidth(width);
    namespace chrome = metrics::chrome;
    const int iconSpace =
            mode == Presentation::ListAction && iconVisible ? int(chrome::cellIcon) + px(20) : 0;
    const bool information = descriptionStyle == DescriptionStyle::Information;
    const int descriptionInset = information ? descriptionIconSize + descriptionIconGap : 0;
    const int preview = previewWidth();
    const int available = qMax(1,
                               width - chrome::inset - chrome::actionRight - iconSpace
                                       - (preview ? preview + px(20) : 0) - descriptionInset);
    const auto label = font();
    const auto noteFont = valueCaption ? interfaceFont(chrome::descriptionText) : captionFont();
    const auto descriptionFont =
            interfaceFont(information ? chrome::captionText : chrome::descriptionText);
    const int titleHeight = note.isEmpty() ? interfaceLineHeight(label)
                                           : interfaceLineHeight(label) / 2 + chrome::noteLinePitch
                    + interfaceLineHeight(noteFont) / 2;
    return qMax(int(chrome::listActionHeight),
                titleHeight + px(40)
                        + wrappedInterfaceTextHeight(description, descriptionFont, available));
}

int CaptionButton::previewWidth() const
{
    return rowSample ? rowSample->width() : previewFace.isEmpty() ? 0 : int(px(88));
}

CaptionButton *makeCaptionButton(QWidget *parent, QBoxLayout *layout, const char *name,
                                 const QString &text, std::function<void()> action)
{
    auto *button = new CaptionButton(CaptionButton::Presentation::ListAction, parent);
    button->setText(text);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    if (layout)
        layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, parent, std::move(action));
    return button;
}

CaptionButton *listAction(QWidget *parent, QBoxLayout *rows, const char *name, const QString &label,
                          std::function<void()> action, bool wrap, int rowHeight)
{
    auto *button = makeCaptionButton(parent, rows, name, label, std::move(action));
    button->setRule(Qt::BottomEdge);
    auto look = looks::font(metrics::chrome::labelText)
                        .unedged()
                        .leftAligned()
                        .filled(Tone::Paper)
                        .inked(Tone::Ink);
    if (wrap) {
        setLook(button, look.padded(0));
        button->setMinimumHeight(rowHeight);
    } else {
        look.fixedHeight(rowHeight).padded(0, metrics::chrome::inset);
        look.pressed.fill = Tone::Pressed;
        setLook(button, look);
        button->setFixedHeight(rowHeight);
    }
    return button;
}

void CaptionButton::paintEvent(QPaintEvent *)
{
    if (mode == Presentation::ToolbarAction || mode == Presentation::CompactAction) {
        QPainter painter(this);
        const auto ink = labelInk(this);
        const auto paper = palette().color(QPalette::Window);
        const bool pressed = isEnabled() && isDown();
        painter.fillRect(rect(), pressed ? ink : paper);
        paintEdges(painter, rect(), rule, dividerColor(this));
        painter.setPen(pressed ? paper : ink);
        if (isIconAboveLabel()) {
            painter.setFont(font());
            const int iconSize = metrics::chrome::cellIcon, gap = px(8);
            const int labelHeight = interfaceLineHeight(font());
            const int top = (height() - iconSize - gap - labelHeight) / 2;
            const QRect iconArea((width() - iconSize) / 2, top, iconSize, iconSize);
            if (isEnabled())
                icon().paint(&painter, iconArea, Qt::AlignCenter, QIcon::Normal,
                             pressed ? QIcon::On : QIcon::Off);
            else
                paintTintedIcon(painter, icon(), iconArea, ink);
            const QRect labelArea(px(16), top + iconSize + gap, qMax(0, width() - 2 * px(16)),
                                  labelHeight);
            drawInterfaceText(painter, labelArea,
                              elideInterfaceText(text(), font(), labelArea.width()),
                              Qt::AlignCenter);
            return;
        }
        painter.setFont(interfaceFont(metrics::chrome::labelText));
        const int iconSize = metrics::chrome::cellIcon, gap = text().isEmpty() ? 0 : px(16);
        const int inset =
                mode == Presentation::CompactAction ? px(16) : int(metrics::chrome::inset);
        const int available = qMax(0, width() - 2 * inset - iconSize - gap);
        const auto label = elideInterfaceText(text(), painter.font(), available);
        const int labelWidth = interfaceTextWidth(label, painter.font());
        const int left = (width() - iconSize - gap - labelWidth) / 2;
        const QRect iconArea(left, (height() - iconSize) / 2, iconSize, iconSize);
        if (isEnabled())
            icon().paint(&painter, iconArea, Qt::AlignCenter, QIcon::Normal,
                         pressed ? QIcon::On : QIcon::Off);
        else
            paintTintedIcon(painter, icon(), iconArea, ink);
        const QRect labelArea(left + iconSize + gap, 0, labelWidth, height());
        if (mode == Presentation::CompactAction) {
            drawOpticalPrivateText(painter, labelArea, label, Qt::AlignHCenter);
        } else {
            drawInterfaceText(painter, labelArea, label, Qt::AlignCenter);
        }
        return;
    }
    if (mode == Presentation::ListAction) {
        namespace chrome = metrics::chrome;
        QPainter painter(this);
        painter.fillRect(rect(),
                         isEnabled() && isDown() ? themeColors(this).pressedPaper
                                                 : palette().color(QPalette::Window));
        paintEdges(painter, rect(), rule, dividerColor(this));
        // A disabled row paints all of its contents in the disabled label ink.
        const auto ink = labelInk(this);
        painter.setPen(ink);
        QFont label = font();
        painter.setFont(label);
        const bool actionIcon = iconVisible;
        const int left = chrome::inset + (actionIcon ? chrome::cellIcon + px(20) : 0);
        // Balance the visible icon-to-border and icon-to-label gaps, including the glyph bearings.
        if (actionIcon) {
            const QRect iconArea(chrome::inset - px(7), (height() - chrome::cellIcon) / 2 + px(1),
                                 chrome::cellIcon, chrome::cellIcon);
            if (isEnabled())
                icon().paint(&painter, iconArea);
            else
                paintTintedIcon(painter, icon(), iconArea, ink);
        }
        const int previewWidth = this->previewWidth();
        const int textWidth = qMax(0,
                                   width() - left - chrome::actionRight
                                           - (previewWidth ? previewWidth + px(20) : 0));
        // The label and its note are one block, centred on its letters. Their
        // line boxes are noteLinePitch apart, centre to centre, which grows
        // with the text.
        const QFont noteFont =
                valueCaption ? interfaceFont(chrome::descriptionText) : captionFont();
        const int labelHeight = interfaceLineHeight(label),
                  noteHeight = interfaceLineHeight(noteFont);
        const int pitch = chrome::noteLinePitch;
        const int titleHeight =
                note.isEmpty() ? labelHeight : labelHeight / 2 + pitch + noteHeight / 2;
        const bool information = descriptionStyle == DescriptionStyle::Information;
        const auto descriptionFont =
                interfaceFont(information ? chrome::captionText : chrome::descriptionText);
        const int descriptionInset = information ? descriptionIconSize + descriptionIconGap : 0;
        const int descriptionWidth = qMax(1, textWidth - descriptionInset);
        const int descriptionGap = descriptionStyle == DescriptionStyle::Compact
                ? metrics::settings::descriptionTop - metrics::settings::checkboxSize
                        - metrics::settings::checkboxTop
                : information ? px(6)
                              : px(12);
        const int descriptionHeight = description.isEmpty()
                ? 0
                : wrappedInterfaceTextHeight(description, descriptionFont, descriptionWidth);
        const int blockHeight =
                titleHeight + (description.isEmpty() ? 0 : descriptionGap + descriptionHeight);
        // Use the same line baselines for measurement and painting. A rendered
        // glyph image can have different vertical padding for each label.
        const auto &titleFont = note.isEmpty() ? label : noteFont;
        const auto &lastFont = description.isEmpty() ? titleFont : descriptionFont;
        const int top = (height() - blockHeight) / 2 - opticalCenterShift(label, lastFont);
        drawLineCenteredText(painter, QRect(left, top, textWidth, labelHeight),
                             elideInterfaceText(text(), painter.font(), textWidth),
                             Qt::AlignVCenter | Qt::AlignLeft);
        if (chevron) {
            const int size = px(28);
            controlIcon(ControlIcon::Next, ink)
                    .paint(&painter,
                           QRect(width() - chrome::chevronRight - size / 2, (height() - size) / 2,
                                 size, size));
        }
        if (!description.isEmpty()) {
            const int descriptionTop = top + titleHeight + descriptionGap;
            const auto descriptionInk = isEnabled() ? noteColor(this) : ink;
            if (information) {
                const int iconSize = descriptionIconSize;
                const int iconTop =
                        descriptionTop + (interfaceLineHeight(descriptionFont) - iconSize) / 2;
                controlIcon(ControlIcon::About, descriptionInk)
                        .paint(&painter, QRect(left, iconTop, iconSize, iconSize));
            }
            painter.setFont(descriptionFont);
            painter.setPen(descriptionInk);
            const QRect descriptionArea(left + descriptionInset, descriptionTop, descriptionWidth,
                                        descriptionHeight);
            drawWrappedInterfaceText(painter, descriptionArea, description);
        }
        if (!rowSample && previewWidth) {
            painter.setFont(previewFont);
            painter.setPen(ink);
            drawOpticalText(
                    painter,
                    QRect(width() - chrome::actionRight - previewWidth, 0, previewWidth, height()),
                    QStringLiteral("Aa"), true, { previewWeight });
        }
        if (!note.isEmpty()) {
            painter.setFont(noteFont);
            painter.setPen(isEnabled() ? noteColor(this) : ink);
            const int noteTop = top + labelHeight / 2 + pitch - noteHeight / 2;
            drawLineCenteredText(painter, QRect(left, noteTop, textWidth, noteHeight),
                                 elideInterfaceText(note, painter.font(), textWidth),
                                 Qt::AlignLeft | Qt::AlignVCenter);
        }
        return;
    }
    namespace chrome = metrics::chrome;
    QPainter painter(this);
    painter.fillRect(rect(),
                     isEnabled() && isDown() ? themeColors(this).pressedPaper
                                             : palette().color(QPalette::Window));
    paintEdges(painter, rect(), rule, dividerColor(this));
    const auto ink = palette().color(QPalette::WindowText);
    controlIcon(glyph, ink)
            .paint(&painter,
                   QRect(chrome::inset, (height() - chrome::cellIcon) / 2, chrome::cellIcon,
                         chrome::cellIcon));
    const int left = chrome::inset + chrome::cellIcon + px(24),
              right = chevron ? int(chrome::actionRight) : int(chrome::inset);
    const int available = qMax(0, width() - left - right);
    const auto labelFont = interfaceFont(chrome::labelText), noteFont = captionFont(px(20));
    const int labelHeight = interfaceLineHeight(labelFont),
              noteHeight = note.isEmpty() ? 0 : interfaceLineHeight(noteFont);
    const int gap = note.isEmpty() ? 0 : px(2),
              top = (height() - labelHeight - gap - noteHeight) / 2;
    painter.setPen(ink);
    painter.setFont(labelFont);
    drawInterfaceText(painter, QRect(left, top, available, labelHeight),
                      elideInterfaceText(text(), painter.font(), available), Qt::AlignVCenter);
    if (!note.isEmpty()) {
        painter.setFont(noteFont);
        painter.setPen(noteColor(this));
        drawInterfaceText(painter, QRect(left, top + labelHeight + gap, available, noteHeight),
                          elideInterfaceText(note, painter.font(), available), Qt::AlignVCenter);
    }
    if (chevron) {
        const int size = px(28);
        controlIcon(ControlIcon::Next, ink)
                .paint(&painter,
                       QRect(width() - chrome::chevronRight - size / 2, (height() - size) / 2, size,
                             size));
    }
}
} // namespace kobalt::ui
