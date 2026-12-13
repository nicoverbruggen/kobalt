#pragma once
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/font_preview.h"
#include <QLabel>

class QPainter;

#include "ui/controls/text.h"
#include "private_text_label.h"

namespace kobalt::ui {
class SampleLabel : public PrivateTextLabel
{
public:
    using PrivateTextLabel::PrivateTextLabel;
    bool optical = false;

    void setPreviewSource(const FontPreviewSource &value)
    {
        if (previewSource.identity == value.identity && previewSource.family == value.family)
            return;
        previewSource = value;
        update();
    }

    void setAppearance(const SampleAppearance &value)
    {
        if (appearance == value)
            return;
        appearance = value;
        update();
    }

    SampleAppearance sampleAppearance() const { return appearance; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    SampleAppearance appearance;
    FontPreviewSource previewSource;
};
} // namespace kobalt::ui
