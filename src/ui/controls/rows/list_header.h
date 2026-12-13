#pragma once
#include "ui/style/look.h"
#include "ui/style/private_text.h"

namespace kobalt::ui {
class ListHeader : public QWidget
{
public:
    explicit ListHeader(QWidget *parent);
    void setCaptions(const QString &left, const QString &right = {});
    void setTrailingInset(int pixels);
    void setShaded(bool shaded);

    // PopupCard joins this to nearby list rows; other containers choose their own rule.
    void setTopDivider(bool shown)
    {
        topDivider = shown;
        update();
    }

    QLabel *leftLabel() const { return left; }

    QLabel *rightLabel() const { return right; }

    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    QLabel *left, *right;
    int trailingInset = 0;
    bool shaded = false, topDivider = false;
};
} // namespace kobalt::ui
