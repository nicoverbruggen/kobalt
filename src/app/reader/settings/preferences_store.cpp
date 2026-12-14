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
                                   std::function<void()> showError)
    : path(paths.preferences()), current(current), showError(std::move(showError))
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

void PreferencesStore::persistApplied(const QJsonObject &before, const QJsonObject &next)
{
    logChanges(before, next);
    for (auto it = next.begin(); it != next.end(); ++it)
        current[it.key()] = it.value();
    if (discarded)
        return;
    ++pending;
    writeChange(before, next, [this](bool saved) {
        changeSettled();
        if (!saved)
            showError();
    });
}

void PreferencesStore::changeSettled()
{
    --pending;
    saves::settled();
}

void PreferencesStore::writeChange(const QJsonObject &before, const QJsonObject &next,
                                   std::function<void(bool)> done)
{
    QPointer<PreferencesStore> guard(this);
    writer.post(
            [path = path, before, next] { return storage::updatePreferences(path, before, next); },
            [guard, done = std::move(done)](bool saved) {
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, saved, done] {
                            if (guard && !guard->discarded)
                                done(saved);
                        },
                        Qt::QueuedConnection);
            });
}

void PreferencesStore::postDraft(const QJsonObject &before, const QJsonObject &next,
                                 std::function<void(bool)> done, int attempt)
{
    if (discarded)
        return;
    if (attempt == 1)
        ++pending;
    writeChange(before, next, [this, before, next, done = std::move(done), attempt](bool saved) {
        // Keep one pending edit across retries. The final book checkpoint needs
        // the privacy decision from this draft, even if the first write failed.
        if (!saved && drainingDraft && attempt < 3) {
            qt::later(100, this, [this, before, next, done, attempt] {
                postDraft(before, next, done, attempt + 1);
            });
            return;
        }
        changeSettled();
        if (saved || !drainingDraft) {
            done(saved);
            return;
        }
        diagnostic("settings-handoff-save-failed", { { "attempts", attempt } },
                   DiagnosticSeverity::Error);
        failedDraft = [this, before, next, done](bool retry) {
            if (retry)
                postDraft(before, next, done);
            else
                done(false);
        };
    });
}

void PreferencesStore::retryFailedDraft()
{
    if (failedDraft)
        std::exchange(failedDraft, {})(true);
}

void PreferencesStore::abandonFailedDraft()
{
    if (failedDraft) {
        lostDraft = true;
        std::exchange(failedDraft, {})(false);
    }
}

bool PreferencesStore::discardQueued()
{
    // USB handoff retires this writer. Dropped jobs have no completion.
    discarded = true;
    failedDraft = {};
    pending = 0;
    return writer.discardQueued();
}

void PreferencesStore::saveDraft(const QJsonObject &next, const QJsonObject &state,
                                 std::function<void(const QJsonObject &, bool)> done)
{
    const auto before = appearance::globalPreferences(current);
    const auto global = globalForEdit(next, state);
    if (global == before) {
        done(next, true);
        return;
    }
    postDraft(before, global, [this, initial = current, next, done = std::move(done)](bool saved) {
        // Keep edits already applied in this session while the draft was queued.
        auto applied = next;
        if (saved && initial != current) {
            for (auto it = initial.begin(); it != initial.end(); ++it)
                if (!current.contains(it.key()))
                    applied.remove(it.key());
            for (auto it = current.constBegin(); it != current.constEnd(); ++it)
                if (it.value() != initial.value(it.key()))
                    applied.insert(it.key(), it.value());
        }
        done(applied, saved);
    });
}

void PreferencesStore::saveBeforeApply(const QJsonObject &next, const QJsonObject &state,
                                       std::function<void(bool)> done)
{
    const auto before = appearance::globalPreferences(current);
    const auto global = globalForEdit(next, state);
    if (global == before) {
        done(true);
        return;
    }

    // Settings must be able to undo this exact change on failure. Use the same
    // writer so this edit follows every earlier applied setting.
    mainthread::AllowBlocking allow("settings write");
    const bool saved = writer.writeNow([path = path, before, global] {
        return storage::updatePreferences(path, before, global);
    });
    if (!saved)
        showError();
    done(saved);
}

void PreferencesStore::markActivityWelcomeSeen()
{
    current[QStringLiteral("activity_welcome_seen")] = true;
    // A failed save only means showing the welcome again next time.
    writer.post(
            [path = path] {
                return storage::updatePreferences(
                        path, qt::object({ { "activity_welcome_seen", false } }),
                        qt::object({ { "activity_welcome_seen", true } }));
            },
            {});
}
} // namespace kobalt::reader
