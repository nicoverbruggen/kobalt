#include "crosspoint.h"
#include "highlight_session.h"
#include "bookmark_session.h"
#include "reader_session.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "sync/kosync.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QUrl>

namespace kobalt::crosspoint {
bool supportsBook(const QString &identity)
{
    const auto path = QUrl(identity).toLocalFile().toLower();
    return identity.startsWith("file://")
            && (path.endsWith(".epub") || path.endsWith(".epub3") || path.endsWith(".kepub"));
}

namespace {
using kosync::AnnotationResult;
using strings::get;

// Planning can outlive a cancelled exchange. Never join the profile worker on cancellation.
storage::RecordWriter &exchangeWriter()
{
    static storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
    return writer;
}

class Exchange final : public QObject
{
public:
    Exchange(QObject *owner, kosync::Client &account, ReaderSession &reader,
             HighlightSession &marks, BookmarkSession &pins, Done callback, Review choice)
        : QObject(owner),
          client(&account),
          accountIdentity(account.deferredAccount()),
          session(&reader),
          highlights(&marks),
          bookmarks(&pins),
          done(std::move(callback)),
          decision(std::move(choice)),
          channel(*this, nullptr, nullptr)
    {
        setObjectName("crosspointExchange");
        document = account.filenameMatching() ? reader.syncFilenameDigest() : reader.syncDigest();
        scope.provider = "crosspoint";
        // Existing pairings use QUrl's display form, including decoded spaces.
        const auto server = QUrl(account.server()).toString();
        scope.accountDocumentHash = QString::fromLatin1(
                QCryptographicHash::hash((server + QChar(0) + account.username()).toUtf8()
                                                 + QByteArray(1, 0) + document,
                                         QCryptographicHash::Sha256)
                        .toHex());
    }

    void prepare()
    {
        if (parent()->property("cancelled").toBool() || !sameAccount() || !session || !highlights
            || !bookmarks || !highlights->writable() || !bookmarks->writable()
            || highlights->hasFailedSave() || bookmarks->hasFailedSave())
            return finish(get("crosspoint.busy"));
        snapshot = highlights->syncSnapshot();
        if (!snapshot || bookmarks->saving())
            return qt::later(50, this, [this] { prepare(); });
        generation = highlights->generation();
        editedNote = highlights->editedNote();
        editedPin = bookmarks->editedPin();
        bookmarkGeneration = bookmarks->editGeneration();
        pull(0, false);
    }

private:
    QPointer<kosync::Client> client;
    const QJsonObject accountIdentity;
    QPointer<ReaderSession> session;
    QPointer<HighlightSession> highlights;
    QPointer<BookmarkSession> bookmarks;
    Done done;
    Review decision;
    kosync::detail::Transport channel;

    QByteArray document;
    AnnotationScope scope;
    std::shared_ptr<HighlightStore> snapshot;
    QString editedNote, editedPin;
    quint64 generation = 0, bookmarkGeneration = 0;
    QJsonArray remote, remoteBookmarks;
    QSet<QString> ids;
    QJsonObject previous, delta;
    ClippingPlan plan;
    int checked = 0, patched = 0, sent = 0, sentBookmarks = 0;
    // Two seconds at most, so that an unusual book does not stop the exchange.
    static constexpr int maxPageWaits = 40;
    int pageWaits = 0;

    void finish(const QString &error, AnnotationResult result = AnnotationResult::Failed)
    {
        auto callback = std::move(done);
        if (callback)
            callback(error, result,
                     result == AnnotationResult::Committed ? std::move(plan.reviews)
                                                           : QVector<Review>{});
    }

    bool sameAccount() const
    {
        return client && client->syncAnnotations() && client->deferredAccount() == accountIdentity;
    }

    bool current() const
    {
        return parent() && !parent()->property("cancelled").toBool() && sameAccount() && session
                && highlights && bookmarks && highlights->generation() == generation
                && bookmarks->editGeneration() == bookmarkGeneration
                && (highlights->editedNote().isEmpty() || highlights->editedNote() == editedNote)
                && (bookmarks->editedPin().isEmpty() || bookmarks->editedPin() == editedPin);
    }

    void requestFailed(const QString &error)
    {
        finish(error, current() ? AnnotationResult::RequestFailed : AnnotationResult::Failed);
    }

    void pull(qint64 cursor, bool pins)
    {
        client->clippings(
                channel, document, cursor, {},
                [this, cursor, pins](int status, const QJsonObject &page, QString error) {
                    if (!current())
                        return finish(get("crosspoint.busy"));
                    if (!error.isEmpty()) {
                        if (status == 404 || status == 405 || status == 501)
                            return requestFailed(error);
                        return finish(error);
                    }
                    const double cursorValue = page["cursor"].toDouble(-1);
                    if (cursorValue < 0 || cursorValue > 9007199254740991.0
                        || cursorValue != qint64(cursorValue))
                        return requestFailed(get("kosync.invalid_response"));
                    const qint64 next = qint64(cursorValue);
                    const auto items = page["items"].toArray();
                    if (status != 200 || page["sync_version"].toInt() != 2
                        || page["document"].toString() != QString::fromLatin1(document)
                        || !page["items"].isArray() || !page["more"].isBool() || next < cursor
                        || (page["more"].toBool() && (next == cursor || items.isEmpty()))
                        || items.size() > 8)
                        return requestFailed(get("kosync.invalid_response"));
                    for (const auto &entry : items) {
                        const auto row = entry.toObject();
                        const auto id = row["id"].toString();
                        if (id.isEmpty() || id.size() > maxItemIdLength || ids.contains(id)
                            || ids.size() >= 4000
                            || (row["deleted"].toInt(-1) != 0 && row["deleted"].toInt(-1) != 1))
                            return finish(get("kosync.invalid_response"));
                        // Only an explicit empty name or cleared note can erase saved text.
                        const auto value = row[pins ? "name" : "note"];
                        if (!row["deleted"].toInt() && !value.isString()
                            && (pins || !value.isNull()))
                            return finish(get("kosync.invalid_response"));
                        ids.insert(id);
                        // A color change sends the whole clipping. Keep the reader's
                        // layout fields or the server resets them to defaults.
                        QJsonObject selected;
                        for (auto key : { "id",         "deleted",    "revision",
                                          "text",       "spine",      "start_offset",
                                          "end_offset", "note",       "color",
                                          "chapter",    "created_at", "xpath",
                                          "percentage", "summary",    "name",
                                          "si",         "pp",         "pc",
                                          "vo",         "start_page", "end_page",
                                          "pages",      "start_word", "end_word",
                                          "words",      "para",       "layout_signature" }) {
                            if (row[key].isArray() || row[key].isObject()
                                || row[key].toString().size() > 4096)
                                return finish(get("kosync.invalid_response"));
                            selected.insert(key, row[key]);
                        }
                        (pins ? remoteBookmarks : remote).append(selected);
                    }
                    if (page["more"].toBool())
                        return pull(next, pins);
                    ids.clear();
                    if (!pins)
                        return pull(0, true);
                    preparePlan();
                },
                pins);
    }

    void preparePlan()
    {
        if (!current())
            return finish(get("crosspoint.busy"));
        auto marks = bookmarks->bookmarks();
        // Whole-book pages follow shortly after opening or a layout change.
        if (!marks.isEmpty() && pageWaits < maxPageWaits
            && (session->bookPages() <= 0 || !bookmarks->sync())) {
            ++pageWaits;
            return qt::later(50, this, [this] { preparePlan(); });
        }
        QHash<QString, double> percent;
        const int pages = session->bookPages();
        for (int i = 0; pages > 0 && i < marks.size(); ++i) {
            const int page = bookmarks->bookPage(i);
            if (page >= 0)
                percent.insert(marks[i].position, qMin(1., double(page) / pages));
        }
        auto result = std::make_shared<ClippingPlan>();
        auto state = std::make_shared<QJsonObject>();
        if (decision.scope != scope.accountDocumentHash)
            decision = {};
        exchangeWriter().post(
                [path = session->syncPath(), digest = session->syncDigest(), store = snapshot,
                 items = remote, pins = remoteBookmarks, marks, percent, result, state,
                 decision = decision, scope = scope, editedNote = editedNote,
                 editedPin = editedPin] {
                    QVector<Highlight> local;
                    QStringList ids;
                    for (const auto &h : store->highlights())
                        ids.append(h.id);
                    if ((!ids.isEmpty() && !store->details(ids, &local))
                        || !AnnotationDatabase::exchangeState(store->syncBook(), scope, state.get(),
                                                              false))
                        return false;
                    *result =
                            planClippings(path, digest, local, items, *state, decision, editedNote);
                    planBookmarks(*result, marks, pins, percent, decision, editedPin);
                    // Keep the sent values before the network can lose an acknowledgement.
                    auto &pending = result->pending;
                    if (!pending.isEmpty()
                        && !AnnotationDatabase::exchangeState(store->syncBook(), scope, &pending,
                                                              true))
                        return false;
                    for (auto it = pending.constBegin(); it != pending.constEnd(); ++it)
                        state->insert(it.key(), it.value());
                    return true;
                },
                [guard = QPointer<Exchange>(this), result, state](bool ok) {
                    qt::invoke(
                            QCoreApplication::instance(),
                            [guard, ok, result, state] {
                                if (!guard)
                                    return;
                                if (!ok)
                                    return guard->finish(get("crosspoint.busy"));
                                guard->previous = *state;
                                guard->plan = std::move(*result);
                                guard->verify();
                            },
                            Qt::QueuedConnection);
                });
    }

    void verify()
    {
        if (!current())
            return finish(get("crosspoint.busy"));
        if (checked == plan.incoming.size())
            return verifyBookmarks();
        if (session->busy())
            return qt::later(50, this, [this] { verify(); });
        const auto row = plan.incoming.at(checked);
        const auto layout = session->layoutRevision();
        session->textRange(row.start, row.end,
                           [guard = QPointer<Exchange>(this), row, layout](TextRange range) {
                               if (!guard)
                                   return;
                               // A layout change invalidates both queries. Retry the same passage.
                               if (!guard->current() || guard->session->layoutRevision() != layout)
                                   return guard->verify();
                               if (range.text.simplified() != row.text.simplified())
                                   return guard->skipPassage();
                               guard->checkOverlap(row, layout);
                           });
    }

    void skipPassage()
    {
        const auto key = "h" + wireId(plan.incoming.at(checked++).id);
        plan.state.insert(key, previous.value(key));
        ++plan.skipped;
        verify();
    }

    void checkOverlap(const Highlight &row, quint64 layout)
    {
        // Include earlier imports in this exchange. A move may overlap its own old range.
        int replace = -1;
        QVector<QPair<QString, QString>> others;
        others.reserve(plan.local.size());
        for (int i = 0; i < plan.local.size(); ++i) {
            const auto &h = plan.local.at(i);
            if (h.id == row.id)
                replace = i;
            else
                others.append({ h.start, h.end });
        }
        if (replace < 0 && plan.local.size() >= HighlightStore::maxHighlights)
            return skipPassage();
        session->intersectingRanges(
                row.start, row.end, std::move(others),
                [guard = QPointer<Exchange>(this), row, layout, replace](QVector<int> hits) {
                    if (!guard)
                        return;
                    if (!guard->current() || !guard->session->canReadLayout(layout))
                        return guard->verify();
                    if (!hits.isEmpty())
                        return guard->skipPassage();
                    if (replace < 0)
                        guard->plan.local.append(row);
                    else
                        guard->plan.local[replace] = row;
                    guard->plan.changed = true;
                    ++guard->checked;
                    guard->verify();
                });
    }

    void verifyBookmarks()
    {
        QSet<QString> known;
        for (const auto &mark : bookmarks->bookmarks())
            known.insert(mark.position);
        QStringList positions;
        for (const auto &mark : plan.bookmarks)
            if (!known.contains(mark.position))
                positions.append(mark.position);
        if (positions.isEmpty())
            return push();
        session->bookmarkPages(positions,
                               [guard = QPointer<Exchange>(this), positions](QVector<int> pages) {
                                   if (!guard)
                                       return;
                                   if (!guard->current() || pages.size() != positions.size())
                                       return guard->finish(get("crosspoint.busy"));
                                   for (int i = 0; i < pages.size(); ++i) {
                                       if (pages[i] >= 0)
                                           continue;
                                       auto &plan = guard->plan;
                                       ++plan.skipped;
                                       for (int j = plan.bookmarks.size() - 1; j >= 0; --j)
                                           if (plan.bookmarks.at(j).position == positions[i])
                                               plan.bookmarks.removeAt(j);
                                       for (const auto &value : guard->remoteBookmarks) {
                                           const auto item = value.toObject();
                                           if (item["xpath"].toString() == positions[i])
                                               plan.state.remove("b" + item["id"].toString());
                                       }
                                   }
                                   guard->push();
                               });
    }

    void push()
    {
        if (!current())
            return finish(get("crosspoint.busy"));
        if (patched < plan.patches.size()) {
            auto body = plan.patches.at(patched++).toObject();
            const auto id = body.take("id").toString();
            return client->patchNote(
                    channel, document, id, body, [this](int status, QJsonObject, QString error) {
                        // A concurrent edit invalidated this revision. Preserve
                        // the draft and pull both copies again on the next sync.
                        if (status == 409)
                            return finish(get("crosspoint.stale"));
                        if (status != 200 || !error.isEmpty())
                            return finish(error.isEmpty() ? get("kosync.invalid_response") : error);
                        push();
                    });
        }
        const bool pins = sent == plan.uploads.size();
        const auto &rows = pins ? plan.bookmarkUploads : plan.uploads;
        const int start = pins ? sentBookmarks : sent;
        if (start < rows.size()) {
            QJsonArray batch;
            for (int i = start; i < rows.size() && i < start + 8; ++i)
                batch.append(rows.at(i));
            return client->clippings(
                    channel, document, 0, batch,
                    [this, pins, count = batch.size()](int status, const QJsonObject &answer,
                                                       QString error) {
                        if (!error.isEmpty())
                            return finish(error);
                        if (status != 200 || answer["accepted"].toInt(-1) != count)
                            return finish(get("kosync.invalid_response"));
                        (pins ? sentBookmarks : sent) += count;
                        push();
                    },
                    pins);
        }
        // Each imported row must commit with its server ID, even if the
        // reader cancels or deletes it before the save callback runs.
        const bool changedPins = plan.bookmarks != bookmarks->bookmarks();
        AnnotationPairings marks{ scope, {} }, pinChanges{ scope, {} };
        for (auto it = plan.state.constBegin(); it != plan.state.constEnd(); ++it) {
            if (it.value() == previous.value(it.key()))
                continue;
            auto &target = it.key().startsWith("h") ? (plan.changed ? marks.rows : delta)
                                                    : (changedPins ? pinChanges.rows : delta);
            target.insert(it.key(), it.value());
        }
        if (plan.changed && !highlights->applySync(generation, std::move(plan.local), marks))
            return finish(get("crosspoint.busy"));
        generation = highlights->generation();
        if (changedPins && !bookmarks->applySync(std::move(plan.bookmarks), pinChanges))
            return finish(get("crosspoint.busy"));
        bookmarkGeneration = bookmarks->editGeneration();
        saved();
    }

    void saved()
    {
        if (!current() || highlights->hasFailedSave() || bookmarks->hasFailedSave())
            return finish(get("annotations.change_not_saved"));
        if (highlights->saving() || bookmarks->saving())
            return qt::later(50, this, [this] { saved(); });
        exchangeWriter().post(
                [book = snapshot->syncBook(), delta = delta, scope = scope]() mutable {
                    return delta.isEmpty()
                            || AnnotationDatabase::exchangeState(book, scope, &delta, true);
                },
                [guard = QPointer<Exchange>(this)](bool ok) {
                    qt::invoke(
                            QCoreApplication::instance(),
                            [guard, ok] {
                                if (!guard)
                                    return;
                                if (!guard->current())
                                    return guard->finish(get("crosspoint.busy"));
                                if (!ok)
                                    return guard->finish(get("kosync.storage_error"));
                                auto &plan = guard->plan;
                                for (auto &review : plan.reviews)
                                    review.scope = guard->scope.accountDocumentHash;
                                const int count = plan.conflicts + plan.skipped;
                                QStringList reasons;
                                const auto reason = [&](const char *key, int items) {
                                    if (items > 0)
                                        reasons.append(get(key).arg(items));
                                };
                                reason("crosspoint.mixed_conflicts", plan.reviews.size());
                                reason("crosspoint.mixed_diverged",
                                       plan.conflicts - plan.reviews.size());
                                reason("crosspoint.mixed_unsupported", plan.skipped);
                                QString message;
                                if (count == 1)
                                    message =
                                            get(!plan.reviews.isEmpty()  ? "crosspoint.conflict_one"
                                                        : plan.conflicts ? "crosspoint.diverged_one"
                                                                         : "crosspoint.result_one");
                                else if (reasons.size() > 1) {
                                    message = get("crosspoint.mixed")
                                                      .arg(count)
                                                      .arg(reasons.join(QStringLiteral(", ")));
                                    if (!plan.reviews.isEmpty())
                                        message += ' ' + get("crosspoint.mixed_compare");
                                } else if (count > 1)
                                    message = get(!plan.reviews.isEmpty()  ? "crosspoint.conflict"
                                                          : plan.conflicts ? "crosspoint.diverged"
                                                                           : "crosspoint.result")
                                                      .arg(count);
                                guard->finish(message, AnnotationResult::Committed);
                            },
                            Qt::QueuedConnection);
                });
    }
};
} // namespace

void synchronize(QObject *owner, kosync::Client &client, ReaderSession &reader,
                 HighlightSession &marks, BookmarkSession &pins, Done done, Review decision)
{
    (new Exchange(owner, client, reader, marks, pins, std::move(done), std::move(decision)))
            ->prepare();
}
} // namespace kobalt::crosspoint
