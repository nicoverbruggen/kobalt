#include "manager.h"
#include "support/main_thread.h"
#include "support/percentage_text.h"
#include "stardict.h"
#include <dictionary_catalog.h>
#include "publication/zip_resource.h"
#include "storage/reader_storage.h"
#include "support/qt_compat.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QFileInfo>
#include <QDir>
#include <QThread>
#include <QTimer>
#include <QEventLoop>
#include <atomic>
#include <QSaveFile>
#include <QRegularExpression>
#include <limits>
#include <sys/statvfs.h>

namespace kobalt {
namespace {
bool validId(const QString &id)
{
    return QRegularExpression("^[a-z]{2,3}-[a-z]{2,3}$").match(id).hasMatch();
}

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

QString folder(const QString &root, const QString &id)
{
    return QDir(root).filePath(id);
}

// Where a removal deletes the files. The search for dictionaries skips hidden folders.
QString removalFolder(const QString &root, const QString &id)
{
    return folder(root, ".remove-" + id);
}

// A reader may already have a hidden backup with the same name. Only
// remove the installation that Kobalt moved into its own subdirectory.
void finishRemoval(const QString &leaving, const QString &id)
{
    const auto files = folder(leaving, "kobalt-dictionary");
    const auto marker = folder(leaving, "kobalt-removal.json");
    if (QFileInfo(leaving).isSymLink() || QFileInfo(files).isSymLink()
        || QFileInfo(marker).isSymLink() || storage::readJson(marker)["id"].toString() != id)
        return;
    if (QDir(files).removeRecursively() && QFile::remove(marker))
        QDir().rmdir(leaving);
}

// All readers of the same directory need to refresh when an archive is published
// or a removal starts or finishes. Only the reader thread changes pending removals.
class DictionaryChanges final : public QObject
{
    Q_OBJECT
public:
    QHash<QString, QSet<QString>> removals;

    void finishRemoval(const QString &root, const QString &id, bool removed)
    {
        auto pending = removals.find(root);
        pending.value().remove(id);
        if (pending.value().isEmpty())
            removals.erase(pending);
        emit contentsChanged(root, id, removed);
    }

signals:
    void contentsChanged(const QString &root, const QString &id, bool removed);
};

DictionaryChanges &dictionaryChanges()
{
    static DictionaryChanges changes;
    return changes;
}

using Progress = std::function<void(DictionaryTransfer::Phase, qint64, qint64)>;
bool installVerified(const QString &directory, const DownloadDictionary &entry, QFile &archive,
                     QString *error, const std::function<bool()> &cancelled,
                     const Progress &progress);

class InstallJob final : public QThread
{
public:
    QString root, result;
    DictionaryDownloadResult outcome = DictionaryDownloadResult::Failed;
    DownloadDictionary entry;
    DictionaryManager *owner;
    DictionaryManager::NetworkFactory networkFactory;
    Progress progress;
    bool connectionFailed = false;
    std::atomic_bool stopped{ false };

    void run() override
    {
        mainthread::blocking("dictionary download storage");
        if (QFileInfo(root).isSymLink() || !QDir().mkpath(root)) {
            result = strings::get("dictionaries.cannot_create_dictionary_storage");
            return;
        }
        QTemporaryFile file(folder(root, ".download-XXXXXX"));
        if (!file.open()) {
            result = strings::get("dictionaries.cannot_save_the_download");
            return;
        }
        auto network =
                networkFactory ? networkFactory() : std::make_unique<QNetworkAccessManager>();
        QUrl url(entry.url);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 received = 0;
        for (int redirects = 0; !stopped; ++redirects) {
            if (url.scheme() != "https" || redirects > 5) {
                result = strings::get("dictionaries.unsafe_download_redirect");
                return;
            }
            QNetworkRequest request(url);
            request.setRawHeader("User-Agent", "Kobalt dictionary downloader");
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                 QNetworkRequest::ManualRedirectPolicy);
#endif
            std::unique_ptr<QNetworkReply> reply(network->get(request));
            reply->setReadBufferSize(65536);
            QEventLoop loop;
            QTimer timeout(reply.get());
            timeout.setSingleShot(true);
            timeout.setInterval(30000);
            auto awaitingOrReceivingFile = [&] {
                const int status =
                        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                return status == 0 || status == 200;
            };
            connect(&timeout, &QTimer::timeout, &loop, [&] {
                connectionFailed = awaitingOrReceivingFile();
                result = strings::get("dictionaries.download_timed_out");
                reply->abort();
            });
            connect(owner, &DictionaryManager::cancelDownload, reply.get(), &QNetworkReply::abort);
            connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
            auto drain = [&] {
                timeout.start();
                if (reply->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid())
                    return;
                while (!stopped && result.isEmpty() && reply->bytesAvailable()) {
                    const auto bytes = reply->read(65536);
                    mainthread::blocking("dictionary download write");
                    if (bytes.isEmpty() || received + bytes.size() > entry.size
                        || file.write(bytes) != bytes.size()) {
                        result = strings::get("dictionaries.download_size_or_storage_error");
                        reply->abort();
                        return;
                    }
                    received += bytes.size();
                    hash.addData(bytes);
                    progress(DictionaryTransfer::Downloading, received, entry.size);
                }
            };
            connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
            timeout.start();
            if (!stopped && !reply->isFinished())
                loop.exec();
            if (stopped)
                break;
            drain();
            if (!result.isEmpty())
                return;
            const auto redirect =
                    reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            if (!redirect.isEmpty()) {
                url = reply->url().resolved(redirect);
                continue;
            }
            if (reply->error() != QNetworkReply::NoError) {
                const auto error = reply->error();
                connectionFailed = awaitingOrReceivingFile()
                        && (error == QNetworkReply::HostNotFoundError
                            || error == QNetworkReply::ConnectionRefusedError
                            || error == QNetworkReply::RemoteHostClosedError
                            || error == QNetworkReply::ProxyConnectionRefusedError
                            || error == QNetworkReply::ProxyConnectionClosedError
                            || error == QNetworkReply::ProxyTimeoutError
                            || error == QNetworkReply::ProxyNotFoundError
                            || error == QNetworkReply::TemporaryNetworkFailureError
                            || error == QNetworkReply::NetworkSessionFailedError
                            || error == QNetworkReply::UnknownNetworkError
                            || error == QNetworkReply::TimeoutError);
                result = reply->errorString();
                return;
            }
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200
                || received != entry.size || hash.result() != entry.sha256) {
                result = strings::get("dictionaries.dictionary_checksum_or_size_differs");
                return;
            }
            if (!file.flush()) {
                result = strings::get("dictionaries.download_size_or_storage_error");
                return;
            }
            // The download already checked the digest. Extract from that same open file.
            const auto cancelled = [this] {
                if (!stopped)
                    return false;
                outcome = DictionaryDownloadResult::Cancelled;
                return true;
            };
            if (installVerified(root, entry, file, &result, cancelled, progress)) {
                outcome = DictionaryDownloadResult::Installed;
                result = strings::get("dictionaries.dictionary_installed");
            }
            return;
        }
        outcome = DictionaryDownloadResult::Cancelled;
        result = strings::get("dictionaries.download_cancelled");
    }
};

// Deletes an installed dictionary off the main thread. A large dictionary on
// a slow SD card takes a while to delete.
class RemoveJob final : public QThread
{
public:
    QString directory, id;
    bool removed = false;

    void run() override
    {
        mainthread::blocking("dictionary removal");
        // The folder leaves its place first. If the deletion then stops halfway,
        // the files that are left cannot block a new installation.
        const auto leaving = removalFolder(directory, id);
        const auto installation = folder(directory, id);
        finishRemoval(leaving, id);
        const bool created = QDir().mkdir(leaving);
        if (created) {
            if (storage::writeJson(folder(leaving, "kobalt-removal.json"),
                                   qt::object({ { "id", id } }))) {
                removed = QDir().rename(installation, folder(leaving, "kobalt-dictionary"));
                finishRemoval(leaving, id);
            } else {
                QDir().rmdir(leaving);
            }
        }
        if (!removed)
            removed = QDir(installation).removeRecursively();
    }
};
} // namespace

struct DictionaryManager::Data
{
    QString root, message, activeId, language;
    DictionaryTransfer transfer;
    std::unique_ptr<DictionaryService> fallback;
    std::unique_ptr<StarDict> active;
    QHash<QString, QString> selected;
    NetworkFactory network;
    InstallJob *job = nullptr;
    // Dictionaries being deleted. They no longer count as installed.
    QHash<QString, RemoveJob *> removals;
    // A directory change invalidates this id in every reader using the directory.
    mutable QHash<QString, bool> installed;
};

DictionaryManager::DictionaryManager(QString directory, std::unique_ptr<DictionaryService> fallback,
                                     QObject *parent, NetworkFactory network)
    : QObject(parent), data(std::make_unique<Data>())
{
    data->root = QDir(directory).absolutePath();
    connect(&dictionaryChanges(), &DictionaryChanges::contentsChanged, this,
            [this](const QString &root, const QString &id, bool removed) {
                if (root != data->root)
                    return;
                data->installed.remove(id);
                if (data->activeId == id) {
                    data->active.reset();
                    data->activeId.clear();
                }
                if (removed) {
                    for (auto it = data->selected.begin(); it != data->selected.end();) {
                        if (it.value() == dictionaryIds::downloaded + id)
                            it = data->selected.erase(it);
                        else
                            ++it;
                    }
                }
                emit changed();
            });
    data->fallback = std::move(fallback);
    data->network = std::move(network);
}

DictionaryManager::~DictionaryManager()
{
    disconnect(&dictionaryChanges(), nullptr, this, nullptr);
    if (data->job) {
        cancel();
        mainthread::blocking("dictionary download shutdown");
        data->job->wait();
        delete data->job;
    }
    for (auto *removal : data->removals.values()) {
        mainthread::blocking("dictionary removal shutdown");
        removal->wait();
        dictionaryChanges().finishRemoval(data->root, data->removals.key(removal),
                                          removal->removed);
        delete removal;
    }
}

namespace {
QVector<DownloadDictionary> parseCatalog()
{
    QVector<DownloadDictionary> entries;
    for (const auto &value :
         QJsonDocument::fromJson(dictionaryCatalog).object()["dictionaries"].toArray()) {
        const auto d = value.toObject();
        DownloadDictionary entry;
        entry.id = d["id"].toString();
        entry.name = d["name"].toString();
        entry.language = d["language"].toString();
        entry.target = d["target"].toString();
        entry.description = d["description"].toString();
        entry.license = d["license"].toString();
        entry.url = d["url"].toString();
        entry.sha256 = QByteArray::fromHex(d["sha256"].toString().toLatin1());
        entry.size = qint64(d["size"].toDouble());
        if (validId(entry.id) && entry.sha256.size() == 32 && entry.size > 0
            && entry.size <= 256 * 1024 * 1024)
            entries.append(entry);
    }
    return entries;
}

// The catalog in display order. Sorting compares language names, so it runs once.
const QVector<DownloadDictionary> &orderedEntries()
{
    static const auto entries = DictionaryManager::orderedCatalog(DictionaryManager::catalog());
    return entries;
}
} // namespace

QVector<DownloadDictionary> DictionaryManager::catalog()
{
    // The catalog is compiled in, so it is parsed once.
    static const auto entries = parseCatalog();
    return entries;
}

QSet<QString> DictionaryManager::removingIds() const
{
    return dictionaryChanges().removals.value(data->root);
}

bool DictionaryManager::installed(const QString &id) const
{
    if (!validId(id) || removingIds().contains(id))
        return false;
    const auto known = data->installed.constFind(id);
    if (known != data->installed.constEnd())
        return known.value();
    const auto directory = folder(data->root, id);
    const QFileInfo info(directory);
    const bool present = !info.isSymLink() && info.isDir()
            && storage::readJson(folder(directory, "installed.json"))["id"].toString() == id;
    data->installed.insert(id, present);
    return present;
}

QVector<DictionaryChoice> DictionaryManager::choices() const
{
    QVector<DictionaryChoice> current, other;
    for (const auto &entry : orderedEntries())
        if (installed(entry.id)) {
            const DictionaryChoice choice{ dictionaryIds::downloaded + entry.id, entry.name,
                                           normalizeLanguage(entry.language), false };
            (choice.language == data->language ? current : other).append(choice);
        }
    for (auto choice : data->fallback->choices()) {
        choice.fallback = true;
        choice.language = normalizeLanguage(choice.language);
        current.append(choice);
    }
    current += other;
    return current;
}

bool DictionaryManager::select(const QString &book, const QString &id, QString *error)
{
    if (dictionaryIds::has(id, dictionaryIds::downloaded)) {
        const auto pair = dictionaryIds::withoutPrefix(id, dictionaryIds::downloaded);
        if (!installed(pair))
            return fail(error, strings::get("dictionaries.this_dictionary_is_not_installed"));
        if (data->activeId != pair) {
            auto active = std::make_unique<StarDict>();
            if (!active->open(folder(data->root, pair), pair, error))
                return false;
            data->active = std::move(active);
            data->activeId = pair;
        }
    } else if (!data->fallback->select(book, id, error))
        return false;
    if (data->selected.value(book) == id)
        return true;
    data->selected.insert(book, id);
    emit changed();
    return true;
}

DictionaryResult DictionaryManager::lookup(const QString &book, const QString &word)
{
    const auto available = choices();
    auto id = data->selected.value(book);
    bool present = false;
    for (const auto &choice : available)
        present |= choice.id == id;
    if (!present) {
        data->selected.remove(book);
        id = data->fallback->preferredDictionary(data->language);
        if (id.isEmpty() && !available.isEmpty())
            id = available.first().id;
    }
    if (id.isEmpty())
        return data->fallback->lookup(book, word);
    QString error;
    if (!dictionaryIds::has(id, dictionaryIds::downloaded)) {
        if (!data->fallback->select(book, id, &error)) {
            DictionaryResult result;
            result.word = word;
            result.error = error;
            return result;
        }
        auto result = data->fallback->lookup(book, word);
        result.dictionaryId = id;
        if (result.dictionary.isEmpty())
            for (const auto &choice : available)
                if (choice.id == id) {
                    result.dictionary = choice.name;
                    break;
                }
        return result;
    }
    const auto pair = dictionaryIds::withoutPrefix(id, dictionaryIds::downloaded);
    if (data->activeId != pair) {
        auto active = std::make_unique<StarDict>();
        if (!active->open(folder(data->root, pair), pair, &error)) {
            DictionaryResult result;
            result.word = word;
            result.error = error;
            return result;
        }
        data->active = std::move(active);
        data->activeId = pair;
    }
    auto result = data->active->lookup(word);
    result.dictionaryId = id;
    for (const auto &entry : catalog())
        if (entry.id == pair) {
            result.dictionary = entry.name;
            result.language = entry.language;
            break;
        }
    return result;
}

bool DictionaryManager::busy() const
{
    return data->job != nullptr;
}

void DictionaryManager::setLanguage(const QString &language)
{
    data->language = normalizeLanguage(language);
}

QString DictionaryManager::status() const
{
    return data->message;
}

DictionaryTransfer DictionaryManager::transfer() const
{
    return data->transfer;
}

QHash<QString, qint64> DictionaryManager::installedSizes() const
{
    QHash<QString, qint64> result;
    for (const auto &entry : catalog())
        if (installed(entry.id)) {
            qint64 bytes = 0;
            // Installations are flat directories. Do not follow user-added symlinks.
            for (const auto &file : QDir(folder(data->root, entry.id))
                                            .entryInfoList(QDir::Files | QDir::NoDotAndDotDot))
                if (!file.isSymLink())
                    bytes += file.size();
            result.insert(entry.id, bytes);
        }
    return result;
}

qint64 DictionaryManager::availableBytes() const
{
    QFileInfo path(data->root);
    while (!path.exists()) {
        const auto parent = path.absolutePath();
        if (parent == path.absoluteFilePath())
            return -1;
        path.setFile(parent);
    }
    struct statvfs space{};
    if (::statvfs(QFile::encodeName(path.absoluteFilePath()).constData(), &space) != 0)
        return -1;
    const auto maximum = quint64(std::numeric_limits<qint64>::max());
    const auto blocks = quint64(space.f_bavail), size = quint64(space.f_frsize);
    if (size && blocks > maximum / size)
        return qint64(maximum);
    return qint64(blocks * size);
}

QString DictionaryManager::selectedDictionary(const QString &book) const
{
    const auto selected = data->selected.value(book);
    if (!dictionaryIds::has(selected, dictionaryIds::downloaded))
        return {};
    const auto id = dictionaryIds::withoutPrefix(selected, dictionaryIds::downloaded);
    return installed(id) ? id : QString();
}

void DictionaryManager::cancel()
{
    if (data->job) {
        data->job->stopped = true;
        emit cancelDownload();
    }
}

void DictionaryManager::download(const QString &id)
{
    if (busy() || installed(id) || removingIds().contains(id))
        return;
    DownloadDictionary entry;
    for (const auto &candidate : catalog())
        if (candidate.id == id) {
            entry = candidate;
            break;
        }
    if (entry.id.isEmpty())
        return;
    auto *job = new InstallJob;
    job->owner = this;
    job->root = data->root;
    job->entry = entry;
    job->networkFactory = data->network;
    job->progress = [this, job, lastPhase = DictionaryTransfer::Downloading, lastPercent = -1](
                            DictionaryTransfer::Phase phase, qint64 done, qint64 total) mutable {
        const int percent = total ? int(done * 100 / total) : 0;
        // Limit e-ink updates during installation, even for millions of index entries.
        const int step = phase == DictionaryTransfer::Downloading ? 1 : 5;
        if (phase == lastPhase && percent < lastPercent + step)
            return;
        lastPhase = phase;
        lastPercent = percent;
        qt::invoke(
                this,
                [this, job, phase, done, total, percent] {
                    if (data->job != job || job->stopped)
                        return;
                    data->transfer = { job->entry.id, done, total, phase };
                    data->message = phase == DictionaryTransfer::Downloading
                            ? strings::get("dictionaries.downloading_progress")
                                      .arg(job->entry.name, strings::percentArgument(percent))
                            : strings::get("dictionaries.installing_name").arg(job->entry.name);
                    emit progressChanged();
                },
                Qt::QueuedConnection);
    };
    data->job = job;
    data->transfer = { entry.id, 0, entry.size };
    data->message = strings::get("dictionaries.downloading_name").arg(entry.name);
    connect(job, &QThread::finished, this, [this, job] {
        data->message = job->result;
        data->transfer = {};
        data->transfer.result = job->outcome;
        data->job = nullptr;
        const QString offlineId =
                job->connectionFailed && !job->stopped ? job->entry.id : QString();
        job->deleteLater();
        emit changed();
        if (!offlineId.isEmpty())
            emit downloadConnectionFailed(offlineId);
    });
    job->start();
    emit changed();
}

bool DictionaryManager::remove(const QString &id, QString *error)
{
    if (busy() && data->transfer.id == id)
        return fail(error, strings::get("dictionaries.wait_for_this_download_to_finish"));
    if (!installed(id))
        return fail(error, strings::get("dictionaries.this_dictionary_is_not_installed"));
    auto *removal = new RemoveJob;
    removal->directory = data->root;
    removal->id = id;
    data->removals.insert(id, removal);
    dictionaryChanges().removals[data->root].insert(id);
    connect(removal, &QThread::finished, this, [this, id, removal] {
        data->removals.remove(id);
        const bool removed = removal->removed;
        removal->deleteLater();
        if (!busy())
            data->message = removed ? strings::get("dictionaries.dictionary_removed")
                                    : strings::get("dictionaries.cannot_remove_this_dictionary");
        dictionaryChanges().finishRemoval(data->root, id, removed);
    });
    // Readers close this dictionary before its files are deleted.
    emit dictionaryChanges().contentsChanged(data -> root, id, false);
    removal->start();
    return true;
}

bool DictionaryManager::installArchive(const QString &directory, const DownloadDictionary &entry,
                                       const QString &zip, QString *error,
                                       const std::function<bool()> &cancelled)
{
    mainthread::blocking("dictionary archive installation");
    QFile archive(zip);
    if (!archive.open(QIODevice::ReadOnly) || archive.size() != entry.size)
        return fail(error, strings::get("dictionaries.dictionary_download_is_incomplete"));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!archive.atEnd()) {
        if (cancelled && cancelled())
            return fail(error, strings::get("dictionaries.installation_cancelled"));
        const auto block = archive.read(65536);
        if (block.isEmpty())
            return fail(error, strings::get("dictionaries.dictionary_download_is_incomplete"));
        hash.addData(block);
    }
    if (hash.result() != entry.sha256)
        return fail(error, strings::get("dictionaries.dictionary_checksum_differs"));
    return installVerified(directory, entry, archive, error, cancelled, {});
}

namespace {
bool installVerified(const QString &directory, const DownloadDictionary &entry, QFile &archive,
                     QString *error, const std::function<bool()> &cancelled,
                     const Progress &progress)
{
    mainthread::blocking("dictionary archive installation");
    if (!validId(entry.id) || QFileInfo(directory).isSymLink() || !QDir().mkpath(directory)
        || QFileInfo::exists(folder(directory, entry.id)))
        return fail(error, strings::get("dictionaries.cannot_install_this_dictionary"));
    finishRemoval(removalFolder(directory, entry.id), entry.id);
    QTemporaryDir stage(folder(directory, ".install-XXXXXX"));
    if (!stage.isValid())
        return fail(error, strings::get("dictionaries.cannot_create_dictionary_storage"));
    ZipResourceIndex index;
    // Firmware can index loose text files as books. Keep the notices in metadata.
    QJsonObject notices;
    for (const auto &name : QStringList{ "LICENSE", "ATTRIBUTION" }) {
        ZipResource resource;
        if (!resource.open(archive, entry.id + "/" + name, index, 1024 * 1024))
            return fail(error,
                        strings::get("dictionaries.dictionary_archive_is_missing_required_files"));
        QByteArray text;
        while (resource.valid() && !resource.finished()) {
            if (cancelled && cancelled())
                return fail(error, strings::get("dictionaries.installation_cancelled"));
            text += resource.next();
        }
        if (!resource.valid())
            return fail(error, strings::get("dictionaries.dictionary_archive_is_damaged"));
        notices.insert(name.toLower(), QString::fromUtf8(text));
    }
    if (!storage::writeJson(folder(stage.path(), "notices.json"), notices))
        return fail(error, strings::get("dictionaries.cannot_save_dictionary_metadata"));
    const auto files = QStringList{ entry.id + ".ifo", entry.id + ".idx", entry.id + ".dict.dz",
                                    entry.id + ".syn" };
    const auto open = [&](ZipResource &resource, const QString &name) {
        const qint64 limit = name.endsWith(".ifo") ? 65536 : 256LL * 1024 * 1024;
        return resource.open(archive, entry.id + "/" + name, index, limit);
    };
    // Count only the members we install. Both passes share the ZIP directory.
    QStringList members;
    qint64 total = 0, extracted = 0;
    for (const auto &name : files) {
        ZipResource resource;
        if (!open(resource, name)) {
            if (name.endsWith(".syn"))
                continue;
            return fail(error,
                        strings::get("dictionaries.dictionary_archive_is_missing_required_files"));
        }
        members.append(name);
        total += resource.size();
    }
    if (progress)
        progress(DictionaryTransfer::Extracting, 0, total);
    for (const auto &name : members) {
        ZipResource resource;
        if (!open(resource, name))
            return fail(error, strings::get("dictionaries.dictionary_archive_is_damaged"));
        mainthread::BlockingOperation blockingOperation("dictionary-install-write");
        QFile output(folder(stage.path(), name));
        if (!output.open(QIODevice::WriteOnly))
            return fail(error, strings::get("dictionaries.cannot_save_dictionary_files"));
        while (resource.valid() && !resource.finished()) {
            if (cancelled && cancelled())
                return fail(error, strings::get("dictionaries.installation_cancelled"));
            const auto bytes = resource.next();
            if (output.write(bytes) != bytes.size())
                return fail(error,
                            strings::get("dictionaries.not_enough_space_for_this_dictionary"));
            extracted += bytes.size();
            if (progress)
                progress(DictionaryTransfer::Extracting, extracted, total);
        }
        if (!resource.valid())
            return fail(error, strings::get("dictionaries.dictionary_archive_is_damaged"));
        if (!output.flush())
            return fail(error, strings::get("dictionaries.not_enough_space_for_this_dictionary"));
    }
    if (!StarDict::prepare(stage.path(), entry.id, error, cancelled,
                           [&](qint64 done, qint64 count) {
                               if (progress)
                                   progress(DictionaryTransfer::Indexing, done, count);
                           }))
        return false;
    if (!storage::writeJson(
                folder(stage.path(), "installed.json"),
                qt::object({ { "id", entry.id },
                             { "name", entry.name },
                             { "sha256", QString::fromLatin1(entry.sha256.toHex()) } })))
        return fail(error, strings::get("dictionaries.cannot_save_dictionary_metadata"));
    if (cancelled && cancelled())
        return fail(error, strings::get("dictionaries.installation_cancelled"));
    if (!QDir().rename(stage.path(), folder(directory, entry.id)))
        return fail(error, strings::get("dictionaries.cannot_activate_installed_dictionary"));
    stage.setAutoRemove(false);
    emit dictionaryChanges().contentsChanged(QDir(directory).absolutePath(), entry.id, false);
    return true;
}
} // namespace
} // namespace kobalt

#include "manager.moc"
