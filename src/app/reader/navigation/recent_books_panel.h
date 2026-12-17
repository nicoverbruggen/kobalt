#pragma once
#include "app/reader_window.h"
#include "ui/controls/panel.h"
#include <array>
class QPushButton;

namespace kobalt::reader {
class RecentBookButton;

class RecentBooksPanel final : public ui::Panel
{
public:
    explicit RecentBooksPanel(ReaderWindow *reader);
    void present(int top, int bottom);
    void place(int top, int bottom);
    std::function<void()> dismissed;

private:
    ReaderWindow *reader;
    ui::Panel *heading;
    QLabel *title, *message;
    QPushButton *closeButton;
    std::array<RecentBookButton *, 5> buttons;
    void load();
};
} // namespace kobalt::reader
