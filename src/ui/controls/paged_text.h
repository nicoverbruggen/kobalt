#pragma once
#include "ui/input/hold_timer.h"
#include "ui/style/rich_text.h"
#include <QTextDocument>
#include <QTextBlock>
#include <QMargins>
#include <QWidget>
#include <functional>

namespace kobalt::ui {
// Qt lays out rich text without a web view. Resources cannot start I/O while
// a definition is visible or while Nickel is handing storage to USB.
class PagedDocument : public QTextDocument
{
protected:
    QVariant loadResource(int, const QUrl &) override { return {}; }
};

class PagedText : public QWidget
{
public:
    explicit PagedText(QWidget *parent = nullptr);
    void setHtml(const QString &html);
    void setPlainText(const QString &text);
    void clear();
    // A negative weight uses the renderer's default for this family.
    void setTextFont(const QFont &font, int weight = -1);
    void setTextAlignment(Qt::Alignment alignment);
    // Minimum leading relative to the font. Zero keeps the source formatting.
    void setMinimumLineHeight(int percent);

    QFont textFont() const { return document.font(); }

    int textWeight() const { return weight; }

    void setMargins(const QMargins &value);
    // Layout waits until the page count or a paint needs it, so a panel can
    // set its text and font before it has its final size. The page is
    // clamped by that layout, so read pages() before relying on page().
    int pages() const;
    int contentHeight() const;
    // Balance the visible ink within a fitted page, including paragraph spacing.
    int balanceVerticalMargins();
    // The pager takes space from the text only if it needs multiple pages.
    void fitWithPager(const QRect &available, int pagerHeight, int textPosition = -1);
    // A single page takes only the height of its content and margins.
    void fitToContent(const QRect &available);

    int page() const { return current; }

    int pageStartPosition(int page = -1) const;

    void setPage(int number);
    QString wordAt(const QPoint &point) const;
    std::function<void(QString)> wordHeld;
    std::function<bool()> wordHoldAllowed;
    void cancelWordHold();
    QPair<int, int> wordSelection() const;
    void setWordSelection(QPair<int, int> range);

protected:
    void paintEvent(QPaintEvent *) override;
    void changeEvent(QEvent *event) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    mutable PrivateRichText document;
    int weight = -1;
    mutable int current = 0;
    mutable bool stale = true;
    mutable QSize layoutSize, fitSize;
    int fitPagerHeight = 0, fitHeight = 0;
    int minimumLineHeight = 0;
    QMargins margins;
    QString source;
    HoldTimer wordHold;
    QPoint holdOrigin;
    PrivateRichText::Word heldWord;
    QPair<int, int> selectedWord;
    PrivateRichText::Word wordHit(const QPoint &point) const;
    void selectHeldWord();
    QSize textSize(QSize size) const;
    void fitGeometry(const QRect &available, int pagerHeight);
    void ensureLayout() const;
};
} // namespace kobalt::ui
