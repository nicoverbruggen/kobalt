#pragma once
#include "render/ruled_lines.h"
#include <QAbstractButton>

namespace kobalt::reader {
// A gray for ruled lines, as one segment of a strip. The chosen one has a frame.
class ShadeSwatch final : public QAbstractButton
{
public:
    ShadeSwatch(render::RuledLines::Shade shade, const QString &name, QWidget *parent);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    render::RuledLines::Shade shade;
};
} // namespace kobalt::reader
