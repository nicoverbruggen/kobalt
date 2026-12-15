#pragma once
#include "controls/text_preset_card.h"
#include "controls/text_preset_toggle.h"
#include "text_preset_view.h"
#include "ui/controls/buttons/button.h"
#include <QVector>
#include <QWidget>
#include <functional>

namespace kobalt::ui {
class ListHeader;
} // namespace kobalt::ui

namespace kobalt::reader {
// The top of the Text panel: the Text presets bar, and when open, the cards
// and, after a change, Update and Save as new. The reader supplies the
// presets and handles the requests.
class TextPresetSection final : public QWidget
{
public:
    // The presets the row shows before All.
    static constexpr int cardCount = 4;

    explicit TextPresetSection(QWidget *parent);
    // `selected` is the preset in force, or empty. `cards` are the presets the
    // row shows, in order.
    void setState(const QVector<TextPresetView> &cards, const QString &selected,
                  const QString &selectedName, bool modified, bool open);

    bool isOpen() const { return open; }

    QSize sizeHint() const override;

    std::function<void()> toggled, allRequested, updateRequested, saveAsRequested;
    std::function<void(const QString &)> chosen, held;

    TextPresetToggle *toggle;
    QVector<TextPresetCard *> cards;
    TextPresetCard *allCard;
    ui::Button *updateButton, *saveAsButton;

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    void arrange();
    ui::ListHeader *header;
    QWidget *row, *actions;
    bool open = false, modified = false;
};
} // namespace kobalt::reader
