#pragma once
#include "app/reader_window.h"
#include "ui/controls/panel.h"
#include <QVector>
#include <QPointer>

namespace kobalt::reader {
class RecentBookButton;

class RecentBooksPanel final : public ui::Panel
{
public:
    explicit RecentBooksPanel(ReaderWindow *reader);
    static int capacity(int width);
    void present(int top, int bottom);
    void place(int top, int bottom);

    QWidget *confirmation() const { return prompt.data(); }

    void cancelRemoval();

private:
    ReaderWindow *reader;
    int bottomLimit = 0;
    QLabel *message;
    QVector<RecentBookButton *> buttons;
    int columns = 0;
    void ensureButtons(int count);
    QPointer<QWidget> prompt;
    void confirmRemoval(const ReaderWindow::RecentBook &book);
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void load();
};
} // namespace kobalt::reader
