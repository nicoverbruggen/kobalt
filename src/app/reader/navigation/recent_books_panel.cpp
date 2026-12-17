#include "recent_books_panel.h"
#include "app/library/book_pages.h"
#include "support/percentage_text.h"
#include "support/reading_density.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include <QPainter>
#include <QPointer>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
int titleSize(int width)
{
    return isNarrowWidth(width, ui::density()) ? ui::textPx(22) : ui::textPx(26);
}
} // namespace

class RecentBookButton final : public QPushButton
{
public:
    explicit RecentBookButton(QWidget *parent) : QPushButton(parent)
    {
        setFocusPolicy(Qt::NoFocus);
        hide();
    }

    ReaderWindow::RecentBook book;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto paper = palette().color(isDown() ? QPalette::Midlight : QPalette::Window);
        const auto ink = palette().color(QPalette::WindowText);
        painter.fillRect(rect(), paper);
        const int pad = qMin(int(ui::px(17)), width() / 12);
        const int label = titleSize(parentWidget()->width());
        const int small = qMin(label, int(ui::textPx(22)));
        const auto font = ui::interfaceFont(label);
        const int line = ui::interfaceLineHeight(font);
        const int meterHeight = ui::interfaceLineHeight(ui::interfaceFont(small));
        const int lines = qBound(1, (height() - meterHeight - 4 * pad) / (line * 2), 3);
        const int textHeight = line * lines;
        const int room = qMax(1, height() - meterHeight - textHeight - 4 * pad);
        const int w = qMin(qMin(width() - 2 * pad, int(ui::px(256))), room * 2 / 3);
        const QRect cover((width() - w) / 2, pad, w, w * 3 / 2);
        if (!book.cover.isNull()) {
            const auto scaled = book.cover.size().scaled(cover.size(), Qt::KeepAspectRatio);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(QRect(QPoint((width() - scaled.width()) / 2,
                                           cover.bottom() + 1 - scaled.height()),
                                    scaled),
                              book.cover);
        } else {
            library::Book entry;
            entry.title = book.title;
            library::BookPages::paintPlainCover(painter, cover, entry, ink, paper);
        }
        const int percent = qBound(0, book.finished ? 100 : book.percent, 100);
        const QRect meter(pad, height() - pad - meterHeight, width() - 2 * pad, meterHeight);
        painter.setPen(ink);
        painter.setFont(font);
        const bool centered = width() > ui::px(260);
        ui::drawWrappedInterfaceText(
                painter, QRect(pad, cover.bottom() + 1 + pad, meter.width(), textHeight),
                book.title, (centered ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignTop, lines);
        painter.setFont(ui::interfaceFont(small));
        const auto percentText = strings::localizedPercent(percent);
        const int length = ui::interfaceTextWidth(percentText, painter.font());
        ui::drawInterfaceText(painter, meter, percentText);
        const int start = meter.left() + length + ui::px(10);
        const int barWidth = meter.right() + 1 - start;
        const int barHeight = ui::px(13);
        const int edge = ui::metrics::control::border;
        if (barWidth > 2 * edge) {
            const QRect bar(start, meter.center().y() - barHeight / 2, barWidth, barHeight);
            ui::paintEdges(painter, bar,
                           ui::Edges(Qt::LeftEdge) | Qt::RightEdge | Qt::TopEdge | Qt::BottomEdge,
                           ink);
            painter.fillRect(bar.x() + edge, bar.y() + edge,
                             (bar.width() - 2 * edge) * percent / 100, bar.height() - 2 * edge,
                             ink);
        }
    }
};

RecentBooksPanel::RecentBooksPanel(ReaderWindow *parent)
    : ui::Panel(parent, Qt::BottomEdge), reader(parent)
{
    setObjectName("recentBooksPanel");
    setEdgeWidth(chrome::heavyRule);
    heading = new ui::Panel(this);
    heading->setDividers(Qt::BottomEdge);
    title = new ui::PageHeading(strings::get("reader.recent_books"), heading);
    title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText));
    auto *dismiss = new ui::CellButton(ui::ControlIcon::Close, heading);
    dismiss->setObjectName("recentBooksClose");
    dismiss->setRule(Qt::LeftEdge);
    dismiss->setAccessibleName(strings::get("reader.close_recent_books"));
    closeButton = dismiss;
    connect(dismiss, &QPushButton::clicked, this, [this] { dismissed(); });
    message = new ui::InterfaceLabel(this);
    message->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(message, ui::looks::font(chrome::labelText));
    int index = 0;
    for (auto &button : buttons) {
        button = new RecentBookButton(this);
        button->setObjectName(QStringLiteral("recentBook%1").arg(index++));
        connect(button, &QPushButton::clicked, this, [this, button] {
            if (!reader->openRecentBook(button->book.key)) {
                load();
                return;
            }
            // Wait for selection validation without accepting a second tap.
            for (auto *choice : buttons)
                choice->setEnabled(false);
        });
    }
}

void RecentBooksPanel::present(int top, int bottom)
{
    place(top, bottom);
    show();
    raise();
    load();
}

void RecentBooksPanel::load()
{
    for (auto *button : buttons) {
        button->hide();
        button->book = {};
    }
    message->setText(strings::get("reader.recent_loading"));
    message->show();
    reader->recentBookUnavailable = [guard = QPointer<RecentBooksPanel>(this)] {
        if (guard && guard->isVisible())
            guard->load();
    };
    reader->recentBooks([guard = QPointer<RecentBooksPanel>(this)](const auto &choices) {
        if (!guard || !guard->isVisible())
            return;
        guard->message->setText(strings::get("reader.recent_empty"));
        guard->message->setVisible(choices.isEmpty());
        for (int i = 0; i < qMin(int(choices.size()), int(guard->buttons.size())); ++i) {
            auto *button = guard->buttons[i];
            button->book = choices[i];
            button->setEnabled(true);
            button->setAccessibleName(button->book.title);
            button->show();
            button->update();
        }
    });
}

void RecentBooksPanel::place(int top, int bottom)
{
    const int width = reader->width();
    const int inset = chrome::inset;
    const int edge = chrome::heavyRule;
    const int header = chrome::actionHeight;
    const int side = qMin(inset / 2, width / 60);
    const int cell = (width - 2 * side) / int(buttons.size());
    const int pad = qMin(int(ui::px(17)), cell / 12);
    const int cover = qMin(int(ui::px(256)), cell - 2 * pad);
    const int line = ui::interfaceLineHeight(ui::interfaceFont(titleSize(width)));
    const int preferred = cover * 3 / 2 + 4 * (line + pad);
    const int body = qMax(1, qMin(preferred, bottom - top - header - edge));
    setGeometry(0, top, width, header + body + edge);
    heading->setGeometry(0, 0, width, header);
    title->setGeometry(inset, 0, width - inset - chrome::cellWidth,
                       header - int(ui::metrics::control::border));
    closeButton->setGeometry(width - chrome::cellWidth, 0, chrome::cellWidth,
                             header - int(ui::metrics::control::border));
    message->setGeometry(0, header, width, body);
    for (int i = 0; i < int(buttons.size()); ++i) {
        const int left = side + i * (width - 2 * side) / int(buttons.size());
        const int right = side + (i + 1) * (width - 2 * side) / int(buttons.size());
        buttons[i]->setGeometry(left, header, right - left, body);
    }
}
} // namespace kobalt::reader
