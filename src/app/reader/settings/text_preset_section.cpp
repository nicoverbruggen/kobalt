#include "ui/controls/buttons/button.h"
#include "ui/controls/panel.h"
#include "text_preset_section.h"

#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include "app/reader/settings/controls/preset_hold_timer.h"
#include "text_preset_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;

using presetStyle::actionsHeight;
using presetStyle::cardHeight;
using presetStyle::holdMilliseconds;

namespace {
class ChangeButton final : public ui::Button
{
public:
    ChangeButton(ui::ControlIcon icon, QWidget *parent) : ui::Button(parent), glyph(icon)
    {
        setFocusPolicy(Qt::NoFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    }

    static int iconGap() { return ui::px(16); }

    // The width of the icon and the whole label, with the usual side insets.
    static int fullWidth(const QString &label)
    {
        return 2 * chrome::inset + metrics::control::iconSize + iconGap()
                + ui::interfaceTextWidth(label, ui::interfaceFont(metrics::text::secondary));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto colors = ui::themeColors(this);
        const bool pressed = isDown();
        painter.fillRect(rect(), pressed ? colors.ink : colors.paper);
        const auto color = pressed ? colors.paper : colors.ink;
        const QFont font = ui::interfaceFont(metrics::text::secondary);
        painter.setFont(font);
        painter.setPen(color);
        const int icon = metrics::control::iconSize, gap = iconGap();
        // A narrow bar, as on a phone, gives the side insets to the label first.
        const int room = qMax(0, width() - 2 * ui::px(8) - icon - gap);
        const auto label = ui::elideInterfaceText(text(), font, room);
        const int labelWidth = ui::interfaceTextWidth(label, font);
        const int left = (width() - icon - gap - labelWidth) / 2;
        ui::controlIcon(glyph, color)
                .paint(&painter,
                       QRect(left, (height() - icon) / 2 + ui::iconInkOffset(glyph, icon), icon,
                             icon));
        ui::drawOpticalText(painter, QRectF(left + icon + gap, 0, labelWidth + 2, height()), label);
    }

private:
    ui::ControlIcon glyph;
};
} // namespace

TextPresetSection::TextPresetSection(QWidget *parent) : QWidget(parent)
{
    setObjectName("textPresets");
    header = new ui::ListHeader(this);
    header->setObjectName("textPresetsHeader");
    header->setShaded(true);
    header->setCaptions(strings::get("text_presets.title").toUpper());
    toggle = new TextPresetToggle(header);
    connect(toggle, &QPushButton::clicked, this, [this] {
        if (toggled)
            toggled();
    });
    row = new QWidget(this);
    row->setObjectName("textPresetCards");
    auto *cardsLayout = new QHBoxLayout(row);
    cardsLayout->setContentsMargins(0, 0, 0, 0);
    cardsLayout->setSpacing(0);
    for (int index = 0; index < cardCount; ++index) {
        auto *card = new TextPresetCard(row);
        cardsLayout->addWidget(card, 1);
        cards.append(card);
        new HoldTimer(card, [this, card] {
            if (held && !card->presetId().isEmpty())
                held(card->presetId());
        });
        connect(card, &QPushButton::clicked, this, [this, card] {
            if (chosen && !card->presetId().isEmpty())
                chosen(card->presetId());
        });
    }
    allCard = new TextPresetCard(row);
    allCard->setObjectName("textPresetAll");
    allCard->setAction(ui::ControlIcon::Grid, strings::get("text_presets.all"));
    allCard->setDivider(false);
    // A narrow cell, as wide as a toolbar cell, so four presets fit beside it.
    // The cards ignore their width hint; a fixed cell must not, or the layout
    // gives the whole row to the cards.
    allCard->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    allCard->setFixedWidth(chrome::cellWidth);
    cardsLayout->addWidget(allCard);
    connect(allCard, &QPushButton::clicked, this, [this] {
        if (allRequested)
            allRequested();
    });
    // The section draws the divider above the bar, as it does under the
    // cards. A panel edge here would add a second, heavy rule.
    actions = new ui::Panel(this);
    actions->setObjectName("textPresetChangeBar");
    auto *actionsLayout = new QHBoxLayout(actions);
    actionsLayout->setContentsMargins(0, 0, 0, 0);
    actionsLayout->setSpacing(0);
    const auto actionButton = [this](const char *name, ui::ControlIcon icon) {
        auto *button = new ChangeButton(icon, actions);
        button->setObjectName(name);
        return button;
    };
    updateButton = actionButton("textPresetUpdate", ui::ControlIcon::Check);
    saveAsButton = actionButton("textPresetSaveAs", ui::ControlIcon::Plus);
    actionsLayout->addWidget(updateButton, 1);
    auto *divider = new ui::Panel(actions);
    divider->setObjectName("textPresetChangeDivider");
    divider->setFixedWidth(metrics::control::border);
    divider->setDividers(Qt::LeftEdge);
    actionsLayout->addWidget(divider);
    actionsLayout->addWidget(saveAsButton, 1);
    updateButton->setText(strings::get("text_presets.update"));
    saveAsButton->setText(strings::get("text_presets.save_as_new"));
    connect(updateButton, &QPushButton::clicked, this, [this] {
        if (updateRequested)
            updateRequested();
    });
    connect(saveAsButton, &QPushButton::clicked, this, [this] {
        if (saveAsRequested)
            saveAsRequested();
    });
    setState({}, {}, {}, false, false);
}

void TextPresetSection::setState(const QVector<TextPresetView> &views, const QString &selected,
                                 const QString &selectedName, bool isModified, bool isOpen)
{
    const bool resized = open != isOpen || modified != isModified;
    open = isOpen;
    modified = isModified;
    const auto label = selectedName.isEmpty() ? strings::get("text_presets.none")
            : modified ? strings::get("text_presets.modified").arg(selectedName)
                       : selectedName;
    toggle->setState(label, open);
    for (int index = 0; index < cards.size(); ++index) {
        auto *card = cards[index];
        card->setVisible(index < views.size());
        if (index < views.size())
            card->setPreset(views[index], views[index].id == selected,
                            views[index].id == selected && modified);
    }
    // Saving goes through this bar: Update and Save as new for a changed
    // preset, and Save as new alone when the text matches no preset.
    const bool none = selectedName.isEmpty();
    updateButton->setVisible(!none);
    if (auto *divider = actions->findChild<QWidget *>("textPresetChangeDivider"))
        divider->setVisible(!none);
    const bool showActions = open && (modified || none);
    const bool rearranged = resized || row->isHidden() == open || actions->isHidden() == showActions
            || toggle->width() != qMin(toggle->sizeHint().width(), width() / 2);
    row->setVisible(open);
    actions->setVisible(showActions);
    // Children repaint themselves when they change. The section paints only
    // its dividers, which move when the row or the change bar shows or hides.
    if (!rearranged)
        return;
    arrange();
    update();
    if (resized)
        updateGeometry();
}

QSize TextPresetSection::sizeHint() const
{
    int height = metrics::list::headerHeight;
    if (open)
        height += cardHeight() + metrics::control::border;
    if (!actions->isHidden())
        height += actionsHeight() + metrics::control::border;
    return { 0, height };
}

void TextPresetSection::resizeEvent(QResizeEvent *)
{
    arrange();
}

void TextPresetSection::paintEvent(QPaintEvent *)
{
    // The cards and the change bar each end with a full-width divider.
    QPainter painter(this);
    const int rule = metrics::control::border;
    if (open)
        painter.fillRect(0, metrics::list::headerHeight + cardHeight(), width(), rule,
                         ui::dividerColor(this));
    if (!actions->isHidden())
        painter.fillRect(0, actions->geometry().bottom() + 1, width(), rule,
                         ui::dividerColor(this));
}

void TextPresetSection::arrange()
{
    const int band = metrics::list::headerHeight;
    header->setGeometry(0, 0, width(), band);
    const int toggleWidth = qMin(toggle->sizeHint().width(), width() / 2);
    toggle->setGeometry(width() - toggleWidth, 0, toggleWidth, band);
    header->setTrailingInset(toggleWidth);
    int y = band;
    if (open) {
        row->setGeometry(0, y, width(), cardHeight());
        y += cardHeight();
        // The cards end with a divider, as a list row does.
        y += metrics::control::border;
    }
    if (actions->isHidden())
        return;
    // Update and Save as new share the bar equally when both labels fit their
    // half. On a narrow screen each takes room in proportion to its label.
    auto *buttons = static_cast<QHBoxLayout *>(actions->layout());
    const int update = ChangeButton::fullWidth(updateButton->text()),
              saveAs = ChangeButton::fullWidth(saveAsButton->text());
    const bool equal = updateButton->isHidden() || qMax(update, saveAs) <= width() / 2;
    buttons->setStretchFactor(updateButton, equal ? 1 : update);
    buttons->setStretchFactor(saveAsButton, equal ? 1 : saveAs);
    actions->setGeometry(0, y, width(), actionsHeight());
}

// A page of tiles, painted as one surface so a page turn redraws once.
} // namespace kobalt::reader
