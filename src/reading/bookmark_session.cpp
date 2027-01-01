#include "bookmark_session.h"
#include "support/save_wait.h"
#include "reader_session.h"
#include "model/appearance.h"
#include "support/diagnostics.h"
#include "storage/profile_database.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QMap>
#include <QPointer>
#include <QUuid>

namespace kobalt {
QString bookmarkLayoutKey(int pages, const QJsonObject &state, const QSize &pageArea)
{
    QJsonObject layout;
    appearance::copy(layout, state);
    layout["pages"] = pages;
    layout["page_width"] = pageArea.width();
    layout["page_height"] = pageArea.height();
    if (state.contains("book_fraction")) {
        layout["slice_start"] = state.value("slice_start");
        layout["rough_pages"] = state.value("rough_pages");
        if (state.value("columns").toInt() == 2 && state.value("whole_book_ready").toBool())
            layout["whole_book_ready"] = true;
    }
    return QString::fromUtf8(QJsonDocument(layout).toJson(QJsonDocument::Compact));
}

static bool sameBookmarkLayout(const QJsonObject &state, const QJsonObject &previous)
{
    // Repeated calls for the same frame share the JSON object's storage.
    if (state == previous)
        return true;
    const bool sliced = state.contains("book_fraction");
    if (sliced != previous.contains("book_fraction"))
        return false;
    if (sliced
        && (state.value("slice_start") != previous.value("slice_start")
            || state.value("rough_pages") != previous.value("rough_pages")
            || (state.value("columns").toInt() == 2
                && state.value("whole_book_ready").toBool()
                        != previous.value("whole_book_ready").toBool())))
        return false;
    return appearance::same(state, previous);
}

QString BookmarkLayoutKeyCache::key(int pages, const QJsonObject &state, const QSize &pageArea)
{
    if (lastKey.isEmpty() || pages != lastPages || pageArea != lastArea
        || !sameBookmarkLayout(state, lastState)) {
        lastPages = pages;
        lastArea = pageArea;
        lastKey = bookmarkLayoutKey(pages, state, pageArea);
    }
    lastState = state;
    return lastKey;
}

// Legacy JSON records and newly created bookmarks have no database ID yet.
// Assign one before the UI and background writer take their copies.
static void ensureBookmarkIds(QVector<Bookmark> &marks)
{
    for (int i = 0; i < marks.size(); ++i)
        if (marks.at(i).localId.isEmpty())
            marks[i].localId = QUuid::createUuid().toString().mid(1, 36);
}

BookmarkSession::BookmarkSession(ReaderSession &session, std::function<QString()> layout,
                                 const QString &annotations, const QString &identity,
                                 const QByteArray &fingerprint, const QString &title,
                                 const QString &database)
    : session(session),
      layout(std::move(layout)),
      store(std::make_unique<BookmarkStore>(annotations, identity, fingerprint, title, database))
{
    if (!store->available()) {
        store.reset();
        return;
    }
    QString error;
    if (!store->load(&error)) {
        loadFailed_ = true;
        error_ = strings::get("bookmarks.load_failed");
        diagnostic("bookmarks-load", { { "error", error } }, DiagnosticSeverity::Error);
    }
    saved = store->bookmarks();
    ensureBookmarkIds(saved);
    store->setBookmarks(saved);
}

const QVector<Bookmark> &BookmarkSession::bookmarks() const
{
    static const QVector<Bookmark> none;
    return store ? store->bookmarks() : none;
}

bool BookmarkSession::resolved() const
{
    return store && !layout_.isEmpty() && layoutRevision_ == session.layoutRevision()
            && layout_ == layout();
}

bool BookmarkSession::marked(int page) const
{
    return resolved() && pages_.contains(page);
}

int BookmarkSession::page(int index) const
{
    return resolved() ? pages_.value(index, -1) : -1;
}

// A prepared two-column book can pair its columns differently from the chapter.
// In that case even the current spread needs the page mapped from its anchor.
static int progressPage(const ReaderSession &session, const QJsonObject &state)
{
    if (state.value("whole_book_ready").toBool() && state.value("columns").toInt() == 2)
        return -1;
    return session.page();
}

int BookmarkSession::slicedBookPage(int index, int progressPage) const
{
    if (progressPage >= 0 && pages_.value(index, -1) == progressPage)
        return session.bookPage();
    return bookPages_.value(bookmarks()[index].anchor(), -1);
}

int BookmarkSession::bookPage(int index) const
{
    if (!resolved() || index < 0 || index >= bookmarks().size())
        return -1;
    const auto state = session.state();
    return state.contains("book_fraction") ? slicedBookPage(index, progressPage(session, state))
                                           : pages_.value(index, -1);
}

BookmarkLocations BookmarkSession::locations() const
{
    BookmarkLocations result;
    if (!resolved())
        return result;
    result.pages = pages_;
    const auto state = session.state();
    if (!state.contains("book_fraction")) {
        result.bookPages = pages_;
        return result;
    }
    const int current = progressPage(session, state);
    result.bookPages.reserve(pages_.size());
    for (int i = 0; i < pages_.size(); ++i)
        result.bookPages.append(slicedBookPage(i, current));
    return result;
}

int BookmarkSession::pageOf(const QString &position) const
{
    const auto &list = bookmarks();
    for (int i = 0; i < list.size(); ++i)
        if (list[i].position == position)
            return page(i);
    return -1;
}

// The images of bookmarked pages are the last decoded images to go. The
// engine finds them again after each layout change and each edit.
void BookmarkSession::preferBookmarkedImages()
{
    QStringList positions;
    for (const auto &bookmark : store->bookmarks())
        positions << bookmark.position;
    session.keepImagesAt(positions);
}

bool BookmarkSession::sync()
{
    if (!store || loadFailed_ || session.busy() || session.pages() <= 0)
        return false;
    const auto key = layout();
    const auto revision = session.layoutRevision();
    if (key == layout_ && layoutRevision_ == revision)
        return true;
    // There are no source positions to resolve. Queueing a lookup here leaves
    // the first tap after opening or reflow temporarily unable to add a mark.
    if (store->bookmarks().isEmpty()) {
        preferBookmarkedImages();
        ++lookupRequest_;
        lookup_.clear();
        layout_ = key;
        layoutRevision_ = revision;
        pages_.clear();
        return true;
    }
    if (lookup_ == key && lookupRevision_ == revision && lookupGeneration_ == generation)
        return false;
    lookup_ = key;
    lookupRevision_ = revision;
    lookupGeneration_ = generation;
    const auto request = ++lookupRequest_;
    QStringList positions;
    QHash<int, QString> references;
    for (const auto &bookmark : store->bookmarks()) {
        if (!bookmark.noteReference.isEmpty())
            references.insert(positions.size(), bookmark.noteReference);
        positions << bookmark.position;
    }
    preferBookmarkedImages();
    QPointer<BookmarkSession> guard(this);
    session.bookmarkLocations(
            positions,
            [guard, key, revision, request, positions,
             generation = generation](BookmarkLocations locations) {
                const auto &pages = locations.pages;
                if (!guard || guard->lookupRequest_ != request)
                    return;
                guard->lookup_.clear();
                // An empty answer for a non-empty list means the layout changed
                // meanwhile. A changed list or window layout needs a new lookup too.
                if (pages.size() != positions.size() || guard->generation != generation
                    || guard->layout() != key || guard->session.layoutRevision() != revision) {
                    if (guard->changed)
                        guard->changed();
                    return;
                }
                guard->layout_ = key;
                guard->layoutRevision_ = revision;
                guard->pages_ = pages;
                guard->bookPages_.clear();
                guard->printedPages_.clear();
                for (int i = 0; i < positions.size(); ++i) {
                    const auto anchor = guard->bookmarks().at(i).anchor();
                    guard->bookPages_.insert(anchor, locations.bookPages.value(i, -1));
                    guard->printedPages_.insert(anchor, locations.printedPages.value(i));
                }
                guard->merge();
                if (guard && guard->changed)
                    guard->changed();
            },
            false, false, {}, true, references);
    return false;
}

static Bookmark bookmarkAt(const PageSummary &summary, const QDateTime &created)
{
    Bookmark mark{ summary.start, summary.chapter, summary.excerpt, created };
    mark.noteReference = summary.noteReference;
    return mark;
}

// Several bookmarks on one page, for example after a font change, become one
// at the page start with the oldest date.
void BookmarkSession::merge()
{
    if (syncPolicy.syncBookmarks)
        return;
    QMap<int, int> counts;
    QHash<int, QString> references;
    for (int i = 0; i < pages_.size(); ++i) {
        const int page = pages_[i];
        if (page < 0)
            continue;
        ++counts[page];
        if (!bookmarks().at(i).noteReference.isEmpty())
            references.insert(page, bookmarks().at(i).noteReference);
    }
    QList<int> shared;
    for (auto it = counts.begin(); it != counts.end(); ++it)
        if (it.value() > 1)
            shared.append(it.key());
    if (shared.isEmpty())
        return;

    auto summaries = std::make_shared<QMap<int, PageSummary>>();
    auto remaining = std::make_shared<int>(shared.size());
    const auto key = layout_;
    const auto revision = layoutRevision_;
    QPointer<BookmarkSession> guard(this);
    for (int p : shared) {
        session.pageSummary(
                p,
                [guard, p, key, revision, summaries, remaining](PageSummary summary) {
                    if (!guard)
                        return;
                    (*summaries)[p] = std::move(summary);
                    // A layout change drops the merge; the next lookup merges again.
                    // A list edit does not: the merge below reads the current list and
                    // its pages, and the summaries still describe this layout.
                    if (--*remaining > 0 || guard->syncPolicy.syncBookmarks || guard->layout_ != key
                        || guard->layout() != key || guard->session.layoutRevision() != revision)
                        return;
                    // An unavailable source cannot supply a replacement bookmark.
                    for (auto it = summaries->begin(); it != summaries->end(); ++it) {
                        if (!it.value().start.isEmpty())
                            continue;
                        guard->layout_.clear();
                        if (guard->changed)
                            guard->changed();
                        return;
                    }
                    QMap<Bookmark::Anchor, int> pageOf;
                    QMap<int, int> bookPageOf;
                    const auto &list = guard->store->bookmarks();
                    for (int i = 0; i < list.size() && i < guard->pages_.size(); ++i) {
                        const int page = guard->pages_[i];
                        pageOf[list[i].anchor()] = page;
                        const int bookPage = guard->bookPage(i);
                        if (page >= 0 && bookPage >= 0)
                            bookPageOf.insert(page, bookPage);
                    }
                    // The list can have changed since the merge started. Every group in
                    // it must have a summary; otherwise look the pages up again.
                    QMap<int, int> current;
                    for (int page : guard->pages_)
                        if (page >= 0)
                            ++current[page];
                    for (auto it = current.begin(); it != current.end(); ++it) {
                        if (it.value() > 1 && !summaries->contains(it.key())) {
                            guard->layout_.clear();
                            if (guard->changed)
                                guard->changed();
                            return;
                        }
                    }
                    for (auto it = summaries->begin(); it != summaries->end(); ++it)
                        if (it.value().bookPage >= 0)
                            bookPageOf.insert(it.key(), it.value().bookPage);
                    const auto previous = guard->store->bookmarks();
                    const bool merged = guard->store->merge(
                            [&pageOf](const Bookmark &mark) {
                                return pageOf.value(mark.anchor(), -1);
                            },
                            [summaries](int page, const QDateTime &created) {
                                return bookmarkAt(summaries->value(page), created);
                            });
                    if (!merged)
                        return;
                    const auto mergedBookmarks = guard->store->bookmarks();
                    guard->store->setBookmarks(previous);
                    // Each replacement starts on a known page. Keep that pairing rather
                    // than resolving the shorter list again after every merge.
                    for (auto it = summaries->begin(); it != summaries->end(); ++it) {
                        const Bookmark::Anchor anchor{ it.value().start, it.value().noteReference };
                        pageOf.insert(anchor, it.key());
                        guard->printedPages_.insert(anchor, it.value().printedPage);
                        guard->bookPages_.insert(anchor, bookPageOf.value(it.key(), -1));
                    }
                    QVector<int> mergedPages;
                    for (const auto &bookmark : mergedBookmarks)
                        mergedPages.append(pageOf.value(bookmark.anchor(), -1));
                    if (!guard->save(mergedBookmarks, mergedPages, "merged"))
                        return;
                    if (guard->changed)
                        guard->changed();
                },
                references.value(p));
    }
}

bool BookmarkSession::save(QVector<Bookmark> bookmarks, QVector<int> pages, const char *reason,
                           const AnnotationPairings *pairings)
{
    if (bookmarks.size() > BookmarkStore::maxBookmarks) {
        diagnostic("bookmarks-saved",
                   { { "reason", reason },
                     { "count", int(store->bookmarks().size()) },
                     { "failed", true },
                     { "error", "bookmark-limit" } },
                   DiagnosticSeverity::Warning);
        error_ = strings::get("bookmarks.save_failed");
        ++errors;
        if (failed)
            failed();
        return false;
    }
    if (pairings)
        pendingPairings = *pairings;
    // Remember the pages of the list being replaced, so a failed save can
    // return to the saved list in this layout.
    if (restoreLayout != layout_ || restoreRevision != layoutRevision_) {
        restore.clear();
        restoreLayout = layout_;
        restoreRevision = layoutRevision_;
    }
    const auto &previous = store->bookmarks();
    if (!layout_.isEmpty() && pages_.size() == previous.size())
        for (int i = 0; i < previous.size(); ++i)
            restore.insert(previous[i].anchor(), pages_[i]);
    ensureBookmarkIds(bookmarks);
    store->setBookmarks(bookmarks);
    preferBookmarkedImages();
    ++generation;
    pages_ = std::move(pages);
    // Retain old display labels for a failed-save rollback, with a bound
    // for repeated edits in one slice. Clearing the layout forces a lookup.
    if (bookPages_.size() > 2 * BookmarkStore::maxBookmarks) {
        bookPages_.clear();
        printedPages_.clear();
        layout_.clear();
    }
    if (!writer) {
        writer = std::make_unique<storage::RecordWriter>();
        saver = std::make_shared<BookmarkStore>(*store);
    }
    const auto id = ++posted;
    const auto copy = saver;
    const QPointer<BookmarkSession> guard(this);
    auto error = std::make_shared<QString>();
    writer->post(
            [copy, bookmarks, error, changes = pendingPairings] {
                storage::RoutineWrites routine;
                copy->setBookmarks(bookmarks);
                copy->setPairings(changes);
                return copy->save(error.get());
            },
            [guard, id, bookmarks, error, reason, before = errors](bool ok) {
                kobalt::qt::invoke(
                        QCoreApplication::instance(),
                        [guard, id, bookmarks, error, before, reason, ok] {
                            if (guard)
                                guard->finishSave(id, ok, *error, before, bookmarks, reason);
                        },
                        Qt::QueuedConnection);
            });
    return true;
}

void BookmarkSession::finishSave(quint64 id, bool ok, const QString &error, quint64 before,
                                 const QVector<Bookmark> &bookmarks, const char *reason)
{
    reported = qMax(reported, id);
    saves::settled();
    diagnostic("bookmarks-saved",
               { { "reason", reason },
                 { "count", int(bookmarks.size()) },
                 { "failed", !ok },
                 { "error", error } },
               ok ? DiagnosticSeverity::Activity : DiagnosticSeverity::Error);
    if (ok)
        saved = bookmarks;
    // A newer save writes the whole list again, so only its result counts.
    if (id != posted)
        return;
    if (ok) {
        pendingPairings = {};
        // An error set after this save started stays.
        if (errors == before)
            error_.clear();
        restore.clear();
        retryPending = false;
        retryBookmarks.clear();
        retryPairings = {};
        return;
    }
    retryBookmarks = bookmarks;
    // Only the failed list can confirm the imported bookmarks on retry.
    retryPairings = pendingPairings;
    pendingPairings = {};
    retryPending = true;
    // Return to the saved list. Its pages are known when every saved
    // bookmark was on screen in this layout; otherwise look them up again.
    QVector<int> pages;
    if (!layout_.isEmpty() && restoreLayout == layout_ && restoreRevision == layoutRevision_) {
        auto known = restore;
        const auto &current = store->bookmarks();
        for (int i = 0; i < current.size() && i < pages_.size(); ++i)
            known.insert(current[i].anchor(), pages_[i]);
        for (const auto &bookmark : saved) {
            if (!known.contains(bookmark.anchor())) {
                pages.clear();
                break;
            }
            pages.append(known.value(bookmark.anchor()));
        }
    }
    store->setBookmarks(saved);
    preferBookmarkedImages();
    ++generation;
    if (pages.size() == saved.size()) {
        pages_ = std::move(pages);
    } else {
        layout_.clear();
        pages_.clear();
    }
    restore.clear();
    error_ = strings::get("bookmarks.save_failed");
    ++errors;
    if (changed)
        changed();
    if (failed)
        failed();
}

void BookmarkSession::flush()
{
    if (writer)
        writer->flush();
}

bool BookmarkSession::retryFailedSave()
{
    if (!retryPending)
        return true;
    // Resolve the retried list against the current layout after persistence.
    layout_.clear();
    return save(retryBookmarks, {}, "retry", &retryPairings);
}

bool BookmarkSession::remove(const QString &localId)
{
    if (!store)
        return false;
    if (loadFailed_) {
        if (failed)
            failed();
        return false;
    }
    QVector<Bookmark> kept;
    QVector<int> keptPages;
    const auto &current = store->bookmarks();
    for (int i = 0; i < current.size(); ++i)
        if (current[i].localId != localId) {
            kept.append(current[i]);
            keptPages.append(pages_.value(i, -1));
        }
    if (kept.size() == current.size())
        return false;
    return save(kept, keptPages, "removed");
}

bool BookmarkSession::setPin(const QString &localId, const QString &name, const QString &icon)
{
    if (!writable() || name.size() > 128 || icon.size() > 64)
        return false;
    auto list = store->bookmarks();
    int count = 0;
    for (const auto &item : list)
        count += item.pinned();
    for (auto &item : list) {
        if (item.localId != localId)
            continue;
        if (!icon.isEmpty() && !item.pinned() && count >= BookmarkStore::maxPins)
            return false;
        // Unpin removes a local shortcut. A synced name belongs to the bookmark.
        if (!icon.isEmpty())
            item.name = name.trimmed();
        else if (!syncPolicy.syncBookmarks)
            item.name.clear();
        item.icon = icon;
        if (!save(list, pages_, "pin"))
            return false;
        if (changed)
            changed();
        return true;
    }
    return false;
}

BookmarkSession::Toggle BookmarkSession::toggle(int current)
{
    if (loadFailed_) {
        if (failed)
            failed();
        return Toggle::Refused;
    }
    if (!store || session.busy() || !resolved()) {
        diagnostic("bookmark-toggle-refused",
                   { { "busy", session.busy() },
                     { "layout_known", resolved() },
                     { "lookup_running", !lookup_.isEmpty() } },
                   false);
        return Toggle::Refused;
    }
    if (pages_.contains(current)) {
        QVector<Bookmark> kept;
        QVector<int> keptPages;
        const auto &list = store->bookmarks();
        for (int i = 0; i < list.size(); ++i)
            if (pages_.value(i, -1) != current) {
                kept.append(list[i]);
                keptPages.append(pages_.value(i, -1));
            }
        return save(kept, keptPages, "removed") ? Toggle::Removed : Toggle::Refused;
    }
    if (adding.contains(current))
        return Toggle::Adding;
    adding.insert(current);
    const auto key = layout();
    const auto revision = session.layoutRevision();
    const auto state = session.state();
    const bool fast = state.contains("book_fraction");
    const auto slice = state.value("slice_start");
    const auto shown = session.pageStart();
    const auto reference =
            current == session.page() ? state.value("note_reference").toString() : QString();
    QPointer<BookmarkSession> guard(this);
    // The reply appends to the current list, so an edit of the list meanwhile
    // does not matter. A layout change or page turn does.
    session.pageSummary(
            current,
            [guard, current, key, revision, fast, slice, shown,
             reference](const PageSummary &summary) {
                if (!guard)
                    return;
                guard->adding.remove(current);
                // An estimate update changes displayed page numbers, not this slice's text.
                const bool layoutChanged = fast ? guard->session.layoutRevision() != revision
                                || guard->session.state().value("slice_start") != slice
                                                : guard->layout() != key;
                // Idle time can lay out the next slice meanwhile. The page
                // then has another index but shows the same text.
                const bool pageChanged = guard->session.page() != current;
                const bool switched = layoutChanged && guard->session.pageStart() == shown
                        && !shown.isEmpty()
                        && guard->session.state().value("note_reference").toString() == reference;
                // After a switch, pages_ still holds the pages of the old
                // slice. The check for a mark at this start below covers it.
                if (!switched && guard->pages_.contains(current))
                    return;
                if (summary.start.isEmpty() || ((layoutChanged || pageChanged) && !switched)) {
                    diagnostic("bookmark-toggle-refused",
                               { { "start_empty", summary.start.isEmpty() },
                                 { "layout_changed", layoutChanged },
                                 { "page_changed", pageChanged } },
                               false);
                    return;
                }
                auto list = guard->store->bookmarks();
                // Until the new layout is resolved, a mark at this start is
                // not in pages_.
                const Bookmark::Anchor anchor{ summary.start, summary.noteReference };
                for (const auto &mark : list)
                    if (mark.anchor() == anchor)
                        return;
                list.append(bookmarkAt(summary,
                                       guard->utcNow ? guard->utcNow()
                                                     : QDateTime::currentDateTimeUtc()));
                // Known pages always pair with the list. When a merge or new lookup
                // has made them unknown meanwhile, the next lookup finds this page too.
                const bool known = guard->resolved();
                auto pages = guard->pages_;
                if (known)
                    pages.append(guard->session.page());
                else
                    pages.clear();
                const auto state = guard->session.state();
                const int bookPage = summary.bookPage >= 0 ? summary.bookPage
                        : state.contains("book_fraction")  ? state.value("rough_page").toInt(0) - 1
                                                           : guard->session.page();
                guard->printedPages_.insert(anchor, summary.printedPage);
                guard->bookPages_.insert(anchor, bookPage);
                if (!guard->save(list, pages, "added"))
                    return;
                if (guard->added)
                    guard->added();
                if (!known && guard && guard->changed)
                    guard->changed();
            },
            reference);
    return Toggle::Adding;
}
} // namespace kobalt
