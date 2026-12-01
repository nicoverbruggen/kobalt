#pragma once
#include "ui/controls/buttons.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "ui/controls/paged_text.h"
#include "ui/style/metrics.h"
#include "platform/api/dictionary_service.h"
#include "platform/api/keyboard_controller.h"
#include <QFont>
#include <QLabel>
#include "ui/dialogs/modals.h"
#include <QPointer>
class QLineEdit;

namespace kobalt {
// A sheet across the full width, fixed to the screen edge away from the word.
class DictionaryPanel : public ui::Panel
{
public:
    explicit DictionaryPanel(QWidget *parent, KeyboardFactory makeKeyboard = {});
    std::function<void()> dismissed;
    std::function<void()> backRequested;
    std::function<void(QString)> chosen;
    std::function<void(QString)> requested, searchRequested, nestedRequested;
    std::function<void(const QFont &)> prepareEditorFont;
    // The My Words cell uses a checkbox to show whether the word is saved.
    // Hidden while `available` is false, such as without a definition.
    void setSaved(bool saved, bool available = true);
    QWidget *saveActionButton() const;
    std::function<void(bool)> saveToggled;
    void setChoices(QVector<DictionaryChoice> values);
    const QString &shownDictionary() const { return currentId; }
    void setLanguage(const QString &language);
    // The resolved book face supplies the header and default definition text.
    void setBookFont(const QString &family);
    static QFont definitionFont(const QString &family, int percent);
    static int definitionLineHeight(int percent, bool customFont = false);
    void setDefinitionFont(const QString &family, int percent);
    void setDefinitionAlignment(Qt::Alignment alignment);
    void open(const QString &word, const DictionaryResult &result, const QRect &selection,
              bool canGoBack = false, int definitionPage = 0, QPair<int, int> definitionWord = {});

    int definitionPage() const { return text->page(); }

    QPair<int, int> definitionWord() const { return text->wordSelection(); }
    void place(const QRect &selection);
    void dismiss();
    static QString formatDefinition(const QString &html);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    ui::PagerBar *pages, *choicesPaging;
    KeyboardFactory keyboardFactory;
    std::unique_ptr<KeyboardController> keyboard;
    // On a narrow sheet, `actions` opens a menu with edit, search and save.
    ui::CellButton *dictionary, *back, *close, *edit, *submit, *search, *actions;
    ui::CheckCellButton *save;
    QPointer<ui::ModalOverlay> actionMenu;
    void openActions();
    bool saved = false, saveAvailable = false;
    QLineEdit *query;
    QRect selection;
    bool editing = false;
    bool canGoBack = false, hasDefinition = false;
    QLabel *headword, *editHint;
    QString word, bookFamily, language, definitionFamily;
    QString definitionHtml, sourceText, renderedHtml;
    int definitionPercent = 100;
    QFont headwordFont;
    QFont bookFont(int pixels) const;
    ui::Panel *dropdown;
    QVector<DictionaryChoice> options;
    QVector<QPushButton *> optionButtons;
    QString currentId;
    int optionsPage = 0;
    bool lower = true;
    // Open at the page that holds the selected dictionary.
    void redrawChoices(bool atCurrent = false);
    ui::PagedText *text;
    int rowTop() const;
    int contentBottom() const;
    void arrange();
    void updateDefinition();
    void refresh();
    void editQuery();
    void finishEditing(bool restore = true);
    void submitQuery();
};
} // namespace kobalt
