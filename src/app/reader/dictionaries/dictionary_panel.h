#pragma once
#include "app/reader/panels/reading_card.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/buttons/check_cell_button.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/paged_text.h"
#include "ui/style/metrics.h"
#include "platform/api/dictionary_service.h"
#include "platform/api/keyboard_controller.h"
#include <QFont>
#include <QLabel>
#include "ui/dialogs/modal_overlay.h"
#include <QPointer>
class QLineEdit;
class QUrl;

namespace kobalt {
class DictionaryPanel : public ReadingCard
{
public:
    explicit DictionaryPanel(QWidget *parent, KeyboardFactory makeKeyboard = {});
    std::function<void()> dismissed;
    std::function<void()> backRequested;
    std::function<void(QString)> chosen;
    std::function<void(QString)> requested, searchRequested, nestedRequested;
    std::function<bool()> webSearchAvailable;
    std::function<void(const QUrl &)> webSearchRequested;
    // The My Words cell uses a checkbox to show whether the word is saved.
    // Hidden while `available` is false, such as without a definition.
    void setSaved(bool saved, bool available = true);
    QWidget *saveActionButton() const;
    std::function<void(bool)> saveToggled;
    void setChoices(QVector<DictionaryChoice> values);

    const QString &shownDictionary() const { return currentId; }

    void setSafeTop(int top) { safeTop = top; }

    void setLanguage(const QString &language);
    // The resolved book face supplies the header and default definition text.
    void setBookFont(const QString &family, int weight = 0);
    void setDefinitionFont(const QString &family, int percent);
    void setDefinitionAlignment(Qt::Alignment alignment);

    void setWebSearchProvider(const QString &id) { webSearchProvider = id; }

    void open(const QString &word, const DictionaryResult &result, const QRect &selection,
              bool canGoBack = false, int definitionPage = 0, QPair<int, int> definitionWord = {},
              const QRect &readingArea = {}, bool vertical = false);
    void reposition(const QRect &selection, const QRect &readingArea, bool vertical);

    int definitionPage() const { return text->page(); }

    QPair<int, int> definitionWord() const { return text->wordSelection(); }

    void dismiss();
    static QString formatDefinition(const QString &html);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    int safeTop = 0;
    ui::PagerBar *pages, *choicesPaging;
    KeyboardFactory keyboardFactory;
    std::unique_ptr<KeyboardController> keyboard;
    // On a narrow sheet, `actions` opens a menu with edit, search and save.
    ui::CellButton *dictionary, *back, *close, *edit, *submit, *search, *actions;
    ui::CheckCellButton *save;
    QAbstractButton *editWord;
    QPointer<ui::ModalOverlay> actionMenu;
    void openActions();
    bool saved = false, saveAvailable = false;
    QLineEdit *query;
    QRect selection, readingArea;
    bool vertical = false;
    bool editing = false;
    bool canGoBack = false, hasDefinition = false;
    QLabel *headword, *editHint;
    QString word, bookFamily, language, definitionFamily;
    QString definitionHtml, sourceText, renderedHtml;
    QString webSearchProvider;
    int definitionPercent = 100;
    int definitionWeight = 0;
    QFont headwordFont;
    QFont bookFont(int pixels) const;
    ui::Panel *dropdown;
    QVector<DictionaryChoice> options;
    QVector<QPushButton *> optionButtons;
    QString currentId;
    int optionsPage = 0; // -1 opens the page with the selected dictionary.
    bool lower = true;
    void redrawChoices();
    int rowTop() const;
    int contentBottom() const;
    void relayoutCard() override;
    void arrange();
    int fittedCardHeight(QSize limit) override;
    void updateDefinition(int panelWidth);
    void closeChoices();
    void refresh();
    void editQuery();
    void finishEditing(bool restore = true);
    void submitQuery();
};
} // namespace kobalt
