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

#include "highlight_swatch.h"

namespace kobalt::ui {
// Presentation only: the owner supplies selection and handles persistence.
class HighlightPalette : public QWidget
{
public:
    HighlightPalette(const QString &selected, std::function<void(QString)> changed,
                     QWidget *parent);

    static int compactHeight();

    void setError(const QString &message);

    ~HighlightPalette() override { retireRepairBounds(); }

    void setSelectedColor(const QString &selected);

private:
    QString selectedColor;
    QLabel *error = nullptr;

    void measureError();

    void retireRepairBounds();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

    void resizeEvent(QResizeEvent *event) override;

    void showEvent(QShowEvent *event) override;

    void hideEvent(QHideEvent *event) override;

public:
    void syncRepairBounds();
};
} // namespace kobalt::ui
