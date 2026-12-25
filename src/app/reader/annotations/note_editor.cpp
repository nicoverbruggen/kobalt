#include "ui/controls/labels/private_text_label.h"
#include "note_editor.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "render/highlight_paint.h"
#include "support/strings.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QFontMetrics>
#include <QGuiApplication>
#include <QInputMethod>
#include <QKeyEvent>
#include <QTextDocument>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

namespace kobalt {
namespace chrome = ui::metrics::chrome;
namespace notice = ui::metrics::notice;

namespace {
// A text box whose border and padding sit around its viewport. A scroll
// area places its viewport by its viewport margins, not its contents margins.
class NoteText final : public QTextEdit
{
public:
    using QTextEdit::QTextEdit;
    using QTextEdit::setViewportMargins;
};

// The text box shows four lines, or two when the keyboard leaves less room.
constexpr int roomyLines = 4, tightLines = 2;
// A longer passage ends with an ellipsis on its last shown line.
constexpr int passageLines = 3;

// The padding around the text inside the box border.
int boxPadding()
{
    return ui::px(14);
}

// Whole lines, so that a box scrolled to the cursor never cuts a line.
int boxHeight(const QTextEdit *editor, int lines)
{
    const int line = QFontMetrics(editor->font()).lineSpacing();
    return lines * line + 2 * boxPadding() + 2 * int(ui::metrics::control::border);
}
} // namespace

NoteEditor::NoteEditor(QWidget *parent, const KeyboardFactory &makeKeyboard, const QString &title,
                       const NotePassage &passage, const QString &note, AnnotationSyncPolicy policy)
    : QObject(parent)
{
    dialog = new ui::ChoiceModal(parent, { {}, title, {} },
                                 { strings::get("common.cancel"), "noteCancel" },
                                 { strings::get("common.save"), "noteSave" });
    dialog->setObjectName("noteEditor");
    dialog->setDimmed(true);
    dialog->installEventFilter(this);
    platform::readerRoot(parent)->installEventFilter(this);
    heading = dialog->titleLabel()->parentWidget();
    auto *card = dialog->card();

    auto *passageRow = new QWidget(card);
    passageRow->setObjectName("notePassage");
    auto *passageLayout = new QVBoxLayout(passageRow);
    // The heading above keeps its own gap.
    passageLayout->setContentsMargins(notice::cardMargins.left(), 0, notice::cardMargins.right(),
                                      0);
    passageLayout->setSpacing(ui::px(8));
    if (!passage.chapter.isEmpty()) {
        auto *chapter = new ui::InterfaceLabel(passage.chapter, passageRow);
        chapter->setObjectName("noteChapter");
        chapter->setFont(ui::interfaceFont(chrome::captionText));
        ui::setTreeLook(chapter, ui::looks::font(chrome::captionText));
        passageLayout->addWidget(chapter);
    }
    auto *quoteLabel = new ui::PrivateTextLabel(passageRow);
    quote = quoteLabel;
    quoteLabel->setObjectName("noteQuote");
    quoteLabel->setTextFormat(Qt::PlainText);
    quoteLabel->setFont(passage.font);
    // The card's looks set the interface font; name the reading font here,
    // as list rows do for their excerpts.
    ui::setTreeLook(quoteLabel,
                    ui::Look()
                            .typeface(ui::Face::Named, passage.font.family())
                            .size(passage.font.pixelSize())
                            .strong(false)
                            .slanted(false)
                            .transparent()
                            .unedged());
    quoteLabel->setWordWrap(true);
    quoteLabel->setMaximumLines(passageLines);
    quoteLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    quoteLabel->setHighlight(passage.style.isEmpty() ? QStringLiteral("shaded") : passage.style,
                             render::highlightTint(passage.color), ui::px(44));
    quoteLabel->setText(passage.text.simplified());
    passageLayout->addWidget(quoteLabel);
    card->rows()->insertWidget(1, passageRow);

    auto *textRow = new QWidget(card);
    auto *textLayout = new QVBoxLayout(textRow);
    textLayout->setContentsMargins(notice::cardMargins.left(), notice::cardGap,
                                   notice::cardMargins.right(), notice::cardGap);
    textLayout->setSpacing(ui::px(8));
    auto *noteText = new NoteText(textRow);
    editor = noteText;
    platform::setNoteEditor(platform::readerRoot(parent), editor);
    editor->installEventFilter(this);
    editor->setObjectName("noteText");
    editor->setAcceptRichText(false);
    // Ask Android for Done. A multiline keyboard inserts a newline directly
    // instead of sending the editor a Return key press.
    editor->setInputMethodHints(editor->inputMethodHints() & ~Qt::ImhMultiLine);
    editor->setTabChangesFocus(true);
    editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor->setAccessibleName(strings::get("annotations.note_placeholder"));
    editor->setPlaceholderText(strings::get("annotations.note_placeholder"));
    editor->setFont(ui::interfaceFont(chrome::labelText));
    ui::setLook(editor,
                ui::looks::font(chrome::labelText)
                        .edged(ui::metrics::control::border, ui::Tone::Disabled)
                        .padded(boxPadding())
                        .filled(ui::Tone::Paper)
                        .inked(ui::Tone::Ink));
    const int inset = boxPadding() + int(ui::metrics::control::border);
    noteText->setViewportMargins(inset, inset, inset, inset);
    editor->document()->setDocumentMargin(0);
    editor->setPlainText(note);
    // The text box can change characters, such as no-break spaces.
    original = text();
    editor->moveCursor(QTextCursor::End);
    editor->setFixedHeight(boxHeight(editor, roomyLines));
    textLayout->addWidget(editor);
    auto *errorLabel = new ui::InterfaceLabel(textRow);
    error = errorLabel;
    errorLabel->setObjectName("noteError");
    errorLabel->setWordWrap(true);
    errorLabel->setFont(ui::interfaceFont(chrome::captionText));
    ui::setTreeLook(errorLabel, ui::looks::font(chrome::captionText));
    errorLabel->hide();
    textLayout->addWidget(errorLabel);
    card->rows()->insertWidget(2, textRow);

    if (policy.passageBytes) {
        const bool longPassage = !policy.acceptsPassage(passage.text);
        const auto updateWarning = [this, policy, longPassage] {
            if (saving_ || !error)
                return;
            const bool checkNote = editor->document()->characterCount() > policy.passageBytes / 3;
            const auto value = checkNote ? text() : QString();
            const bool localOnly =
                    longPassage || (!policy.acceptsPassage(value) && !value.trimmed().isEmpty());
            if (localOnly)
                error->setText(strings::get("crosspoint.size"));
            if (localOnly == error->isHidden()) {
                error->setVisible(localOnly);
                place();
            }
        };
        connect(editor, &QTextEdit::textChanged, this, updateWarning);
        updateWarning();
    }
    connect(dialog->primaryButton(), &QPushButton::clicked, this, &NoteEditor::save);
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, [this] { close(); });
    dialog->dismissed = [this] { dismiss(); };
    dialog->setFocusPolicy(Qt::StrongFocus);
    place();
    dialog->show();
    dialog->raise();
    if (makeKeyboard) {
        keyboard = makeKeyboard(dialog, editor);
        keyboard->setSubmitText(strings::get("keyboard.done"));
        keyboard->submitted = [this] { save(); };
        keyboard->show();
    } else {
        editor->setFocus();
    }
    place();
}

NoteEditor::~NoteEditor()
{
    closeQuestion();
    if (keyboard) {
        keyboard->hide();
        keyboard->submitted = {};
        keyboard.reset();
    }
    if (dialog) {
        dialog->hide();
        dialog->deleteLater();
    }
}

QString NoteEditor::text() const
{
    return editor ? editor->toPlainText() : QString();
}

QString NoteEditor::committedText()
{
    // The last word can still be visible only as input method preedit text.
    // Making the editor read-only first can discard it.
    QGuiApplication::inputMethod()->commit();
    return text();
}

void NoteEditor::save()
{
    if (!dialog || !dialog->isVisible() || saving_ || question || !saveRequested)
        return;
    saving_ = true;
    const auto note = committedText();
    editor->setReadOnly(true);
    dialog->primaryButton()->setEnabled(false);
    dialog->secondaryButton()->setEnabled(false);
    saveRequested(note);
}

void NoteEditor::saved()
{
    saving_ = false;
    close();
}

void NoteEditor::setError(const QString &message)
{
    saving_ = false;
    editor->setReadOnly(false);
    dialog->primaryButton()->setEnabled(true);
    dialog->secondaryButton()->setEnabled(true);
    if (!error)
        return;
    error->setText(message);
    error->setVisible(!message.isEmpty());
    place();
}

void NoteEditor::close()
{
    // The host can hide the whole reader before it closes the editor.
    if (saving_ || !dialog || dialog->isHidden())
        return;
    closeQuestion();
    if (keyboard)
        keyboard->hide();
    dialog->hide();
    const auto callback = closed;
    if (callback)
        callback();
}

void NoteEditor::dismiss()
{
    if (saving_ || question || !dialog || dialog->isHidden())
        return;
    if (committedText() == original)
        close();
    else
        askToDiscard();
}

void NoteEditor::askToDiscard()
{
    auto *host = dialog->parentWidget();
    question =
            new ui::ChoiceModal(host, { {}, strings::get("annotations.discard_note_prompt"), {} },
                                { strings::get("annotations.keep_editing"), "noteKeepEditing" },
                                { strings::get("annotations.discard"), "noteDiscard" });
    question->setObjectName("noteDiscardQuestion");
    // The question takes the focus, so that keys cannot change the note behind
    // it. On Android that also hides the keyboard, so remember whether it was open.
    const bool typing = !platform::keyboardBounds(platform::readerRoot(host)).isEmpty();
    const auto keep = [this, typing] { keepEditing(typing); };
    question->dismissed = keep;
    connect(question->secondaryButton(), &QPushButton::clicked, this, keep);
    connect(question->primaryButton(), &QPushButton::clicked, this, [this] { close(); });
    place();
    question->show();
    question->raise();
    question->setFocus();
}

void NoteEditor::keepEditing(bool showKeyboard)
{
    closeQuestion();
    if (keyboard && showKeyboard)
        keyboard->show();
    else
        editor->setFocus();
}

void NoteEditor::closeQuestion()
{
    if (!question)
        return;
    question->dismissed = {};
    question->hide();
    question->deleteLater();
    question.clear();
}

void NoteEditor::place()
{
    if (!dialog || !dialog->parentWidget())
        return;
    auto *host = dialog->parentWidget();
    dialog->setGeometry(host->rect());
    const auto bounds = platform::keyboardBounds(platform::readerRoot(host));
    const int bottom = bounds.isEmpty() ? dialog->height()
                                        : dialog->mapFrom(host->window(), bounds.topLeft()).y();
    const QRect area(0, 0, dialog->width(), qMax(1, bottom));
    dialog->setCardArea(area);
    if (question)
        question->setCardArea(area);
    const int cardWidth =
            qMin<int>(notice::cardWidth, host->width() - 2 * int(notice::sideClearance));
    const int room = bottom - 2 * int(notice::sideClearance);
    auto *card = dialog->card();
    auto *passage = card->findChild<QWidget *>("notePassage");
    // A short screen with the keyboard open drops the title, then the
    // passage, then text box lines. They return when the keyboard closes.
    if (heading)
        heading->show();
    if (passage)
        passage->show();
    editor->setFixedHeight(boxHeight(editor, roomyLines));
    card->fitToWidth(cardWidth);
    if (quote) {
        // The label draws at most passageLines lines but asks for the height
        // of the whole passage. Give it the height of the lines it draws.
        const int pitch = qMax(int(ui::px(44)), QFontMetrics(quote->font()).lineSpacing());
        const int whole = ui::wrappedInterfaceTextHeight(quote->text(), quote->font(),
                                                         qMax(1, quote->width()));
        const int lines = qBound(1, (whole + pitch - 1) / pitch, passageLines);
        quote->setFixedHeight(lines * pitch);
        card->rows()->activate();
        card->fitToWidth(cardWidth);
    }
    if (!bounds.isEmpty()) {
        for (auto *widget : { heading.data(), passage }) {
            if (card->height() <= room || !widget)
                continue;
            widget->hide();
            card->fitToWidth(cardWidth);
        }
        if (card->height() > room) {
            editor->setFixedHeight(boxHeight(editor, tightLines));
            card->fitToWidth(cardWidth);
        }
    }
    dialog->centerCard();
}

bool NoteEditor::eventFilter(QObject *object, QEvent *event)
{
    if (object == editor && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && !(key->modifiers() & Qt::ShiftModifier)) {
            if (!key->isAutoRepeat())
                save();
            return true;
        }
    }
    if (dialog && platform::RefreshHintChange::is(event, platform::RefreshHint::KeyboardBounds))
        place();
    if (object == dialog && event->type() == QEvent::Resize) {
        if (keyboard)
            keyboard->place();
        place();
    }
    return QObject::eventFilter(object, event);
}
} // namespace kobalt
