#pragma once
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>
#include <functional>

#include "button.h"

namespace kobalt::ui {
// Caption rows and list actions retain their different text and icon placement.
class CaptionButton : public Button
{
public:
    enum class Presentation { Caption, ListAction, ToolbarAction, CompactAction };
    CaptionButton(ControlIcon icon, QWidget *parent);
    CaptionButton(Presentation presentation, QWidget *parent);
    QSize sizeHint() const override;
    static int compactActionWidth(const QString &label);

    Presentation presentation() const { return mode; }

    void setCaption(const QString &caption)
    {
        if (note == caption)
            return;
        note = caption;
        if (!description.isEmpty())
            updateGeometry();
        update();
    }

    enum class DescriptionStyle { Standard, Compact, Information };
    void setDescription(const QString &text, DescriptionStyle style = DescriptionStyle::Standard);

    void setValueCaption(bool enabled)
    {
        valueCaption = enabled;
        update();
    }

    bool hasHeightForWidth() const override { return !description.isEmpty(); }

    int heightForWidth(int width) const override;

    QString caption() const { return note; }

    // Typeface rows reserve an Aa sample before their chevron.
    void setTypefacePreview(const QString &face);

    void setTypefacePreviewWeight(int steps)
    {
        if (previewWeight != steps) {
            previewWeight = steps;
            update();
        }
    }

    void setSample(QWidget *sample);

    QWidget *sample() const { return rowSample; }

    QString typefacePreview() const { return previewFace; }

    Edges rules() const { return rule; }

    void setRule(Edges edges)
    {
        if (rule == edges)
            return;
        rule = edges;
        update();
    }

    void setChevron(bool shown)
    {
        if (chevron == shown)
            return;
        chevron = shown;
        update();
    }

    // List actions have an optional icon; caption rows retain their required glyph.
    void setIconVisible(bool shown)
    {
        if (mode != Presentation::ListAction || iconVisible == shown)
            return;
        iconVisible = shown;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Presentation mode;
    ControlIcon glyph = ControlIcon::Link;
    QString note, previewFace, description;
    DescriptionStyle descriptionStyle = DescriptionStyle::Standard;
    QWidget *rowSample = nullptr;
    QFont previewFont;
    int previewDensity = 0;
    int previewWeight = 0;
    Edges rule;
    bool chevron = false, iconVisible = true, valueCaption = false;
    // The width of the row sample or typeface preview, or 0 without one.
    int previewWidth() const;
};

CaptionButton *makeCaptionButton(QWidget *parent, QBoxLayout *layout, const char *name,
                                 const QString &text, std::function<void()> action);

CaptionButton *listAction(QWidget *parent, QBoxLayout *rows, const char *name, const QString &label,
                          std::function<void()> action, bool wrap = false,
                          int rowHeight = metrics::chrome::listActionHeight);
} // namespace kobalt::ui
