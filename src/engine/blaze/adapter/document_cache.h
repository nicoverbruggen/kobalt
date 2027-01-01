#pragma once
#include "publication/document_cache_limits.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <lvtinydom.h>
#include <sys/statvfs.h>

namespace kobalt {
// CREngine's document cache is process-wide, like its font manager. Kobalt
// enables it only while one book loads or saves, so that previews and other
// documents never write to user storage. A document restored from the cache
// keeps its own file open until it is destroyed.
class DocumentCacheScope
{
public:
    static constexpr lvsize_t maxBytes = documentCacheBytes;
    // Below this much free space on the storage, books open and close
    // without the cache.
    static constexpr unsigned long long minimumFreeBytes = 256ULL * 1024 * 1024;

    explicit DocumentCacheScope(const QString &directory, bool publishingChapters = false)
    {
        if (directory.isEmpty() || QFileInfo(directory).isSymLink())
            return;
        // The serialized engine worker is the only conversion writer. Reclaim
        // an interrupted conversion even if it left too little space to cache.
        if (!publishingChapters)
            QFile::remove(directory + chapterStagingSuffix);
        struct statvfs storage{};
        const auto parent = QFile::encodeName(QFileInfo(directory).absolutePath());
        if (statvfs(parent.constData(), &storage) != 0 || (storage.f_flag & ST_RDONLY)
            || (unsigned long long)storage.f_bavail * storage.f_frsize < minimumFreeBytes)
            return;
        const auto path = directory.toUtf8();
        enabled_ = ldomDocCache::init(Utf8ToUnicode(lString8(path.constData())), maxBytes);
    }

    ~DocumentCacheScope()
    {
        if (enabled_)
            ldomDocCache::close();
    }

    DocumentCacheScope(const DocumentCacheScope &) = delete;
    DocumentCacheScope &operator=(const DocumentCacheScope &) = delete;

    bool enabled() const { return enabled_; }

private:
    bool enabled_ = false;
};

// CREngine names a cache file after the document name, which it shortens to
// 24 characters, and a 32-bit checksum. The name carries the publication
// fingerprint; the checksum carries everything that shapes the parsed book.
inline QString documentCacheName(const QByteArray &fingerprint)
{
    return QString::fromLatin1(fingerprint);
}

// Incompatible parser changes can alter both the cached book and its page counts.
// Earlier EPUBs can omit object fallback text or use the wrong chapter encoding.
// Neither the source fingerprint nor the layout settings detect these omissions.
inline constexpr int epubCacheFormat = 30;
inline constexpr int markdownCacheFormat = 7;
inline constexpr int fictionBookCacheFormat = 9;
inline constexpr int plainTextCacheFormat = 11;

// Zero disables Bold Reading. Nonzero values also identify its layout in Blaze's
// render context and saved page counts. Version 1 could repeat a styled first line.
inline constexpr int boldReadingLayout = 2;

inline lUInt32 documentCacheChecksum(const QByteArray &policy, int domVersion, int formatVersion)
{
    const auto digest = QCryptographicHash::hash(policy + '|' + QByteArray::number(formatVersion)
                                                         + '|' + QByteArray::number(domVersion),
                                                 QCryptographicHash::Sha256);
    return lUInt32(uchar(digest[0])) << 24 | lUInt32(uchar(digest[1])) << 16
            | lUInt32(uchar(digest[2])) << 8 | lUInt32(uchar(digest[3]));
}
} // namespace kobalt
