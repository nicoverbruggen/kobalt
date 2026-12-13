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
class Index;
struct Settings;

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
