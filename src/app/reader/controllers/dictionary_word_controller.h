#pragma once
#include "platform/api/dictionary_service.h"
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

namespace reader {
// The reader owns selection geometry and the overlay widgets. A dictionary
// visit ends on dismissal, but the store and list layout survive overlay rebuilds.
class DictionaryWordController final : public QObject
{
public:
    DictionaryWordController(ReadingBook &book, const QJsonObject &preferences);
    void initialize(std::unique_ptr<DictionaryService> service, bool downloadable);

    DictionaryManager *manager() const { return downloads; }
    void setLanguage(const QString &language) { dictionary->setLanguage(language); }

    void enableWords();
    void watchWords();

    bool hasStore() const { return bool(savedWords); }

    bool wordsEnabled() const;
    bool discardQueuedWrites();
    void closeStore();

    void attachDictionary(DictionaryPanel &panel, std::function<bool()> canRequest,
                          std::function<void(bool)> present, std::function<void()> writeError,
                          std::function<void(const QString &)> feedback);

    QVector<DictionaryChoice> choices() const { return dictionary->choices(); }

    DictionaryResult lookup(const QString &query);
    void beginVisit(const QString &query, const DictionaryResult &result, const QString &context,
                    const QString &position);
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
    QPointer<DictionaryPanel> dictionaryPanel;
    std::function<void(const QString &)> showWordNotice;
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
