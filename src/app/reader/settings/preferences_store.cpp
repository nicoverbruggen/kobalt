#include "preferences_store.h"
#include "reading/appearance_settings.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/save_wait.h"
#include <QCoreApplication>
#include "model/sleep_settings.h"
#include <QRegularExpression>
#include <QPointer>
#include <utility>

namespace kobalt::reader {
namespace {
QJsonObject globalWithLayout(const QJsonObject &values, const QJsonObject &state)
{
    return appearance::mergeLayoutMemory(appearance::globalPreferences(values),
                                         appearance::layoutMemory(state));
}

QJsonObject globalForEdit(const QJsonObject &next, const QJsonObject &state)
{
    auto global = appearance::globalPreferences(next);
    // ReadingBook saves margin edits. Other settings can still have the opening values.
    appearance::rememberTextLayout(global, state);
    return global;
}

bool usable(storage::ReadStatus status)
{
    return status == storage::ReadStatus::Ok || status == storage::ReadStatus::Missing;
}
} // namespace

PreferencesStore::PreferencesStore(const storage::Paths &paths, QJsonObject &current,
                                   std::function<void()> showError,
                                   std::function<bool()> inSettings)
    : path(paths.preferences()),
      current(current),
      showError(std::move(showError)),
      inSettings(std::move(inSettings))
{
}

storage::JsonRead PreferencesStore::load(const QJsonObject &bookLayout)
{
    // Missing and damaged settings both use defaults. Log only the damaged file.
    const auto saved = storage::readPreferences(path);
    if (!usable(saved.status))
        diagnostic("settings-unreadable", { { "status", storage::readStatusName(saved.status) } },
                   false);
    current = appearance::readerPreferences(saved.object, bookLayout);
    return saved;
}

void PreferencesStore::rememberLayoutBeforeInput(const storage::JsonRead &saved,
                                                 const QJsonObject &state)
{
    if (!usable(saved.status))
        return;
    const auto global = globalWithLayout(current, state);
    if (global == saved.object)
        return;

    // The shared layout must be on disk before the window accepts input.
    mainthread::AllowBlocking allow("remembered layout before reader input");
    if (!storage::updatePreferences(path, saved.object, global))
        diagnostic("last-appearance-unsaved", {}, DiagnosticSeverity::Error);
}

// Skip defaults on first save. Log only simple values and choice tokens.
// Never include the sleep greeting, even when it looks like a choice token.
void PreferencesStore::logChanges(const QJsonObject &previous, const QJsonObject &next,
                                  bool defaults)
{
    const auto loggable = [](const QJsonValue &value) {
        static const QRegularExpression token(QStringLiteral("^[a-z0-9_-]{1,32}$"));
        return value.isBool() || value.isDouble()
                || (value.isString() && token.match(value.toString()).hasMatch());
    };
    const QStringList typed = { QString::fromLatin1(kobalt::sleep::greetingKey) };
    for (auto it = next.begin(); it != next.end(); ++it) {
        const auto before = previous.value(it.key());
        const auto after = it.value();
        if (before == after)
            continue;
        if (before.isUndefined())
            continue;
        QJsonObject fields;
        fields["setting"] = it.key();
        const bool values = !typed.contains(it.key());
        if (values && loggable(before))
            fields["previous"] = before;
        if (values && loggable(after))
            fields["value"] = after;
        if (defaults)
            fields["restore_defaults"] = true;
        kobalt::diagnostic("setting-changed", fields, kobalt::DiagnosticSeverity::Activity);
    }
}

// Only track keys we edited. The writer merges these deltas with the latest
// file, including changes made by the Library. Retain the first value until
// the write starts, so toggling a switch back can cancel a queued edit.
void PreferencesStore::Changes::add(const QJsonObject &from, const QJsonObject &to)
{
    const auto change = [&](const QString &key) {
        if (from.value(key) == to.value(key))
            return;
        if (!keys.contains(key))
            before.insert(key, from.value(key));
        keys.insert(key);
        after.insert(key, to.value(key));
    };
    for (auto it = from.begin(); it != from.end(); ++it)
        change(it.key());
    for (auto it = to.begin(); it != to.end(); ++it)
        if (!from.contains(it.key()))
            change(it.key());
}

void PreferencesStore::persistApplied(const QJsonObject &before, const QJsonObject &next)
{
    logChanges(before, next);
    for (auto it = next.begin(); it != next.end(); ++it)
        current[it.key()] = it.value();
    queue(before, next);
}

void PreferencesStore::apply(const QJsonObject &next, const QJsonObject &state)
{
    logChanges(current, next);
    const auto before = appearance::globalPreferences(current);
    current = next;
    queue(before, globalForEdit(next, state));
}

void PreferencesStore::queue(const QJsonObject &before, const QJsonObject &after)
{
    if (discarded)
        return;
    if (draftDone) {
        afterDraft.add(before, after);
        return;
    }
    if (inSettings()) {
        deferred.add(before, after);
        return;
    }
    queued.add(before, after);
    submit();
}

void PreferencesStore::submit()
{
    if (discarded || writing || failedDraft)
        return;
    failedApplied = false;
    auto applied = std::exchange(queued, {});
    const bool closing = bool(draftDone);
    auto changes = applied;
    if (closing) {
        changes.add(draft.before, draft.after);
        draft = {};
    }
    if (changes.empty()) {
        if (closing) {
            QPointer<PreferencesStore> guard(this);
            std::exchange(draftDone, {})(true);
            if (guard && !queued.empty())
                submit();
        }
        return;
    }
    writing = true;
    submitted = changes;
    post(changes, [this, applied, closing](bool saved) mutable {
        const bool newer = !queued.empty() || (!closing && draftDone) || !afterDraft.keys.isEmpty();
        if (!saved) {
            applied.add(queued.before, queued.after);
            queued = std::move(applied);
            failedApplied = !queued.empty();
        }
        // The next batch starts only after this result. A reversal while
        // writing must be compared with the value that actually reached disk.
        writing = false;
        QPointer<PreferencesStore> guard(this);
        if (closing)
            std::exchange(draftDone, {})(saved);
        // A waiting Close retries these edits and owns the error dialog.
        else if (failedApplied && !drainingDraft && !draftDone)
            showError();
        if (guard && newer)
            submit();
        saves::settled();
    });
}

void PreferencesStore::post(const Changes &changes, std::function<void(bool)> done, int attempt)
{
    QPointer<PreferencesStore> guard(this);
    writer.post(
            [path = path, changes] {
                return storage::updatePreferences(path, changes.before, changes.after);
            },
            [guard, changes, done, attempt](bool saved) {
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, changes, done, attempt, saved] {
                            if (!guard || guard->discarded)
                                return;
                            if (saved || !guard->drainingDraft) {
                                done(saved);
                                return;
                            }
                            if (attempt < 3) {
                                qt::later(100, guard, [guard, changes, done, attempt] {
                                    if (guard && !guard->discarded)
                                        guard->post(changes, done, attempt + 1);
                                });
                                return;
                            }
                            diagnostic("settings-handoff-save-failed", { { "attempts", attempt } },
                                       DiagnosticSeverity::Error);
                            guard->writing = false;
                            guard->failedDraft = [guard, changes, done] {
                                guard->writing = true;
                                guard->post(changes, done);
                            };
                            saves::settled();
                        },
                        Qt::QueuedConnection);
            });
}

void PreferencesStore::retryApplied()
{
    if (failedApplied)
        submit();
}

QJsonObject PreferencesStore::discardUnsaved()
{
    auto saved = current;
    if (draftDone)
        return saved;
    queued.add(deferred.before, deferred.after);
    for (const auto &key : queued.keys)
        saved.insert(key, queued.before.value(key));
    queued = deferred = {};
    failedApplied = false;
    if (writing) {
        // This write can still succeed. The next one then puts the old values back.
        for (const auto &key : submitted.keys)
            saved.insert(key, submitted.before.value(key));
        queued.add(submitted.after, submitted.before);
    }
    return saved;
}

void PreferencesStore::saveApplied()
{
    // Only confirmed changes have reached deferred. The panel owns its draft.
    if (!draftDone) {
        queued.add(deferred.before, deferred.after);
        deferred = {};
        submit();
    }
}

void PreferencesStore::drainDraft()
{
    drainingDraft = true;
    // A saving handoff can arrive while Settings is still open.
    saveApplied();
}

void PreferencesStore::retryFailedDraft()
{
    if (failedDraft)
        std::exchange(failedDraft, {})();
}

void PreferencesStore::abandonFailedDraft()
{
    if (failedDraft) {
        lostDraft = true;
        failedDraft = {};
        queued = deferred = draft = afterDraft = {};
        failedApplied = false;
        if (draftDone)
            std::exchange(draftDone, {})(false);
    }
}

bool PreferencesStore::discardQueued()
{
    // USB retires this writer. A dropped job has no completion, so retract
    // any pending sleep privacy change before the reader goes away.
    discarded = true;
    failedDraft = {};
    if (draftDone)
        std::exchange(draftDone, {})(false);
    queued = deferred = draft = afterDraft = {};
    writing = failedApplied = false;
    return writer.discardQueued();
}

void PreferencesStore::saveDraft(const QJsonObject &next, const QJsonObject &state,
                                 std::function<void(const QJsonObject &, bool)> done)
{
    const auto before = appearance::globalPreferences(current);
    draft = deferred;
    const auto target = globalForEdit(next, state);
    draft.add(before, target);
    draftDone = [this, target, next, done = std::move(done)](bool saved) {
        // If Close failed, keep confirmed edits in order, starting at the
        // original value on disk. The panel still owns the unconfirmed draft.
        if (!saved)
            queued.add(deferred.before, deferred.after);
        deferred = {};
        // Edits made after Close take precedence, even if a key was changed
        // back to its original value while the draft waited for the writer.
        auto applied = next;
        if (saved) {
            for (const auto &key : afterDraft.keys) {
                applied.insert(key, current.value(key));
                afterDraft.before.insert(key, target.value(key));
            }
        }
        queued.add(afterDraft.before, afterDraft.after);
        afterDraft = {};
        // submit() checked the queue before we restored the confirmed edits.
        if (!saved)
            failedApplied = !queued.empty();
        done(applied, saved);
    };
    submit();
}

void PreferencesStore::markActivityWelcomeSeen()
{
    const QString key = QStringLiteral("activity_welcome_seen");
    persistApplied(qt::object({ { key, current.value(key) } }), qt::object({ { key, true } }));
}
} // namespace kobalt::reader
