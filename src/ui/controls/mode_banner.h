#pragma once
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
// A mode title and instruction, independent of the page layout.
class ModeBanner : public QWidget
{
public:
    ModeBanner(const QString &title, const QString &text, QWidget *parent,
               Qt::Alignment alignment = Qt::AlignLeft);

    int preferredHeight(int width) const;

protected:
    void paintEvent(QPaintEvent *) override;

    void resizeEvent(QResizeEvent *event) override;

    bool eventFilter(QObject *object, QEvent *event) override;

private:
    const bool centered;
    QLabel *heading = nullptr, *helper = nullptr;

    int titleWidth() const;

    bool fitsInline(int room) const;

    static int wrappedHeight(const QLabel *label, int room);

    void arrange();
};
} // namespace kobalt::ui
