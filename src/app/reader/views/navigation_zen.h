#pragma once
#include <QWidget>

namespace kobalt::reader {
// The frame overlays the tabs. Attached tabs share the straight rule of
// the full-screen view above them. Otherwise the top corners are rounded.
class ZenFrame final : public QWidget
{
public:
    explicit ZenFrame(QWidget *parent);
    static int outset();
    bool setAttached(bool value);
    void paintBackground(QWidget &bar) const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool attached = false;
};

// Paper beside the tabs when Chapters or Bookmarks fills the screen.
class ZenViewBase final : public QWidget
{
public:
    explicit ZenViewBase(QWidget *parent);
    void place(QSize size, int end, QWidget *lowerEdge);

protected:
    void paintEvent(QPaintEvent *) override;
};

void paintZenToolbarRules(QPainter &painter, const QWidget &rules, int status, int zenWidth);
} // namespace kobalt::reader
