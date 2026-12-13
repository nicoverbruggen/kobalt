#pragma once
#include "ui/controls/panel.h"
#include <QVector>
#include <functional>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace kobalt::ui {
class Button;
class CaptionDropdown;
class CellButton;
class DescribedOption;
class ListHeader;
class ListRow;
class PagerBar;
class RadioList;
} // namespace kobalt::ui

namespace kobalt::library {
struct Settings;

// Sort and filter choices, dropped over the top of the books. A short screen
// puts each group in its own column, side by side.
class SortSheet final : public ui::Panel
{
public:
    // The host's settings must outlive the sheet. Read them again at selection time.
    SortSheet(const Settings &settings, QWidget *parent);
    void open();
    static void updateCaption(ui::CaptionDropdown &button, const Settings &settings, bool scanning,
                              int found);
    std::function<void(const Settings &)> chosen;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    const Settings &current;
    ui::RadioList *sorts, *filters, *covers;
    ui::Panel *columns[3];
    QVBoxLayout *columnRows[3];
    ui::ListHeader *coverHeading;
    QVector<QWidget *> groups;
    // Cover size applies only to the cover grid.
    void arrange(bool sideBySide, bool grid);
};
} // namespace kobalt::library
