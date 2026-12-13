#pragma once
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/buttons/button.h"
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include <QPointer>

namespace kobalt::ui {
// Plain-text lists share line spacing, dividers and accessory geometry.
// Labels remain widgets so callers can keep their accessibility and test names.
// Horizontal contents margins inset the text and icons without shrinking the hit area.
class ListRow : public Button
{
public:
    struct None
    {
    };

    struct Caption
    {
        Caption(const QString &text = {}, int reservedWidth = 0)
            : text(text), reservedWidth(reservedWidth)
        {
        }

        QString text;
        int reservedWidth;

        bool operator==(const Caption &other) const
        {
            return text == other.text && reservedWidth == other.reservedWidth;
        }
    };

    struct Chevron
    {
    };

    struct Check
    {
    };

    class Accessory
    {
    public:
        enum class Kind { None, Caption, Chevron, Check };

        Accessory(None = {}) : type(Kind::None) { }

        Accessory(const Caption &value) : type(Kind::Caption), captionValue(value)
        {
            if (captionValue.reservedWidth < 0)
                captionValue.reservedWidth = 0;
        }

        Accessory(Chevron) : type(Kind::Chevron) { }

        Accessory(Check) : type(Kind::Check) { }

        Kind kind() const { return type; }

        const Caption *caption() const { return type == Kind::Caption ? &captionValue : nullptr; }

        bool operator==(const Accessory &other) const
        {
            return type == other.type
                    && (type != Kind::Caption || captionValue == other.captionValue);
        }

    private:
        Kind type;
        Caption captionValue;
    };

    explicit ListRow(QWidget *parent);
    void setTitle(const QString &text);

    void setTopDivider(bool shown)
    {
        if (topDivider == shown)
            return;
        topDivider = shown;
        update();
    }

    // A hidden icon keeps the same text alignment unless alignWithoutIcon is false.
    void setTitleIcon(ControlIcon icon, bool visible = true, bool alignWithoutIcon = true);
    void setDetail(const QString &text);
    void setDetailLines(int lines);
    void setDetailHighlight(const QString &style, QColor color, int lineSpacing);
    // A note of up to `lines` lines below the detail, after a note icon.
    // Zero lines leaves no room for it.
    void setNote(const QString &text, int lines);
    // The height that `lines` note lines add to a row, with the gap below them.
    static int noteHeight(int lines);
    static int noteGap();
    static int noteLead();
    void setCaption(const QString &text);
    void setLeading(const QString &text, int indent = 0);
    void setLeadingIcon(ControlIcon icon);
    void setAccessory(Accessory value);

    const Accessory &accessoryValue() const { return accessory; }

    void setTitlePixels(int pixels);
    void setTitleFont(const QFont &font);
    void setTitleLineCentered(bool enabled);
    void setTitleGap(int pixels);
    void setDetailFont(const QFont &font);
    void setMetadataFont(const QFont &font);
    // The caption alone, after setMetadataFont; the leading and trailing text keep theirs.
    void setCaptionFont(const QFont &font);
    QPushButton *addAction(const QString &name, const QString &accessibleName);
    void setActionIcon(ControlIcon icon);
    QSize sizeHint() const override;

    QLabel *titleLabel() const { return title; }

    QLabel *detailLabel() const { return detail; }

    QLabel *captionLabel() const { return caption; }

    QLabel *leadingLabel() const { return leading; }

    QLabel *trailingLabel() const { return trailing; }

protected:
    void resizeEvent(QResizeEvent *) override;
    void moveEvent(QMoveEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void changeEvent(QEvent *event) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void checkStateSet() override;
    void nextCheckState() override;

private:
    void arrange();
    void syncLabelStyles();
    void setLabelFont(PrivateTextLabel *label, int index, const QFont &font);
    void observeParent();
    PrivateTextLabel *title = nullptr, *detail = nullptr, *caption = nullptr, *leading = nullptr,
                     *trailing = nullptr, *note = nullptr;
    QPushButton *action = nullptr;
    QString titleText, detailText, captionText, leadingText, noteText;
    Look labelLooks[6];
    Accessory accessory = None{};
    ControlIcon leadingIcon{};
    bool hasLeadingIcon = false, topDivider = false;
    QPointer<QWidget> observedParent;
    int detailLines = 1;
    int noteLines = 0;
    int titleGap = 0;
    int indentation = 0;
    bool arranging = false, synchronizing = false;
};
} // namespace kobalt::ui
