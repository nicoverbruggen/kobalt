#pragma once
#include <QWidget>

namespace kobalt::reader {
// Paper beside the tabs when Chapters or Bookmarks fills the screen.
class ZenViewBase final : public QWidget
{
public:
    explicit ZenViewBase(QWidget *parent);
    void place(QSize size, int end, QWidget *lowerEdge);

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::reader
