#include "recent_books_panel.h"
#include "app/library/book_pages.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/input/hold_timer.h"
#include "ui/input/input.h"
#include <QPainter>
#include <QPointer>
#include <QPushButton>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
int titleSize(int width)
{
    return isNarrowWidth(width, ui::density()) ? ui::textPx(25) : ui::textPx(30);
}
} // namespace

class RecentBookButton final : public QPushButton
{
public:
    explicit RecentBookButton(QWidget *parent) : QPushButton(parent)
    {
        setFocusPolicy(Qt::NoFocus);
        hold.setSingleShot(true);
        hold.setInterval(ui::metrics::input::longPressMilliseconds);
        connect(&hold, &QTimer::timeout, this, [this] { triggerHold(); });
        hide();
    }

    ReaderWindow::RecentBook book;
    QRect cover, caption;
    int lines = 0;
    std::function<void()> held;

private:
    ui::HoldTimer hold;
    QPoint origin;
    bool consumed = false;

    void triggerHold()
    {
        if (held && isDown() && isVisible() && isEnabled()) {
            consumed = true;
            setDown(false);
            held();
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        consumed = false;
        QPushButton::mousePressEvent(event);
        if (isDown() && held && event->button() == Qt::LeftButton) {
            origin = ui::mousePosition(event).toPoint();
            hold.start(event);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if ((ui::mousePosition(event).toPoint() - origin).manhattanLength() > ui::px(48)) {
            hold.stop();
            consumed = true;
            setDown(false);
        }
        if (!consumed)
            QPushButton::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (hold.finish(event)
            && (ui::mousePosition(event).toPoint() - origin).manhattanLength() <= ui::px(48))
            triggerHold();
        if (consumed) {
            event->accept();
            return;
        }
        QPushButton::mouseReleaseEvent(event);
    }

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::Hide || event->type() == QEvent::Leave
            || event->type() == QEvent::TouchCancel)
            hold.stop();
        return QPushButton::event(event);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto paper = palette().color(isDown() ? QPalette::Midlight : QPalette::Window);
        const auto ink = palette().color(QPalette::WindowText);
        painter.fillRect(rect(), paper);
        if (!book.cover.isNull()) {
            const auto scaled = book.cover.size().scaled(cover.size(), Qt::KeepAspectRatio);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            // Keep the spine and bottom edge in place even for a narrower thumbnail.
            painter.drawImage(QRect(cover.left(), cover.bottom() + 1 - scaled.height(),
                                    scaled.width(), scaled.height()),
                              book.cover);
        } else {
            library::Book entry;
            entry.title = book.title;
            library::BookPages::paintPlainCover(painter, cover, entry, ink, paper);
        }
        if (book.opensInNickel) {
            const int size = qMin(ui::px(48), cover.width() / 2);
            const int inset = size / 8;
            // Keep the title and the plain cover's outline clear.
            const QRect badge(cover.left() + inset, cover.bottom() + 1 - inset - size, size, size);
            painter.fillRect(badge, paper);
            painter.setPen(QPen(ink, ui::metrics::control::border));
            painter.drawRect(badge.adjusted(0, 0, -1, -1));
            ui::paintOpeningIcon(painter, ui::ControlIcon::Lock,
                                 badge.adjusted(inset, inset, -inset, -inset), ink);
        }
        painter.setPen(ink);
        painter.setFont(ui::brandFontForText(titleSize(parentWidget()->width()), book.title));
        ui::drawWrappedInterfaceText(painter, caption, book.title, Qt::AlignLeft | Qt::AlignTop,
                                     lines);
    }
};

RecentBooksPanel::RecentBooksPanel(ReaderWindow *parent)
    : ui::Panel(parent, Qt::BottomEdge), reader(parent)
{
    setObjectName("recentBooksPanel");
    setEdgeWidth(chrome::heavyRule);
    message = new ui::InterfaceLabel(this);
    message->setObjectName("recentBooksMessage");
    message->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(message, ui::looks::font(chrome::labelText));
}

void RecentBooksPanel::ensureButtons(int count)
{
    while (buttons.size() < count) {
        auto *button = new RecentBookButton(this);
        button->setObjectName(QStringLiteral("recentBook%1").arg(buttons.size()));
        buttons.append(button);
        if (reader->removeRecentBook)
            button->held = [this, button] { confirmRemoval(button->book); };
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

void RecentBooksPanel::confirmRemoval(const ReaderWindow::RecentBook &book)
{
    if (prompt || book.key.isEmpty())
        return;
    auto *choice =
            new ui::ChoiceModal(reader,
                                { strings::get("reader.recent_remove_detail").arg(book.title),
                                  strings::get("reader.recent_remove_prompt"),
                                  {} },
                                { strings::get("common.cancel"), "keepRecentBook" },
                                { strings::get("reader.recent_remove"), "removeRecentBook" });
    prompt = choice;
    choice->setObjectName("recentBookConfirmation");
    choice->setDimmed(true);
    choice->setGeometry(reader->rect());
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [this] { cancelRemoval(); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [this, key = book.key] {
        cancelRemoval();
        if (reader->removeRecentBook)
            reader->removeRecentBook(key);
        load();
    });
    choice->dismissed = [guard = QPointer<RecentBooksPanel>(this)] {
        if (guard)
            guard->cancelRemoval();
    };
    choice->show();
    choice->raise();
    choice->secondaryButton()->setFocus();
}

void RecentBooksPanel::cancelRemoval()
{
    if (prompt) {
        prompt->hide();
        prompt->deleteLater();
        prompt.clear();
    }
}

void RecentBooksPanel::paintEvent(QPaintEvent *event)
{
    Panel::paintEvent(event);
    if (!message->isHidden() || !columns || buttons.front()->isHidden())
        return;
    // Unused slots are decoration only. Keep them out of hit testing and focus order.
    QPainter painter(this);
    painter.setPen(QPen(palette().color(QPalette::Mid), ui::metrics::control::border, Qt::DotLine,
                        Qt::FlatCap));
    for (int i = 0; i < columns; ++i) {
        const auto *button = buttons[i];
        if (button->isHidden())
            painter.drawRect(button->cover.translated(button->pos()).adjusted(0, 0, -1, -1));
    }
}

void RecentBooksPanel::hideEvent(QHideEvent *event)
{
    cancelRemoval();
    Panel::hideEvent(event);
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
    message->hide();
    reader->recentBookUnavailable = [guard = QPointer<RecentBooksPanel>(this)] {
        if (guard && guard->isVisible())
            guard->load();
    };
    reader->recentBooks(columns, [guard = QPointer<RecentBooksPanel>(this)](const auto &choices) {
        if (!guard || !guard->isVisible())
            return;
        if (choices.isEmpty()) {
            guard->message->setText(strings::get("reader.recent_empty"));
            guard->message->show();
            return;
        }
        guard->message->hide();
        for (int i = 0; i < qMin(int(choices.size()), guard->columns); ++i) {
            auto *button = guard->buttons[i];
            button->book = choices[i];
            button->setEnabled(true);
            button->setAccessibleName(button->book.title);
            button->setAccessibleDescription(button->book.opensInNickel
                                                     ? strings::get("native_ui.read_with_nickel")
                                                     : QString());
            button->show();
            button->update();
        }
        guard->place(guard->y(), guard->bottomLimit);
    });
    // Cached results already showed the books. Only an outstanding request needs a message.
    if (buttons.front()->isHidden() && message->isHidden()) {
        message->setText(strings::get("reader.recent_loading"));
        message->show();
    }
}

int RecentBooksPanel::capacity(int width)
{
    // Allow about 17 mm per cover including the gutter, independent of pixel density.
    return qMax(1, width / ui::px(204));
}

void RecentBooksPanel::place(int top, int bottom)
{
    bottomLimit = bottom;
    if (prompt)
        prompt->setGeometry(reader->rect());
    const int width = reader->width();
    const int edge = chrome::heavyRule;
    const int count = capacity(width);
    const bool reload = isVisible() && columns != count;
    columns = count;
    ensureButtons(count);
    const int gap = qMin(int(ui::px(28)), width / 30);
    const int inset = qMin(int(chrome::inset), width / 30);
    const int titleGap = ui::px(10);
    const int available = qMax(1, bottom - top - edge - 2 * gap - titleGap);
    const int line = ui::interfaceLineHeight(ui::brandFont(titleSize(width)));
    const int lines = qBound(1, available / (3 * line), 3);
    // Size the row once, so rounding and font fallback cannot move individual covers.
    const int column = (width - 2 * inset - (count - 1) * gap) / count;
    const int cover =
            qMax(1, qMin(qMin(column, int(ui::px(256))), (available - lines * line) * 2 / 3));
    int textHeight = 0;
    for (int i = 0; i < count; ++i) {
        const auto &title = buttons[i]->book.title;
        if (!title.isEmpty()) {
            const auto font = ui::brandFontForText(titleSize(width), title);
            const int wrapped = ui::wrappedInterfaceTextHeight(title, font, cover, lines);
            textHeight = qMax(textHeight, qMin(wrapped, lines * ui::interfaceLineHeight(font)));
        }
    }
    textHeight = textHeight ? qMin(textHeight, available / 2) : lines * line;
    const int coverHeight = cover * 3 / 2;
    const int titleTop = gap + coverHeight + titleGap;
    const int preferred = titleTop + textHeight + gap * 3 / 4;
    // Join the navigation rule rather than exposing a sliver of a line of book text.
    const int limit = bottom - top;
    const bool attached = limit - preferred - edge < line;
    const int body = attached ? qMax(1, limit) : preferred;
    setEdges(attached ? ui::Edges{} : ui::Edges{ Qt::BottomEdge });
    setGeometry(0, top, width, body + (attached ? 0 : edge));
    message->setGeometry(0, 0, width, body);
    // Divide extra space evenly on wide or short screens. Keep the gaps tappable.
    const int side = qMax(inset, (width - count * cover) / (count + 1));
    const qreal step = count == 1 ? cover : qreal(width - 2 * side - cover) / (count - 1);
    const int padding = (int(step) - cover) / 2;
    for (int i = 0; i < count; ++i) {
        const int x = side + qRound(i * step);
        auto *button = buttons[i];
        button->cover = QRect(padding, gap, cover, coverHeight);
        button->caption = QRect(padding, titleTop, cover, textHeight);
        button->lines = lines;
        button->setGeometry(x - padding, 0, qRound((i + 1) * step) - qRound(i * step), body);
    }
    if (reload) {
        cancelRemoval();
        load();
    }
}
} // namespace kobalt::reader
