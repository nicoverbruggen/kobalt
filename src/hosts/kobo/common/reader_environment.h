#pragma once
#include "app/reader_interface.h"
#ifdef KOBALT_PACKAGE_READER
#  include "hosts/kobo/update/transaction.h"
#  include "build_info.h"
#  include "installation.h"
#  include "native_fallback.h"
#  include "native_lifecycle.h"
#  include "update_wifi.h"
#  include <QRunnable>
#  include <QThreadPool>
#endif
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "assets/system_fonts.h"
#include "diagnostics.h"
#include "dictionary_scan.h"
#include "last_boot.h"
#include "settings/preferences.h"
#include "publication/native_resources.h"
#include "storage/preview_store.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "support/diagnostics.h"
#include "support/strings.h"
#include "support/main_thread.h"
#include "engine/engine_worker.h"
#include "support/qt_compat.h"
#include "ui/style/fonts.h"
#ifdef KOBALT_SCENARIO_PLAYER
#  include "tools/scenario/files.h"
#endif
#include <QCoreApplication>
#include <QPointer>
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>

namespace kobalt::nickel {
inline constexpr auto configDir = KOBALT_CONFIG_DIR;
#ifdef KOBALT_PACKAGE_READER
inline constexpr auto profileDir = KOBALT_CONFIG_DIR "/userdata";
#else
inline constexpr auto profileDir = configDir;
#endif
inline constexpr auto selectionPath = KOBALT_CONFIG_DIR "/config.json";
#ifdef KOBALT_READER_HARDWARE
inline constexpr auto startupPath = KOBALT_CONFIG_DIR "/startup-session";
inline constexpr auto activePath = KOBALT_CONFIG_DIR "/active-session.json";
inline constexpr auto stateReport = KOBALT_CONFIG_DIR "/diagnostics/state.json";
inline constexpr auto sessionReport = KOBALT_CONFIG_DIR "/diagnostics/session.json";
#else
inline constexpr auto activePath = "/instance/kobalt-active";
inline constexpr auto stateReport = "/instance/artifacts/kobalt-state.json";
inline constexpr auto sessionReport = "/instance/artifacts/kobalt-session.json";
#endif

// Nickel owns one environment for the loaded modification. Sessions receive
// values from it; engine and UI code do not look up a platform environment.
struct ReaderEnvironment
{
#ifdef KOBALT_PACKAGE_READER
    // The bootstrap protocol also has to work with previously installed versions.
    const QString activationToken = QString::fromLatin1(qgetenv("KOBALT_TRIAL_TOKEN"));
    const Installation installation{ QStringLiteral(KOBALT_CONFIG_DIR "/releases/current"),
                                     QStringLiteral(KOBALT_VERSION),
                                     QString::fromLatin1(kobaltCommit) };
    Validation validation = Validation::CheckingAssets;
    bool verifiedOpeningPendingFonts = false;
    QJsonObject sampleSettings;
    std::shared_ptr<AssetBundle> validationAssets;
    // The coordinator shows or closes the validation window.
    std::function<void()> validationChanged;

    // The window can show before the asset check ends. A new package has no
    // record of an earlier check, so that check reads every file and can take
    // many seconds. The window uses fonts that were checked on their own.
    bool loadValidationFonts()
    {
        return validationAssets && ui::initializeOpeningFonts(*validationAssets);
    }

    // The worker makes `assets` available before it reads the interface fonts,
    // and they arrive here later still. Until then, a font that does not load
    // says nothing about the installation.
    bool canValidateInstallation() const
    {
        return validation == Validation::Pending && assetsAvailable() && !preparingOpeningFonts;
    }

    void installationFailed(const QString &message)
    {
        if (validation == Validation::Failed)
            return;
        validation = Validation::Failed;
        sampleSettings = {};
        if (validationChanged)
            validationChanged();
        const bool revert = !activationToken.isEmpty();
        auto *alert = new NativeErrorAlert(qApp);
        alert->request(message + QStringLiteral("\n\n")
                               + strings::get(revert ? "native_ui.validation_restore"
                                                     : "native_ui.validation_reinstall"),
                       [revert] {
                           if (revert && !NativeLifecycle::stockStorageBlocked())
                               NativeLifecycle::restartForPackageUpdate();
                       });
    }

    const ReaderInterface *interface() const { return &readerInterface(); }
    explicit ReaderEnvironment(const QString &assetRoot = QStringLiteral(
                                       KOBALT_CONFIG_DIR "/releases/current/package/assets"))
#else
    const ReaderInterface *interface() const { return &readerInterface(); }
    explicit ReaderEnvironment(const QString &assetRoot = QStringLiteral(KOBALT_CONFIG_DIR
                                                                         "/assets"))
#endif
        : assets(assetRoot, QStringLiteral(KOBALT_VERSION), AssetBundle::Verification::Explicit)
    {
#ifdef KOBALT_READER_HARDWARE
#  ifdef KOBALT_PACKAGE_READER
        paths.preferencesFile = QStringLiteral("settings.json");
#  endif
        if (!diagnosticsRequested(QString::fromLatin1(configDir))) {
            paths.stateReport.clear();
            paths.sessionReport.clear();
        }
#endif
#ifdef KOBALT_SCENARIO_PLAYER
        const auto checks = scenario::checkProfile(QString::fromLatin1(configDir));
        if (!checks.isEmpty())
            paths.directory = checks;
#endif
    }

    void reportSession(const QJsonObject &report) const
    {
        if (!paths.sessionReport.isEmpty()
            && !sessionReports.tryPost([path = paths.sessionReport, report] {
                   return storage::writeJson(path, report);
               }))
            diagnostic("session-report-worker-unavailable", {}, DiagnosticSeverity::Warning);
    }

    void recordSuccessfulLaunch(quint64 (*storageGeneration)())
    {
#ifdef KOBALT_PACKAGE_READER
        if (validation != Validation::Ready)
            return;
#endif
        const auto release = QStringLiteral(KOBALT_VERSION);
        const auto permit = storageGeneration();
        if (!permit)
            return;
        if (!lastBoot.tryPost([this, directory = paths.directory, release, permit,
                               storageGeneration] {
                // USB revokes storage before draining this same lock.
                std::lock_guard<std::mutex> storage(stockStorageWork());
                if (lastRecordedRelease == release || storageGeneration() != permit)
                    return true;
                QFile version(QStringLiteral("/mnt/onboard/.kobo/version"));
                const auto firmware = version.open(QIODevice::ReadOnly)
                        ? diagnosticDeviceFields(version.read(512)).value("firmware").toString()
                        : QString();
                if (!recordLastBoot(directory, release, firmware)) {
                    diagnostic("last-boot-write-failed", {}, DiagnosticSeverity::Warning);
                    return false;
                }
                lastRecordedRelease = release;
                return true;
            }))
            diagnostic("last-boot-worker-unavailable", {}, DiagnosticSeverity::Warning);
    }

    AssetBundle assets;
    std::function<void()> assetsChanged;
    std::function<void(bool)> setSystemGrayscale;
    bool grayscaleConfirmed = false;

    // Both entry points call this only after the profile writer accepts the edit.
    void applySavedGrayscale(bool on)
    {
        if (on)
            grayscaleConfirmed = true;
        setSystemGrayscale(on);
    }

    // Manage Kobalt edits the same field as the reader. Merge on the profile
    // writer so changes to other preferences survive. USB can revoke access
    // before the job runs or before its result reaches the display.
    void saveSystemGrayscale(bool on, std::function<void(bool)> done)
    {
        const auto current = [permit = requestedStorage, storage = stockStorage] {
            return permit && (!storage || storage() == permit);
        };
        if (!setSystemGrayscale || !assetsAvailable() || !current()) {
            done(false);
            return;
        }
        grayscaleWriter.post(
                [path = paths.preferences(), current, on] {
                    std::lock_guard<std::mutex> lock(stockStorageWork());
                    auto edit = qt::object({ { appearance::systemGrayscaleKey, on } });
                    if (on)
                        edit[appearance::systemGrayscaleConfirmedKey] = true;
                    return current() && storage::updatePreferences(path, {}, edit);
                },
                [this, current, on, done](bool saved) {
                    qt::invoke(
                            qApp,
                            [this, current, on, done, saved] {
                                const bool accepted = saved && current();
                                if (accepted)
                                    applySavedGrayscale(on);
                                done(accepted);
                            },
                            Qt::QueuedConnection);
                });
    }

    bool verificationForStorage(quint64 permit) const
    {
        return permit && permit == requestedStorage;
    }

    bool assetsAvailable() const
    {
        return (!stockStorage || verificationForStorage(stockStorage())) && assets.available();
    }

    // Yield to boot or update work, but never hold up a later font read or
    // profile write. USB export and update backups need closed handles.
    static bool tryBatteryStorageWork(const std::function<bool()> &operation)
    {
        std::unique_lock<std::mutex> stock(stockStorageWork(), std::try_to_lock);
        if (!stock.owns_lock())
            return false;
        std::unique_lock<std::mutex> battery(batteryStorageWork(), std::try_to_lock);
        stock.unlock();
        return battery.owns_lock() && operation();
    }

    // Called after the engine has released its book and native publication.
    static void releaseReaderStorage(std::function<void()> finished)
    {
        // A cancelled preload or moved-book lookup can post an inspected EPUB
        // while the profile drains. Queue the handoff after those results so
        // their file descriptors close before Nickel exports the volume.
        storage::closeProfile();
        releaseResourceConnections(std::move(finished));
    }

    // Called after the stock workflow revokes storage. Workers check availability
    // under their respective locks before touching files.
    static void afterStockStorageWork(std::function<void()> finished)
    {
        std::unique_lock<std::mutex> stock(stockStorageWork(), std::defer_lock);
        std::unique_lock<std::mutex> battery(batteryStorageWork(), std::defer_lock);
        dictionaryScan().cancel();
        if (!dictionaryScan().isRunning() && !storage::previewWorkPending()
            && std::try_lock(stock, battery) == -1) {
            battery.unlock();
            stock.unlock();
            finished();
            return;
        }
        qt::invoke(
                engineWorker(),
                [finished] {
                    finishStockStorageWork();
                    qt::invoke(qApp, finished, Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
    }

    // A battery job releases the stock lock once admitted. Drain that job
    // before copying userdata, then keep the stock lock to exclude new jobs.
    static std::unique_lock<std::mutex> lockForProfileCopy()
    {
        mainthread::blocking("stock storage work");
        std::unique_lock<std::mutex> stock(stockStorageWork());
        std::lock_guard<std::mutex> battery(batteryStorageWork());
        return stock;
    }

    static void finishStockStorageWork()
    {
        dictionaryScan().wait();
        lockForProfileCopy();
        storage::finishPreviewWork();
    }

    // USB calls this only after draining the engine and releasing storage.
    // A cancelled USB cleanup must not invalidate an otherwise usable bundle.
    void invalidateAssets()
    {
        ++assetGeneration;
        preparedPlaceholders.clear();
        requestedStorage = 0;
        preparingOpeningFonts = false;
        cancelOpeningFontWait();
        finishHomeFontWait(false);
#ifdef KOBALT_PACKAGE_READER
        verifiedOpeningPendingFonts = false;
        validationAssets.reset();
#endif
        assets.invalidate();
        ui::setPreparedOpeningFonts(assets, {});
        if (assetsChanged)
            assetsChanged();
    }

    // A verified bundle can already admit a tap while its font bytes are still
    // being prepared. Only the active loading surface needs this continuation.
    void whenOpeningFontsReady(std::function<void()> ready)
    {
        // The worker can verify the bundle and then fail to read its fonts.
        // Read them again on the worker instead of refusing every opening
        // until the next USB session or restart.
        if (!preparingOpeningFonts && assetsAvailable() && !ui::openingFontsPrepared(assets))
            readOpeningFontsAgain();
        if (preparingOpeningFonts)
            openingFontsReady = std::move(ready);
        else
            ready();
    }

    void cancelOpeningFontWait() { openingFontsReady = {}; }

    // The Home frame can outlive an opening cancelled by sleep or power-off.
    bool deferHomeFonts(std::function<void(bool)> ready)
    {
        // As for an opening, a failed font read is tried again on the worker.
        if (!preparingOpeningFonts && assetsAvailable() && !ui::openingFontsPrepared(assets))
            readOpeningFontsAgain();
        if (!preparingOpeningFonts)
            return false;
        homeFontsReady = std::move(ready);
        return true;
    }

    bool canPrepareSpeculatively() const
    {
        return !preparingOpeningFonts && !startupPreparationCancelled;
    }

    void cancelStartupPreparation() { startupPreparationCancelled = true; }

    void verifyAssets(QObject *context, const char *reason, std::function<void(bool)> finished = {},
                      std::function<quint64()> storageGeneration = {})
    {
        invalidateAssets();
        preparingOpeningFonts = true;
        const auto generation = assetGeneration.load();
        stockStorage = storageGeneration;
        const auto permit = requestedStorage = storageGeneration ? storageGeneration() : 1;
        const auto current = [this, generation, storageGeneration, permit] {
            return generation == assetGeneration.load() && permit
                    && (!storageGeneration || storageGeneration() == permit);
        };
        const QPointer<QObject> guard(context);
        const bool boot = !systemFontsReady && qstrcmp(reason, "boot") == 0;
        qt::invoke(
                engineWorker(),
                [this, guard, generation, reason, finished, current, storageGeneration, permit,
                 boot] {
                    // Holding this lock never waits for a GUI callback. The queued
                    // result runs separately, after the last asset file is closed.
                    std::unique_lock<std::mutex> reading(stockStorageWork());
                    if (generation != assetGeneration.load())
                        return;
                    DiagnosticOperation operation("asset-verification");
#ifdef KOBALT_PACKAGE_READER
                    const bool validated = current() && installation.validated(activationToken);
                    if (!validated && current())
                        announceInstallation(generation);
#else
                    const bool validated = true;
#endif
                    const bool valid = current() && assets.verify(current);
                    auto fonts = valid ? ui::readOpeningFonts(assets, current) : ui::OpeningFonts{};
                    // Home can be the first screen after boot or USB. Read the
                    // preference under the same storage permit as the assets.
                    bool needSettings = bool(setSystemGrayscale);
#ifdef KOBALT_PACKAGE_READER
                    needSettings |= !validated;
#endif
                    const auto preferences = valid && needSettings && current()
                            ? storage::readPreferencesOnly(paths.preferences()).object
                            : QJsonObject{};
                    const bool grayscale =
                            preferences.value(appearance::systemGrayscaleKey).toBool();
                    const bool confirmed =
                            preferences.value(appearance::systemGrayscaleConfirmedKey).toBool();
                    const bool warm = boot && validated && valid && fonts && current();
                    QStringList placeholders, firmware;
                    if (warm) {
#ifdef KOBALT_PACKAGE_READER
                        // A verified, previously accepted installation can take an
                        // opening now. Keep the existing asynchronous font wait
                        // instead of sending that tap to Nickel during the scan.
                        qt::invoke(
                                qApp,
                                [this, guard, current] {
                                    if (guard && current()
                                        && validation == Validation::CheckingAssets)
                                        verifiedOpeningPendingFonts = true;
                                },
                                Qt::QueuedConnection);
#endif
                        DiagnosticOperation timing("prepare-placeholder-files");
                        placeholders = placeholderFontFiles(assets, bootCopies, current);
                    }
                    // Firmware fonts and temporary copies are outside USB storage.
                    reading.unlock();
                    const bool scan = warm && current();
                    if (scan) {
                        DiagnosticOperation timing("prepare-system-fonts");
                        firmware = systemFontFiles(QStringLiteral(KOBALT_SYSTEM_FONT_DIRECTORY),
                                                   bootCopies);
                    }
                    qt::invoke(
                            qApp,
                            [this, guard, generation, reason, valid, fonts, finished, grayscale,
                             confirmed, scan, placeholders, firmware,
#ifdef KOBALT_PACKAGE_READER
                             validated, preferences,
#endif
                             storageGeneration, permit] {
                                if (generation != assetGeneration.load())
                                    return;
                                const auto storage =
                                        storageGeneration ? storageGeneration() : permit;
                                if (!storage || storage != permit) {
                                    // Stock USB can start before a coordinator exists. If storage
                                    // already came back, check the new files before resuming a tap.
                                    if (guard && storage) {
                                        auto resume = std::move(openingFontsReady);
                                        verifyAssets(guard, reason, finished, storageGeneration);
                                        openingFontsReady = std::move(resume);
                                    } else {
                                        invalidateAssets();
                                        if (guard && finished)
                                            finished(false);
                                    }
                                    return;
                                }
#ifdef KOBALT_PACKAGE_READER
                                verifiedOpeningPendingFonts = false;
                                if (validation == Validation::CheckingAssets) {
                                    validation =
                                            validated ? Validation::Ready : Validation::Pending;
                                }
                                if (validation == Validation::Pending) {
                                    if (valid)
                                        sampleSettings = preferences;
                                    else
                                        installationFailed(
                                                strings::get("native_ui.missing_assets_message")
                                                        .arg(installation.version));
                                }
#endif
                                if (guard && setSystemGrayscale) {
                                    grayscaleConfirmed = confirmed;
                                    setSystemGrayscale(grayscale);
                                }
                                // Never replace a directory already used by an early opening.
                                if (guard && scan && !systemFontsReady) {
                                    systemFonts = firmware;
                                    systemFontsReady = true;
                                    preparedPlaceholders = placeholders;
                                    systemFontDirectory = bootCopies.directory();
                                }
                                ui::setPreparedOpeningFonts(assets, fonts);
                                preparingOpeningFonts = false;
                                finishHomeFontWait(bool(fonts));
                                auto resume = std::move(openingFontsReady);
                                openingFontsReady = {};
                                if (resume)
                                    resume();
                                if (!guard || generation != assetGeneration.load())
                                    return;
                                diagnostic("assets-checked",
                                           { { "reason", QString::fromLatin1(reason) },
                                             { "valid", valid } },
                                           valid ? DiagnosticSeverity::Activity
                                                 : DiagnosticSeverity::Warning);
                                if (assetsChanged)
                                    assetsChanged();
                                if (finished)
                                    finished(valid);
                            },
                            Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
    }

#ifdef KOBALT_PACKAGE_READER
    // Runs on the worker, before the asset check. Taps on books wait from here
    // on, so Nickel cannot open one behind the validation window.
    void announceInstallation(quint64 generation)
    {
        const auto current = [this, generation] {
            return generation == assetGeneration.load()
                    && (validation == Validation::CheckingAssets
                        || validation == Validation::Pending);
        };
        qt::invoke(
                qApp,
                [this, current] {
                    if (current())
                        validation = Validation::Pending;
                },
                Qt::QueuedConnection);
        // The running check holds the lock of `assets` until it ends, so the
        // window must not read its fonts through that bundle.
        const auto early = std::make_shared<AssetBundle>(assets.root(), installation.version);
        const auto fonts = ui::readSplashFonts(*early);
        if (!fonts)
            return;
        qt::invoke(
                qApp,
                [this, current, early, fonts] {
                    if (!current())
                        return;
                    ui::setPreparedOpeningFonts(*early, fonts);
                    validationAssets = early;
                    if (validationChanged)
                        validationChanged();
                },
                Qt::QueuedConnection);
    }

    void updatePackage(QObject *context, update::Operation op, const QString &receipt,
                       std::function<void(update::Result)> done,
                       std::function<void(update::Phase, int)> showProgress = {},
                       UpdateChannel channel = UpdateChannel::Beta)
    {
        struct Job final : QRunnable
        {
            UpdateWifiUse wifi;
            std::function<void()> work;

            void run() override { work(); }
        };

        auto *job = new Job;
        const auto permit = requestedStorage;
        const auto storage = stockStorage;
        const QPointer<QObject> guard(context);
        job->work = [this, op, receipt, permit, storage, guard, done, showProgress, channel] {
            update::Result result;
            {
                mainthread::blocking("Kobo update transaction");
                const auto lock =
                        op == update::Operation::Update || op == update::Operation::Prepare
                        ? lockForProfileCopy()
                        : std::unique_lock<std::mutex>(stockStorageWork());
                const auto available = [storage, permit] {
                    return permit && (!storage || storage() == permit);
                };
                if (available()) {
                    update::Progress progress;
                    update::Phase lastPhase = update::Phase::Download;
                    int lastPercent = -2;
                    if (showProgress) {
                        progress = [&](update::Phase phase, qint64 count, qint64 total) {
                            const int percent =
                                    total > 0 ? int(qMin(count, total) * 100 / total) : -1;
                            if (phase == lastPhase && percent == lastPercent)
                                return;
                            lastPhase = phase;
                            lastPercent = percent;
                            qt::invoke(
                                    qApp,
                                    [guard, showProgress, phase, percent] {
                                        if (guard)
                                            showProgress(phase, percent);
                                    },
                                    Qt::QueuedConnection);
                        };
                    }
                    result = update::transact(QStringLiteral(KOBALT_CONFIG_DIR), op, receipt,
                                              available, progress, channel);
                }
            }
            qt::invoke(
                    qApp,
                    [guard, result, done] {
                        if (guard)
                            done(result);
                    },
                    Qt::QueuedConnection);
        };
        QThreadPool::globalInstance()->start(job);
    }

    // Commit the installation only after a rendered sample. USB drains this
    // worker and revokes its permit before the computer gets the filesystem.
    void acceptInstallation(QObject *context, std::function<void(bool, bool, QString)> done)
    {
        const QPointer<QObject> guard(context);
        const auto permit = requestedStorage;
        const auto storage = stockStorage;
        qt::invoke(
                engineWorker(),
                [this, guard, permit, storage, done] {
                    std::lock_guard<std::mutex> lock(stockStorageWork());
                    const auto available = [storage, permit] {
                        return permit && (!storage || storage() == permit);
                    };
                    QString ticket;
                    bool accepted = available() && installation.record();
                    if (accepted && !activationToken.isEmpty()) {
                        const auto result = update::transact(QStringLiteral(KOBALT_CONFIG_DIR),
                                                             update::Operation::Accept,
                                                             activationToken, available);
                        accepted = result.state == update::State::Done;
                        ticket = result.returnTicket;
                    }
                    qt::invoke(
                            qApp,
                            [guard, accepted, available, done, ticket] {
                                if (guard)
                                    done(accepted, available(), ticket);
                            },
                            Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
    }

    // Once the reader has shown a page from the migrated profile, move the
    // legacy profile files into its backups. Runs at most once per process.
    void finishProfileMigration()
    {
        if (profileMigrationFinished)
            return;
        profileMigrationFinished = true;
        const auto permit = requestedStorage;
        const auto storage = stockStorage;
        qt::invoke(
                engineWorker(),
                [this, permit, storage] {
                    std::lock_guard<std::mutex> lock(stockStorageWork());
                    // USB took the storage: the next start tries again.
                    if (!permit || (storage && storage() != permit))
                        return;
                    mainthread::blocking("finish Kobo profile migration");
                    const auto result = update::transact(QStringLiteral(KOBALT_CONFIG_DIR),
                                                         update::Operation::FinishMigration);
                    if (result.state != update::State::Done)
                        diagnostic("profile-migration-cleanup-failed",
                                   qt::object({ { "detail", result.detail } }),
                                   DiagnosticSeverity::Warning);
                },
                Qt::QueuedConnection);
    }

    bool profileMigrationFinished = false;
#endif

    // Separate writers for a boot scan and a concurrent foreground opening.
    // Keep both directories alive while the engine or Qt can map their files.
    FontCopies bootCopies;
    FontCopies fontCopies;
    storage::Paths paths{ QString::fromLatin1(profileDir),
#ifdef KOBALT_READER_HARDWARE
                          QString::fromLatin1(startupPath),
#else
        {},
#endif
                          QString::fromLatin1(activePath), QString::fromLatin1(stateReport),
                          QString::fromLatin1(sessionReport) };
    EngineFontInputs fonts()
    {
        auto inputs = engineFontInputs(assets, {}, QStringLiteral("/mnt/onboard/fonts"));
        if (inputs.sources.bundled.isEmpty()) {
            return inputs;
        }
        if (!systemFontsReady) {
            systemFonts = systemFontFiles(QStringLiteral(KOBALT_SYSTEM_FONT_DIRECTORY), fontCopies);
            systemFontsReady = true;
            systemFontDirectory = fontCopies.directory();
        }
        inputs.sources.systemFiles = systemFonts;
        inputs.contentAddressedFontDirectory = systemFontDirectory;
        return inputs;
    }

    QString placeholderFamily()
    {
        if (placeholder.isEmpty())
            placeholder = preparedPlaceholders.isEmpty()
                    ? placeholderFontFamily(assets, fontCopies)
                    : registerPlaceholderFonts(preparedPlaceholders);
        return placeholder;
    }

    // Work on the storage that USB has to wait for.
    static std::mutex &stockStorageWork()
    {
        static std::mutex mutex;
        return mutex;
    }

private:
    static std::mutex &batteryStorageWork()
    {
        static std::mutex mutex;
        return mutex;
    }

    // Reads the interface fonts of the current verification again, under the
    // same storage permit. A changed generation means that USB or a new
    // verification took over the opening's wait.
    void readOpeningFontsAgain()
    {
        preparingOpeningFonts = true;
        const auto generation = assetGeneration.load();
        const auto storageGeneration = stockStorage;
        const auto permit = requestedStorage;
        const auto current = [this, generation, storageGeneration, permit] {
            return generation == assetGeneration.load() && permit
                    && (!storageGeneration || storageGeneration() == permit);
        };
        qt::invoke(
                engineWorker(),
                [this, generation, current, storageGeneration, permit] {
                    // The same lock as verification, so that USB waits for this read.
                    std::lock_guard<std::mutex> reading(stockStorageWork());
                    if (generation != assetGeneration.load())
                        return;
                    auto fonts =
                            current() ? ui::readOpeningFonts(assets, current) : ui::OpeningFonts{};
                    qt::invoke(
                            qApp,
                            [this, generation, fonts, storageGeneration, permit] {
                                if (generation != assetGeneration.load())
                                    return;
                                // Stock USB can take the storage before this result arrives.
                                // As after a verification, check remounted files first.
                                const auto storage =
                                        storageGeneration ? storageGeneration() : permit;
                                if (!storage || storage != permit) {
                                    if (storage) {
                                        auto resume = std::move(openingFontsReady);
                                        verifyAssets(qApp, "opening-fonts", {}, storageGeneration);
                                        openingFontsReady = std::move(resume);
                                    } else {
                                        invalidateAssets();
                                    }
                                    return;
                                }
                                diagnostic("opening-fonts-read", { { "ready", bool(fonts) } },
                                           fonts ? DiagnosticSeverity::Activity
                                                 : DiagnosticSeverity::Warning);
                                ui::setPreparedOpeningFonts(assets, fonts);
                                preparingOpeningFonts = false;
                                finishHomeFontWait(bool(fonts));
                                auto resume = std::move(openingFontsReady);
                                openingFontsReady = {};
                                if (resume)
                                    resume();
                            },
                            Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
    }

    std::function<quint64()> stockStorage;
    quint64 requestedStorage = 0;
    std::atomic<quint64> assetGeneration{ 0 };
    bool preparingOpeningFonts = false;
    bool startupPreparationCancelled = false;
    std::function<void()> openingFontsReady;
    std::function<void(bool)> homeFontsReady;

    void finishHomeFontWait(bool prepared)
    {
        if (const auto ready = std::exchange(homeFontsReady, {}))
            ready(prepared);
    }

    mutable storage::RecordWriter sessionReports;
    storage::RecordWriter grayscaleWriter{ storage::RecordWriter::Delivery::All };
    // Accessed on the writer thread while the stock storage lock is held.
    QString lastRecordedRelease;
    storage::RecordWriter lastBoot;
    QString placeholder;
    QStringList preparedPlaceholders;
    QString systemFontDirectory;
    QStringList systemFonts;
    bool systemFontsReady = false;
};
} // namespace kobalt::nickel
