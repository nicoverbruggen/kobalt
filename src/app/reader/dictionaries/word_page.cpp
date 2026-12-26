#include "ui/controls/panel.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/private_text_label.h"
#include "word_page.h"
#include "dictionary_panel.h"
#include "word_list.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include <QDateTime>
#include <QLocale>
#include <QPainter>
#include <QRegularExpression>

namespace kobalt {
namespace chrome = ui::metrics::chrome;

WordPage::WordPage(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("wordPage");
    backButton = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    backButton->setObjectName("wordPageBack");
    backButton->setRule(Qt::RightEdge);
    backButton->setAccessibleName(strings::get("library.back"));
    connect(backButton, &QPushButton::clicked, this, [this] {
        if (back)
            back();
    });
    remove = new ui::CellButton(ui::ControlIcon::Trash, this);
    remove->setObjectName("wordPageRemove");
    remove->setRule(Qt::LeftEdge);
    remove->setAccessibleName(strings::get("words.remove"));
    connect(remove, &QPushButton::clicked, this, [this] {
        if (!removeRequested)
            return;
        const auto word = current;
        confirmWordRemoval(this, word, [this, word] {
            if (removeRequested)
                removeRequested(word);
        });
    });
    passageCell = new ui::CellButton(ui::ControlIcon::Dictionary, this);
    passageCell->setObjectName("wordPagePassageCell");
    passageCell->setRule(Qt::LeftEdge);
    connect(passageCell, &QPushButton::clicked, this, [this] {
        if (passageRequested)
            passageRequested(current);
    });
    headword = new ui::PrivateTextLabel(this);
    headword->setObjectName("wordPageWord");
    headword->setTextFormat(Qt::PlainText);
    headword->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    definitionHeading = new ui::ListHeader(this);
    definitionHeading->setShaded(true);
    contextHeading = new ui::ListHeader(this);
    contextHeading->setShaded(true);
    definition = new ui::PagedText(this);
    definition->setObjectName("wordPageDefinition");
    definition->setMargins(
            QMargins(chrome::inset, chrome::blockTop, chrome::inset, chrome::blockTop));
    context = new ui::InterfaceLabel({}, this);
    context->setObjectName("wordPageContext");
    context->setTextFormat(Qt::RichText);
    context->setWordWrap(true);
    context->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    passage = new ui::Button(QString(), this);
    passage->setObjectName("wordPagePassage");
    ui::setLook(passage, ui::looks::outlined().size(chrome::labelText));
    passage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    connect(passage, &QPushButton::clicked, this, [this] {
        if (passageRequested)
            passageRequested(current);
    });
    missing = new ui::InterfaceLabel(strings::get("words.book_missing"), this);
    missing->setObjectName("wordPageMissing");
    missing->setTextFormat(Qt::PlainText);
    missing->setAlignment(Qt::AlignCenter);
    missing->setWordWrap(true);
    ui::setTreeLook(missing,
                    ui::looks::font(chrome::descriptionText)
                            .captionInk()
                            .transparent()
                            .edged(ui::metrics::control::border, ui::Tone::Disabled)
                            .dashedBorder());
    facts = new ui::InterfaceLabel({}, this);
    facts->setObjectName("wordPageFacts");
    facts->setTextFormat(Qt::PlainText);
    facts->setWordWrap(true);
    ui::setTreeLook(facts, ui::looks::font(chrome::descriptionText).captionInk().transparent());
    pager = new ui::PagerBar(this, "wordPage");
    for (auto *button : { backButton, remove, passageCell, pager->previous, pager->next })
        button->setFocusPolicy(Qt::TabFocus);
    connect(pager->previous, &QPushButton::clicked, this, [this] {
        definition->setPage(definition->page() - 1);
        arrange();
    });
    connect(pager->next, &QPushButton::clicked, this, [this] {
        definition->setPage(definition->page() + 1);
        arrange();
    });
    setFonts({}, {}, 100, {});
    hide();
}

QFont WordPage::bookFont(int pixels) const
{
    QFont font = bookFamily.isEmpty() ? ui::interfaceFont(pixels) : QFont(bookFamily);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setWeight(QFont::Normal);
    font.setItalic(false);
    font.setPixelSize(pixels);
    return font;
}

// The headword and the sentence use the book's face, as in the dictionary
// sheet. The definition uses the dictionary font settings.
void WordPage::setFonts(const QString &family, const QString &definitionFamily,
                        int definitionPercent, Qt::Alignment definitionAlignment,
                        int definitionWeight)
{
    bookFamily = family;
    headword->setFont(bookFont(chrome::titleText));
    auto headwordLook = ui::looks::font(chrome::titleText).transparent();
    if (!family.isEmpty())
        headwordLook.typeface(ui::Face::Named, family).strong(false);
    ui::setTreeLook(headword, headwordLook);
    context->setFont(bookFont(ui::metrics::search::excerptText));
    auto contextLook = ui::looks::font(ui::metrics::search::excerptText).transparent();
    if (!family.isEmpty())
        contextLook.typeface(ui::Face::Named, family);
    ui::setTreeLook(context, contextLook);
    ReadingCard::setBodyFont(*definition, family, definitionFamily, definitionPercent,
                             definitionWeight);
    definition->setTextAlignment(definitionAlignment);
    // The first line's leading sits above its capitals. Give the last line the
    // same space below, so the definition has even padding in its section.
    const QFontMetrics metrics(definition->textFont());
    definition->setMargins(QMargins(chrome::inset, chrome::blockTop, chrome::inset,
                                    chrome::blockTop + metrics.lineSpacing() / 2));
    if (isVisible())
        arrange();
}

static QString markedContext(const SavedWord &word)
{
    // Prefer the saved spelling. An edited lookup can differ in case or have
    // no match at all. Match before escaping so HTML entities cannot match.
    QRegularExpression pattern("\\b" + QRegularExpression::escape(word.word) + "\\b",
                               QRegularExpression::UseUnicodePropertiesOption);
    auto found = pattern.match(word.context);
    if (!found.hasMatch()) {
        pattern.setPatternOptions(pattern.patternOptions()
                                  | QRegularExpression::CaseInsensitiveOption);
        found = pattern.match(word.context);
    }
    if (!found.hasMatch())
        return word.context.toHtmlEscaped();
    return word.context.left(found.capturedStart()).toHtmlEscaped() + "<b><u>"
            + found.captured().toHtmlEscaped() + "</u></b>"
            + word.context.mid(found.capturedEnd()).toHtmlEscaped();
}

void WordPage::open(const SavedWord &word, const QString &action, const QString &note)
{
    current = word;
    setAccessibleName(word.word);
    definitionHeading->setCaptions(strings::get("words.definition"), word.dictionary);
    contextHeading->setCaptions(strings::get("words.in_context"), word.chapter);
    if (word.definition.isEmpty()) {
        // A word saved without a dictionary entry, such as a name, says so.
        definition->setHtml(QString("<p style=\"color:%1;\">%2</p>")
                                    .arg(ui::noteColor(this).name(),
                                         strings::get("words.no_entry_detail").toHtmlEscaped()));
    } else {
        definition->setHtml(DictionaryPanel::formatDefinition(word.definition));
    }
    definition->setPage(0);
    context->setText(markedContext(word));
    this->action = action;
    passage->setText(action);
    passageCell->setAccessibleName(action);
    missing->setText(note.isEmpty() ? strings::get("words.book_missing") : note);
    QStringList details;
    if (!word.title.isEmpty())
        details << word.title;
    if (word.lookups > 1)
        details << strings::get("words.looked_up").arg(word.lookups);
    if (word.created > 0)
        details << strings::get("words.first_looked_up")
                           .arg(QLocale().toString(QDateTime::fromMSecsSinceEpoch(word.created)
                                                           .toLocalTime()
                                                           .date(),
                                                   "d MMM yyyy"));
    facts->setText(details.join(QStringLiteral(" · ")));
    if (auto *focused = parentWidget()->focusWidget();
        focused && focused->hasFocus() && !isAncestorOf(focused))
        returnFocus = focused;
    arrange();
    show();
    raise();
    // Word rows take focus only from the keyboard. After a tap, another control
    // can still have it, and a focus frame on Back would come out of nowhere.
    if (returnFocus)
        (returnFocus->focusPolicy() == Qt::TabFocus ? static_cast<QWidget *>(backButton) : this)
                ->setFocus(Qt::TabFocusReason);
}

void WordPage::resizeEvent(QResizeEvent *)
{
    arrange();
}

void WordPage::hideEvent(QHideEvent *event)
{
    ui::Panel::hideEvent(event);
    if (returnFocus && returnFocus->isVisible() && returnFocus->isEnabled())
        returnFocus->setFocus(Qt::TabFocusReason);
    returnFocus.clear();
}

bool WordPage::focusNextPrevChild(bool next)
{
    auto *candidate = focusWidget();
    if (!candidate)
        candidate = this;
    auto *start = candidate;
    do {
        candidate = next ? candidate->nextInFocusChain() : candidate->previousInFocusChain();
        if (candidate != this && isAncestorOf(candidate) && candidate->isVisible()
            && candidate->isEnabled() && (candidate->focusPolicy() & Qt::TabFocus)) {
            candidate->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
            return true;
        }
    } while (candidate != start);
    return true;
}

void WordPage::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                     palette().color(QPalette::WindowText));
}

void WordPage::arrange()
{
    const int bar = chrome::actionHeight - chrome::heavyRule,
              inner = qMax(1, width() - 2 * int(chrome::inset));
    // A short screen keeps the definition and the sentence; the action moves
    // into the bar and the lookup details leave.
    const bool compact = isShortHeight(height(), ui::density());
    const bool hasPassage = !action.isEmpty(), showPassage = !compact && hasPassage;
    const bool showPassageCell = compact && hasPassage;
    const bool showContext = !current.context.isEmpty();
    const bool showContextHeading = showContext || !current.chapter.isEmpty();
    backButton->setGeometry(0, 0, chrome::cellWidth, bar);
    remove->setGeometry(width() - chrome::cellWidth, 0, chrome::cellWidth, bar);
    passageCell->setGeometry(width() - 2 * chrome::cellWidth, 0, chrome::cellWidth, bar);
    const int cells = showPassageCell ? 3 : 2;
    const int wordLeft = chrome::cellWidth + chrome::inset,
              wordWidth = qMax(1, width() - cells * chrome::cellWidth - 2 * chrome::inset);
    headword->setGeometry(wordLeft, 0, wordWidth, bar);
    headword->setText(ui::elideInterfaceText(current.word, headword->font(), wordWidth));
    const int header = ui::metrics::list::headerHeight;
    definitionHeading->setGeometry(0, chrome::actionHeight, width(), header);
    // Lay out the sentence and the button from the bottom up. The definition
    // takes the space that is left and pages when it needs more.
    const int pagerTop = height() - chrome::actionHeight;
    const int factsHeight = compact || facts->text().isEmpty() ? 0 : facts->heightForWidth(inner);
    const int actionHeight = showPassage || !hasPassage
            ? qMax(passage->sizeHint().height(), int(chrome::actionHeight))
            : 0;
    const int contextHeight = showContext ? context->heightForWidth(inner) : 0;
    int y = definitionHeading->geometry().bottom() + 1;
    const int lower = (showContextHeading ? header : 0)
            + (contextHeight ? chrome::blockTop + contextHeight : 0)
            + (actionHeight ? chrome::blockTop + actionHeight : 0)
            + (factsHeight ? chrome::textGap + factsHeight : 0) + chrome::blockTop;
    // A definition that fits keeps the sentence right below it.
    definition->fitToContent(
            { 0, y, width(), qMax(int(chrome::actionHeight), pagerTop - y - lower) });
    y += definition->height();
    contextHeading->setGeometry(0, y, width(), header);
    if (showContextHeading)
        y += header;
    if (contextHeight) {
        y += chrome::blockTop;
        context->setGeometry(chrome::inset, y, inner, contextHeight);
        y += contextHeight;
    }
    if (actionHeight) {
        y += chrome::blockTop;
        passage->setGeometry(chrome::inset, y, inner, actionHeight);
        missing->setGeometry(chrome::inset, y, inner, actionHeight);
        y += actionHeight;
    }
    if (factsHeight) {
        y += chrome::textGap;
        facts->setGeometry(chrome::inset, y, inner, factsHeight);
    }
    const int pages = definition->pages();
    pager->setGeometry(0, pagerTop, width(), chrome::actionHeight);
    pager->setPage(definition->page(), pages);
    passage->setVisible(showPassage);
    passageCell->setVisible(showPassageCell);
    missing->setVisible(!hasPassage);
    context->setVisible(showContext);
    contextHeading->setVisible(showContextHeading);
    facts->setVisible(factsHeight > 0);
    pager->setVisible(pages > 1);
    update();
}
} // namespace kobalt
