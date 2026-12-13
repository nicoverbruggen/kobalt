#pragma once
#include "ui/style/fonts.h"
#include "platform/api/reader_root.h"
#include "platform/api/reader_refresh.h"
#include "ui/controls/buttons/button.h"
#include "render/highlight_paint.h"
#include "ui/style/theme.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include <QEvent>
#include <QLabel>

namespace kobalt::ui {
class HighlightStyleSample : public Button
{
public:
    HighlightStyleSample(const QString &style, const QString &label, bool last, QWidget *parent);

    static int height();

    void setColor(const QString &key);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString style;
    QColor color = render::highlightTint("gray");
    bool last;
};
} // namespace kobalt::ui
