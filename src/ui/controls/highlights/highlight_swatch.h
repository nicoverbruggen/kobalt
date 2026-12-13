#pragma once
#include "ui/style/fonts.h"
#include "platform/api/reader_root.h"
#include "platform/api/reader_refresh.h"
#include "render/highlight_paint.h"
#include "ui/style/theme.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include <QAbstractButton>
#include <QEvent>
#include <QLabel>

namespace kobalt::ui {
// The swatch's name is its accessible name. The circles carry no labels, so
// that the popover stays small.
class HighlightSwatch : public QAbstractButton
{
public:
    HighlightSwatch(QString key, QString label, QWidget *parent);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString key;
};
} // namespace kobalt::ui
