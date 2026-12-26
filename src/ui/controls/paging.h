#pragma once
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/labels/interface_label.h"
#include <QPointer>
#include <functional>

namespace kobalt::ui {
// Uses the deepest visible pager, including a list inside a paged settings sheet.
// A disabled page arrow still consumes the request at a text/list boundary.
bool turnVisiblePageControl(QWidget *scope, int direction);

// A full-width bar with a cell at each end and the count between them.
// It hides itself when there is only one page unless showSinglePage is set.
// Horizontal swipes in the parent panel use its arrows. Controls with their
// own gestures can opt out with WidgetTraits::setOwnsSwipes. A row can use
// WidgetTraits::setPreservesHold to keep its long-press action instead of paging.
class PagerBar : public QWidget
{
public:
    PagerBar(QWidget *parent, const QString &prefix);
    ~PagerBar() override;

    // Modal cards reuse the preceding list's bottom rule at this boundary.
    void setTopDivider(bool shown)
    {
        if (topDivider == shown)
            return;
        topDivider = shown;
        arrange();
        update();
    }

    void setPage(int page, int count, const QString &label = {}, bool wrap = false,
                 const QRect &blank = {}, bool showSinglePage = false);
    // Coordinates in the pager's parent. Never reserve space or cover list rows.
    void setBlankArea(const QRect &bounds);
    // Resolve a user turn using the last presented page and list bounds.
    int turnTarget(int direction) const;
    // Runs `turn` with -1 for the previous arrow and 1 for the next arrow.
    void onTurn(QObject *context, std::function<void(int direction)> turn);
    InterfaceLabel *counter;
    CellButton *previous, *next;

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    int page = 0, count = 1;
    bool wrap = false, topDivider = true;
    QPointer<QLabel> continuationHint;
    QRect blankArea;
    void updateHint();
    void arrange();
};
} // namespace kobalt::ui
