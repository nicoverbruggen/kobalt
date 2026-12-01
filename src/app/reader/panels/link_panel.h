#pragma once
#include "reading_card.h"
#include "ui/controls/buttons.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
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
                      Qt::Alignment alignment);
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
    ui::CaptionButton *passage;
    bool lower = true;
    int rowTop() const;
    void relayoutCard() override;
    void arrange();
    void refresh();
};

class WebsiteDialog : public ui::ChoiceModal
{
public:
    explicit WebsiteDialog(QWidget *parent);
    void open(const QString &target);
    std::function<bool()> browserAvailable;
    std::function<bool(const QUrl &)> openBrowser;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QString destination;
    QLabel *address, *error;
    QScrollArea *scroll = nullptr;
    QPushButton *confirm;
    void arrange();
};
} // namespace kobalt
