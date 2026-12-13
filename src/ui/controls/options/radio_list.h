#pragma once
#include "ui/style/theme.h"
#include "ui/style/font_preview.h"
#include "ui/style/private_text.h"
#include <QVector>
#include <functional>
#include "described_option.h"

namespace kobalt::ui {
// A pick-one list: a row per choice with a radio on the left, its label and
// an optional description or value. By default rows share one height, the
// tallest any row needs and at least the minimum; otherwise each row is as
// tall as it needs. Dividers sit between rows. A held row shows the pressed
// gray. Owners that page the list show a range of rows.
class RadioList : public QWidget
{
public:
    explicit RadioList(QWidget *parent);
    DescribedOption *add(const QString &name, const QString &label,
                         const QString &description = {});

    const QVector<DescribedOption *> &options() const { return rows; }

    void setCurrent(int index);
    void setMinimumRowHeight(int pixels);
    // PopupCard sets this from adjacent visible content; other containers choose their own rule.
    void setTopDivider(bool shown);
    // False lets each row take the height it needs.
    void setUniformRows(bool uniform);
    void setTwoColumns(bool enabled);
    int rowHeight(int width) const;
    int rowHeight(int index, int width) const;
    QVector<int> rowHeights(int width) const;
    // Shows the next count choices in row-major order.
    void showRows(int first, int count);
    // A left-out row stays in options() but is never shown and takes no
    // height, also inside the range of showRows().
    void setLeftOut(int index, bool leftOut);

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    std::function<void(int)> chosen;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    QVector<DescribedOption *> rows;
    QVector<bool> leftOut;
    int minimum = 0, first = 0, count = -1;
    bool topDivider = false, uniformRows = true, twoColumns = false;
    void arrange();
};
} // namespace kobalt::ui
