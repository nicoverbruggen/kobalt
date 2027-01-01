#include "cover_thumbnails.h"
#include "book_metadata.h"
#include "publication/publication.h"
#include "storage/preview_store.h"
#include "storage/reader_storage.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QRunnable>
#include <QUrl>
#include <utility>

namespace kobalt::library {
namespace {
// Reads each book's cover in turn and hands it back to the owner. A newer
// request makes the rest of the list unnecessary.
class CoverReader final : public QRunnable
{
public:
    using Done = std::function<void(const QString &key, const QImage &cover, bool missing)>;
    QVector<QPair<QString, QString>> books;
    QString directory, profileDirectory;
    QSize size;
    quint64 ticket = 0;
    std::shared_ptr<std::atomic<quint64>> generation;
    Done done;

    void run() override
    {
        for (const auto &book : books) {
            if (generation->load() != ticket)
                return;
            QImage cover;
            QFile file(book.second);
            bool missing = book.second.isEmpty() || !file.exists();
            if (!missing && file.open(QIODevice::ReadOnly)) {
                const auto *provider = BookProviders::builtIn().resolve({ book.second });
                if (provider && provider->preview) {
                    const auto preview = provider->preview(file, book.second, size);
                    if (preview.result == BookPreview::Result::Deferred) {
                        // The file is present. Show its title initial until a preview fits.
                        done(book.first, QImage(), false);
                        continue;
                    }
                    missing = preview.result != BookPreview::Result::Ok
                            || (book.first.startsWith("file-")
                                && book.first.mid(5).toLatin1() != preview.fingerprint);
                    // Activity retains the old history key after a document rename.
                    if (missing && preview.result == BookPreview::Result::Ok
                        && provider->input == BookProvider::Input::Document
                        && !profileDirectory.isEmpty()) {
                        const auto id = QUrl::fromLocalFile(book.second).toString();
                        auto state = storage::readBookState({ profileDirectory }, id);
                        const auto literal = "file://" + book.second;
                        if (state.status == storage::ReadStatus::Missing && literal != id)
                            state = storage::readBookState({ profileDirectory }, literal);
                        const auto &saved = state.object;
                        missing = saved.value("fingerprint") != book.first.mid(5)
                                || saved.value("document_fingerprint")
                                        != QString::fromLatin1(preview.fingerprint);
                    }
                    done(book.first, missing ? QImage() : preview.cover, missing);
                    continue;
                }
                Publication publication;
                QString error;
                if (publication.inspect(file, &error) && !publication.protectedBook()) {
                    const auto fingerprint = publication.fingerprint();
                    if (book.first.startsWith("file-")
                        && book.first.mid(5).toLatin1() != fingerprint) {
                        missing = true;
                    } else {
                        const auto cache = "activity-cover:" + fingerprint + ':'
                                + QByteArray::number(size.width()) + 'x'
                                + QByteArray::number(size.height());
                        cover = storage::readPreview(directory, cache);
                        if (cover.isNull()) {
                            const auto source = readBookMetadata(file, publication).cover;
                            if (!source.isNull()) {
                                cover = source.scaled(size, Qt::KeepAspectRatio,
                                                      Qt::SmoothTransformation);
                                storage::writePreview(directory, cache, cover,
                                                      storage::PreviewStore::storageLimit);
                            }
                        }
                    }
                }
            }
            done(book.first, cover, missing);
        }
    }
};
} // namespace

CoverThumbnails::CoverThumbnails(QString cacheDirectory, QObject *parent)
    : QObject(parent),
      directory(std::move(cacheDirectory)),
      generation(std::make_shared<std::atomic<quint64>>(0))
{
}

CoverThumbnails::~CoverThumbnails()
{
    ++*generation;
}

void CoverThumbnails::request(const QVector<QPair<QString, QString>> &books, QSize size,
                              Ready ready, QString profileDirectory)
{
    const quint64 ticket = ++*generation;
    if (books.isEmpty())
        return;
    QPointer<CoverThumbnails> guard(this);
    auto reader = std::make_unique<CoverReader>();
    reader->books = books;
    reader->size = size;
    reader->directory = directory;
    reader->profileDirectory = std::move(profileDirectory);
    reader->ticket = ticket;
    reader->generation = generation;
    reader->done = [guard, ticket, ready](const QString &key, const QImage &image, bool missing) {
        qt::invoke(
                QCoreApplication::instance(),
                [guard, ticket, ready, key, image, missing] {
                    if (guard && guard->generation->load() == ticket)
                        ready(key, image, missing);
                },
                Qt::QueuedConnection);
    };
    storage::queueCoverPreview(std::move(reader));
}
} // namespace kobalt::library
