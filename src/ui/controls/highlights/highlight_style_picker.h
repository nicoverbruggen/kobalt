#pragma once
#include "ui/style/fonts.h"
#include "platform/api/reader_root.h"
#include "platform/api/reader_refresh.h"
#include "render/highlight_paint.h"
#include "ui/style/theme.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include <QEvent>
#include <QLabel>
#include <functional>

#include "highlight_style_sample.h"

namespace kobalt::ui {
class HighlightStylePicker : public QWidget
{
public:
    HighlightStylePicker(const QString &selected, std::function<void(QString)> changed,
                         QWidget *parent);

    void setSelectedStyle(const QString &selected);

    void setColor(const QString &color);

    void setError(const QString &message, const QString &selected);

private:
    QLabel *error = nullptr;
};
} // namespace kobalt::ui
