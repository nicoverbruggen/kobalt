#include "dictionary_word_controller.h"
#include "app/reader/annotations/bookmark_list.h"
#include "dictionary_panel.h"
#include "word_list.h"
#include "word_page.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "dictionaries/manager.h"
#include "settings/features.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include "reading/reading_progress.h"
#include "storage/bookmark_store.h"
#include "support/strings.h"
#include "ui/dialogs/button_feedback.h"
#include "ui/panel_timing.h"
#include <QDateTime>
#include <QJsonObject>
#include <QUrl>
#include <utility>

namespace kobalt::reader {
DictionaryWordController::DictionaryWordController(ReadingBook &book,
                                                   const QJsonObject &preferences,
                                                   OverlayPiece<DictionaryPanel> &panel)
    : book(book), preferences(preferences), dictionaryPanel(panel)
{
}

DictionaryWordController::~DictionaryWordController()
{
    detachSettings();
}

void DictionaryWordController::initialize(std::unique_ptr<DictionaryService> service,
                                          bool downloadable)
{
    if (downloadable) {
        auto manager = std::make_unique<DictionaryManager>(book.paths().directory + "/dictionaries",
                                                           std::move(service));
        downloads = manager.get();
        service = std::move(manager);
    }
    dictionary = std::move(service);
    if (!book.dictionaryChoice().isEmpty()) {
        QString error;
        dictionary->select(book.identity(), book.dictionaryChoice(), &error);
    }
}

void DictionaryWordController::attachSettings(DictionariesPage &page, const QString &language,
                                              SyncNetworkFactory network,
                                              SyncNetworkFactory wifiFallback)
{
    detachSettings();
    if (!downloads)
        return;
    settingsPage = &page;
    auto *dictionarySettings = &page;
    auto *manager = downloads;
    dictionarySettings->setLanguage(language);
    const auto catalog = kobalt::DictionaryManager::catalog();
    dictionarySettings->setCatalog(catalog);
    auto updateDictionaries = [this, manager, dictionarySettings, catalog,
                               previous = QSet<QString>{},
                               sizes = QHash<QString, qint64>{}]() mutable {
        QSet<QString> installed;
        for (const auto &entry : catalog)
            if (manager->installed(entry.id))
                installed.insert(entry.id);
        if (installed != previous) {
            sizes = manager->installedSizes();
            previous = installed;
        }
        dictionarySettings->setStorage(sizes, manager->availableBytes());
        const auto transfer = manager->transfer();
        dictionarySettings->setTransfer(transfer);
        dictionarySettings->setState(installed, manager->busy(), transfer.result,
                                     manager->removingIds());
        if (dictionaryPanel.built())
            dictionaryPanel->setChoices(manager->choices());
    };
    dictionarySettings->installRequested = [this, manager, dictionarySettings, network,
                                            wifiFallback](const QString &id) {
        if (wifiFallback || !network) {
            manager->download(id);
            return;
        }
        if (!dictionaryNetwork)
            dictionaryNetwork = network();
        if (!dictionaryNetwork) {
            manager->download(id);
            return;
        }
        dictionaryNetwork->prepare(true,
                                   [guard = QPointer<DictionaryManager>(manager),
                                    page = QPointer<DictionariesPage>(dictionarySettings),
                                    id](bool ready) {
                                       if (guard && ready)
                                           guard->download(id);
                                       else if (page)
                                           page->showDownloadFailure(id);
                                   });
    };
    if (wifiFallback) {
        offerWifi =
                connect(manager, &DictionaryManager::downloadConnectionFailed, dictionarySettings,
                        [wifiFallback, dictionarySettings](const QString &id) {
                            dictionarySettings->offerWifiDownload(id, wifiFallback());
                        });
    }
    dictionarySettings->removeRequested = [manager, dictionarySettings,
                                           catalog](const QString &id) {
        QString error;
        if (!manager->remove(id, &error)) {
            QSet<QString> installed;
            for (const auto &entry : catalog)
                if (manager->installed(entry.id))
                    installed.insert(entry.id);
            dictionarySettings->setState(installed, manager->busy(), DictionaryDownloadResult::None,
                                         manager->removingIds());
        }
    };
    dictionarySettings->cancelRequested = [this, manager] {
        if (dictionaryNetwork)
            dictionaryNetwork->cancel();
        manager->cancel();
    };
    // The page's controls go with Settings, and the connection with them.
    transferProgress = connect(manager, &DictionaryManager::progressChanged, dictionarySettings,
                               [manager, dictionarySettings] {
                                   dictionarySettings->setTransfer(manager->transfer());
                               });
    transferChanged =
            connect(manager, &DictionaryManager::changed, dictionarySettings, updateDictionaries);
    updateDictionaries();
}

void DictionaryWordController::detachSettings()
{
    // A transfer can outlive a settings rebuild. Only release the old page.
    disconnect(transferChanged);
    disconnect(transferProgress);
    disconnect(offerWifi);
    if (settingsPage) {
        settingsPage->installRequested = {};
        settingsPage->removeRequested = {};
        settingsPage->cancelRequested = {};
        settingsPage.clear();
    }
}

void DictionaryWordController::enableWords()
{
    savedWords = std::make_unique<SavedWords>(book.paths().directory);
}

void DictionaryWordController::watchWords()
{
    if (!savedWords)
        return;
    savedWords->relocate(wordsBook(), wordsSource(), book.session()->title(),
                         book.session()->author());
    savedWords->changed = [this] { reloadWords(); };
}

bool DictionaryWordController::wordsEnabled() const
{
    return savedWords && features::enabled(preferences, features::Words);
}

bool DictionaryWordController::discardQueuedWrites()
{
    return !savedWords || savedWords->discardQueuedWrites();
}

void DictionaryWordController::closeStore()
{
    detach();
    savedWords.reset();
}

void DictionaryWordController::buildFeedback(QWidget &parent)
{
    if (!savedWords)
        return;
    feedback = new ui::ButtonFeedback(&parent);
    feedback->setObjectName("wordNotice");
}

QWidget *DictionaryWordController::wordFeedback() const
{
    return feedback.data();
}

void DictionaryWordController::addFeedback(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { feedback.data(), OverlayManager::Role::Popup,
                      OverlayManager::Removal::Controls } });
}

void DictionaryWordController::addPanel(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { dictionaryPanel.built(), OverlayManager::Role::Panel,
                      OverlayManager::Removal::Controls } });
}

bool DictionaryWordController::isFeedback(const QObject *object) const
{
    return feedback && feedback.data() == object;
}

void DictionaryWordController::placeFeedback(const QRect &area)
{
    if (feedback) {
        feedback->setGeometry(area);
        feedback->reposition();
    }
}

void DictionaryWordController::showWordNotice(const QString &text)
{
    if (feedback && feedback->parentWidget()->isVisible() && dictionaryPanel.built()
        && canShowFeedback())
        feedback->showFor(dictionaryPanel->saveActionButton(), text);
}

void DictionaryWordController::attachDictionary(std::function<bool()> available,
                                                std::function<void(bool)> present,
                                                std::function<void()> writeError)
{
    const auto canRequest = [guard = QPointer<DictionaryWordController>(this),
                             panel = QPointer<DictionaryPanel>(dictionaryPanel.built()),
                             available = std::move(available)] {
        return guard && panel && guard->dictionaryPanel.is(panel.data()) && available();
    };
    canShowFeedback = canRequest;
    const auto lookupAgain = [this, canRequest, present](QString query, bool nested) {
        if (!canRequest()
            || (nested && (dictionaryVisit.query.isEmpty() || query == dictionaryVisit.query)))
            return;
        // A native lookup can dismiss the visit before returning its result.
        const auto epoch = selectionEpoch;
        QPointer<DictionaryWordController> guard(this);
        const auto result = lookup(query);
        if (!guard || guard->selectionEpoch != epoch || !canRequest())
            return;
        if (nested) {
            dictionaryVisit.page = dictionaryPanel->definitionPage();
            dictionaryVisit.definitionWord = dictionaryPanel->definitionWord();
            dictionaryHistory.append(std::move(dictionaryVisit));
        }
        dictionaryVisit = { query, result };
        present(true);
    };
    dictionaryPanel->requested = [lookupAgain](const QString &query) { lookupAgain(query, false); };
    dictionaryPanel->nestedRequested = [lookupAgain](const QString &query) {
        lookupAgain(query, true);
    };
    dictionaryPanel->backRequested = [this, canRequest, present] {
        if (!canRequest() || dictionaryHistory.isEmpty())
            return;
        dictionaryVisit = dictionaryHistory.takeLast();
        present(false);
    };
    dictionaryPanel->chosen = [this, canRequest, present, writeError,
                               lookupAgain](const QString &id) {
        if (!canRequest())
            return;
        const auto previous = dictionaryPanel->shownDictionary();
        QString error;
        if (!dictionary->select(book.identity(), id, &error)) {
            kobalt::DictionaryResult result;
            result.error = error;
            dictionaryVisit.result = result;
            dictionaryVisit.page = 0;
            dictionaryVisit.definitionWord = {};
            present(false);
            return;
        }
        book.saveDictionaryChoice(
                id, [this, previous, canRequest, lookupAgain, writeError](bool saved) {
                    if (!saved) {
                        if (!previous.isEmpty()) {
                            QString ignored;
                            dictionary->select(book.identity(), previous, &ignored);
                        }
                        writeError();
                        return;
                    }
                    if (!canRequest() || !dictionaryPanel.shown())
                        return;
                    lookupAgain(dictionaryVisit.query, false);
                });
    };
    if (savedWords)
        dictionaryPanel->saveToggled = [this, canRequest](bool save) {
            if (canRequest())
                saveLookedUpWord(save);
        };
}

DictionaryResult DictionaryWordController::lookup(const QString &query)
{
    return dictionary->lookup(book.identity(), query);
}

void DictionaryWordController::lookupSelection(const TextRange &selection, SelectionActions actions)
{
    if (selection.start.isEmpty() || selection.end.isEmpty())
        return;
    const auto epoch = ++selectionEpoch;
    pending = true;
    QPointer<DictionaryWordController> guard(this);
    actions.syncControls();
    if (!guard || guard->selectionEpoch != epoch)
        return;
    ui::PanelTiming timing("dictionary");
    book.session()->textRange(
            selection.start, selection.end,
            [guard, epoch, actions = std::move(actions), timing](TextRange range) mutable {
                if (!guard || guard->selectionEpoch != epoch || actions.hidden()
                    || actions.suspended())
                    return;
                timing.stage("range");
                guard->pending = false;
                const auto query = range.text.simplified();
                if (query.isEmpty()) {
                    actions.syncControls();
                    return;
                }
                actions.locate();
                const auto result = guard->lookup(query);
                // A native dictionary can reenter the reader and dismiss this visit.
                if (!guard || guard->selectionEpoch != epoch || actions.hidden())
                    return;
                timing.stage("lookup");
                timing.field("chars", result.html.size());
                guard->dictionaryHistory.clear();
                guard->dictionaryVisit = { query, result };
                guard->lookupContext = range.context;
                guard->lookupPosition = range.start;
                actions.present(timing);
                if (guard)
                    actions.syncControls();
            },
            true);
}

std::function<void()> DictionaryWordController::forCurrentVisit(std::function<void()> ready)
{
    QPointer<DictionaryWordController> guard(this);
    return [guard, epoch = selectionEpoch, ready = std::move(ready)] {
        if (guard && guard->selectionEpoch == epoch)
            ready();
    };
}

void DictionaryWordController::showVisit(const QRect &bounds, const QRect &area, bool vertical,
                                         bool record)
{
    if (feedback)
        feedback->hide();
    dictionaryPanel->open(dictionaryVisit.query, dictionaryVisit.result, bounds,
                          !dictionaryHistory.isEmpty(), dictionaryVisit.page,
                          dictionaryVisit.definitionWord, area, vertical);
    updateLookupSavedState(record);
}

void DictionaryWordController::cancelVisit()
{
    if (feedback)
        feedback->hide();
    ++selectionEpoch;
    pending = false;
    dictionaryVisit = {};
    dictionaryHistory.clear();
    lookupContext.clear();
    lookupPosition.clear();
    ++savedLookupEpoch;
    lookupSnapshot = {};
}

void DictionaryWordController::disableSaving()
{
    if (feedback)
        feedback->hide();
    ++savedLookupEpoch;
    lookupSnapshot = {};
    if (dictionaryPanel.built())
        dictionaryPanel->setSaved(false, false);
}

void DictionaryWordController::setSortOrder(const QString &order)
{
    if (wordList)
        wordList->setSortOrder(order);
}

void DictionaryWordController::setUseScreens(bool screens)
{
    if (wordList)
        wordList->useScreens = screens;
}

void DictionaryWordController::closeWordPages()
{
    if (allWords)
        allWords->hide();
    if (wordPage)
        wordPage->hide();
}

void DictionaryWordController::detach()
{
    detachSettings();
    cancelVisit();
    ++listRequest;
    if (dictionaryPanel.built()) {
        dictionaryPanel->requested = {};
        dictionaryPanel->nestedRequested = {};
        dictionaryPanel->backRequested = {};
        dictionaryPanel->chosen = {};
        dictionaryPanel->saveToggled = {};
        dictionaryPanel->cardSizeChanged = {};
        dictionaryPanel->dismissed = {};
        dictionaryPanel->searchRequested = {};
        dictionaryPanel->webSearchAvailable = {};
        dictionaryPanel->webSearchRequested = {};
    }
    if (bookmarkList) {
        bookmarkList->wordsRequested = {};
        bookmarkList->allWordsRequested = {};
        bookmarkList->wordsLayoutRequested = {};
    }
    if (wordList) {
        wordList->cancelPendingSelection();
        wordList->pageLabel = {};
        wordList->selected = {};
        wordList->removeRequested = {};
    }
    if (allWords) {
        allWords->cancelPendingSelection();
        allWords->selected = {};
        allWords->removeRequested = {};
        allWords->back = {};
        allWords->layoutRequested = {};
    }
    if (wordPage) {
        wordPage->back = {};
        wordPage->removeRequested = {};
        wordPage->passageRequested = {};
    }
    dictionaryPanel.reset();
    feedback.clear();
    canShowFeedback = {};
    bookmarkList = nullptr;
    wordList = nullptr;
    allWords = nullptr;
    wordPage = nullptr;
}

void DictionaryWordController::attachWords(BookmarkList &marks, WordList &words, WordList &library,
                                           WordPage &page, std::function<WordStyle()> style,
                                           std::function<void()> hidePopover,
                                           std::function<void(const QString &)> goToPassage)
{
    wordStyle = std::move(style);
    hideAnnotationPopover = std::move(hidePopover);
    bookmarkList = &marks;
    wordList = &words;
    wordList->setSortOrder(preferences.value("marks_sort").toString("position"));
    wordList->selected = [this](const SavedWord &word) { openWord(*wordList, word); };
    wordList->removeRequested = [this](const SavedWord &word) {
        savedWords->removeKey(word.book, word.storedKey);
    };
    bookmarkList->wordsRequested = [this] {
        if (features::enabled(preferences, features::Words))
            showWords();
    };
    bookmarkList->allWordsRequested = [this] { showAllWords(); };
    // Both cover the Bookmarks list and share its place between the reader's bars.
    allWords = &library;
    allWords->back = [this] { allWords->hide(); };
    allWords->selected = [this](const SavedWord &word) { openWord(*allWords, word); };
    allWords->removeRequested = wordList->removeRequested;
    const auto changeWordsLayout = [this](bool enabled) {
        largeWords = enabled;
        wordList->setLargeWords(enabled);
        allWords->setLargeWords(enabled);
        bookmarkList->setLargeWords(enabled);
    };
    bookmarkList->wordsLayoutRequested = [this, changeWordsLayout] {
        changeWordsLayout(!wordList->largeWordsShown());
    };
    allWords->layoutRequested = changeWordsLayout;
    if (!largeWords)
        changeWordsLayout(false);
    wordPage = &page;
    wordPage->back = [this] { wordPage->hide(); };
    wordPage->removeRequested = [this](const SavedWord &word) {
        savedWords->removeKey(word.book, word.storedKey);
        wordPage->hide();
    };
    wordPage->passageRequested = [this, goToPassage](const SavedWord &word) {
        wordPage->hide();
        if (allWords)
            allWords->hide();
        bookmarkList->hide();
        goToPassage(word.position);
    };
}

void DictionaryWordController::saveLookedUpWord(bool save)
{
    if (lookupSnapshot.book.isEmpty() || !features::enabled(preferences, features::Words))
        return;
    const auto epoch = ++savedLookupEpoch;
    QPointer<DictionaryWordController> guard(this);
    const auto finished = [guard, epoch, save](bool ok) {
        if (!guard || guard->savedLookupEpoch != epoch || !guard->dictionaryPanel.built()
            || guard->dictionaryPanel->isHidden()
            || !features::enabled(guard->preferences, features::Words))
            return;
        if (!ok)
            guard->dictionaryPanel->setSaved(!save, true);
        guard->showWordNotice(strings::get(!ok            ? "words.update_failed"
                                                   : save ? "words.added"
                                                          : "words.removed"));
    };
    if (save)
        savedWords->record(lookupSnapshot, finished);
    else
        savedWords->remove(lookupSnapshot.book, lookupSnapshot.word, finished);
    dictionaryPanel->setSaved(save, true);
}

// The Library's key for this file: the host's source key, or a local path.
QString DictionaryWordController::wordsSource() const
{
    return book.sourceKey().isEmpty() && book.identity().startsWith("file://")
            ? QUrl(book.identity()).toLocalFile()
            : book.sourceKey();
}

QString DictionaryWordController::wordsBook() const
{
    return BookmarkStore::bookKey(book.identity(), book.fingerprint());
}

void DictionaryWordController::updateLookupSavedState(bool record)
{
    const auto &query = dictionaryVisit.query;
    const auto &result = dictionaryVisit.result;
    const auto epoch = ++savedLookupEpoch;
    const bool found = result.received && result.error.isEmpty()
            && !DictionaryPanel::formatDefinition(result.html).trimmed().isEmpty();
    if (!savedWords || query.simplified().isEmpty() || wordsBook().isEmpty()
        || !features::enabled(preferences, features::Words)) {
        dictionaryPanel->setSaved(false, false);
        return;
    }
    SavedWord word;
    word.book = wordsBook();
    word.word = query;
    word.identity = book.identity();
    word.fingerprint = QString::fromLatin1(book.fingerprint());
    word.sourceKey = wordsSource();
    word.title = book.session()->title();
    word.author = book.session()->author();
    word.chapter = book.session()->chapterTitle();
    if (dictionaryHistory.isEmpty()) {
        word.context = lookupContext;
        word.position = lookupPosition;
    }
    // A word without an entry, such as a name from the book, is saved
    // without a definition, and only by hand.
    word.dictionary = found ? result.dictionary : QString();
    word.definition = found ? result.html : QString();
    word.created = word.lookedUp = QDateTime::currentMSecsSinceEpoch();
    lookupSnapshot = word;
    if (!record || !found || !preferences.value("save_looked_up_words").toBool(true)) {
        // The sheet shows whether an earlier lookup saved the word.
        dictionaryPanel->setSaved(false, true);
        QPointer<DictionaryWordController> guard(this);
        savedWords->contains(wordsBook(), query, [guard, epoch](bool saved) {
            if (guard && guard->savedLookupEpoch == epoch && guard->dictionaryPanel.built()
                && !guard->dictionaryPanel->isHidden())
                guard->dictionaryPanel->setSaved(saved, true);
        });
        return;
    }
    QPointer<DictionaryWordController> guard(this);
    savedWords->record(word, [guard, epoch](bool ok) {
        if (ok || !guard || guard->savedLookupEpoch != epoch || guard->dictionaryPanel.hidden())
            return;
        // A failed update can leave an older entry in My Words.
        guard->updateLookupSavedState(false);
        guard->showWordNotice(strings::get("words.update_failed"));
    });
    dictionaryPanel->setSaved(true, true);
}

void DictionaryWordController::showWords()
{
    if (!savedWords)
        return;
    hideAnnotationPopover();
    const auto style = wordStyle();
    wordList->setExcerptFont(style.bookFace);
    wordList->setGlossFont(style.dictionaryFace.isEmpty() ? style.bookFace : style.dictionaryFace);
    bookmarkList->beginWords();
    reloadWords();
}

void DictionaryWordController::showAllWords()
{
    if (!savedWords)
        return;
    allWords->setGeometry(bookmarkList->rect());
    const auto style = wordStyle();
    allWords->setExcerptFont(style.bookFace);
    allWords->setGlossFont(style.dictionaryFace.isEmpty() ? style.bookFace : style.dictionaryFace);
    allWords->showLoading();
    allWords->show();
    allWords->raise();
    reloadWords();
}

// Lists are read when they open and after each change, on the writer thread.
void DictionaryWordController::reloadWords()
{
    if (!savedWords)
        return;
    QPointer<DictionaryWordController> guard(this);
    const auto request = ++listRequest;
    if (bookmarkList && bookmarkList->isVisible() && bookmarkList->wordsRequestedOrShown())
        savedWords->load(
                wordsBook(),
                [guard, request](bool ok, QVector<SavedWord> words) {
                    if (!guard || guard->listRequest != request || !guard->wordList)
                        return;
                    if (!ok) {
                        guard->wordList->showLoadError();
                        guard->bookmarkList->finishWords();
                        return;
                    }
                    QStringList positions;
                    for (const auto &word : words)
                        positions.append(word.position);
                    guard->wordList->setWords(std::move(words), guard->savedWords.get());
                    // A grid in book order can still move as page numbers arrive.
                    // Give fast lookups the same frame as the words.
                    if (positions.isEmpty() || !guard->wordList->needsPages())
                        guard->bookmarkList->finishWords();
                    if (positions.isEmpty())
                        return;
                    // Pages follow the current layout, as bookmark pages do.
                    guard->book.session()->bookmarkPageLabels(
                            positions, [guard, request, positions](BookmarkLocations locations) {
                                const auto &found = locations.bookPages;
                                if (!guard || guard->listRequest != request || !guard->wordList)
                                    return;
                                if (found.size() != positions.size())
                                    return guard->bookmarkList->finishWords();
                                QHash<QString, int> pages;
                                QHash<QString, QString> labels;
                                for (int i = 0; i < positions.size(); ++i) {
                                    pages.insert(positions[i], found[i]);
                                    if (guard->wordList->useScreens)
                                        labels.insert(positions[i],
                                                      locations.printedPages.value(i));
                                }
                                guard->wordList->setPages(std::move(pages), std::move(labels));
                                guard->bookmarkList->finishWords();
                            });
                },
                SavedWords::Fields::List);
    if (allWords && allWords->isVisible())
        savedWords->load(
                {},
                [guard, request](bool ok, QVector<SavedWord> words) {
                    if (!guard || guard->listRequest != request || !guard->allWords)
                        return;
                    if (!ok)
                        return guard->allWords->showLoadError();
                    guard->allWords->setWords(std::move(words), guard->savedWords.get());
                },
                SavedWords::Fields::List);
}

void DictionaryWordController::openWord(WordList &source, const SavedWord &word)
{
    const auto request = source.selectionId();
    const auto style = wordStyle();
    wordPage->setFonts(style.bookFace, style.dictionaryFace, style.dictionarySize, style.alignment,
                       style.dictionaryWeight);
    wordPage->setGeometry(bookmarkList->rect());
    if (word.book != wordsBook()) {
        wordPage->open(word, {}, strings::get("words.open_book_first"));
        return;
    }
    QPointer<DictionaryWordController> guard(this);
    book.session()->bookmarkPageLabels(
            { word.position },
            [guard, list = QPointer<WordList>(&source), request,
             word](BookmarkLocations locations) {
                if (!guard || !list || !list->isVisible() || list->selectionId() != request
                    || !guard->wordPage || !guard->wordList)
                    return;
                const int page = locations.bookPages.value(0, -1);
                const bool useScreens = guard->wordList->useScreens;
                const auto printed = useScreens ? locations.printedPages.value(0) : QString();
                const auto action =
                        strings::get(useScreens && printed.isEmpty() ? "words.go_to_screen"
                                                                     : "words.go_to_page");
                guard->wordPage->open(
                        word,
                        page >= 0 ? action.arg(locationPageLabel(page, printed,
                                                                 guard->wordList->pageLabel))
                                  : QString(),
                        page >= 0 ? QString() : strings::get("words.passage_missing"));
            });
}
} // namespace kobalt::reader
