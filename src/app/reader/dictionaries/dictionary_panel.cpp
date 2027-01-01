#include "ui/controls/paged_text.h"
#include "ui/controls/text.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/buttons/cell_button.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/text_field.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "dictionary_panel.h"
#include "support/reading_density.h"
#include "dictionaries/manager.h"
#include "settings/web_search.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include <QPainter>
#include <QRegularExpression>
#include <QGuiApplication>
#include <QInputMethod>
#include <QHideEvent>
#include <QTextDocumentFragment>
#include <QUrl>
#include <algorithm>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
QString attributionColor(const QWidget *widget)
{
    const auto ink = ui::themeColors(widget).ink;
    return QString("rgba(%1,%2,%3,128)").arg(ink.red()).arg(ink.green()).arg(ink.blue());
}

class SaveWordButton final : public ui::CellButton
{
public:
    explicit SaveWordButton(QWidget *parent) : CellButton(ui::ControlIcon::WordsAdd, parent)
    {
        setCheckable(true);
        setGrayPress(true);
        // An automatic save can finish between pressing Add and releasing it.
        connect(this, &QPushButton::pressed, this, [this] { target = !isChecked(); });
        connect(this, &QPushButton::toggled, this, [this](bool checked) {
            setGlyph(checked ? ui::ControlIcon::WordsSaved : ui::ControlIcon::WordsAdd);
        });
    }

protected:
    void nextCheckState() override { setChecked(target); }

    void paintEvent(QPaintEvent *) override { paintCell(false); }

private:
    bool target = false;
};

class EditLookupWord final : public QAbstractButton
{
public:
    explicit EditLookupWord(QWidget *parent) : QAbstractButton(parent)
    {
        setFocusPolicy(Qt::StrongFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const int icon = ui::px(29);
        ui::paintOpeningIcon(
                painter, ui::ControlIcon::EditHighlight,
                QRect(width() - chrome::inset - icon, (height() - icon) / 2, icon, icon),
                palette().color(QPalette::WindowText));
        if (hasFocus() || isDown())
            ui::paintEdges(painter, rect(), Qt::BottomEdge, palette().color(QPalette::WindowText));
    }
};

class DictionaryChoiceRow final : public ui::ListRow
{
public:
    DictionaryChoiceRow(QWidget *parent, bool columnDivider)
        : ui::ListRow(parent), columnDivider(columnDivider)
    {
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ui::ListRow::paintEvent(event);
        if (columnDivider) {
            QPainter painter(this);
            ui::paintEdges(painter, rect(), Qt::RightEdge, ui::dividerColor(this));
        }
    }

private:
    bool columnDivider;
};
} // namespace

DictionaryPanel::DictionaryPanel(QWidget *parent, KeyboardFactory makeKeyboard)
    : ReadingCard(parent, "dictionaryResize"), keyboardFactory(std::move(makeKeyboard))
{
    setEdgeWidth(chrome::heavyRule);
    setObjectName("dictionary");
    dictionary = new ui::CellButton(ui::ControlIcon::Dictionaries, this);
    dictionary->setObjectName("dictionarySelect");
    dictionary->setDropdownIndicator(true);
    dictionary->setRule(Qt::LeftEdge);
    headword = new ui::PrivateTextLabel(this);
    headword->setObjectName("dictionaryWord");
    headword->setTextFormat(Qt::PlainText);
    headword->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    headword->setAttribute(Qt::WA_TransparentForMouseEvents);
    editWord = new EditLookupWord(this);
    editWord->setObjectName("dictionaryEditWord");
    editWord->setAccessibleName(strings::get("dictionary_panel.edit_lookup"));
    editWord->stackUnder(headword);
    editWord->hide();
    connect(editWord, &QAbstractButton::clicked, this, [this] { editQuery(); });
    edit = new ui::CellButton(ui::ControlIcon::EditHighlight, this);
    edit->setObjectName("dictionaryEdit");
    edit->setRule(Qt::LeftEdge);
    edit->setAccessibleName(strings::get("dictionary_panel.edit_lookup"));
    edit->setEnabled(bool(keyboardFactory));
    connect(edit, &QPushButton::clicked, this, [this] { editQuery(); });
    query = new ui::TextField(this);
    query->setObjectName("dictionaryQuery");
    query->setMaxLength(256);
    query->setAccessibleName(strings::get("dictionary_panel.lookup_word"));
    query->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    query->setTextMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setLook(query,
                ui::looks::font(chrome::titleText).unedged().padded(0).filled(ui::Tone::Paper));
    query->hide();
    editHint = new ui::InterfaceLabel(strings::get("dictionary_panel.edit_hint"), this);
    editHint->setObjectName("dictionaryEditHint");
    editHint->setWordWrap(true);
    ui::setTreeLook(editHint, ui::looks::font(chrome::descriptionText).transparent().captionInk());
    editHint->hide();
    submit = new ui::CellButton(ui::ControlIcon::Check, this);
    submit->setObjectName("dictionarySubmit");
    submit->setRule(Qt::LeftEdge);
    submit->setAccessibleName(strings::get("dictionary_panel.update_lookup"));
    submit->hide();
    connect(submit, &QPushButton::clicked, this, [this] { submitQuery(); });
    connect(query, &QLineEdit::returnPressed, this, [this] { submitQuery(); });
    const auto updateSubmit = [this] {
        submit->setEnabled(!query->shownText().simplified().isEmpty());
    };
    connect(query, &QLineEdit::textChanged, this, updateSubmit);
    connect(query, &ui::TextField::compositionChanged, this, updateSubmit);
    connect(dictionary, &QPushButton::clicked, this, [this] {
        text->cancelWordHold();
        if (dropdown->isVisible()) {
            closeChoices();
        } else {
            // Lay out the full card before building the rows for the selected dictionary.
            optionsPage = -1;
            dropdown->show();
            if (showingCard())
                relayoutKeepingPlace();
            redrawChoices();
            dropdown->raise();
            refresh();
        }
    });
    dictionary->setAccessibleName(strings::get("dictionary_panel.choose_dictionary"));
    back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    back->setObjectName("dictionaryBack");
    back->setRule(Qt::RightEdge);
    back->setAccessibleName(strings::get("common.back"));
    connect(back, &QPushButton::clicked, this, [this] {
        if (backRequested)
            backRequested();
    });
    back->hide();
    close = new ui::CellButton(ui::ControlIcon::Close, this);
    close->setObjectName("dictionaryClose");
    close->setRule(Qt::LeftEdge);
    close->setAccessibleName(strings::get("dictionary_panel.close_definition"));
    connect(close, &QPushButton::clicked, this, [this] {
        if (editing)
            finishEditing();
        else if (dismissed)
            dismissed();
    });
    search = new ui::CellButton(ui::ControlIcon::Search, this);
    search->setObjectName("dictionarySearch");
    search->setAccessibleName(strings::get("dictionary_panel.search_in_book"));
    search->setRule(Qt::LeftEdge);
    connect(search, &QPushButton::clicked, this, [this] {
        if (searchRequested && !word.isEmpty())
            searchRequested(word);
    });
    save = new SaveWordButton(this);
    save->setObjectName("dictionarySave");
    save->setRule(Qt::LeftEdge);
    save->hide();
    connect(save, &QPushButton::clicked, this, [this](bool checked) {
        if (checked == saved)
            return;
        if (saveToggled)
            saveToggled(checked);
        else
            save->setChecked(saved);
    });
    actions = new ui::CellButton(ui::ControlIcon::More, this);
    actions->setObjectName("dictionaryActions");
    actions->setRule(Qt::LeftEdge);
    actions->setAccessibleName(strings::get("dictionary_panel.actions"));
    actions->hide();
    connect(actions, &QPushButton::clicked, this, [this] { openActions(); });
    text = new ui::PagedText(this);
    text->setObjectName("dictionaryDefinition");
    text->setTextFont(ui::interfaceFont(chrome::labelText));
    text->wordHoldAllowed = [this] {
        return hasDefinition && !editing && !dropdown->isVisible() && !actionMenu
                && nestedRequested;
    };
    text->wordHeld = [this](const QString &value) { nestedRequested(value); };
    pages = new ui::PagerBar(this, "dictionary");
    pages->counter->setObjectName("dictionaryPages");
    connect(pages->previous, &QPushButton::clicked, this, [this] {
        turnTextPage(-1);
        refresh();
    });
    connect(pages->next, &QPushButton::clicked, this, [this] {
        turnTextPage(1);
        refresh();
    });
    // An ink rule closes the list over the definition.
    dropdown = new ui::Panel(this, Qt::BottomEdge);
    dropdown->setObjectName("dictionaryChoices");
    choicesPaging = new ui::PagerBar(dropdown, "dictionaryChoices");
    choicesPaging->counter->setObjectName("dictionaryChoicesPages");
    choicesPaging->onTurn(this, [this](int direction) {
        optionsPage = choicesPaging->turnTarget(direction);
        redrawChoices();
    });
    dropdown->hide();
    hide();
}

int DictionaryPanel::rowTop() const
{
    return showingCard() ? cardBorder() : lower ? int(chrome::heavyRule) : 0;
}

int DictionaryPanel::contentBottom() const
{
    return height() - (showingCard() ? cardBorder() : lower ? 0 : int(chrome::heavyRule));
}

void DictionaryPanel::reposition(const QRect &selection, const QRect &readingArea, bool vertical)
{
    this->selection = selection;
    this->readingArea = readingArea;
    this->vertical = vertical;
    relayoutKeepingPlace();
}

void DictionaryPanel::closeChoices()
{
    dropdown->hide();
    if (showingCard())
        relayoutKeepingPlace();
    else
        refresh();
}

int DictionaryPanel::fittedCardHeight(QSize limit)
{
    // Use the full card for the dictionary list and paged definitions.
    if (!dropdown->isHidden())
        return limit.height();
    const int edge = metrics::control::border;
    const int top = edge + chrome::actionHeight + metrics::control::border;
    updateDefinition(limit.width());
    const int available = limit.height() - top - edge;
    text->fitWithPager({ edge, top, limit.width() - 2 * edge, available }, chrome::actionHeight,
                       resizeTextPosition);
    return text->pages() == 1 ? top + qMin(available, text->balanceVerticalMargins()) + edge
                              : limit.height();
}

void DictionaryPanel::relayoutCard()
{
    text->setMargins(QMargins(chrome::inset, chrome::blockTop, chrome::inset, chrome::blockTop));
    const int minimumHeight = 2 * chrome::actionHeight + 2 * chrome::blockTop
            + 2 * ui::interfaceLineHeight(text->textFont());
    const int minimumWidth = ui::px(530) + (canGoBack ? int(chrome::compactCellWidth) : 0);
    if (!editing && placeCard(readingArea, selection, vertical, { minimumWidth, minimumHeight })) {
        arrange();
        return;
    }
    const auto size = parentWidget()->size();
    int h = size.height() * metrics::lookup::heightPercent / 100;
    // A short screen leaves the usual share too little room for a definition.
    // The sheet grows into the half without the word, but never over it.
    if (!editing && isShortHeight(size.height(), ui::density())) {
        const bool below = selection.center().y() < size.height() / 2;
        const int room = below ? size.height() - selection.bottom() - 1 : selection.top();
        h = qBound(h, room - int(metrics::lookup::moveTolerance),
                   size.height() * metrics::lookup::shortHeightPercent / 100);
    }
    if (editing) {
        const auto keyboardBounds = platform::keyboardBounds(platform::readerRoot(parentWidget()));
        if (!keyboardBounds.isEmpty()) {
            const int keyboardTop =
                    parentWidget()->mapFrom(parentWidget()->window(), keyboardBounds.topLeft()).y();
            h = qMin(h, keyboardTop);
        }
    }
    // The sheet takes the half without the word and meets the page with its rule.
    lower = !editing && selection.center().y() < size.height() / 2;
    useSheet(lower ? Qt::TopEdge : Qt::BottomEdge);
    // At the top, the sheet starts below a camera band.
    setGeometry(0, lower ? size.height() - h : safeTop, size.width(), h);
    arrange();
}

QString DictionaryPanel::formatDefinition(const QString &html)
{
    const QRegularExpression boundary("</w\\s*>", QRegularExpression::CaseInsensitiveOption);
    if (!html.contains(boundary))
        return html;
    // Nickel returns separate entries without their opening paragraph or word
    // tags. Qt otherwise carries a preceding definition list into the next entry.
    QStringList entries;
    for (auto entry : html.split(boundary)) {
        if (entry.trimmed().isEmpty())
            continue;
        entry.remove(QRegularExpression("<var\\b[^>]*>.*?</var\\s*>",
                                        QRegularExpression::CaseInsensitiveOption
                                                | QRegularExpression::DotMatchesEverythingOption));
        entry.replace(QRegularExpression("<a([^>]*)/>", QRegularExpression::CaseInsensitiveOption),
                      "<a\\1></a>");
        entry.replace(QRegularExpression("<p>\\s*(<(?:ol|ul)\\b)",
                                         QRegularExpression::CaseInsensitiveOption),
                      "\\1");
        entry.replace(QRegularExpression("(</(?:ol|ul)>)\\s*</p>",
                                         QRegularExpression::CaseInsensitiveOption),
                      "\\1");
        entries.append("<p>" + entry);
    }
    return entries.join(QString());
}

void DictionaryPanel::open(const QString &word, const DictionaryResult &result,
                           const QRect &selection, bool canGoBack, int definitionPage,
                           QPair<int, int> definitionWord, const QRect &readingArea, bool vertical)
{
    finishEditing(false);
    this->selection = selection;
    this->readingArea = readingArea;
    this->vertical = vertical;
    this->canGoBack = canGoBack;
    setAccessibleName(strings::get("dictionary_panel.definition_for").arg(word));
    this->word = word.simplified();
    // The word appears as it does in the book. A word the book face cannot draw
    // in full uses the interface sans, so fallback glyphs never mix in one word.
    const QFont book = bookFont(chrome::titleText);
    const bool covered = !bookFamily.isEmpty() && ui::privateFontCovers(book, this->word);
    headwordFont = covered ? book : ui::interfaceFont(chrome::titleText);
    headword->setFont(headwordFont);
    query->setFont(headwordFont);
    const auto typography = ui::looks::font(chrome::titleText)
                                    .typeface(ui::Face::Named, headwordFont.family())
                                    .strong(false)
                                    .slanted(false);
    ui::setTreeLook(headword, ui::Look(typography).transparent());
    ui::setTreeLook(query, ui::Look(typography).unedged().padded(0).filled(ui::Tone::Paper));
    dropdown->hide();
    raise();
    setDefinition(result);
    if (definitionPage > 0) {
        text->setPage(definitionPage);
        refresh();
    }
    text->setWordSelection(definitionWord);
    show();
}

void DictionaryPanel::setDefinition(const DictionaryResult &result)
{
    const auto dictionaryName = result.dictionary.isEmpty()
            ? strings::get("dictionary_panel.dictionary_unavailable")
            : result.dictionary;
    dictionary->setAccessibleDescription(dictionaryName);
    dictionary->setToolTip(dictionaryName);
    currentId = result.dictionaryId;
    const auto note = QString("font-size:%1px;color:%2;")
                              .arg(int(chrome::descriptionText))
                              .arg(ui::noteColor(this).name());
    QString html = formatDefinition(result.html);
    hasDefinition = result.received && result.error.isEmpty() && !html.trimmed().isEmpty();
    // The adapter reports a word without an entry as an error. Name the word instead.
    const bool missing = result.received && result.restored && html.trimmed().isEmpty();
    if (!result.error.isEmpty() && !missing)
        html = "<p>" + result.error.toHtmlEscaped() + "</p>";
    else if (!result.received || html.trimmed().isEmpty())
        html = "<p>" + strings::get("dictionary_panel.no_definition_for").arg(word).toHtmlEscaped()
                + "</p><p style=\"" + note + "\">"
                + (options.size() > 1 ? strings::get("dictionary_panel.try_another_dictionary")
                                      : strings::get("dictionary_panel.try_another_word"))
                          .toHtmlEscaped()
                + "</p>";
    const bool downloaded = dictionaryIds::has(result.dictionaryId, dictionaryIds::downloaded);
    // The catalog uses a fixed gray for sense numbers, usage notes and examples.
    if (downloaded)
        html.replace(QStringLiteral("style=\"color:#666666\""),
                     ui::darkTheme(this) ? QStringLiteral("style=\"color:#bbbbbb\"")
                                         : QStringLiteral("style=\"color:#444444\""));
    sourceText = downloaded && !result.source.isEmpty()
            ? QTextDocumentFragment::fromHtml(result.source).toPlainText()
            : QString();
    if (!downloaded && !result.source.isEmpty()) {
        const auto source = QTextDocumentFragment::fromHtml(result.source)
                                    .toPlainText()
                                    .trimmed()
                                    .toHtmlEscaped()
                                    .replace('\n', "<br>");
        html += QString("<hr><p style=\"font-size:%1px;color:%2;\">%3</p>")
                        .arg(int(chrome::captionText))
                        .arg(attributionColor(this), source);
    }
    definitionHtml = html;
    renderedHtml.clear();
    retainedTextPosition = -1;
    text->setPage(0);
    relayoutCard();
}

void DictionaryPanel::dismiss()
{
    if (isHidden())
        return;
    hide();
    definitionHtml.clear();
    renderedHtml.clear();
    sourceText.clear();
    text->clear();
}

QFont DictionaryPanel::bookFont(int pixels) const
{
    QFont font = bookFamily.isEmpty() ? ui::interfaceFont(pixels) : QFont(bookFamily);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setWeight(QFont::Normal);
    font.setItalic(false);
    font.setPixelSize(pixels);
    return font;
}

void DictionaryPanel::setBookFont(const QString &family, int weight)
{
    if (bookFamily == family && definitionWeight == weight)
        return;
    bookFamily = family;
    definitionWeight = weight;
    setDefinitionFont(definitionFamily, definitionPercent);
}

void DictionaryPanel::setDefinitionFont(const QString &family, int percent)
{
    definitionFamily = family;
    definitionPercent = percent;
    setBodyFont(*text, bookFamily, family, percent, definitionWeight);
    if (showingCard() && isVisible())
        relayoutKeepingPlace();
    else
        arrange();
}

void DictionaryPanel::setDefinitionAlignment(Qt::Alignment alignment)
{
    text->setTextAlignment(alignment);
    arrange();
}

void DictionaryPanel::openActions()
{
    text->cancelWordHold();
    if (actionMenu)
        return;
    if (dropdown->isVisible())
        closeChoices();
    QVector<ui::ActionMenuItem> items;
    if (keyboardFactory && !editWord->isVisible())
        items.append(ui::actionItem(strings::get("dictionary_panel.edit_lookup"),
                                    "dictionaryMenuEdit", ui::ControlIcon::EditHighlight,
                                    [this] { editQuery(); }));
    items.append(ui::actionItem(strings::get("dictionary_panel.search_in_book"),
                                "dictionaryMenuSearch", ui::ControlIcon::Search, [this] {
                                    if (searchRequested && !word.isEmpty())
                                        searchRequested(word);
                                }));
    if (!word.isEmpty() && webSearchRequested && webSearchAvailable && webSearchAvailable()) {
        const auto term = QUrl::toPercentEncoding(word);
        const auto addWebSearch = [&](const char *label, const char *name, ui::ControlIcon icon,
                                      const char *address) {
            const auto url = QUrl::fromEncoded(QByteArray(address) + term);
            items.append(ui::actionItem(strings::get(label), name, icon,
                                        [this, url] { webSearchRequested(url); }));
        };
        addWebSearch("dictionary_panel.search_web", "dictionaryMenuWeb", ui::ControlIcon::Globe,
                     websearch::provider(webSearchProvider).queryUrl);
        addWebSearch("dictionary_panel.search_wikipedia", "dictionaryMenuWikipedia",
                     ui::ControlIcon::WikipediaSearch,
                     "https://en.wikipedia.org/w/index.php?search=");
    }
    // Let short panels use the reader's height for the action rows.
    const int menuHeight =
            items.size() * chrome::menuActionHeight + 2 * metrics::notice::sideClearance + 4;
    auto *scope = height() < menuHeight ? parentWidget() : this;
    auto *menu = new ui::ActionMenu(scope, {}, items);
    actionMenu = menu;
    menu->setObjectName("dictionaryMenu");
    menu->dismissed = [this] {
        if (actionMenu) {
            actionMenu->hide();
            actionMenu->deleteLater();
            actionMenu.clear();
        }
    };
    menu->setDimmed(true);
    menu->setGeometry(scope->rect());
    menu->fitCard();
    menu->show();
    menu->raise();
    menu->setFocus();
}

QWidget *DictionaryPanel::saveActionButton() const
{
    return save;
}

void DictionaryPanel::setSaved(bool value, bool available)
{
    saved = value;
    saveAvailable = available;
    save->setChecked(saved);
    save->setAccessibleName(strings::get(saved ? "dictionary_panel.remove_from_words"
                                               : "dictionary_panel.save_to_words"));
    save->setAccessibleDescription(
            strings::get(saved ? "dictionary_panel.word_saved" : "dictionary_panel.word_unsaved"));
    arrange();
}

void DictionaryPanel::setLanguage(const QString &value)
{
    language = DictionaryManager::normalizeLanguage(value);
}

void DictionaryPanel::setChoices(QVector<DictionaryChoice> values)
{
    options = std::move(values);
    dictionary->setEnabled(!editing && options.size() > 1);
    if (dropdown->isVisible())
        redrawChoices();
}

void DictionaryPanel::resizeEvent(QResizeEvent *)
{
    arrange();
}

void DictionaryPanel::hideEvent(QHideEvent *event)
{
    if (actionMenu)
        actionMenu->dismissed();
    finishEditing(false);
    ReadingCard::hideEvent(event);
}

void DictionaryPanel::keyPressEvent(QKeyEvent *event)
{
    if (editing && event->key() == Qt::Key_Escape) {
        finishEditing();
        event->accept();
        return;
    }
    ui::Panel::keyPressEvent(event);
}

void DictionaryPanel::editQuery()
{
    if (!keyboardFactory || editing)
        return;
    text->cancelWordHold();
    if (!keyboard) {
        // The keyboard stays at the bottom of the reader while the dictionary
        // remains a compact sheet above it. Separate parents also keep key and
        // dictionary damage in separate refresh rectangles.
        keyboard = keyboardFactory(parentWidget(), query);
        keyboard->setSubmitText(QString::fromUtf8("✓"));
        keyboard->submitted = [this] { submitQuery(); };
    }
    dropdown->hide();
    editing = true;
    query->setFont(headwordFont);
    query->setText(word);
    relayoutCard();
    query->setFocus();
    keyboard->show();
    relayoutCard();
}

void DictionaryPanel::finishEditing(bool restore)
{
    if (!editing)
        return;
    editing = false;
    ui::clearQueryFocus(query);
    keyboard->hide();
    QGuiApplication::inputMethod()->hide();
    if (restore)
        relayoutCard();
    else {
        query->hide();
        editHint->hide();
        submit->hide();
    }
}

void DictionaryPanel::submitQuery()
{
    if (!editing)
        return;
    query->finishComposition();
    const auto value = query->text().simplified();
    if (value.isEmpty())
        return;
    finishEditing();
    if (requested)
        requested(value);
}

void DictionaryPanel::updateDefinition(int panelWidth)
{
    QString html = definitionHtml;
    if (!sourceText.isEmpty()) {
        const auto font = ui::interfaceFont(chrome::captionText);
        const auto source =
                ui::elideInterfaceText(sourceText, font, qMax(1, panelWidth - 2 * chrome::inset));
        html += QString("<hr><p style=\"font-family:'%1';font-size:%2px;color:%3;\">%4</p>")
                        .arg(font.family().toHtmlEscaped())
                        .arg(font.pixelSize())
                        .arg(attributionColor(this), source.toHtmlEscaped());
    }
    if (html == renderedHtml)
        return;
    const auto selection = renderedHtml.isEmpty() ? QPair<int, int>{} : text->wordSelection();
    renderedHtml = html;
    const int page = text->page();
    text->setHtml(html);
    text->setPage(page);
    text->setWordSelection(selection);
}

void DictionaryPanel::arrange()
{
    // Keep room for the lookup word when the header has a size control.
    const int cell = chrome::compactCellWidth;
    const int left = cardBorder();
    const int right = width() - cardBorder();
    const bool card = showingCard();
    const bool sizing = !editing && canResizeCard() && !readingArea.isEmpty();
    const bool inlineEdit = sizing && bool(keyboardFactory);
    const int resizeWidth = sizing ? cell : 0;
    const bool narrow = isNarrowWidth(width(), ui::density());
    const bool webActions = !readingArea.isEmpty() && webSearchAvailable && webSearchAvailable();
    const bool compact = !editing && (sizing || narrow || webActions);
    const bool saving = !editing && saveAvailable;
    const bool goingBack = canGoBack && !editing;
    close->setAccessibleName(strings::get(editing ? "dictionary_panel.cancel_edit"
                                                  : "dictionary_panel.close_definition"));
    dictionary->setEnabled(!editing && options.size() > 1);
    const int top = rowTop(), bottom = contentBottom();
    // The word leads the row, like a printed entry. The dictionary sits beside close.
    // Compact action cells leave room for the word. Close keeps its usual width.
    const int closeWidth = sizing ? 0 : narrow ? cell : int(chrome::cellWidth);
    int selectorWidth = dictionary->sizeHint().width() - (int(chrome::cellWidth) - cell);
    const int actionCells = (editing || compact ? 1 : 2) + (saving ? 1 : 0);
    const int backWidth = goingBack ? cell : 0;
    const int wordInset =
            compact && narrow && !inlineEdit ? int(chrome::inset) / 2 : int(chrome::inset);
    const int pencilSpace = inlineEdit ? ui::px(43) : 0;
    const int wordRoom = right - left - actionCells * cell - closeWidth - backWidth - resizeWidth
            - 2 * wordInset - pencilSpace;
    const int wordWanted = qMin(ui::interfaceTextWidth(word, headwordFont), width() / 2);
    if (wordRoom - selectorWidth < wordWanted)
        selectorWidth =
                qMin(selectorWidth, dictionary->widthForLabel(qMax(cell, wordRoom - wordWanted)));
    const int selectorLeft = right - closeWidth - resizeWidth - selectorWidth;
    dictionary->setGeometry(selectorLeft, top, selectorWidth, chrome::actionHeight);
    close->setGeometry(right - closeWidth, top, closeWidth, chrome::actionHeight);
    close->setVisible(!sizing);
    sizeButton->setGeometry(right - closeWidth - resizeWidth, top, resizeWidth,
                            chrome::actionHeight);
    sizeButton->setVisible(sizing);
    save->setGeometry(selectorLeft - cell, top, cell, chrome::actionHeight);
    const int editorLeft = selectorLeft - (saving ? 2 : 1) * cell;
    const int editLeft = editorLeft - (editing || compact ? 0 : cell);
    edit->setGeometry(editLeft, top, cell, chrome::actionHeight);
    search->setGeometry(editorLeft, top, cell, chrome::actionHeight);
    actions->setGeometry(search->geometry());
    submit->setGeometry(search->geometry());
    query->setGeometry(left, top, qMax(1, editorLeft - left), chrome::actionHeight);
    back->setGeometry(left, top, cell, chrome::actionHeight);
    back->setVisible(goingBack);
    const int wordWidth = qMax(1, editLeft - left - backWidth - 2 * wordInset);
    const int titleWidth = qMax(1, wordWidth - pencilSpace);
    const int wordLeft = left + backWidth + wordInset;
    const auto title = ui::elideInterfaceText(word, headwordFont, titleWidth);
    headword->setGeometry(wordLeft, top, titleWidth, chrome::actionHeight);
    headword->setText(title);
    const int titleInk = qMin(titleWidth, ui::interfaceTextWidth(title, headwordFont));
    editWord->setGeometry(left + backWidth, top, wordInset + titleInk + pencilSpace + chrome::inset,
                          chrome::actionHeight);
    editWord->setAccessibleDescription(word);
    editWord->setVisible(inlineEdit);
    int textTop = top + chrome::actionHeight + metrics::control::border;
    if (editing) {
        const int hintWidth = qMax(1, width() - 2 * chrome::inset);
        const int hintHeight = editHint->heightForWidth(hintWidth);
        editHint->setGeometry(chrome::inset, textTop + chrome::textGap, hintWidth, hintHeight);
        textTop = editHint->geometry().bottom() + 1 + chrome::textGap;
    }
    updateDefinition(width());
    text->fitWithPager({ left, textTop, right - left, qMax(1, bottom - textTop) },
                       chrome::actionHeight, resizeTextPosition);
    pages->setGeometry(left, bottom - chrome::actionHeight, right - left, chrome::actionHeight);
    headword->setVisible(!editing);
    edit->setVisible(!card && !editing && !compact);
    actions->setVisible(compact);
    query->setVisible(editing);
    editHint->setVisible(editing);
    submit->setVisible(editing);
    search->setVisible(!card && !editing && !compact);
    save->setVisible(saving);
    refresh();
    if (dropdown->isVisible() && optionsPage >= 0)
        redrawChoices();
}

void DictionaryPanel::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(cardBorder(), rowTop() + chrome::actionHeight, width() - 2 * cardBorder(),
                     metrics::control::border, palette().color(QPalette::Mid));
}

void DictionaryPanel::redrawChoices()
{
    for (auto *button : optionButtons) {
        button->hide();
        button->setObjectName({});
        button->deleteLater();
    }
    optionButtons.clear();
    for (auto *child : dropdown->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (auto *header = dynamic_cast<ui::ListHeader *>(child)) {
            header->hide();
            header->deleteLater();
        }

    struct Page
    {
        QVector<int> indices;
    };

    QVector<Page> pages;
    const int edge = cardBorder();
    const int listWidth = width() - 2 * edge;
    const int columns = listWidth >= ui::px(900) ? 2 : 1;
    const int rowHeight = metrics::lookup::choiceHeight;
    const int available =
            contentBottom() - rowTop() - chrome::actionHeight - 2 * metrics::control::border;
    const auto heading = [this](const DictionaryChoice &choice) {
        // The download manager also treats user-supplied StarDict files as fallbacks.
        if (choice.fallback && !dictionaryIds::has(choice.id, dictionaryIds::folder))
            return strings::get("dictionary_panel.built_in");
        if (language.isEmpty() || QLocale(language).language() == QLocale::C)
            return strings::get("dictionaries.section_installed");
        if (!choice.language.isEmpty() && choice.language != language)
            return strings::get("dictionaries.installed_other");
        return strings::get("dictionary_panel.for_language")
                .arg(DictionaryManager::languageName(language));
    };
    const auto split = [&](int height) {
        const int usable = qMax(int(metrics::list::headerHeight) + rowHeight, height);
        pages = { Page{} };
        int used = 0, column = 0;
        QString previous;
        for (int i = 0; i < options.size(); ++i) {
            const QString caption = heading(options[i]);
            if (previous != caption)
                column = 0;
            int header = previous != caption ? int(metrics::list::headerHeight) : 0;
            if (used && column == 0 && used + header + rowHeight > usable) {
                pages.append(Page{});
                used = 0;
                previous.clear();
                header = metrics::list::headerHeight;
            }
            if (column == 0)
                used += header + rowHeight;
            previous = caption;
            pages.last().indices.append(i);
            column = (column + 1) % columns;
        }
    };
    // Only a list that needs several pages gives up room for the pager.
    split(available);
    if (pages.size() > 1)
        split(available - chrome::actionHeight);
    if (optionsPage < 0)
        for (int p = 0; p < pages.size(); ++p)
            for (int index : pages[p].indices)
                if (options[index].id == currentId)
                    optionsPage = p;
    optionsPage = qBound(0, optionsPage, int(pages.size()) - 1);
    int y = 0, column = 0;
    QString previous;
    for (int index : pages[optionsPage].indices) {
        const auto &option = options[index];
        const auto caption = heading(option);
        if (previous != caption) {
            if (column)
                y += rowHeight;
            column = 0;
            auto *header = new ui::ListHeader(dropdown);
            header->setCaptions(caption);
            header->setGeometry(0, y, listWidth, metrics::list::headerHeight);
            header->show();
            y += metrics::list::headerHeight;
            previous = caption;
        }
        auto *button = new DictionaryChoiceRow(dropdown, columns > 1 && column == 0);
        button->setObjectName(QString("dictionaryChoice%1").arg(optionButtons.size()));
        button->setTitle(option.name);
        button->setCheckable(true);
        button->setChecked(option.id == currentId);
        button->setToolTip(option.name);
        const int left = column * listWidth / columns;
        const int right = (column + 1) * listWidth / columns;
        button->setGeometry(left, y, right - left, rowHeight);
        button->show();
        optionButtons.append(button);
        column = (column + 1) % columns;
        if (!column)
            y += rowHeight;
        connect(button, &QPushButton::clicked, this, [this, id = option.id] {
            closeChoices();
            if (chosen)
                chosen(id);
        });
    }
    if (column)
        y += rowHeight;
    choicesPaging->setPage(optionsPage, pages.size(), {}, true);
    choicesPaging->setGeometry(0, y, listWidth, chrome::actionHeight);
    dropdown->setGeometry(
            edge, rowTop() + chrome::actionHeight + metrics::control::border, listWidth,
            y + (pages.size() > 1 ? chrome::actionHeight : 0) + metrics::control::border);
    // The selector covers the definition without changing its pagination.
    dropdown->raise();
}

void DictionaryPanel::refresh()
{
    // Counting the pages lays the text out and clamps its page first.
    const int count = text->pages();
    pages->setPage(text->page(), count);
    pages->setVisible(!dropdown->isVisible() && count > 1);
}
} // namespace kobalt
