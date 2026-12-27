#include "ui/controls/rows/list_row.h"
#include "ui/controls/panel.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paging.h"
#include "word_list.h"
#include "word_layout_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "reading/reading_progress.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <climits>

namespace kobalt {
namespace chrome = ui::metrics::chrome;

static constexpr ui::TextPx largeWordText{ 38 };

class LargeWordRow final : public ui::ListRow
{
public:
    explicit LargeWordRow(QWidget *parent) : ui::ListRow(parent)
    {
        setFocusPolicy(Qt::TabFocus);
        setTitleLineCentered(true);
    }

    void setColumnDivider(bool visible)
    {
        columnDivider = visible;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ui::ListRow::paintEvent(event);
        QPainter painter(this);
        if (columnDivider)
            ui::paintEdges(painter, rect(), Qt::RightEdge, ui::dividerColor(this));
        if (hasFocus()) {
            const int inset = ui::metrics::list::lineInset;
            ui::paintEdges(painter, rect().adjusted(inset, inset, -inset, -inset),
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           palette().color(QPalette::WindowText));
        }
    }

private:
    bool columnDivider = false;
};

// Closes when the page it covers hides, so it never returns over another word.
class WordRemoval final : public ui::ChoiceModal
{
public:
    using ui::ChoiceModal::ChoiceModal;

private:
    void hideEvent(QHideEvent *event) override
    {
        ui::ChoiceModal::hideEvent(event);
        deleteLater();
    }
};

void confirmWordRemoval(QWidget *host, const SavedWord &word, std::function<void()> confirmed)
{
    auto *choice = new WordRemoval(host,
                                   { strings::get("words.remove_detail").arg(word.word),
                                     strings::get("words.remove_prompt"),
                                     {} },
                                   { strings::get("common.cancel"), "keepWord" },
                                   { strings::get("words.remove_confirm"), "confirmRemoveWord" });
    choice->setObjectName("removeWord");
    choice->setDimmed(true);
    choice->setGeometry(host->rect());
    ui::setTreeLook(choice->descriptionLabel(),
                    ui::looks::font(chrome::descriptionText).captionInk());
    QPointer<ui::ChoiceModal> guard(choice);
    auto *focused = host->focusWidget();
    const QPointer<QWidget> returnFocus = focused && focused->hasFocus() ? focused : nullptr;
    const auto finish = [guard, confirmed, returnFocus](bool remove) {
        if (!guard)
            return;
        guard->hide();
        if (remove)
            confirmed();
        else if (returnFocus && returnFocus->isVisible() && returnFocus->isEnabled())
            returnFocus->setFocus(Qt::TabFocusReason);
    };
    QObject::connect(choice->secondaryButton(), &QPushButton::clicked, choice,
                     [finish] { finish(false); });
    QObject::connect(choice->primaryButton(), &QPushButton::clicked, choice,
                     [finish] { finish(true); });
    choice->dismissed = [finish] { finish(false); };
    choice->show();
    choice->raise();
    if (returnFocus)
        choice->secondaryButton()->setFocus(Qt::TabFocusReason);
}

WordList::WordList(QWidget *parent, Scope scope) : ui::Panel(parent), scope(scope)
{
    setObjectName(scope == Scope::Book ? "wordList" : "myWords");
    if (scope == Scope::Library) {
        backButton = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
        backButton->setObjectName("myWordsBack");
        backButton->setRule(Qt::RightEdge);
        backButton->setAccessibleName(strings::get("library.back"));
        connect(backButton, &QPushButton::clicked, this, [this] {
            if (back)
                back();
        });
        title = new ui::InterfaceLabel(strings::get("words.title"), this);
        title->setTextFormat(Qt::PlainText);
        ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
        count = new ui::InterfaceLabel({}, this);
        count->setObjectName("myWordsCount");
        count->setTextFormat(Qt::PlainText);
        count->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        ui::setTreeLook(count, ui::looks::font(chrome::countText).transparent().captionInk());
        // The strip below the bar, as in the Library: the book filter on the
        // left and the sort on the right.
        sortButton = new ui::CellButton(ui::ControlIcon::Sort, this);
        sortButton->setObjectName("myWordsSort");
        sortButton->setAccessibleName(strings::get("marks.sort_title"));
        sortButton->setRule(ui::Edges(Qt::LeftEdge) | Qt::BottomEdge);
        ui::setLook(sortButton, ui::Look().minimumHeight(0));
        sortButton->setMinimumHeight(0);
        connect(sortButton, &QPushButton::clicked, this, [this] { openSort(); });
        layoutButton = new WordLayoutButton(this, "myWordsLayout");
        filter = new ui::CaptionDropdown(this);
        filter->setObjectName("wordsFilter");
        filter->setAccessibleName(strings::get("words.filter"));
        filter->setLabel(strings::get("words.filter"));
        connect(filter, &QPushButton::clicked, this, [this] { openFilter(); });
        connect(layoutButton, &QPushButton::clicked, this, [this] {
            closePopup();
            const bool enabled = !largeWords;
            setLargeWords(enabled);
            if (layoutRequested)
                layoutRequested(enabled);
        });
    }
    empty = new ui::InterfaceLabel(strings::get("words.empty"), this);
    empty->setObjectName("wordListEmpty");
    empty->setTextFormat(Qt::PlainText);
    empty->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(empty, ui::looks::font(chrome::labelText).transparent());
    emptyHint = new ui::InterfaceLabel(strings::get("words.empty_hint"), this);
    emptyHint->setTextFormat(Qt::PlainText);
    emptyHint->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    emptyHint->setWordWrap(true);
    ui::setTreeLook(emptyHint, ui::looks::font(chrome::descriptionText).captionInk().transparent());
    pager = new ui::PagerBar(this, scope == Scope::Book ? "words" : "myWords");
    pager->onTurn(this, [this](int direction) {
        cancelPendingSelection();
        page = pager->turnTarget(direction);
        redraw();
    });
    hide();
}

void WordList::showLoading()
{
    if (all.isEmpty()) {
        emptyStatus = strings::get("words.loading");
        redraw();
    }
}

void WordList::showLoadError()
{
    if (all.isEmpty()) {
        emptyStatus = strings::get("words.update_failed");
        redraw();
    }
}

void WordList::setWords(QVector<SavedWord> words, SavedWords *detailsSource)
{
    const bool changedList = all.size() != words.size();
    all = std::move(words);
    emptyStatus.clear();
    if (source != detailsSource)
        cancelPendingSelection();
    source = detailsSource;
    ++pageRequest;
    requestedKeys.clear();
    pageDetails.clear();
    // A filter for a book whose last word was removed falls back to every book.
    if (!book.isEmpty() && std::none_of(all.cbegin(), all.cend(), [this](const SavedWord &w) {
            return w.book == book;
        }))
        book.clear();
    if (changedList && isHidden())
        page = 0;
    filterItems();
    arrange();
    redraw();
}

QString WordList::locationLabel(const QString &position) const
{
    const auto printed = printedLabels.value(position);
    return screenLabel(locationPageLabel(pageOf(position), printed, pageLabel),
                       useScreens && printed.isEmpty());
}

void WordList::setPages(QHash<QString, int> value, QHash<QString, QString> labels)
{
    if (pages == value && printedLabels == labels)
        return;
    printedLabels = std::move(labels);
    pages = std::move(value);
    if (!needsPages())
        return;
    const auto previous = items;
    filterItems();
    if (largeWords
        && std::equal(items.cbegin(), items.cend(), previous.cbegin(),
                      [](const SavedWord &a, const SavedWord &b) { return a.word == b.word; }))
        return;
    arrange();
    redraw();
}

void WordList::setSortOrder(const QString &value)
{
    const QStringList valid = scope == Scope::Book
            ? QStringList{ "position", "newest", "oldest" }
            : QStringList{ "newest", "oldest", "alphabetical" };
    const auto next = valid.contains(value) ? value : valid.first();
    if (order == next)
        return;
    cancelPendingSelection();
    order = next;
    page = 0;
    filterItems();
    arrange();
    redraw();
}

void WordList::setGlossFont(const QString &family)
{
    if (glossFamily == family)
        return;
    glossFamily = family;
    redraw();
}

void WordList::setLargeWords(bool enabled)
{
    if (largeWords == enabled)
        return;
    cancelPendingSelection();
    requestedKeys.clear();
    largeWords = enabled;
    if (layoutButton)
        layoutButton->setLargeWords(enabled);
    arrange();
    redraw();
}

void WordList::setExcerptFont(const QString &family)
{
    if (excerptFamily == family)
        return;
    excerptFamily = family;
    arrange();
    redraw();
}

// Use the reading face for the word in both layouts.
QFont WordList::excerptFont(int pixels) const
{
    QFont font = excerptFamily.isEmpty() ? ui::interfaceFont() : QFont(excerptFamily);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setWeight(QFont::Normal);
    font.setItalic(false);
    font.setPixelSize(pixels);
    return font;
}

void WordList::filterItems()
{
    items.clear();
    pending = {};
    if (order == "alphabetical") {
        // The stored key can include text beyond the displayed word.
        pending.reserve(all.size());
        for (int i = 0; i < all.size(); ++i) {
            const auto &word = all.at(i);
            if (book.isEmpty() || word.book == book)
                pending.append({ SavedWord::key(word.word), i });
        }
        items.resize(pending.size());
        firstPending = 0;
        heap = Heap::None;
        return;
    }
    for (const auto &word : all)
        if (book.isEmpty() || word.book == book)
            items.append(word);
    std::stable_sort(items.begin(), items.end(), [&](const SavedWord &a, const SavedWord &b) {
        if (order == "position") {
            const int left = pages.value(a.position, -1), right = pages.value(b.position, -1);
            if (left != right)
                return (left < 0 ? INT_MAX : left) < (right < 0 ? INT_MAX : right);
            return a.lookedUp > b.lookedUp;
        }
        return order == "oldest" ? a.created < b.created : a.lookedUp > b.lookedUp;
    });
}

// A tap can wrap straight from the first page to the last. Take words from
// the nearer end, keeping the heap for the next page in that direction.
void WordList::orderPage(int first, int end)
{
    const int limit = firstPending + pending.size();
    if (end <= firstPending || first >= limit)
        return;
    const bool reverse = limit - first < end - firstPending;
    const auto direction = reverse ? Heap::Last : Heap::First;
    const auto later = [reverse](const PendingWord &a, const PendingWord &b) {
        const int cmp = QString::localeAwareCompare(a.key, b.key);
        if (cmp)
            return reverse ? cmp < 0 : cmp > 0;
        return reverse ? a.index < b.index : a.index > b.index;
    };
    if (direction != heap) {
        heap = direction;
        std::make_heap(pending.begin(), pending.end(), later);
    }
    const int take = qMin(int(pending.size()), reverse ? limit - first : end - firstPending);
    for (int i = 0; i < take; ++i) {
        const int target = reverse ? limit - 1 - i : firstPending++;
        std::pop_heap(pending.begin(), pending.end(), later);
        items[target] = all.at(pending.takeLast().index);
    }
}

int WordList::top() const
{
    return scope == Scope::Book ? 0 : int(chrome::actionHeight + chrome::toolStripHeight);
}

int WordList::columns() const
{
    return largeWords && width() / 2 >= ui::textPx(340) ? 2 : 1;
}

// The bookmark row: a caption, one line in the book's face and a caption below.
int WordList::rowHeight() const
{
    if (largeWords && !items.isEmpty())
        return qMax(int(ui::metrics::list::oneLine),
                    ui::interfaceLineHeight(excerptFont(largeWordText))
                            + 2 * int(ui::metrics::list::lineInset)
                            + int(ui::metrics::control::border));

    const auto font = excerptFont(ui::metrics::search::excerptText);
    const int textLineHeight = ui::needsPrivateText(QStringLiteral("Mg"), font)
            ? ui::measurePrivateTextLayout(QStringLiteral("Mg"), font).lineHeight
            : QFontMetrics(font).lineSpacing();
    const int lineHeight = qMax(
            ui::px(44),
            qMax(textLineHeight, ui::interfaceLineHeight(ui::interfaceFont(chrome::captionText))));
    return qMax(int(ui::metrics::list::threeLines),
                2 * int(ui::metrics::list::lineInset) + 3 * lineHeight + int(ui::px(4))
                        + int(ui::metrics::control::border));
}

void WordList::resizeEvent(QResizeEvent *)
{
    arrange();
    redraw();
}

void WordList::hideEvent(QHideEvent *event)
{
    cancelPendingSelection();
    closePopup();
    ui::Panel::hideEvent(event);
}

void WordList::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    if (scope == Scope::Library)
        painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                         palette().color(QPalette::WindowText));
    if (scope == Scope::Library)
        painter.fillRect(0, top() - ui::metrics::control::border, width(),
                         ui::metrics::control::border, ui::dividerColor(this));
    if (!blankGridCell.isEmpty())
        ui::paintEdges(painter, blankGridCell, Qt::BottomEdge, ui::dividerColor(this));
}

void WordList::arrange()
{
    if (scope == Scope::Library) {
        const int bar = chrome::actionHeight - chrome::heavyRule;
        backButton->setGeometry(0, 0, chrome::cellWidth, bar);
        const int countWidth =
                ui::interfaceTextWidth(count->text(), ui::interfaceFont(chrome::countText));
        const int titleLeft = chrome::cellWidth + chrome::inset,
                  countRight = width() - chrome::inset;
        count->setGeometry(countRight - countWidth, 0, countWidth, bar);
        title->setGeometry(titleLeft, 0,
                           qMax(1, countRight - countWidth - chrome::inset - titleLeft), bar);
        const int stripHeight = chrome::toolStripHeight;
        const int layoutLeft = width() - 2 * chrome::cellWidth;
        filter->setGeometry(0, chrome::actionHeight, qMax(1, layoutLeft),
                            stripHeight - ui::metrics::control::border);
        layoutButton->setGeometry(layoutLeft, chrome::actionHeight, chrome::cellWidth, stripHeight);
        sortButton->setGeometry(width() - chrome::cellWidth, chrome::actionHeight,
                                chrome::cellWidth, stripHeight);
    }
    const int first = pageStarts.value(page, 0), height = rowHeight();
    const int available = qMax(1, this->height() - top());
    const int across = columns();
    const int fits = qMax(1, available / height) * across;
    const int perPage = items.size() > fits
            ? qMax(1, (available - chrome::actionHeight) / height) * across
            : fits;
    pageStarts.clear();
    for (int i = 0; i < qMax(1, int(items.size())); i += perPage)
        pageStarts.append(i);
    page = 0;
    while (page + 1 < pageStarts.size() && pageStarts[page + 1] <= first)
        ++page;
    pager->setGeometry(0, this->height() - chrome::actionHeight, width(), chrome::actionHeight);
    empty->setGeometry(chrome::inset, top() + height / 2, qMax(1, width() - 2 * chrome::inset),
                       height / 2);
    emptyHint->setGeometry(2 * chrome::inset, top() + height, qMax(1, width() - 4 * chrome::inset),
                           height);
}

void WordList::readPage(int first, int count)
{
    if (!source)
        return;
    QVector<QPair<QString, QString>> keys;
    for (int i = first; i < first + count; ++i)
        keys.append(qMakePair(items[i].book, items[i].storedKey));
    if (keys == requestedKeys)
        return;
    requestedKeys = std::move(keys);
    pageDetails.clear();
    // Tests wait for the definitions of the shown page, as for a styling sample.
    setProperty("details_ready", false);
    const auto request = ++pageRequest;
    // The grid displays headwords only. A tap there reads just the selected row.
    if (!count || largeWords)
        return;
    QPointer<WordList> guard(this);
    source->loadDetails(items.mid(first, count),
                        [guard, request](bool ok, QVector<SavedWord> words) {
                            if (!guard || request != guard->pageRequest)
                                return;
                            if (!ok) {
                                guard->requestedKeys.clear();
                                return;
                            }
                            guard->pageDetails = std::move(words);
                            guard->setProperty("details_ready", true);
                            guard->redraw();
                        });
}

void WordList::redraw()
{
    if (scope == Scope::Library) {
        count->setVisible(emptyStatus.isEmpty());
        count->setText(all.size() == 1 ? strings::get("words.count_one")
                                       : strings::get("words.count").arg(all.size()));
        QString shown = strings::get("words.all_books");
        for (const auto &word : all)
            if (word.book == book) {
                shown = word.title.isEmpty() ? strings::get("words.untitled") : word.title;
                break;
            }
        filter->setCaption(ui::CaptionDropdown::Mode::Choices, shown, !all.isEmpty());
        sortButton->setEnabled(!all.isEmpty());
        arrange();
    }
    page = qBound(0, page, qMax(1, int(pageStarts.size())) - 1);
    const int first = pageStarts.value(page, 0);
    const int end = pageStarts.value(page + 1, items.size());
    if (!pending.isEmpty())
        orderPage(first, end);
    const int shown = end - first;
    readPage(first, shown);
    empty->setText(emptyStatus.isEmpty() ? strings::get("words.empty") : emptyStatus);
    empty->setVisible(items.isEmpty());
    emptyHint->setVisible(items.isEmpty() && emptyStatus.isEmpty());
    pager->setVisible(pageStarts.size() > 1);
    pager->setPage(page, qMax(1, int(pageStarts.size())), {}, true);
    const int height = rowHeight();
    const int across = columns();
    const int rowsBottom = top() + (shown + across - 1) / across * height;
    // Complete the last row without a button or a focus stop in the empty cell.
    const int middle = width() / 2;
    blankGridCell = across == 2 && shown % 2
            ? QRect(middle, rowsBottom - height, width() - middle, height)
            : QRect();
    pager->setBlankArea(
            { chrome::inset, rowsBottom, width() - 2 * chrome::inset, pager->y() - rowsBottom });
    if (largeWords) {
        for (auto *button : buttons)
            button->hide();
        for (auto *remove : removes)
            remove->hide();
        redrawLargeWords(first, shown, height);
        update();
        return;
    }
    for (auto *button : largeWordButtons)
        button->hide();
    while (buttons.size() < shown) {
        const int row = buttons.size();
        auto *button = new ui::ListRow(this);
        // A tap leaves the keyboard focus alone, as on a large word. See WordPage::open().
        button->setFocusPolicy(Qt::TabFocus);
        auto *remove = button->addAction({}, strings::get("words.remove"));
        remove->setParent(this);
        buttons.append(button);
        removes.append(remove);
        connect(button, &QPushButton::clicked, this, [this, row] { openWordAt(row); });
        connect(remove, &QPushButton::clicked, this, [this, row] {
            const int index = pageStarts.value(page, 0) + row;
            if (index >= items.size() || !removeRequested)
                return;
            cancelPendingSelection();
            const auto word = items[index];
            confirmWordRemoval(scope == Scope::Book && parentWidget() ? parentWidget() : this, word,
                               [this, word] {
                                   if (removeRequested)
                                       removeRequested(word);
                               });
        });
    }
    int numberWidth = 0;
    if (scope == Scope::Book)
        for (int i = first; i < first + shown; ++i)
            numberWidth = qMax(numberWidth,
                               ui::interfaceTextWidth(locationLabel(items[i].position),
                                                      ui::interfaceFont(chrome::captionText)));
    int y = top();
    // The book's face unless Settings chose a dictionary font, as in the sheet.
    QFont glossFont =
            glossFamily.isEmpty() ? ui::interfaceFont(chrome::descriptionText) : QFont(glossFamily);
    glossFont.setHintingPreference(QFont::PreferNoHinting);
    glossFont.setPixelSize(chrome::descriptionText);
    for (int row = 0; row < buttons.size(); ++row) {
        if (row >= shown) {
            buttons[row]->hide();
            removes[row]->hide();
            continue;
        }
        const int index = first + row;
        const auto &word = items[index];
        auto *item = buttons[row];
        item->setObjectName(QString(scope == Scope::Book ? "word%1" : "myWord%1").arg(index));
        removes[row]->setObjectName(
                QString(scope == Scope::Book ? "wordRemove%1" : "myWordRemove%1").arg(index));
        removes[row]->setAccessibleName(strings::get("words.remove"));
        item->setGeometry(0, y, width(), height);
        item->setActionIcon(ui::ControlIcon::Trash);
        item->setDetailFont(excerptFont(ui::metrics::search::excerptText));
        item->setMetadataFont(ui::interfaceFont(chrome::captionText));
        item->setCaptionFont(glossFont);
        // In the Library, the caption names the book; in a book, its chapter.
        item->setTitle(scope == Scope::Book ? word.chapter
                                            : (word.title.isEmpty() ? strings::get("words.untitled")
                                                                    : word.title));
        item->setTitlePixels(ui::px(24));
        item->setTitleGap(ui::px(4));
        item->titleLabel()->setAlignment(Qt::AlignLeft | Qt::AlignBottom);
        item->setDetailLines(1);
        item->setDetailHighlight(QString(), QColor(), ui::px(44));
        item->setDetail(word.word);
        // A word saved without a dictionary entry says so in place of its definition.
        if (source && row >= pageDetails.size()) {
            item->setCaption({});
        } else {
            const auto gloss = (source ? pageDetails[row] : word).gloss();
            item->setCaption(gloss.isEmpty() ? strings::get("words.no_entry") : gloss);
        }
        item->setAccessibleName(word.word);
        const auto label = scope == Scope::Book ? locationLabel(word.position) : QString();
        item->setAccessory(ui::ListRow::Caption{ label, numberWidth });
        item->show();
        removes[row]->show();
        y += height;
    }
    update();
}

void WordList::openWordAt(int offset)
{
    const int index = pageStarts.value(page, 0) + offset;
    if (index >= items.size() || !selected)
        return;
    const auto request = ++selectionRequest;
    if (!source) {
        selected(items[index]);
    } else if (!largeWords && offset < pageDetails.size()) {
        if (!pageDetails[offset].book.isEmpty())
            selected(pageDetails[offset]);
    } else {
        // A refresh can reorder or repaginate the list while this exact-key read is queued.
        const auto pageAtTap = pageRequest;
        QPointer<WordList> guard(this);
        source->loadDetails(
                { items[index] }, [guard, request, pageAtTap](bool ok, QVector<SavedWord> rows) {
                    if (!guard || !guard->isVisible() || request != guard->selectionRequest || !ok
                        || rows.isEmpty() || rows.first().book.isEmpty() || !guard->selected)
                        return;
                    const auto &word = rows.first();
                    if (guard->pageRequest != pageAtTap
                        && std::none_of(
                                guard->all.cbegin(), guard->all.cend(), [&](const SavedWord &item) {
                                    return (guard->book.isEmpty() || guard->book == item.book)
                                            && item.book == word.book
                                            && item.storedKey == word.storedKey;
                                }))
                        return;
                    guard->selected(word);
                });
    }
}

void WordList::redrawLargeWords(int first, int count, int height)
{
    while (largeWordButtons.size() < count) {
        const int offset = largeWordButtons.size();
        auto *button = new LargeWordRow(this);
        largeWordButtons.append(button);
        connect(button, &QPushButton::clicked, this, [this, offset] { openWordAt(offset); });
    }
    const int across = columns();
    const auto font = excerptFont(largeWordText);
    for (int offset = 0; offset < largeWordButtons.size(); ++offset) {
        auto *button = largeWordButtons[offset];
        if (offset >= count) {
            button->hide();
            button->setObjectName({});
            continue;
        }
        const int index = first + offset, column = offset % across;
        const int left = column * width() / across, right = (column + 1) * width() / across;
        const auto &word = items[index].word;
        button->setObjectName(
                QString(scope == Scope::Book ? "largeWord%1" : "myLargeWord%1").arg(index));
        button->setTitleFont(font);
        button->setTitle(word);
        button->setAccessibleName(word);
        button->setToolTip(word);
        button->setColumnDivider(across == 2 && column == 0);
        button->setGeometry(left, top() + offset / across * height, right - left, height);
        button->show();
    }
}

void WordList::closePopup()
{
    if (!popup)
        return;
    popup->hide();
    popup->deleteLater();
    popup.clear();
}

void WordList::openSort()
{
    cancelPendingSelection();
    closePopup();
    popup = new ui::ModalOverlay(this);
    popup->setObjectName("myWordsSortPopup");
    popup->setGeometry(rect());
    popup->setDimmed(true);
    popup->dismissed = [this] { closePopup(); };
    auto *card = popup->card();
    card->rows()->setContentsMargins(2, 2, 2, 2);
    card->rows()->setSpacing(0);
    card->rows()->addSpacing(ui::metrics::notice::cardMargins.top());
    auto *heading = card->title(strings::get("marks.sort_dialog_title"));
    heading->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    card->rows()->addSpacing(ui::metrics::notice::cardMargins.bottom());
    auto *options = new ui::RadioList(card);
    options->setMinimumRowHeight(chrome::listActionHeight);
    options->setTopDivider(true);
    const QStringList values{ "newest", "oldest", "alphabetical" };
    const QStringList keys{ "marks.sort_newest", "marks.sort_oldest", "words.sort_alphabetical" };
    for (int i = 0; i < values.size(); ++i) {
        options->add("myWordsSort_" + values[i], strings::get(keys[i].toLatin1().constData()),
                     strings::get((keys[i] + "_description").toLatin1().constData()));
        if (order == values[i])
            options->setCurrent(i);
    }
    options->chosen = [this, values](int index) {
        setSortOrder(values[index]);
        closePopup();
        if (sortRequested)
            sortRequested(order);
    };
    card->rows()->addWidget(options);
    const int cardWidth = qMin<int>(ui::metrics::notice::cardWidth,
                                    width() - 2 * ui::metrics::notice::sideClearance);
    options->setFixedHeight(options->heightForWidth(cardWidth - 4));
    card->fitToWidth(cardWidth);
    popup->centerCard();
    popup->show();
    popup->raise();
}

// Every book with saved words, most recent lookup first, after All books.
void WordList::openFilter()
{
    cancelPendingSelection();
    closePopup();
    QStringList keys{ QString() }, names{ strings::get("words.all_books") };
    QSet<QString> seen;
    for (const auto &word : all)
        if (!seen.contains(word.book)) {
            seen.insert(word.book);
            keys.append(word.book);
            names.append(word.title.isEmpty() ? strings::get("words.untitled") : word.title);
        }
    popup = new ui::ModalOverlay(this);
    popup->setObjectName("myWordsFilterPopup");
    popup->setGeometry(rect());
    popup->setDimmed(true);
    popup->dismissed = [this] { closePopup(); };
    auto *card = popup->card();
    card->rows()->setContentsMargins(2, 2, 2, 2);
    card->rows()->setSpacing(0);
    card->rows()->addSpacing(ui::metrics::notice::cardMargins.top());
    auto *heading = card->title(strings::get("words.filter"));
    heading->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    card->rows()->addSpacing(ui::metrics::notice::cardMargins.bottom());
    auto *options = new ui::RadioList(card);
    options->setMinimumRowHeight(chrome::listActionHeight);
    options->setTopDivider(true);
    for (int i = 0; i < names.size(); ++i) {
        options->add(QString("myWordsBook%1").arg(i), names[i]);
        if (keys[i] == book)
            options->setCurrent(i);
    }
    const int cardWidth = qMin<int>(ui::metrics::notice::cardWidth,
                                    width() - 2 * ui::metrics::notice::sideClearance);
    // A long list pages inside the card, below its title.
    const int rowsHeight = options->rowHeight(cardWidth - 4);
    const int room = height() - 4 * chrome::actionHeight;
    const int perPage = qMax(1, room / qMax(1, rowsHeight));
    auto *paging = new ui::PagerBar(card, "myWordsBooks");
    auto shownPage = std::make_shared<int>(qMax(0, int(keys.indexOf(book))) / perPage);
    const int pageCount = (int(names.size()) + perPage - 1) / perPage;
    const auto showPage = [options, paging, shownPage, perPage, pageCount, names, cardWidth] {
        const int first = *shownPage * perPage;
        options->showRows(first, qMin(perPage, int(names.size()) - first));
        options->setFixedHeight(qMin(perPage, int(names.size()) - first)
                                * options->rowHeight(cardWidth - 4));
        paging->setPage(*shownPage, pageCount);
    };
    connect(paging->previous, &QPushButton::clicked, card, [showPage, shownPage] {
        --*shownPage;
        showPage();
    });
    connect(paging->next, &QPushButton::clicked, card, [showPage, shownPage] {
        ++*shownPage;
        showPage();
    });
    options->chosen = [this, keys](int index) {
        book = keys.value(index);
        page = 0;
        closePopup();
        filterItems();
        arrange();
        redraw();
    };
    card->rows()->addWidget(options);
    card->rows()->addWidget(paging);
    paging->setVisible(pageCount > 1);
    showPage();
    card->fitToWidth(cardWidth);
    popup->centerCard();
    popup->show();
    popup->raise();
}
} // namespace kobalt
