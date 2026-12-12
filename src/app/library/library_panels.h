#pragma once
#include "ui/controls/panels.h"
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
class Index;
struct Settings;

ui::Button *libraryActionButton(QWidget *parent, const QString &text, const char *name,
                                bool primary);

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

// The folders the library scans, with the controls to add, remove and rescan.
class FolderPage final : public ui::Panel
{
public:
    FolderPage(const Index &index, QWidget *parent);
    void refresh();
    std::function<void()> addRequested, rescanRequested;
    std::function<void(const Settings &)> settingsRequested;
    std::function<void(const QString &)> removeRequested;

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *event) override;

private:
    ui::CellButton *back;
    ui::DescribedOption *check;
    QPushButton *add, *rescan;
    const Index &index;
    QLabel *title, *description;
    ui::ListHeader *heading;
    QVector<ui::ListRow *> rows;
    QWidget *viewport, *content;
    ui::PagerBar *pager;
    int page = 0;
    void arrange();
};
} // namespace kobalt::library
