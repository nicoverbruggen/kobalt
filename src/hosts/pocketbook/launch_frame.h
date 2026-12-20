#pragma once
#include "support/strings.h"
#include "ui/controls/brand_icon.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include <QEvent>
#include <QPainter>
#include <QWidget>

namespace kobalt::pocketbook {
enum class LaunchFrame { Starting, Book, DarkBook };

inline void paintLaunchFrame(QPainter &painter, const QRect &bounds, LaunchFrame frame)
{
    namespace opening = ui::metrics::opening;
    const auto scale = qMin(bounds.width() / opening::referenceWidth,
                            bounds.height() / opening::referenceHeight);
    const bool dark = frame == LaunchFrame::DarkBook;
    painter.fillRect(bounds, dark ? Qt::black : Qt::white);
    ui::paintBrandSplash(painter, QRectF(bounds).center(), scale, dark ? Qt::white : Qt::black);
    if (frame != LaunchFrame::Starting)
        return;
    const int line = qRound(opening::hint.height() * scale);
    const QRect caption(0, bounds.height() - 2 * line - line / 2, bounds.width(), line);
    painter.setPen(Qt::black);
    painter.setFont(ui::captionFont(qMax(1, qRound(opening::hintText * scale))));
    ui::drawInterfaceText(painter, caption, strings::get("pocketbook.starting"), Qt::AlignCenter);
}

// Cover only the reading page. A finish prompt can already be open when
// the task returns from Home and must stay above the splash.
class ReplacementSplash final : public QWidget
{
public:
    explicit ReplacementSplash(QWidget *page) : QWidget(page)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setGeometry(page->rect());
        page->installEventFilter(this);
        show();
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Resize && object == parentWidget())
            setGeometry(parentWidget()->rect());
        return false;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        paintLaunchFrame(painter, rect(), frame());
    }

    LaunchFrame frame() const
    {
        return ui::darkTheme(parentWidget()) ? LaunchFrame::DarkBook : LaunchFrame::Book;
    }
};
} // namespace kobalt::pocketbook
