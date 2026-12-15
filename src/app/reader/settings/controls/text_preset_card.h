#pragma once
#include "app/reader/settings/text_preset_view.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/icons.h"
#include "ui/style/font_preview.h"
#include <QSize>
#include <QString>

namespace kobalt::reader {
// A preset as "Aa" in its font with the name below, in the look of the
// header and footer preset cards. Save and All use the same card with an icon.
class TextPresetCard final : public ui::Button
{
public:
    explicit TextPresetCard(QWidget *parent);
    void setPreset(const TextPresetView &view, bool selected, bool modified);
    void setAction(ui::ControlIcon icon, const QString &name);
    void setDivider(bool shown);

    const QString &presetId() const { return id; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString id, name;
    ui::FontPreviewSource font;
    int thickness = 0, axisWeight = 0;
    ui::ControlIcon icon = ui::ControlIcon::Plus;
    bool action = false, selected = false, modified = false, divider = true;
};
} // namespace kobalt::reader
