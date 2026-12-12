#include "preferences_store.h"
#include "reading/appearance_settings.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/save_wait.h"
#include <QCoreApplication>
#include <QPointer>
#include <utility>

namespace kobalt::reader {
namespace {
QJsonObject globalWithLayout(const QJsonObject &values, const QJsonObject &state)
{
    auto global = appearance::globalPreferences(values);
    appearance::rememberTextLayout(global, state);
    appearance::rememberPageMargins(global, state);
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

void PreferencesStore::persistApplied(const QJsonObject &before, const QJsonObject &next)
{
    for (auto it = next.begin(); it != next.end(); ++it)
        current[it.key()] = it.value();
    ++pending;
    QPointer<PreferencesStore> guard(this);
    writer.post(
            [path = path, before, next] { return storage::updatePreferences(path, before, next); },
            [guard](bool saved) {
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, saved] {
                            if (!guard)
                                return;
                            --guard->pending;
                            saves::settled();
                            if (!saved)
                                guard->showError();
                        },
                        Qt::QueuedConnection);
            });
}

void PreferencesStore::saveBeforeApply(const QJsonObject &next, const QJsonObject &state,
                                       std::function<void(bool)> done)
{
    const auto before = appearance::globalPreferences(current);
    auto global = appearance::globalPreferences(next);
    // ReadingBook saves margin edits. Other settings can still have the opening values.
    appearance::rememberTextLayout(global, state);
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
