#include "settings_search.h"
#include "controls/mode_row.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/paging.h"
#include "ui/controls/text_field.h"
#include "ui/controls/rows/list_header.h"
#include "ui/panel_timing.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QInputMethod>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <algorithm>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
QStringList words(const QString &text)
{
    static const QRegularExpression separator(QStringLiteral("[^\\p{L}\\p{N}]+"));
    // A user typing "wifi" should also find "Wi-Fi".
    return text.toCaseFolded().replace("wi-fi", "wifi").split(separator, qt::skipEmptyParts);
}

// Allow one missing, extra or mistyped letter, or two adjacent letters in
// reverse order. Short queries need a literal match to keep the list useful.
bool oneEdit(const QString &term, const QString &word)
{
    const int n = term.size(), m = word.size();
    if (n < 4 || qAbs(n - m) > 1)
        return false;
    int i = 0;
    while (i < n && i < m && term.at(i) == word.at(i))
        ++i;
    if (m != n)
        return term.mid(i + (n > m)) == word.mid(i + (m > n));
    return term.mid(i + 1) == word.mid(i + 1)
            || (i + 1 < n && term.at(i) == word.at(i + 1) && term.at(i + 1) == word.at(i)
                && term.mid(i + 2) == word.mid(i + 2));
}

int score(const QString &term, const QStringList &words)
{
    int best = 0;
    for (const auto &word : words) {
        if (word == term)
            return 4;
        if (word.startsWith(term))
            best = 3;
        else if (best < 2 && term.size() >= 2 && word.contains(term))
            best = 2;
        else if (!best && oneEdit(term, word))
            best = 1;
    }
    return best;
}

// Rows paint their own icons, labels, values and controls. Measure the actual
// empty columns once when the result opens, including wrapped and large text.
QRect widestGap(QWidget *row)
{
    const int inset = ui::px(6);
    const QRect inside = row->rect().adjusted(inset, inset, -inset, -inset);
    if (inside.isEmpty())
        return {};
    QImage image(row->size(), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    const QRgb paper = row->palette().color(QPalette::Window).rgb();
    image.fill(paper);
    row->render(&image);
    QVector<bool> occupied(image.width());
    for (int y = inside.top(); y <= inside.bottom(); ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = inside.left(); x <= inside.right(); ++x)
            if (pixels[x] != paper)
                occupied[x] = true;
    }
    QRect gap;
    int start = inside.left();
    for (int x = start; x <= inside.right() + 1; ++x) {
        if (x <= inside.right() && !occupied[x])
            continue;
        if (x - start > gap.width())
            gap = QRect(start, inside.top(), x - start, inside.height());
        start = x + 1;
    }
    return gap;
}

class SearchMark final : public QWidget
{
public:
    SearchMark(QWidget *panel, QWidget *row) : QWidget(panel), target(row)
    {
        setObjectName("settingsSearchMark");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        ui::setTreeLook(this, ui::Look().transparent());
        caption.setBold(true);
        labelHeight = ui::interfaceLineHeight(caption) + ui::px(22);
        const QRect bounds(row->mapTo(panel, QPoint()), row->size());
        const QRect gap = widestGap(row).translated(bounds.topLeft());
        const bool fits = gap.width() >= ui::px(72);
        head = fits ? qMin(ui::px(49), gap.width() / 2 - ui::px(8)) : ui::px(49);
        const int x = fits ? gap.center().x() : bounds.center().x();
        const int width = ui::interfaceTextWidth(label, caption) + ui::px(32);
        const int preferred = labelHeight + ui::px(16) + qMax(ui::px(120), bounds.height() / 2);
        // A crowded row gets a pointer just outside its edge. At the top of
        // a page the arrow points up and the caption moves below it.
        const int above = fits ? bounds.center().y() + 1 : bounds.top();
        const int below = panel->height() - (fits ? bounds.center().y() : bounds.bottom() + 1);
        up = above < preferred && below > above;
        const int height = qMin(preferred, up ? below : above);
        const int top = up ? panel->height() - below : above - height;
        const int left = qBound(0, x - width / 2, qMax(0, panel->width() - width));
        arrowX = x - left;
        setGeometry(left, top, width, height);
        show();
        qApp->installEventFilter(this);
    }

private:
    QPointer<QWidget> target;
    const QString label = strings::get("settings.search_marker").toUpper();
    QFont caption = ui::captionFont(ui::textPx(26));
    int labelHeight, arrowX, head;
    bool up;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        const auto type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::TouchBegin
            || type == QEvent::KeyPress || type == QEvent::Wheel
            || (watched == target
                && (type == QEvent::Hide || type == QEvent::Move || type == QEvent::Resize)))
            hide();
        return false;
    }

    void hideEvent(QHideEvent *) override { qApp->removeEventFilter(this); }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        // Nickel gives this transparent overlay a transparent Window color.
        const auto &colors = ui::themeColors(this);
        painter.setBrush(colors.ink);
        const QRect box(0, up ? height() - labelHeight : 0, width(), labelHeight);
        painter.drawRoundedRect(box, ui::px(8), ui::px(8));
        painter.setPen(colors.paper);
        painter.setFont(caption);
        ui::drawOpticalPrivateText(painter, box, label, Qt::AlignHCenter);
        painter.setPen(Qt::NoPen);
        painter.translate(arrowX, up ? 0 : height());
        if (up)
            painter.scale(1, -1);
        const int stem = qMin(ui::px(13), head / 3);
        const int start = labelHeight + ui::px(16) - height();
        const QPoint arrow[] = { { -stem, start }, { stem, start }, { stem, -head },
                                 { head, -head },  { 0, 0 },        { -head, -head },
                                 { -stem, -head } };
        painter.drawPolygon(arrow, 7);
    }
};
} // namespace

QWidget *SettingsSearch::markResult(QWidget *row)
{
    return new SearchMark(parentWidget(), row);
}

SettingsSearch::SettingsSearch(QWidget *parent, const KeyboardFactory &makeKeyboard,
                               const std::function<void(QWidget *)> &prepare)
    : ui::Panel(parent), prepare(prepare)
{
    setObjectName("settingsSearchPanel");
    hide();
    heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setEdgeWidth(chrome::heavyRule);
    auto *bar = new QHBoxLayout(heading);
    bar->setContentsMargins(0, 0, 0, chrome::heavyRule);
    bar->setSpacing(0);
    auto *back = new ui::CellButton(ui::ControlIcon::Back, heading, chrome::backIcon);
    back->setObjectName("settingsSearchBack");
    back->setAccessibleName(strings::get("common.back"));
    back->setRule(Qt::RightEdge);
    back->setFixedWidth(chrome::cellWidth);
    bar->addWidget(back);
    connect(back, &QPushButton::clicked, this, &SettingsSearch::dismiss);
    query = new ui::TextField(heading);
    query->setObjectName("settingsSearchQuery");
    query->setPlaceholderText(strings::get("settings.search"));
    query->setAccessibleName(query->placeholderText());
    query->setMaxLength(128);
    query->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    query->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    query->setTextMargins(chrome::inset - ui::metrics::control::border, 0, 0, 0);
    ui::setLook(query,
                ui::looks::font(chrome::queryText).unedged().padded(0).filled(ui::Tone::Paper));
    bar->addWidget(query, 1);
    clear = new ui::CellButton(ui::ControlIcon::Close, heading, ui::metrics::search::clearIcon);
    clear->setObjectName("settingsSearchClear");
    clear->setAccessibleName(strings::get("search_panel.clear_search"));
    clear->setFixedWidth(chrome::compactCellWidth);
    bar->addWidget(clear);
    connect(clear, &QPushButton::clicked, this, [this] {
        query->clear();
        keyboard->show();
    });
    auto *submit = new ui::CellButton(ui::ControlIcon::Search, heading, chrome::backIcon);
    submit->setObjectName("settingsSearchSubmit");
    submit->setAccessibleName(strings::get("search_panel.search"));
    submit->setRule(Qt::LeftEdge);
    submit->setFixedWidth(chrome::cellWidth);
    bar->addWidget(submit);
    const auto submitQuery = [this] {
        query->finishComposition();
        endEditing();
    };
    connect(submit, &QPushButton::clicked, this, submitQuery);
    connect(query, &QLineEdit::returnPressed, this, submitQuery);
    connect(query, &QLineEdit::textChanged, this, &SettingsSearch::filter);

    message = new ui::InterfaceLabel(this);
    message->setObjectName("settingsSearchMessage");
    message->setAlignment(Qt::AlignCenter);
    message->setWordWrap(true);
    ui::setTreeLook(message, ui::looks::font(chrome::labelText).transparent());
    pager = new ui::PagerBar(this, "settingsSearch");
    pager->onTurn(this, [this](int direction) {
        first = pager->turnTarget(direction) * perPage;
        arrange();
    });
    keyboard = makeKeyboard(this, query);
    keyboard->setSubmitText(strings::get("search_panel.search"));
    keyboard->submitted = submitQuery;
}

void SettingsSearch::addEntry(SettingsPage page, const QString &path, const QString &name,
                              const QString &title, const QString &description)
{
    entries.append({ page, name, title, path, words(title), words(description), words(path) });
}

void SettingsSearch::addPage(SettingsPage page, const QString &path, QWidget *content)
{
    // Use the row's label and description only. Captions can contain personal
    // values, including the account fields on the KOSync page.
    QString location = path;
    const auto add = [&](QAbstractButton *button) {
        if (!button || button->objectName().isEmpty() || !button->isVisibleTo(content)
            || button->text().isEmpty())
            return;
        addEntry(page, location, button->objectName(), button->text(),
                 button->accessibleDescription());
    };
    auto *layout = content->layout();
    for (int i = 0; i < layout->count(); ++i) {
        auto *item = layout->itemAt(i);
        auto *widget = item->widget();
        if (widget && widget->isHidden())
            continue;
        if (auto *header = dynamic_cast<ui::ListHeader *>(widget)) {
            location = path + QStringLiteral(" › ") + header->leftLabel()->text();
        } else if (auto *modes = dynamic_cast<ModeRow *>(widget)) {
            for (auto *cell : modes->findChildren<QCheckBox *>())
                add(cell);
        } else if (auto *row = item->layout()) {
            // The restore actions sit inside horizontal rows.
            for (int j = 0; j < row->count(); ++j)
                add(qobject_cast<QAbstractButton *>(row->itemAt(j)->widget()));
        } else {
            add(qobject_cast<QAbstractButton *>(widget));
        }
    }
}

void SettingsSearch::open(const QList<SettingsPage> &pages)
{
    pending = pages;
    ui::afterNextPaint(query, [this, current = generation] { indexNextPage(current); });
    platform::readerRoot(this)->installEventFilter(this);
    show();
    filter();
    query->setFocus();
    keyboard->show();
}

void SettingsSearch::indexNextPage(unsigned current)
{
    if (current != generation || pending.isEmpty())
        return;
    // Building a settings section creates and styles widgets. Stay on the GUI
    // thread, but let the keyboard handle input between sections.
    indexPage(pending.takeFirst());
    if (!pending.isEmpty()) {
        qt::invoke(this, [this, current] { indexNextPage(current); }, Qt::QueuedConnection);
    } else if (!query->text().isEmpty()) {
        filter();
    }
}

void SettingsSearch::endEditing()
{
    ui::clearQueryFocus(query);
    keyboard->hide();
    QGuiApplication::inputMethod()->hide();
}

void SettingsSearch::dismiss()
{
    ++generation;
    pending.clear();
    platform::readerRoot(this)->removeEventFilter(this);
    endEditing();
    hide();
    entries.clear();
    matches.clear();
    query->clear();
    closed();
}

void SettingsSearch::filter()
{
    clear->setVisible(!query->text().isEmpty());
    const auto terms = words(query->text());
    matches.clear();
    first = 0;
    message->setText(strings::get(terms.isEmpty()             ? "settings.search_hint"
                                          : pending.isEmpty() ? "search_panel.no_matches_found"
                                                              : "search_panel.searching"));
    if (!terms.isEmpty() && pending.isEmpty()) {
        QVector<int> scores(entries.size());
        for (int i = 0; i < entries.size(); ++i) {
            const auto &entry = entries[i];
            int total = 0;
            for (const auto &term : terms) {
                const int title = score(term, entry.titleWords);
                // An exact description beats a misspelled title. A section
                // name helps narrow a search but is a weaker match than either.
                const int description = score(term, entry.descriptionWords);
                int rank = qMax(title ? title + 5 : 0, description ? description + 3 : 0);
                if (!rank && score(term, entry.pathWords) >= 2)
                    rank = 1;
                if (!rank) {
                    total = 0;
                    break;
                }
                total += rank;
            }
            if (total) {
                matches.append(i);
                scores[i] = total + (terms == entry.titleWords ? 4 : 0);
            }
        }
        std::stable_sort(matches.begin(), matches.end(),
                         [&](int a, int b) { return scores[a] > scores[b]; });
    }
    arrange();
}

void SettingsSearch::resizeEvent(QResizeEvent *)
{
    keyboard->place();
    arrange();
}

bool SettingsSearch::eventFilter(QObject *object, QEvent *event)
{
    if (platform::RefreshHintChange::is(event, platform::RefreshHint::KeyboardBounds))
        arrange();
    return Panel::eventFilter(object, event);
}

void SettingsSearch::arrange()
{
    if (isHidden())
        return;
    auto *root = platform::readerRoot(this);
    const auto bounds = platform::keyboardBounds(root);
    const int bottom =
            bounds.isEmpty() ? height() : qMin(height(), mapFrom(root, bounds.topLeft()).y());
    const int top = chrome::actionHeight;
    heading->setGeometry(0, 0, width(), top);
    const int room = qMax(0, bottom - top);
    message->setGeometry(chrome::inset, top, width() - 2 * chrome::inset, room);
    message->setVisible(matches.isEmpty());
    // A landscape phone has just under one standard row above the pager
    // while typing. Trim the row padding so all results remain reachable.
    const bool paging = matches.size() > room / chrome::listActionHeight
            && room >= chrome::actionHeight + pager->height();
    const int rowHeight = paging ? qMin(int(chrome::listActionHeight), room - pager->height())
                                 : int(chrome::listActionHeight);
    perPage = qMax(1, (room - (paging ? pager->height() : 0)) / rowHeight);
    const int page = first / perPage;
    first = page * perPage;
    pager->setGeometry(0, bottom - pager->height(), width(), pager->height());
    pager->setPage(page, paging ? (matches.size() + perPage - 1) / perPage : 1);
    const int count = room < rowHeight ? 0 : qMin(perPage, int(matches.size()) - first);
    while (rows.size() < count) {
        const int index = rows.size();
        const auto name = QString("settingsSearchResult%1").arg(index).toUtf8();
        auto *row = ui::listAction(this, nullptr, name.constData(), {}, [this, index] {
            const auto entry = entries.at(matches.at(first + index));
            dismiss();
            selected(entry.page, entry.name);
        });
        if (prepare)
            prepare(row);
        rows.append(row);
    }
    for (int i = 0; i < rows.size(); ++i) {
        auto *row = rows[i];
        if (i < count) {
            const auto &entry = entries.at(matches.at(first + i));
            row->setFixedHeight(rowHeight);
            row->setGeometry(0, top + i * rowHeight, width(), rowHeight);
            row->setText(entry.title);
            row->setCaption(entry.path.toUpper());
            row->setAccessibleDescription(entry.path);
        }
        row->setVisible(i < count);
    }
}
} // namespace kobalt::reader
