#pragma once
#include "app/reader/controllers/overlay_manager.h"
#include "platform/api/dictionary_service.h"
#include "platform/api/sync_network.h"
#include "storage/saved_words.h"
#include <QObject>
#include <QPair>
#include <QPointer>
#include <functional>
#include <memory>

class QJsonObject;
class QRect;

namespace kobalt {
class BookmarkList;
class DictionaryManager;
class DictionaryPanel;
class ReadingBook;
class WordList;
class WordPage;
struct TextRange;

namespace ui {
class PanelTiming;
class ButtonFeedback;
} // namespace ui

namespace reader {
class DictionariesPage;

// The reader owns selection geometry and the overlay widgets. A dictionary
// visit ends on dismissal, but the store and list layout survive overlay rebuilds.
class DictionaryWordController final : public QObject
{
public:
    DictionaryWordController(ReadingBook &book, const QJsonObject &preferences,
                             OverlayPiece<DictionaryPanel> &panel);
    ~DictionaryWordController() override;
    void initialize(std::unique_ptr<DictionaryService> service, bool downloadable);

    void setLanguage(const QString &language) { dictionary->setLanguage(language); }

    void attachSettings(DictionariesPage &page, const QString &language, SyncNetworkFactory network,
                        SyncNetworkFactory wifiFallback);
    void enableWords();
    void watchWords();

    bool hasStore() const { return bool(savedWords); }

    bool wordsEnabled() const;
    bool discardQueuedWrites();
    void closeStore();

    void buildFeedback(QWidget &parent);
    void stackPanel(OverlayManager::Stack &stack);
    void stackFeedback(OverlayManager::Stack &stack) const;
    void addFeedback(OverlayManager::Inventory &inventory) const;
    void addPanel(OverlayManager::Inventory &inventory) const;
    bool isFeedback(const QObject *object) const;
    void placeFeedback(const QRect &area);
    void attachDictionary(std::function<bool()> available, std::function<void(bool)> present,
                          std::function<void()> writeError);

    QVector<DictionaryChoice> choices() const { return dictionary->choices(); }

    struct SelectionActions
    {
        std::function<bool()> hidden, suspended;
        std::function<void()> syncControls, locate;
        std::function<void(ui::PanelTiming &)> present;
    };

    void lookupSelection(const TextRange &selection, SelectionActions actions);

    bool lookupPending() const { return pending; }

    // Browser return can finish measuring a selection after a new visit has started.
    std::function<void()> forCurrentVisit(std::function<void()> ready);

    void showVisit(const QRect &bounds, const QRect &area, bool vertical, bool record);
    void cancelVisit();
    void disableSaving();

    struct WordStyle
    {
        QString bookFace, dictionaryFace;
        int dictionarySize;
        Qt::Alignment alignment;
    };

    void attachWords(BookmarkList &marks, WordList &words, WordList &library, WordPage &page,
                     std::function<WordStyle()> style, std::function<void()> hidePopover,
                     std::function<void(const QString &)> goToPassage);
    void setSortOrder(const QString &order);
    void setUseScreens(bool screens);
    void showWords();
    void closeWordPages();
    void detach();

private:
    struct DictionaryVisit
    {
        QString query;
        DictionaryResult result;
        int page = 0;
        QPair<int, int> definitionWord = {};
    };

    DictionaryResult lookup(const QString &query);
    void detachSettings();
    void saveLookedUpWord(bool save);
    void updateLookupSavedState(bool record);
    QString wordsBook() const;
    QString wordsSource() const;
    void showAllWords();
    void reloadWords();
    void openWord(WordList &source, const SavedWord &word);

    ReadingBook &book;
    const QJsonObject &preferences;
    std::unique_ptr<DictionaryService> dictionary;
    DictionaryManager *downloads = nullptr;
    std::unique_ptr<SyncNetwork> dictionaryNetwork;
    QPointer<DictionariesPage> settingsPage;
    QMetaObject::Connection transferChanged, transferProgress, offerWifi;
    OverlayPiece<DictionaryPanel> &dictionaryPanel;
    QPointer<ui::ButtonFeedback> feedback;
    std::function<bool()> canShowFeedback;
    void showWordNotice(const QString &text);
    quint64 selectionEpoch = 0;
    bool pending = false;
    DictionaryVisit dictionaryVisit;
    QVector<DictionaryVisit> dictionaryHistory;
    QString lookupContext, lookupPosition;
    SavedWord lookupSnapshot;
    quint64 savedLookupEpoch = 0;

    // The JSON diagnostic backend has no word store.
    std::unique_ptr<SavedWords> savedWords;
    QPointer<BookmarkList> bookmarkList;
    QPointer<WordList> wordList, allWords;
    QPointer<WordPage> wordPage;
    std::function<WordStyle()> wordStyle;
    std::function<void()> hideAnnotationPopover;
    bool largeWords = true;
    quint64 listRequest = 0;
};
} // namespace reader
} // namespace kobalt
