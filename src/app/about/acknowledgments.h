#pragma once
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include <QFrame>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <functional>
#include "license_text.h"

namespace kobalt {
class Acknowledgments : public QFrame
{
public:
    explicit Acknowledgments(QWidget *parent);
    std::function<void()> finished;
    void open();
    // Return from a license to the projects, then to the owning About view.
    void goBack();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QJsonArray entries;
    ui::CellButton *back;
    ui::PagerBar *pager;
    QLabel *title, *section, *detail, *intro;
    QLabel *description, *version, *license, *url;
    class ProjectRow;
    QVector<ProjectRow *> rows;
    QVector<ui::ListHeader *> headings;
    // Each list page holds entry indexes; -1 marks a group heading before the next entry.
    QVector<QVector<int>> listPages;
    LicenseText *text;
    // listPage -1 asks redraw() for the page that holds listEntry, so rotation keeps the place.
    int entry = -1, listPage = 0, listEntry = 0, divider = 0;
    void select(int index);
    void turnPage(int direction);
    void redraw(bool paging = false);
};
} // namespace kobalt
