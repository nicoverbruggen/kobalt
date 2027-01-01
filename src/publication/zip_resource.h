#pragma once
#include <QByteArray>
#include <QString>
#include <QIODevice>
#include <memory>
#include <vector>

class QFile;

namespace kobalt {
namespace zip {
struct Directory;
}

// One archive directory, bounded to 4 MiB and 4096 entries. Copies share
// the directory and, for inspected files, one descriptor that pins the inode.
class ZipResourceIndex
{
public:
    bool empty() const { return !data_; }

    bool inspected() const;

    bool matches(QIODevice &source) const;
    // A batch keeps the descriptor open, even if a parent directory moves.
    bool matchesPath(const QString &path) const;

private:
    friend class ZipResource;
    struct Data;
    friend class Publication;
    std::shared_ptr<const Data> data_;
    bool assign(QIODevice &source, const zip::Directory &contents, std::vector<int> offsets,
                bool inspected);
    bool prepare(QIODevice &source);
};

// Sequential stored/deflated ZIP input. The caller must already hold Nickel's
// accepted publication. This reads bytes only; it cannot decode protected data.
class ZipResource
{
public:
    ZipResource();
    ~ZipResource();
    bool open(const QString &path, const QString &name, qint64 limit = 32 * 1024 * 1024);
    // The caller keeps source alive until the stream is destroyed.
    bool open(QIODevice &source, const QString &name, qint64 limit = 32 * 1024 * 1024);
    // Reuse directory metadata for one publication. File inputs are checked by
    // identity, size and nanosecond modification/change times on every open.
    bool open(const QString &path, const QString &name, ZipResourceIndex &index,
              qint64 limit = 32 * 1024 * 1024);
    // Non-file sources must keep the same bytes while the index is in use.
    // Each stream still validates its local header, bounds and payload CRC.
    bool open(QIODevice &source, const QString &name, ZipResourceIndex &index,
              qint64 limit = 32 * 1024 * 1024);
    // Select exactly one matching member without decoding legacy ZIP file names.
    bool openUnique(QIODevice &source, const QByteArray &suffix, qint64 limit);
    QByteArray next();
    QByteArray packedPayload() const;
    bool samePayload(const QByteArray &before);
    qint64 size() const;
    // The CRC-32 of the member in the archive directory. A stream that
    // finishes valid delivered bytes with this CRC-32.
    quint32 crc() const;
    bool valid() const;
    bool finished() const;

private:
    bool openMember(QIODevice &source, const QByteArray &wanted, const ZipResourceIndex &index,
                    qint64 limit);
    void clear();
    std::unique_ptr<QFile> ownedFile_;
    struct Data;
    std::unique_ptr<Data> data_;
};
} // namespace kobalt
