#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/labels/private_text_label.h"
#include "support/diagnostics.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/text.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/text_field.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "search_panel.h"
#include "reading/reading_progress.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QPainter>
#include <QtMath>
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include <QGridLayout>
#include <QIntValidator>
#include <algorithm>
#include <utility>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
ui::ControlIcon scopeIcon(SearchScope scope)
{
    switch (scope) {
    case SearchScope::Book:
        return ui::ControlIcon::Dictionary;
    case SearchScope::Chapter:
        return ui::ControlIcon::SearchChapter;
    case SearchScope::Before:
        return ui::ControlIcon::SearchBefore;
    case SearchScope::After:
        return ui::ControlIcon::SearchAfter;
    }
    return ui::ControlIcon::Dictionary;
}

class ScopeIcon : public QWidget
{
public:
    ScopeIcon(SearchScope scope, QWidget *parent) : QWidget(parent), glyph(scopeIcon(scope)) { }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::controlIcon(glyph, palette().color(QPalette::WindowText)).paint(&painter, rect());
    }

private:
    ui::ControlIcon glyph;
};

class PagePicker final : public ui::ChoiceModal
{
public:
    PagePicker(QWidget *parent, int page, int count)
        : ChoiceModal(parent,
                      { strings::get("search_panel.page_range").arg(count),
                        strings::get("search_panel.go_to_page"),
                        {} },
                      { strings::get("common.cancel"), "searchPageCancel" },
                      { strings::get("search_panel.go"), "searchPageGo" })
    {
        setObjectName("searchPageDialog");
        number = addPageKeypad("searchPage", QString::number(page));
        validator = new QIntValidator(1, count, number);
        number->setValidator(validator);
        connect(number, &QLineEdit::textChanged, this, [this] { updateGo(); });
    }

    void setPageCount(int count)
    {
        validator->setTop(count);
        descriptionLabel()->setText(strings::get("search_panel.page_range").arg(count));
        updateGo();
        fitCard();
    }

    QLineEdit *number;

private:
    QIntValidator *validator;

    void updateGo() { primaryButton()->setEnabled(number->hasAcceptableInput()); }
};
} // namespace

SearchPanel::SearchPanel(QWidget *parent, KeyboardFactory makeKeyboard)
    : ui::Panel(parent), keyboardFactory(std::move(makeKeyboard))
{
    setObjectName("search");
    back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    back->setObjectName("searchBack");
    back->setRule(Qt::RightEdge);
    back->setAccessibleName(strings::get("common.back"));
    query = new ui::TextField(this);
    query->setObjectName("searchQuery");
    query->setMaxLength(256);
    ui::setLook(query,
                ui::looks::font(chrome::queryText).unedged().padded(0).filled(ui::Tone::Paper));
    query->setTextMargins(chrome::inset - metrics::control::border, 0,
                          metrics::search::clearWidth + metrics::search::clearRight, 0);
    query->setClearButtonEnabled(false);
    clear = ui::makeButton(query, nullptr, "searchClear", {}, [this] {
        query->clear();
        restartSearch();
    });
    clear->setAccessibleName(strings::get("search_panel.clear_search"));
    ui::buttonIcon(clear, ui::ControlIcon::Close);
    clear->setIconSize(QSize(metrics::search::clearIcon, metrics::search::clearIcon));
    auto clearLook = ui::Look().bare().filled(ui::Tone::Paper);
    clearLook.pressed.fill = ui::Tone::Pressed;
    ui::setLook(clear, clearLook);
    clear->hide();
    connect(query, &QLineEdit::textChanged, this,
            [this](const QString &text) { clear->setVisible(!text.isEmpty()); });
    query->setAccessibleName(strings::get("reader.search_book"));
    query->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    submit = new ui::CellButton(ui::ControlIcon::Search, this, chrome::backIcon);
    submit->setObjectName("searchSubmit");
    submit->setRule(Qt::LeftEdge);
    submit->setAccessibleName(strings::get("search_panel.search"));
    connect(submit, &QPushButton::clicked, this, [this] { run(); });
    original =
            ui::makeCaptionButton(this, nullptr, "searchOriginal",
                                  strings::get("search_panel.return_to_original_position"), [this] {
                                      if (returnToStart) {
                                          activated = original;
                                          returnToStart();
                                      }
                                  });
    previous = ui::makeButton(this, nullptr, "searchPreviousResults",
                              strings::get("search_panel.show_previous_results"),
                              [this] { resumeResults(); });
    ui::setLook(previous, ui::looks::outlined().size(chrome::labelText));
    ui::buttonIcon(previous, ui::ControlIcon::Undo);
    previous->setIconSize(QSize(chrome::cellIcon, chrome::cellIcon));
    status = new ui::InterfaceLabel(strings::get("search_panel.search_this_book"), this);
    status->setObjectName("searchStatus");
    ui::captionLabel(status);
    status->hide();
    scopeStatus = new ui::InterfaceLabel(this);
    scopeStatus->setObjectName("searchScopeStatus");
    ui::captionLabel(scopeStatus);
    static_cast<ui::InterfaceLabel *>(scopeStatus)->setOpticalCentering(true);
    connect(query, &QLineEdit::returnPressed, this, [this] { run(); });
    connect(back, &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    pager = new ui::PagerBar(this, "search");
    pager->onTurn(this, [this](int direction) { visitPage(pager->turnTarget(direction)); });
    empty = new ui::InterfaceLabel(this);
    empty->setObjectName("searchEmpty");
    empty->setTextFormat(Qt::PlainText);
    empty->setWordWrap(true);
    empty->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(empty, ui::looks::font(chrome::labelText).transparent());
    hint = new ui::InterfaceLabel(this);
    hint->setObjectName("searchHint");
    hint->setTextFormat(Qt::PlainText);
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(hint, ui::looks::font(chrome::descriptionText).transparent().captionInk());
    original->setRule(Qt::TopEdge);
    original->setChevron(false);
    original->setIconVisible(true);
    ui::buttonIcon(original, ui::ControlIcon::Undo);
    originalLocation = new ui::InterfaceLabel(original);
    originalLocation->setObjectName("searchOriginalLocation");
    originalLocation->setAttribute(Qt::WA_TransparentForMouseEvents);
    originalLocation->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    originalLocation->setOpticalCentering(true);
    originalLocation->setSecondaryInk(true);
    ui::captionLabel(originalLocation);
    settingsButton = new ui::CellButton(ui::ControlIcon::SearchOptions, this, chrome::backIcon);
    settingsButton->setObjectName("searchOptions");
    settingsButton->setAccessibleName(strings::get("search_panel.options"));
    settingsButton->setRule(Qt::LeftEdge);
    settingsButton->setCheckable(true);
    connect(settingsButton, &QPushButton::clicked, this, [this] { chooseOptions(); });
    ui::setLook(original, ui::looks::font(chrome::labelText));
    scopeButton = new ui::CellButton(scopeIcon(searchScope), this, chrome::backIcon);
    scopeButton->setObjectName("searchScope");
    scopeButton->setAccessibleName(strings::get("search_panel.scope"));
    scopeButton->setRule(Qt::LeftEdge);
    connect(scopeButton, &QPushButton::clicked, this, [this] { chooseScope(); });
    pageJump = ui::makeButton(pager, nullptr, "searchPageJump", {}, [this] { choosePage(); });
    auto jumpLook = ui::looks::font(chrome::countText).unedged().padded(0).filled(ui::Tone::Paper);
    jumpLook.pressed.fill = ui::Tone::Pressed;
    ui::setLook(pageJump, jumpLook);
    pager->counter->setAttribute(Qt::WA_TransparentForMouseEvents);
    pager->counter->raise();
    updates.setSingleShot(true);
    updates.setInterval(2000);
    updates.setTimerType(Qt::PreciseTimer);
    connect(&updates, &QTimer::timeout, this, [this] { flush(); });
    hide();
}

QString SearchPanel::scopeLabel() const
{
    switch (searchScope) {
    case SearchScope::Chapter:
        return strings::get("search_panel.current_chapter");
    case SearchScope::Before:
        return strings::get("search_panel.up_to_here");
    case SearchScope::After:
        return strings::get("search_panel.after_here");
    case SearchScope::Book:
        return strings::get("search_panel.whole_book");
    }
    return {};
}

void SearchPanel::closePopup()
{
    if (!popup)
        return;
    popup->hide();
    popup->deleteLater();
    popup.clear();
}

void SearchPanel::restartSearch()
{
    closePopup();
    if (!query->text().trimmed().isEmpty())
        run();
    else {
        if (!submittedQuery.isEmpty()) {
            if (requested)
                requested({}, false);
            startNewQuery();
        }
        redraw();
        query->setFocus();
        keyboard->show();
    }
}

void SearchPanel::chooseOptions()
{
    closePopup();
    query->finishComposition();
    keyboard->hide();
    ui::clearQueryFocus(query);
    settingsButton->setChecked(searchOptions.matchCase || searchOptions.wholeWords);
    auto *dialog = new ui::ChoiceModal(this, { {}, strings::get("search_panel.options"), {} },
                                       { strings::get("common.cancel"), "searchOptionsCancel" },
                                       { strings::get("common.apply"), "searchOptionsApply" });
    popup = dialog;
    dialog->setObjectName("searchOptionsDialog");
    dialog->setGeometry(rect());
    const auto cancel = [this] {
        closePopup();
        if (query->text().isEmpty()) {
            query->setFocus();
            keyboard->show();
        }
    };
    dialog->dismissed = cancel;
    auto *card = dialog->card();
    const auto add = [card](const char *name, const char *key, bool checked, int index) {
        auto *option = new ui::DescribedOption(strings::get(key), {}, card);
        option->setObjectName(name);
        auto look = option->presentation();
        look.horizontalInset = chrome::inset;
        look.minimumRowHeight = chrome::listActionHeight;
        look.dividers = Qt::TopEdge;
        option->setPresentation(look);
        option->setChecked(checked);
        card->rows()->insertWidget(index, option);
        return option;
    };
    auto *whole = add("searchWholeWords", "search_panel.whole_words", searchOptions.wholeWords, 1);
    auto *match = add("searchMatchCase", "search_panel.match_case", searchOptions.matchCase, 2);
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, cancel);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, whole, match, cancel] {
        if (searchOptions.wholeWords == whole->isChecked()
            && searchOptions.matchCase == match->isChecked()) {
            cancel();
            return;
        }
        searchOptions.wholeWords = whole->isChecked();
        searchOptions.matchCase = match->isChecked();
        settingsButton->setChecked(searchOptions.matchCase || searchOptions.wholeWords);
        restartSearch();
    });
    dialog->show();
    dialog->raise();
}

void SearchPanel::chooseScope()
{
    closePopup();
    query->finishComposition();
    keyboard->hide();
    ui::clearQueryFocus(query);
    popup = new ui::ModalOverlay(this);
    popup->setObjectName("searchScopes");
    popup->setGeometry(rect());
    popup->setDimmed(true);
    popup->dismissed = [this] { closePopup(); };
    auto *card = popup->card();
    card->heading(strings::get("search_panel.scope"));
    auto *options = new ui::RadioList(card);
    options->setUniformRows(false);
    options->setMinimumRowHeight(chrome::listActionHeight);
    options->setTopDivider(true);
    const QVector<SearchScope> scopes = { SearchScope::Book, SearchScope::Chapter,
                                          SearchScope::Before, SearchScope::After };
    const char *keys[] = { "search_panel.whole_book", "search_panel.current_chapter",
                           "search_panel.up_to_here", "search_panel.after_here" };
    const int ids[] = { 3, 0, 1, 2 };
    int current = 0;
    for (int i = 0; i < scopes.size(); ++i) {
        auto *option = options->add(
                QString("searchScope%1").arg(ids[i]), strings::get(keys[i]),
                strings::get(qPrintable(QString::fromLatin1(keys[i]) + "_description")));
        auto *icon = new ScopeIcon(scopes[i], option);
        icon->setObjectName(QString("searchScopeIcon%1").arg(ids[i]));
        option->setPreview(icon, QSize(chrome::backIcon, chrome::backIcon));
        if (searchScope == scopes[i]) {
            options->setCurrent(i);
            current = i;
        }
    }
    options->chosen = [this, scopes](int index) {
        searchScope = scopes[index];
        restartSearch();
    };
    card->rows()->addWidget(options);
    const int cardWidth =
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance);
    options->setFixedHeight(options->heightForWidth(cardWidth - 4));
    card->fitToWidth(cardWidth);
    const int available = height() - 2 * metrics::notice::sideClearance;
    if (card->height() > available) {
        auto *pages = new ui::PagerBar(card, "searchScopes");
        card->rows()->addWidget(pages);
        const int room = qMax(
                1, available - (card->height() - options->height()) - int(chrome::actionHeight));
        QVector<int> starts{ 0 };
        int used = 0;
        for (int row = 0; row < scopes.size(); ++row) {
            const int rowHeight = options->rowHeight(row, cardWidth - 4);
            if (used && used + rowHeight > room) {
                starts.append(row);
                used = 0;
            }
            used += rowHeight;
        }
        auto page = std::make_shared<int>(0);
        for (int i = 0; i < starts.size(); ++i)
            if (starts[i] <= current)
                *page = i;
        const auto showPage = [this, options, pages, card, cardWidth, starts, room, page] {
            const int first = starts[*page];
            const int last =
                    *page + 1 < starts.size() ? starts[*page + 1] : options->options().size();
            options->showRows(first, last - first);
            options->setFixedHeight(room);
            pages->setPage(*page, starts.size());
            card->fitToWidth(cardWidth);
            popup->centerCard();
        };
        pages->onTurn(this, [pages, page, showPage](int direction) {
            *page = pages->turnTarget(direction);
            showPage();
        });
        showPage();
    }
    popup->centerCard();
    popup->show();
    popup->raise();
}

void SearchPanel::choosePage()
{
    if (resultPageCount <= 1)
        return;
    closePopup();
    keyboard->hide();
    ui::clearQueryFocus(query);
    auto *dialog = new PagePicker(this, resultPage + 1, resultPageCount);
    popup = dialog;
    dialog->setGeometry(rect());
    dialog->dismissed = [this] { closePopup(); };
    auto *number = dialog->number;
    const auto go = [this, number] {
        if (!number->hasAcceptableInput())
            return;
        const int page = qBound(0, number->text().toInt() - 1, resultPageCount - 1);
        closePopup();
        visitPage(page);
    };
    connect(dialog->primaryButton(), &QPushButton::clicked, this, go);
    connect(number, &QLineEdit::returnPressed, this, go);
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, [this] { closePopup(); });
    dialog->show();
    dialog->raise();
    number->setFocus();
}

QString SearchPanel::locationLabel(int page, const QString &printed) const
{
    return locationPageLabel(page, printed, pageLabel);
}

void SearchPanel::setOrigin(bool returnAvailable, int originalPage, const QString &printedPage)
{
    canReturn = returnAvailable;
    const auto label = locationLabel(originalPage, printedPage);
    const bool screen = useScreens && printedPage.isEmpty();
    originalLocation->setText(label.isEmpty() ? QString()
                                              : strings::get(screen ? "reader.screen_number"
                                                                    : "search_panel.page_number")
                                                        .arg(label));
}

void SearchPanel::startNewQuery()
{
    // Keep the existing hit list and first result until the next submission.
    // Only the editor and its controls need a separate state.
    if (!submittedQuery.isEmpty() && !hits.isEmpty())
        previousQuery = submittedQuery;
    updates.stop();
    clearDetails();
    query->clear();
    submittedQuery.clear();
    shownCount = rowHeight = 0;
    scanning = searched = false;
    status->setText(strings::get("search_panel.search_this_book"));
}

void SearchPanel::resumeResults()
{
    if (!previousQuery.isEmpty()) {
        submittedQuery = std::exchange(previousQuery, QString());
        searchScope = previousScope;
        searchOptions = previousOptions;
        settingsButton->setChecked(searchOptions.matchCase || searchOptions.wholeWords);
        searched = true;
        shownCount = hits.size();
        rowHeight = 0;
        status->setText(strings::get(complete ? "search_panel.search_complete"
                                              : "search_panel.search_stopped"));
    }
    query->setText(submittedQuery);
    ui::clearQueryFocus(query);
    keyboard->hide();
    QGuiApplication::inputMethod()->hide();
    redraw();
    if (!complete)
        run(true);
}

void SearchPanel::open(const QString &initialQuery, bool resume)
{
    if (!keyboard) {
        keyboard = keyboardFactory(this, query);
        Q_ASSERT(keyboard);
        keyboard->setSubmitText(strings::get("search_panel.search"));
        keyboard->submitted = [this] { run(); };
    }
    platform::readerRoot(this)->installEventFilter(this);
    if (!resume) {
        startNewQuery();
        searchScope = SearchScope::Book;
    }
    show();
    raise();
    if (resume) {
        resumeResults();
    } else if (!initialQuery.isEmpty() && fitsQuery(initialQuery)) {
        query->setText(initialQuery);
        run();
    } else {
        if (!initialQuery.isEmpty()) {
            // QLineEdit would truncate the passage even in the middle of a surrogate pair.
            auto prefix = initialQuery.left(query->maxLength());
            if (!prefix.isEmpty() && prefix.at(prefix.size() - 1).isHighSurrogate())
                prefix.chop(1);
            query->setText(prefix);
        }
        redraw();
        query->setFocus();
        keyboard->show();
    }
}

void SearchPanel::setExcerptFont(const QString &family)
{
    if (family == excerptFamily)
        return;
    excerptFamily = family;
    rowHeight = 0;
    invalidateRows();
}

void SearchPanel::setChapters(const QVector<ChapterLink> &links)
{
    bool same = links.size() == chapters.size();
    for (int i = 0; same && i < links.size(); ++i)
        same = links[i].page == chapters[i].page && links[i].title == chapters[i].title;
    if (same)
        return;
    chapters = links;
    invalidateRows();
}

void SearchPanel::refreshPagination(const QVector<ChapterLink> &links)
{
    setChapters(links);
    if (isVisible())
        redraw(true);
}

void SearchPanel::clearDetails()
{
    ++detailsEpoch;
    visibleFirst = -1;
    visibleCount = 0;
    visibleHits.clear();
    invalidateRows();
}

void SearchPanel::invalidateRows()
{
    for (auto &row : resultRows)
        row.renderedStart.clear();
}

QFont SearchPanel::excerptFont() const
{
    QFont font = excerptFamily.isEmpty() ? ui::interfaceFont() : QFont(excerptFamily);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setWeight(QFont::Normal);
    font.setItalic(false);
    font.setPixelSize(metrics::search::excerptText);
    return font;
}

QString SearchPanel::caption(const SearchHit &hit, const QString &label) const
{
    QString title = hit.chapter.simplified();
    if (title.isEmpty()) {
        // The chapter that starts last at or before the hit contains it.
        int start = -1;
        for (const auto &chapter : chapters)
            if (chapter.page >= 0 && chapter.page <= hit.page && chapter.page >= start
                && !chapter.title.trimmed().isEmpty()) {
                start = chapter.page;
                title = chapter.title.simplified();
            }
    }
    if (label.isEmpty())
        return title;
    const bool screen = useScreens && hit.printedPage.isEmpty();
    return title.isEmpty()
            ? strings::get(screen ? "reader.screen_number" : "search_panel.page_number").arg(label)
            : strings::get(screen ? "search_panel.screen_chapter" : "search_panel.page_chapter")
                      .arg(label, title);
}

void SearchPanel::visitPage(int page)
{
    restoreStart.clear();
    firstResult = page * pageSize;
    redraw();
}

void SearchPanel::rememberFirstResult()
{
    const auto first = hits.page(resultPage * pageSize, 1);
    if (restoreStart.isEmpty() && !first.isEmpty())
        restoreStart = first.first().start;
}

void SearchPanel::run(bool restorePage)
{
    closePopup();
    query->finishComposition();
    const auto text = query->text().trimmed();
    if (text.isEmpty())
        return;
    ui::clearQueryFocus(query);
    keyboard->hide();
    QGuiApplication::inputMethod()->hide();
    updates.stop();
    pendingStatus.clear();
    rowHeight = 0;
    previousQuery.clear();
    previousScope = searchScope;
    previousOptions = searchOptions;
    const bool changed = text != submittedQuery;
    submittedQuery = text;
    clearDetails();
    if (restorePage)
        rememberFirstResult();
    else
        restoreStart.clear();
    hits.clear();
    shownCount = firstResult = 0;
    if (diagnosticsActive())
        firstMatchTimer.start();
    else
        firstMatchTimer.invalidate();
    scanning = true;
    searched = true;
    complete = false;
    status->setText(strings::get("search_panel.searching"));
    redraw();
    if (requested)
        requested(text, changed);
}

void SearchPanel::append(const SearchBatch &batch)
{
    if (batch.reset) {
        closePopup();
        updates.stop();
        pendingStatus.clear();
        clearDetails();
        rememberFirstResult();
        hits.clear();
        shownCount = firstResult = 0;
    }
    const bool firstResults = hits.isEmpty() && !batch.hits.isEmpty();
    if (firstMatchTimer.isValid() && (firstResults || batch.done)) {
        diagnostic("search-first-batch",
                   { { "elapsed_ms", firstMatchTimer.nsecsElapsed() / 1e6 },
                     { "has_matches", firstResults } },
                   false);
        firstMatchTimer.invalidate();
    }
    bool restored = false;
    if (!restoreStart.isEmpty()) {
        const auto match =
                std::find_if(batch.hits.cbegin(), batch.hits.cend(),
                             [this](const auto &hit) { return hit.start == restoreStart; });
        if (match != batch.hits.cend()) {
            firstResult = hits.size() + int(match - batch.hits.cbegin());
            restoreStart.clear();
            restored = true;
        } else if (batch.done) {
            restoreStart.clear();
        }
    }
    scanning = !batch.done;
    hits.append(batch.hits);
    searched = true;
    complete = batch.done;
    pendingStatus = strings::get(batch.done ? (hits.isEmpty() ? "search_panel.no_matches_found"
                                                              : "search_panel.search_complete")
                                            : "search_panel.searching");
    const bool firstPageFilled = shownCount < pageSize && hits.size() >= pageSize;
    if (batch.reset || firstResults || firstPageFilled || restored || batch.done) {
        flush();
    } else if (!updates.isActive()) {
        updates.start();
    }
}

void SearchPanel::flush()
{
    updates.stop();
    shownCount = hits.size();
    status->setText(pendingStatus);
    redraw();
}

void SearchPanel::stop()
{
    platform::readerRoot(this)->removeEventFilter(this);
    clearDetails();
    closePopup();
    updates.stop();
    ui::clearQueryFocus(query);
    if (keyboard)
        keyboard->hide();
    QGuiApplication::inputMethod()->hide();
    if (scanning)
        status->setText(strings::get("search_panel.search_stopped"));
    scanning = false;
}

void SearchPanel::detach()
{
    pageLabel = {};
    requested = {};
    selected = {};
    detailsRequested = {};
    dismissed = {};
    returnToStart = {};
}

void SearchPanel::releaseBook()
{
    hide();
    detach();
    stop();
    keyboard.reset();
    previousQuery.clear();
    query->setText({});
    searchScope = SearchScope::Book;
    searchOptions = {};
    settingsButton->setChecked(false);
    submittedQuery.clear();
    pendingStatus.clear();
    restoreStart.clear();
    excerptFamily.clear();
    chapters.clear();
    hits.clear();
    searched = complete = canReturn = false;
    shownCount = firstResult = resultPage = rowHeight = 0;
    original->setCaption({});
    originalLocation->clear();
    status->setText(strings::get("search_panel.search_this_book"));
    // The result rows hold book text in both their labels and accessibility names.
    for (const auto &row : resultRows)
        delete row.button;
    resultRows.clear();
    empty->clear();
    hint->clear();
    scopeStatus->clear();
    scopeStatus->setAccessibleDescription({});
}

void SearchPanel::resizeEvent(QResizeEvent *)
{
    closePopup();
    redraw();
    if (keyboard)
        keyboard->place();
}

void SearchPanel::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                     palette().color(QPalette::WindowText));
    painter.fillRect(0, chrome::actionHeight + chrome::statusHeight - metrics::control::border,
                     width(), metrics::control::border, palette().color(QPalette::Mid));
}

int SearchPanel::layoutReturnRow()
{
    const auto location = originalLocation->text();
    const int locationWidth = ui::interfaceTextWidth(location, originalLocation->font());
    const int labelWidth = ui::interfaceTextWidth(original->text(), original->font());
    const int left = chrome::inset + chrome::cellIcon + ui::px(20);
    const int right = width() - chrome::inset;
    const bool inlineLocation = left + labelWidth + chrome::inset + locationWidth <= right;
    original->setCaption(inlineLocation ? QString() : location);
    originalLocation->setVisible(inlineLocation);
    if (inlineLocation)
        originalLocation->setGeometry(right - locationWidth, 0, locationWidth,
                                      metrics::list::oneLine);
    return inlineLocation ? metrics::list::oneLine : metrics::list::twoLines;
}

bool SearchPanel::eventFilter(QObject *object, QEvent *event)
{
    if (platform::RefreshHintChange::is(event, platform::RefreshHint::KeyboardBounds))
        layoutEmpty();
    return Panel::eventFilter(object, event);
}

void SearchPanel::layoutEmpty()
{
    if (shownCount || scanning) {
        empty->hide();
        hint->hide();
        previous->hide();
        return;
    }
    empty->setText(submittedQuery.isEmpty()
                           ? strings::get("search_panel.find_a_word_or_phrase")
                           : strings::get("search_panel.empty_query").arg(submittedQuery));
    hint->setText(submittedQuery.isEmpty() ? strings::get("search_panel.search_hint")
                                           : strings::get("search_panel.no_matches_hint"));
    auto *root = platform::readerRoot(this);
    const auto bounds = platform::keyboardBounds(root);
    const int top = chrome::actionHeight + chrome::statusHeight;
    const int bottom = bounds.isEmpty() ? height() : mapFrom(root, bounds.topLeft()).y();
    const int room = qMax(0, bottom - top);
    const int textWidth = qMax(1, width() - 2 * chrome::inset);
    const int titleHeight = empty->heightForWidth(textWidth);
    const int hintHeight = hint->heightForWidth(textWidth);
    const bool offerPrevious = !previousQuery.isEmpty();
    const int buttonHeight = offerPrevious ? qMin<int>(room, metrics::list::oneLine) : 0;
    const int gap = offerPrevious ? int(chrome::inset) : 0;
    const bool showTitle = titleHeight + gap + buttonHeight <= room;
    const bool showHint = titleHeight + chrome::textGap + hintHeight + gap + buttonHeight <= room;
    const int textHeight =
            (showTitle ? titleHeight : 0) + (showHint ? chrome::textGap + hintHeight : 0);
    const int y = top + (room - textHeight - (showTitle ? gap : 0) - buttonHeight) / 2;
    empty->setGeometry(chrome::inset, y, textWidth, titleHeight);
    hint->setGeometry(chrome::inset, y + titleHeight + chrome::textGap, textWidth, hintHeight);
    empty->setVisible(showTitle);
    hint->setVisible(showHint);
    if (offerPrevious) {
        const int buttonWidth = qMin(textWidth, previous->sizeHint().width() + ui::px(12));
        previous->setGeometry((width() - buttonWidth) / 2, y + textHeight + (showTitle ? gap : 0),
                              buttonWidth, buttonHeight);
    }
    previous->setVisible(offerPrevious);
}

void SearchPanel::redraw(bool refreshDetails)
{
    const int textWidth = qMax(1, width() - 2 * chrome::inset);
    const auto font = excerptFont();
    if (!rowHeight || measuredWidth != width()) {
        measuredWidth = width();
        // Room for two excerpt lines, or for a long bold match on its own.
        QStringList sample;
        for (int line = 0; line < metrics::search::excerptLines; ++line)
            sample.append("M");
        qreal lines =
                ui::excerptTextHeight(ui::searchExcerptBlock(sample.join("<br>")), font, textWidth);
        lines = qMax(lines,
                     ui::excerptTextHeight(ui::searchExcerptBlock("<b><u>"
                                                                  + submittedQuery.toHtmlEscaped()
                                                                  + "</u></b>"),
                                           font, textWidth));
        rowHeight = qMax(int(metrics::list::threeLines),
                         metrics::search::excerptTop + qCeil(lines) + metrics::search::rowBottom);
    }
    const bool returning = canReturn && shownCount > 0;
    const int scopeBottom = chrome::actionHeight + chrome::statusHeight;
    const auto matches =
            strings::get(shownCount == 1 ? "search_panel.match" : "search_panel.matches")
                    .arg(strings::count(shownCount));
    if (!searched) {
        scopeStatus->setText(strings::get("search_panel.now_searching").arg(scopeLabel()));
    } else if (searchScope == SearchScope::Before || searchScope == SearchScope::After) {
        scopeStatus->setText(strings::get(complete ? "search_panel.matches_by_page"
                                                   : "search_panel.matches_so_far_by_page")
                                     .arg(matches, scopeLabel().toLower()));
    } else {
        scopeStatus->setText(strings::get(complete ? "search_panel.matches_in_scope"
                                                   : "search_panel.matches_so_far_in_scope")
                                     .arg(matches, scopeLabel()));
    }
    scopeStatus->setAccessibleDescription(status->text());
    scopeStatus->setGeometry(chrome::inset, chrome::actionHeight, textWidth, chrome::statusHeight);
    const int listTop = scopeBottom;
    const int returnHeight = returning ? layoutReturnRow() : 0;
    const int listBottom = height() - chrome::actionHeight - returnHeight;
    const int available = qMax(1, listBottom - listTop);
    const int visibleRowHeight = qMin(rowHeight, available);
    pageSize = qMax(1, available / rowHeight);
    const int count = qMax(1, (shownCount + pageSize - 1) / pageSize);
    if (resultPageCount != count) {
        resultPageCount = count;
        if (auto *picker = dynamic_cast<PagePicker *>(popup.data()))
            picker->setPageCount(count);
    }
    resultPage = qBound(0, firstResult / pageSize, count - 1);
    const int cellHeight = chrome::actionHeight - chrome::heavyRule;
    back->setGeometry(0, 0, chrome::cellWidth, cellHeight);
    // On a phone, let the three actions share the space of two full toolbar cells.
    const int actionWidth = qBound<int>(2 * chrome::cellWidth / 3, width() / 9, chrome::cellWidth);
    const int queryWidth = qMax(1, width() - chrome::cellWidth - 3 * actionWidth);
    submit->setGeometry(width() - actionWidth, 0, actionWidth, cellHeight);
    query->setGeometry(chrome::cellWidth, 0, queryWidth, cellHeight);
    query->setPlaceholderText(strings::get(actionWidth < chrome::cellWidth
                                                   ? "search_panel.search"
                                                   : "search_panel.find_a_word_or_phrase"));
    clear->setGeometry(query->width() - metrics::search::clearWidth - metrics::search::clearRight,
                       0, metrics::search::clearWidth, query->height());
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    const int used = listTop
            + qMin(pageSize, qMax(0, shownCount - resultPage * pageSize)) * visibleRowHeight;
    const auto pageCaption = strings::get(complete ? "search_panel.result_pages"
                                                   : "search_panel.result_pages_so_far")
                                     .arg(resultPage + 1)
                                     .arg(count);
    pager->setPage(resultPage, count, pageCaption, true,
                   { chrome::inset, used, width() - 2 * chrome::inset, listBottom - used },
                   shownCount > 0);
    pageJump->setEnabled(count > 1);
    settingsButton->setGeometry(width() - 2 * actionWidth, 0, actionWidth, cellHeight);
    scopeButton->setGeometry(width() - 3 * actionWidth, 0, actionWidth, cellHeight);
    scopeButton->setGlyph(scopeIcon(searchScope));
    scopeButton->setAccessibleName(strings::get("search_panel.scope") + ": " + scopeLabel());
    pageJump->setGeometry(chrome::cellWidth, metrics::control::border,
                          qMax(1, width() - 2 * chrome::cellWidth),
                          pager->height() - metrics::control::border);
    pageJump->setAccessibleName(strings::get("search_panel.go_to_page") + ". " + pageCaption);
    original->setGeometry(0, listBottom, width(), returnHeight);
    original->setVisible(returning);
    layoutEmpty();
    const auto excerptLook = ui::Look()
                                     .transparent()
                                     .unedged()
                                     .typeface(ui::Face::Named, font.family())
                                     .size(metrics::search::excerptText)
                                     .strong(false);
    // The initial proxy resize can leave hidden rows with painting disabled.
    // Create each row when it has a match to show.
    const int firstVisible = resultPage * pageSize;
    const int countVisible = qMin(pageSize, shownCount - firstVisible);
    while (resultRows.size() < countVisible) {
        const int row = resultRows.size();
        auto *button = new ui::Button(this);
        // Results can arrive while the keyboard or scope picker is open.
        button->stackUnder(pager);
        auto *meta = new ui::PrivateTextLabel(button);
        ui::captionLabel(meta);
        meta->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *label = new ui::WholeLineLabel(button);
        resultRows.append(ResultRow{ button, meta, label, {}, {} });
        label->setWordWrap(true);
        label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        label->setTextFormat(Qt::RichText);
        auto rowLook =
                ui::Look()
                        .minimumHeight(0)
                        .padded(0)
                        .edged(QMargins(0, 0, 0, metrics::control::border), ui::Tone::Divider)
                        .filled(ui::Tone::Paper);
        rowLook.pressed.fill = ui::Tone::Pressed;
        ui::setLook(button, rowLook);
        connect(button, &QPushButton::clicked, this, [this, row] {
            if (row < visibleHits.size() && selected) {
                const auto hit = visibleHits[row];
                restoreStart.clear();
                firstResult = resultPage * pageSize;
                stop();
                activated = resultRows[row].button;
                selected(hit);
            }
        });
    }
    const bool pageChanged = visibleFirst != firstVisible || visibleCount != countVisible;
    if (isVisible() && (pageChanged || refreshDetails)) {
        if (pageChanged)
            clearDetails();
        else
            ++detailsEpoch; // Keep the visible excerpts until the exact labels arrive.
        visibleFirst = firstVisible;
        visibleCount = countVisible;
        const auto requestedHits = hits.page(firstVisible, countVisible);
        const bool needsDetails =
                std::any_of(requestedHits.cbegin(), requestedHits.cend(),
                            [](const SearchHit &hit) { return hit.text.isEmpty(); });
        if (countVisible && detailsRequested && needsDetails) {
            const auto epoch = detailsEpoch;
            QPointer<SearchPanel> guard(this);
            QElapsedTimer elapsed;
            if (diagnosticsActive())
                elapsed.start();
            else
                elapsed.invalidate(); // Qt 5.2 leaves a default timer uninitialized.
            detailsRequested(requestedHits, [guard, epoch, elapsed](QVector<SearchHit> resolved) {
                if (!guard || guard->detailsEpoch != epoch)
                    return;
                if (elapsed.isValid())
                    diagnostic("search-visible-details",
                               { { "elapsed_ms", elapsed.nsecsElapsed() / 1e6 },
                                 { "rows", int(resolved.size()) } },
                               false);
                guard->visibleHits = std::move(resolved);
                guard->invalidateRows();
                guard->redraw();
            });
        } else {
            visibleHits = requestedHits;
        }
    }
    for (int row = 0; row < resultRows.size(); ++row) {
        auto &result = resultRows[row];
        const int index = resultPage * pageSize + row;
        const bool visible = row < pageSize && index < shownCount;
        if (!visible) {
            result.button->hide();
            continue;
        }
        result.button->setObjectName(QString("searchResult%1").arg(index));
        result.button->setGeometry(0, listTop + row * visibleRowHeight, width(), visibleRowHeight);
        result.button->show();
        // An estimated page label can arrive before the excerpt, and a
        // resolved excerpt can be opened before its book page is known.
        const bool ready = row < visibleHits.size() && !visibleHits[row].text.isEmpty();
        result.button->setEnabled(ready);
        if (!ready) {
            result.metadata->clear();
            result.label->clear();
            result.button->setAccessibleName({});
            continue;
        }
        const auto &hit = visibleHits[row];
        result.metadata->setGeometry(chrome::inset, metrics::search::captionTop, textWidth,
                                     metrics::search::excerptTop - metrics::search::captionTop
                                             - chrome::textGap);
        result.label->setGeometry(chrome::inset, metrics::search::excerptTop, textWidth,
                                  visibleRowHeight - metrics::search::excerptTop
                                          - metrics::search::rowBottom);
        if (ui::ownLook(result.label).family != excerptLook.family)
            ui::setTreeLook(result.label, excerptLook);
        if (result.renderedStart == hit.start && result.renderedSize == result.label->size())
            continue;
        result.renderedStart = hit.start;
        result.renderedSize = result.label->size();
        const auto label = locationLabel(hit.page, hit.printedPage);
        result.metadata->setText(
                ui::elideInterfaceText(caption(hit, label), result.metadata->font(), textWidth));
        {
            DiagnosticOperation timing("search-excerpt-fit");
            result.label->setText(ui::fitSearchExcerpt(hit.before, hit.text, hit.after, font,
                                                       result.label->size()));
        }
        result.button->setAccessibleName(
                !label.isEmpty() || hit.chapter.isEmpty()
                        ? strings::get(useScreens && hit.printedPage.isEmpty()
                                               ? "search_panel.screen_detail"
                                               : "search_panel.page_detail")
                                  .arg(label)
                                  .arg(hit.text)
                        : strings::get("search_panel.chapter_detail")
                                  .arg(hit.chapter.simplified(), hit.text));
    }
}
} // namespace kobalt
