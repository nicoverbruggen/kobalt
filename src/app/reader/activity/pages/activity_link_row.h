#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"

namespace kobalt {
class LinkRow final : public ui::Button
{
public:
    LinkRow(QWidget *parent, const QString &name, const QString &label);

    void setCaption(const QString &text);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString title, caption;
};
} // namespace kobalt
