#pragma once
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/panel.h"
#include "reading/header_footer.h"
#include "app/reader/views/reading_page.h"
#include <QVector>
#include <array>
#include <functional>

namespace kobalt::ui {
class DescribedOption;
class ListHeader;
class RadioList;
class PagerBar;
class ModalOverlay;
} // namespace kobalt::ui
class QLabel;
class QVBoxLayout;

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
