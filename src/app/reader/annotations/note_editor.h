#pragma once
#include "reading/annotation_sync_policy.h"
#include "platform/api/keyboard_controller.h"
#include <QFont>
#include <QObject>
#include <QPointer>
#include <functional>
#include <memory>

class QLabel;
class QWidget;

namespace kobalt::ui {
class ChoiceModal;
class TextBox;
} // namespace kobalt::ui

namespace kobalt {
// The text that the note editor shows above its text box.
struct NotePassage
{
    QString text, chapter, style, color;
    QFont font;
};

// A modal card that writes the note of one saved highlight. It quotes the
// passage, keeps its text box above the keyboard and leaves saving to the
// owner. Destroying the editor closes its card and keyboard.
class NoteEditor final : public QObject
{
public:
    NoteEditor(QWidget *parent, const KeyboardFactory &keyboard, const QString &title,
               const NotePassage &passage, const QString &note, AnnotationSyncPolicy policy = {});
    ~NoteEditor() override;

    QString text() const;
    // The text with any word that the input method still holds.
    QString committedText();
    // Hides the card and calls closed, unless a save is running.
    void close();
    // Shows a save error below the text box and keeps the text.
    void setError(const QString &message);

    bool saving() const { return saving_; }

    // Close when the write succeeded or the host took responsibility for retrying it.
    void finishSave();
    std::function<void(const QString &)> saveRequested;
    // The owner destroys the editor, which may not happen inside this call.
    std::function<void()> closed;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    bool saving_ = false;
    void save();
    // A tap or swipe outside the card, or Escape. Asks first when the text has unsaved changes.
    void dismiss();
    void askToDiscard();
    void keepEditing(bool showKeyboard);
    void closeQuestion();
    void place();
    QString original;
    QPointer<ui::ChoiceModal> dialog, question;
    QPointer<ui::TextBox> editor;
    QPointer<QLabel> quote, error;
    QPointer<QWidget> heading;
    std::unique_ptr<KeyboardController> keyboard;
};
} // namespace kobalt
