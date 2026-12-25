#pragma once
#include "ui/controls/progress_bar.h"
#include <QBoxLayout>
#include <QRegion>
#include <functional>

#include "ui/controls/widget_traits.h"
#include "popup_card.h"

namespace kobalt::ui {
// One tile of the pattern that dims what lies behind a modal card.
const QImage &backdropTile(int pitch, const QColor &fade, const QColor &pattern);

// The input barrier can pattern the background for settings choices. Transparent
// overlays keep local refreshes for progress and anchored reading tools.
class ModalOverlay : public QWidget, public WidgetTraits
{
public:
    explicit ModalOverlay(QWidget *parent);
    void setVisible(bool visible) override;

    PopupCard *card() const { return content; }

    // Nonblocking anchored menus receive input only over their card and arrow.
    // Page gestures and controls outside those pixels remain available.
    void setInputBarrier(bool enabled);
    // Keep underlying adjustment handles usable without dismissing the menu.
    void setInputExclusions(const QRegion &region);
    // The patterned backdrop covers the parent only while this overlay blocks input.
    void setDimmed(bool enabled);

    bool inputBarrier() const { return blocksInput; }

    void centerCard();

    // Restrict text-entry cards to the part of the screen above the keyboard.
    void setCardArea(const QRect &area)
    {
        cardArea = area;
        centerCard();
    }

    void fitCard();

    // Keep list pages at the card width unless a row cannot fit on its own.
    void preferPagingToWidening() { pageBeforeWidening = true; }

    void setDelayedProgress(bool active, qint64 elapsedMilliseconds, int percent,
                            const QString &message = {});
    // Window coordinates for a value-only update of the visible progress bar.
    // Appearance, message and layout changes keep the modal's normal refresh.
    QRect progressUpdateRect(int percent, const QString &message = {}) const;

    enum class AnchorSide { Below, Above, Left };

    void anchorTo(const QRect &bounds, AnchorSide side = AnchorSide::Below,
                  const QPoint &sideOffset = {})
    {
        anchor = bounds;
        anchorSide = side;
        anchorOffset = sideOffset;
        centerCard();
    }

    std::function<void()> dismissed;
    // A choice list can page its own rows to fit the available viewport.
    std::function<void(bool keepPage)> fitChoiceContents;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void updateInputRegion();
    bool blocksInput = true, dimmed = false, pageBeforeWidening = false;
    PopupCard *content;
    QWidget *pointer;
    QRect anchor, cardArea;
    AnchorSide anchorSide = AnchorSide::Below;
    QPoint anchorOffset;
    QRegion inputExclusions;
    ProgressBar *loadingProgress = nullptr;
    QLabel *loadingMessage = nullptr;
};
} // namespace kobalt::ui
