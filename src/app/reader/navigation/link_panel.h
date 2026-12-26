#pragma once
#include "app/reader/panels/reading_card.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/choice_modal.h"
#include "engine/links.h"
#include <QUrl>
#include <QScrollArea>
#include "ui/controls/paged_text.h"

namespace kobalt {
class LinkPanel : public ReadingCard
{
public:
    explicit LinkPanel(QWidget *parent);
    void setTextStyle(const QString &bookFamily, const QString &customFamily, int percent,
                      Qt::Alignment alignment, int weight = -1);
    void open(const LinkDetails &details, const QRect &reference, const QRect &readingArea = {});
    void dismiss();
    std::function<void()> dismissed;
    std::function<void(const QString &)> navigate;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QString destination;
    QRect reference, readingArea;
    bool vertical = false;
    ui::PagerBar *pages;
    QLabel *heading;
    ui::CellButton *close;
    ui::ActionButton *passage;
    bool lower = true;
    int rowTop() const;
    void relayoutCard() override;
    void arrange();
    void refresh();
};
} // namespace kobalt
