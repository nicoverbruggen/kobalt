#pragma once
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/panel.h"
#include <QBoxLayout>
#include <QImage>
#include <QPointer>

namespace kobalt::ui {
class PagerBar;

// All centered notices share this card, including nonblocking feedback.
class PopupCard : public Panel
{
public:
    explicit PopupCard(QWidget *parent);

    QVBoxLayout *rows() const { return contentRows; }

    struct Heading
    {
        QLabel *title, *description;
    };

    Heading heading(const QString &title, const QString &description = {},
                    const QString &titleName = {}, const QString &descriptionName = {});
    QLabel *title(const QString &text, const QString &name = {});
    QLabel *message(const QString &text, const QString &name = {});
    QHBoxLayout *actions();
    void image(const QImage &image);
    void adaptiveActions(const QVector<ActionButton *> &buttons);
    void fitToWidth(int width);
    // A card taller than `height`, as on a phone in landscape, keeps its first
    // row and its actions and pages the rows between them. Call after
    // fitToWidth(); a card that fits shows every row again.
    void fitToHeight(int height, int fallbackWidth = 0);

protected:
    // A tap on the card's own padding, title or text stays on the card. It
    // does not reach the backdrop, which would close the pop-up.
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QVBoxLayout *contentRows;
    PagerBar *rowPager = nullptr;
    QVector<QVector<QWidget *>> rowPages;
    QVector<QPointer<QWidget>> pagedRows;
    int rowPage = 0;
    void showRowPage(int page);
    // The card joins list rows to headings and prose, including nested sections.
    void updateListDividers();
    QBoxLayout *actionRows = nullptr;
    QVector<ActionButton *> actionButtons;
    QLabel *artwork = nullptr;
    QImage artworkImage;
};
} // namespace kobalt::ui
