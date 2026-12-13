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
} // namespace kobalt::reader
