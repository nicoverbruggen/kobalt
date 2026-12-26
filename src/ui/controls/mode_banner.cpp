#include "ui/controls/labels/interface_label.h"
#include "ui/style/private_text.h"
#include "mode_banner.h"

namespace kobalt::ui {
ModeBanner::ModeBanner(const QString &title, const QString &text, QWidget *parent,
                       Qt::Alignment alignment)
    : QWidget(parent), centered(alignment.testFlag(Qt::AlignHCenter))
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    heading = new kobalt::ui::InterfaceLabel(title, this);
    helper = new kobalt::ui::InterfaceLabel(text, this);
    for (auto *label : { heading, helper }) {
        label->setWordWrap(true);
        label->setAlignment((centered ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setFont(chromeFont(px(25)));
        const bool strong = label == heading;
        setLook(label,
                Look().transparent()
                        .inked(strong ? Tone::Paper : Tone::Pressed)
                        .typeface(Face::Chrome)
                        .size(px(25))
                        .strong(strong));
        label->ensurePolished();
        label->installEventFilter(this);
    }
}

QLabel *ModeBanner::titleLabel() const
{
    return heading;
}

void ModeBanner::setText(const QString &text)
{
    if (helper->text() == text) {
        return;
    }
    helper->setText(text);
    arrange();
    if (contentChanged) {
        contentChanged();
    }
}

int ModeBanner::preferredHeight(int width) const
{
    const int room = qMax(1, width - 2 * px(36));
    const int minimum = px(56) - int(metrics::chrome::heavyRule);
    if (fitsInline(room)) {
        return qMax(minimum,
                    qMax(heading->fontMetrics().height(), helper->fontMetrics().height())
                            + 2 * px(8));
    }
    return qMax(minimum,
                wrappedHeight(heading, room) + px(4) + wrappedHeight(helper, room) + 2 * px(8));
}

void ModeBanner::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::WindowText));
}

void ModeBanner::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

bool ModeBanner::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::FontChange) {
        arrange();
        if (contentChanged) {
            contentChanged();
        }
    }
    return QWidget::eventFilter(object, event);
}

int ModeBanner::titleWidth() const
{
    return interfaceTextWidth(heading->text(), heading->font());
}

bool ModeBanner::fitsInline(int room) const
{
    return titleWidth() + px(24) + interfaceTextWidth(helper->text(), helper->font()) <= room;
}

int ModeBanner::wrappedHeight(const QLabel *label, int room)
{
    return qMax(label->fontMetrics().height(), label->heightForWidth(room));
}

void ModeBanner::arrange()
{
    const int inset = px(36), room = qMax(1, width() - 2 * inset);
    if (fitsInline(room)) {
        const int title = titleWidth();
        const int text = centered ? interfaceTextWidth(helper->text(), helper->font())
                                  : room - title - px(24);
        const int left = centered ? (width() - title - px(24) - text) / 2 : inset;
        heading->setGeometry(left, 0, title, height());
        helper->setGeometry(left + title + px(24), 0, text, height());
    } else {
        const int title = wrappedHeight(heading, room);
        heading->setGeometry(inset, px(8), room, title);
        helper->setGeometry(inset, px(8) + title + px(4), room, wrappedHeight(helper, room));
    }
}
} // namespace kobalt::ui
