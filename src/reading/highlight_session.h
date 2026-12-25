#pragma once
#include "annotation_sync_policy.h"
#include "storage/highlight_store.h"
#include "storage/record_writer.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt {
class ReaderSession;
struct BookmarkLocations;
struct TextRange;

// An edit changes the list at once. Its save runs on a writer thread, because
// each save syncs storage several times. When the newest save fails, the list
// returns to the last saved one and `failed` runs. Destruction waits for a
// running save.
class HighlightSession final : public QObject
{
public:
    HighlightSession(ReaderSession &session, std::function<QString()> layout,
                     const QString &annotations, const QString &identity,
                     const QByteArray &fingerprint, const QString &title,
                     const QString &database = {});
    ~HighlightSession() override;

    bool available() const { return bool(store_); }

    bool writable() const { return store_ && !loadFailed_; }

    QString error() const { return error_; }

    quint64 generation() const { return generation_; }

    const QVector<Highlight> &highlights() const;

    int indexOf(const QString &id) const { return indices_.value(id, -1); }

    const Highlight *find(const QString &id) const;
    // Ordinary reading fetches payloads only for visible rows or an edited passage.
    bool excerpts(const QStringList &ids, QVector<HighlightExcerpt> *rows);
    bool detail(const QString &id, Highlight *row);
    // Fetch one revision-checked snapshot in source order. Requires resolved locations.
    bool exportDetails(QVector<Highlight> *rows);
    bool sync();
    // Stop an abandoned lookup without discarding already resolved locations.
    void cancelLookup();
    bool resolved() const;
    // One validity check for callers rendering an entire annotation list.
    BookmarkLocations locations() const;
    int page(int index) const;
    int endPage(int index) const;

    int sourceOrder(int index) const { return resolved() ? order_.value(index * 2, -1) : -1; }

    // Empty id creates a distinct passage. Existing IDs replace that passage.
    // Ranges may touch, but cannot overlap another saved passage.
    // Completion returns the accepted passage ID, or an empty ID on failure
    // or stale work. The asynchronous storage write can still fail.
    void save(const QString &start, const QString &end, const QString &id = {},
              std::function<void(const QString &)> finished = {});
    void savePrepared(const TextRange &range, quint64 revision, quint64 generation,
                      const QString &id, std::function<void(const QString &)> finished,
                      const QString &color = {}, const QString &style = {});
    // Omitted save colors preserve an existing passage, or use gray for a new one.
    // Recolor changes only the color and commits atomically with rollback on failure.
    bool recolor(const QString &id, const QString &color);
    bool restyle(const QString &id, const QString &style);
    // Empty fields preserve saved values. Both changes persist together or roll back.
    bool updateAppearance(const QString &id, const QString &color, const QString &style);
    // Replaces the passage's note. A note of only whitespace removes it.
    bool setNote(const QString &id, const QString &note);

    // The draft lives in the editor until Save or a host exit. Keep incoming
    // edits to this passage on the server until the next exchange.
    void setNoteEditor(QObject *editor, const QString &id)
    {
        noteEditor_ = editor;
        editedId_ = id;
    }

    QString editedNote() const { return noteEditor_ ? editedId_ : QString(); }

    bool setEditorNote(const Highlight &original, quint64 generation, const QString &note,
                       bool editorOwnsRetry = true);

    // On exit the editor can no longer ask for a retry. Keep the entire
    // submitted snapshot if the pending write fails.
    void takeNoteRetry() { editorWrite_ = 0; }

    bool remove(const QString &id);
    AnnotationSyncPolicy syncPolicy;

    // Copy the last committed revision without waiting for the writer.
    std::shared_ptr<HighlightStore> syncSnapshot() const
    {
        if (!writable() || saving() || hasFailedSave() || (writer_ && !writer_->idle()))
            return {};
        return std::make_shared<HighlightStore>(saver_ ? *saver_ : *store_);
    }

    bool applySync(quint64 expected, QVector<Highlight> rows, AnnotationPairings changes = {})
    {
        if (generation_ != expected || saving() || hasFailedSave() || !writable())
            return false;
        return persist(std::move(rows), &changes);
    }

    // True until the newest save has reported back.
    bool discardQueuedWrites() { return !writer_ || writer_->discardQueued(); }

    bool saving() const { return reported_ < posted_; }

    // Waits for the running and pending save, for example before USB export.
    void flush();

    bool hasFailedSave() const { return retryPending_; }

    bool retryFailedSave();
    // `failed` reports a refused edit or a failed save. `saveFailed` reports
    // only a failed save, after the list has returned to the saved one.
    std::function<void()> changed, failed, saved, saveFailed;
    // Optional UTC time that dates a saved passage. Empty uses the system clock.
    std::function<QDateTime()> utcNow;

private:
    bool persist(QVector<Highlight> highlights, const AnnotationPairings *pairings = nullptr);
    void apply(QVector<Highlight> highlights);
    // `before` is the error count when the save was posted.
    void finishSave(quint64 id, bool ok, const QString &error, quint64 before,
                    const QVector<Highlight> &highlights);
    void adoptSaved();
    void indexHighlights();
    bool updateNote(const Highlight &full, const QString &note, bool editorOwnsRetry);
    ReaderSession &session_;
    QPointer<QObject> noteEditor_;
    QString editedId_;
    std::function<QString()> layout;
    std::unique_ptr<HighlightStore> store_;
    QString layout_, lookup_, error_;
    QStringList printedPages_;
    QVector<int> pages_, order_, bookPages_;
    std::shared_ptr<std::atomic_bool> lookupCancelled_;
    quint64 generation_ = 0;
    quint64 layoutRevision_ = 0, lookupRevision_ = 0, lookupRequest_ = 0;
    quint64 rangesGeneration_ = 0, lookupGeneration_ = 0;
    bool loadFailed_ = false;
    // The writer thread owns `saver_`, a copy of the store that tracks what
    // is on storage. `saved_` is the newest list known to be there.
    // A newer edit can replace the queued save before it starts.
    AnnotationPairings pendingPairings;
    std::unique_ptr<storage::RecordWriter> writer_;
    std::shared_ptr<HighlightStore> saver_;
    QVector<Highlight> saved_;

    struct Retry
    {
        QVector<Highlight> highlights;
        AnnotationPairings pairings;
    };

    Retry retry_;
    bool retryPending_ = false;
    // A failed editor write leaves its draft in the editor. Keep any earlier
    // edits which shared the same writer snapshot available for retry.
    quint64 editorWrite_ = 0;
    Retry beforeEditorWrite_;
    quint64 posted_ = 0, reported_ = 0, adopted_ = 0;
    // Counts errors, so a save clears only errors set before it was posted.
    quint64 errors_ = 0;
    // Positions refer to the current metadata, independent of list sort order.
    QHash<QString, int> indices_;
    QHash<QString, HighlightExcerpt> visible_;
};
} // namespace kobalt
