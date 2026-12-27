#pragma once
#include "ui/controls/panel.h"
#include <QPointer>
#include <functional>

namespace kobalt {
namespace ui {
class CellButton;
class PagedText;
} // namespace ui

// Dictionary definitions and footnotes share the same reading-area card.
class ReadingCard : public ui::Panel
{
public:
    ReadingCard(QWidget *parent, const char *sizeButtonName);
    ~ReadingCard() override;
    static bool availableFor(QSize screen, int ppi);
    static QFont bodyFont(const QString &family, int percent);
    static int bodyLineHeight(int percent, bool customFont = false);
    static void setBodyFont(ui::PagedText &text, const QString &bookFamily,
                            const QString &customFamily, int percent, int weight);
    void setCardMode(bool available, bool preferExpanded);
    std::function<void(bool)> cardSizeChanged;

protected:
    bool placeCard(QRect area, const QRect &anchor, bool vertical, QSize minimum);
    void useSheet(Qt::Edge edge);

    bool showingCard() const { return card; }

    bool canResizeCard() const { return compactFits; }

    int cardBorder() const;
    void relayoutKeepingPlace();
    void turnTextPage(int direction);
    ui::CellButton *sizeButton;
    ui::PagedText *text = nullptr;
    int resizeTextPosition = -1;
    int retainedTextPosition = -1;
    bool expanded = true;

    virtual int fittedCardHeight(QSize limit) { return limit.height(); }

    virtual void relayoutCard() = 0;

    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    class Pointer;
    QPointer<Pointer> pointer;
    bool card = false;
    bool available = false;
    bool compactFits = false;
    void setCardExpanded(bool value);
};
} // namespace kobalt
