#pragma once
#include "ui/controls/buttons/dropdown_button.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/panel.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/paging.h"
#include <QStackedWidget>
#include <QVBoxLayout>

namespace kobalt::ui {
class InterfaceLabel;
}

#include "app/reader/settings/appearance_types.h"

namespace kobalt::reader {
// Measure only the selected page. When it does not fit the available reader
// area, it pages between complete rows, as the Header and footer sheet does.
class AppearanceSheet final : public ui::Panel
{
public:
    explicit AppearanceSheet(QWidget *parent);
    AppearanceLayout controls() const;
    // A full-width section above the Typography rows, under the sheet's top
    // rule: the Text presets bar. It stays in place when the rows page.
    void setTopSection(QWidget *section);
    int fitHeight(int width, int availableHeight);
    QStackedWidget *pages;
    QLabel *message;

private:
    QWidget *clip;
    QWidget *topSection = nullptr;
    ui::PagerBar *pager;
    // The top and bottom of each page of rows, in the selected page's coordinates.
    QVector<QPair<int, int>> rowPages;
    int rowPage = 0, pagedIndex = -1;
    void showRows(int page);
};
} // namespace kobalt::reader
