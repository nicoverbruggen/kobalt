#pragma once
#include "ui/controls/panel.h"
#include <QPair>
#include <QVector>
#include <functional>

class QLabel;
class QVBoxLayout;

namespace kobalt::ui {
class CellButton;
class PagerBar;
} // namespace kobalt::ui

namespace kobalt::reader {
// The customization view fills the reader below the status bar. Short screens
// page between complete rows. Close returns to the Layout panel.
class HeaderFooterView final : public ui::Panel
{
public:
    explicit HeaderFooterView(QWidget *parent);

    QWidget *body() const { return content; }

    QVBoxLayout *rows() const { return contentRows; }

    // The title row and the rows' height at this width.
    int preferredHeight(int width) const;
    std::function<void()> closed;
    ui::CellButton *fontButton;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    ui::Panel *heading;
    ui::CellButton *close;
    QLabel *title;
    QWidget *content, *clip;
    QVBoxLayout *contentRows;
    ui::PagerBar *pager;
    QVector<QPair<int, int>> pages;
    int currentPage = 0;
    void showPage(int page);
    int headingHeight(int width) const;
};
} // namespace kobalt::reader
