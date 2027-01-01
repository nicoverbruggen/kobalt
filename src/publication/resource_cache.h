#pragma once
#include <QFile>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <QSize>
#include <QHash>
#include <QSet>
#include <atomic>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <vector>

class QImage;

namespace kobalt {
// Streams keep names and offsets, never pointers into cache storage. Evicting a
// resource therefore releases its bytes even while the engine retains a stream.
class ResourceCache
{
public:
    enum class Format { Epub, Markdown, FictionBook, PlainText };

    Format format() const { return format_; }

    // A generated spine may be much bigger than its compressed source. This
    // ceiling also applies where the host cannot sample free memory.
    qint64 wholeBookLimit() const { return wholeBookLimit_; }

    void setProviderCachePolicy(const QByteArray &key, bool disk)
    {
        providerCacheKey_ = key;
        diskCacheAllowed_ = disk;
    }

    bool diskCacheAllowed() const { return diskCacheAllowed_; }

    enum class Failure { None, Transfer, Limit, Cancelled, Changed };
    static constexpr qint64 blockBytes = 64 * 1024;
    static constexpr qint64 budgetBytes = 32 * 1024 * 1024;
    using Sink = std::function<bool(const char *, qint64)>;
    using Loader = std::function<bool(const QString &, const Sink &, QString *)>;

    // What a loader knows about the bytes it delivers. A loader that checks
    // them against a CRC-32 of its own, as the ZIP reader does with the
    // archive directory, sets `known` before its first call of the sink and
    // `crc` before it returns. The cache then does not compute the CRC-32
    // again. A loader that delivers other bytes than the member's, such as an
    // image placeholder, leaves `known` false.
    struct MemberCrc
    {
        bool known = false;
        quint32 crc = 0;
        // Only a windowed reader expecting a whole-book pass needs a copy
        // of the compressed input for byte-for-byte validation on reuse.
        bool retainPacked = false;
        QByteArray packed;
    };

    using Current = std::function<bool()>;
    static constexpr int initialTimeoutMs = 5000;

    // One sequential pass over a publication on the engine worker. Only
    // local ZIP access opens the file. The caller owns its lifetime, even
    // when a scan is cancelled or the document outlives the scan.
    struct ReadBatch
    {
        QFile archive;
    };

    struct Transfer
    {
        Current current;
        int timeoutMs = initialTimeoutMs;
        ReadBatch *batch = nullptr;
    };

    using CheckedLoader = std::function<bool(const QString &, const Sink &, QString *, MemberCrc *,
                                             const Transfer &)>;
    using ImageProbe = std::function<QSize(const QString &)>;
    using Statistics = std::function<QJsonObject()>;

    struct Access
    {
        Loader loader;
        std::function<bool()> cancelled;
        Statistics statistics;
        ImageProbe imageProbe;
        Format format = Format::Epub;
        // Already inspected and budgeted. Share these bytes with the provider.
        QByteArray document{};
        qint64 byteBudget = budgetBytes;
        qint64 wholeBookLimit = std::numeric_limits<qint64>::max();
    };

    // Older single-document positions may need a chapter and a local paragraph.
    using PositionMapper = std::function<QString(const QString &)>;

    void setPositionMapper(PositionMapper mapper) { positionMapper_ = std::move(mapper); }

    QString mapPosition(const QString &position) const
    {
        return positionMapper_ ? positionMapper_(position) : position;
    }

    ~ResourceCache();
    ResourceCache(QStringList names, Access access);

    // Replaces the loader of the access by one that can vouch for its bytes.
    // Before the first read.
    using VerifyPayload = std::function<bool(const QString &, const QByteArray &)>;

    void setCheckedLoader(CheckedLoader loader, VerifyPayload verify = {})
    {
        checkedLoader_ = std::move(loader);
        verifyPayload_ = std::move(verify);
    }

    // Worker-only, after the previous opening has drained. Existing streams
    // retain this cache object; all access callbacks must change together.
    bool rebind(const ResourceCache &fresh);
    // New resource bytes and image state, through the same authorized access.
    // Retains member fingerprints so a reload still rejects changed content.
    std::shared_ptr<ResourceCache> fresh() const;

    // Share immutable chapter blocks only. The new cache checks the current
    // archive before first use and manages its own eviction and image state.
    void retainForPagination() { retainPacked_ = true; }

    std::shared_ptr<ResourceCache> forPagination() const;
    ResourceCache(QStringList names, Loader loader, std::shared_ptr<std::atomic_bool> cancelled,
                  Statistics transferStatistics = {}, ImageProbe imageProbe = {});
    QSize deferredImageSize(const QString &name);
    bool imageReady(const QString &name);

    // The failed resource of the last placeholder, or -1 while loading.
    int failedImageIndex() const { return failedImageIndex_; }

    void imageDecoded(const QString &name) { retryTimeouts_.remove(name); }

    void imageDecodeFailed(const QString &name);
    bool retryImage(int index);
    // Only the deferred draw path can accept pixels in place of a byte stream.
    using ImageLoader = std::function<bool(const QString &, const Sink &, QString *, QImage &,
                                           const Transfer &)>;

    void setImageLoader(ImageLoader loader) { imageLoader_ = std::move(loader); }

    bool loadNextImage(const Current &current = {}, const std::function<void()> &redraw = {});
    bool drawPreview(const std::function<void()> &draw);
    QImage nativeRaster(const QString &name);
    bool loadImage(const QString &name);
    // Keep dimensions and integrity checks, but no encoded resource bytes.
    // Also drops the decoded images.
    void releaseBytes();

    // Pixels of an image as it was last drawn: scaled to the drawn size, in
    // the engine's 32-bit format, with alpha. A page that leaves the page
    // cache draws its images again from here instead of decoding them.
    using DecodedPixels = std::shared_ptr<const std::vector<quint32>>;
    // No fixed limit: the device's free memory decides (setDecodedMemoryLimit).
    static constexpr qint64 defaultDecodedBudgetBytes = std::numeric_limits<qint64>::max();
    // 0 keeps no decoded images. A smaller budget drops images at once.
    void setDecodedBudget(qint64 bytes);

    bool keepsDecodedImages() const { return decodedBudget_ > 0; }

    // What the device's free memory allows now, below the budget. Negative
    // means no limit.
    void setDecodedMemoryLimit(qint64 bytes);

    qint64 decodedBytes() const { return decodedBytes_; }

    // Drops the decoded images and their inversion verdicts, and keeps the
    // rest, as for a layout that is kept but not shown.
    void clearDecoded();
    // Drops decoded images in eviction order until `bytes` are free, or all
    // of them for a negative value. Returns the bytes freed.
    qint64 purgeDecoded(qint64 bytes);

    // While one lives, draws use decoded images but keep no new ones, as
    // while a whole-book build needs the memory.
    class GrowthPause
    {
    public:
        explicit GrowthPause(const ResourceCache &cache) : pauses(cache.growthPauses_)
        {
            ++*pauses;
        }

        ~GrowthPause() { --*pauses; }

        GrowthPause(const GrowthPause &) = delete;
        GrowthPause &operator=(const GrowthPause &) = delete;

    private:
        std::shared_ptr<std::atomic_int> pauses;
    };

    // While paused, draws neither use nor keep decoded images.
    void setKeptPixelsPaused(bool paused) { keptPixelsPaused_ = paused; }

    bool keptPixelsPaused() const { return keptPixelsPaused_; }

    // Whether the dark theme inverts an image, as its first draw found: 1
    // or 0, or -1 when unknown. Kept with the decoded images.
    int inversionVerdict(const QString &name) const;
    void keepInversionVerdict(const QString &name, bool invert);
    // Images on bookmarked pages. They are dropped last.
    void setPreferredDecodedImages(QSet<QString> names);

    const QSet<QString> &preferredDecodedImages() const { return preferredDecoded_; }

    DecodedPixels decodedImage(const QString &name, QSize size);
    void keepDecodedImage(const QString &name, QSize size, DecodedPixels pixels,
                          const QString &chapter = {});

    // The spine item that the reader is in. Images drawn in other spine
    // items go before the ones drawn in it.
    void setCurrentDecodedChapter(const QString &chapter) { currentChapter_ = chapter; }

    // Keeps the decoded images of another cache of the same publication, as
    // when a new layout of the book takes over, and shares its build pause.
    // The pixels are shared until the old layout is retired and clears them.
    void keepDecodedImages(const ResourceCache &other);

    quint64 imageRevision() const { return imageRevision_; }

    // Counts the times imageReady() said no. A caller that drew an image
    // compares it before and after to learn whether it drew a placeholder.
    quint64 unreadyImageRequests() const { return unreadyImageRequests_; }

    // Counts releaseBytes(). After it, a loaded image is a placeholder again.
    quint64 imageReleases() const { return imageReleases_; }

    bool contains(const QString &name) const;

    const QStringList &names() const { return names_; }

    QByteArray readBounded(const QString &name, qint64 limit, ReadBatch *batch = nullptr);
    QByteArray readOptional(const QString &name, qint64 limit, ReadBatch *batch = nullptr);
    // A chapter that could not be read must not keep the others closed.
    void retryAfterFailure();
    qint64 size(const QString &name);
    qint64 read(const QString &name, qint64 offset, void *buffer, qint64 count);

    QString error() const { return error_; }

    Failure failure() const { return failure_; }

    QJsonObject statistics() const;

private:
    struct Entry
    {
        std::list<QString>::iterator recent;
        qint64 size = 0;
        qint64 capacity = 0;
        std::vector<std::shared_ptr<char>> blocks;
        bool borrowed = false;
        QByteArray packed;
    };

    PositionMapper positionMapper_;
    Format format_;
    QByteArray document_;
    qint64 byteBudget_;
    qint64 wholeBookLimit_;
    Entry documentEntry_;
    QByteArray providerCacheKey_;
    bool diskCacheAllowed_ = true;
    QStringList names_;
    bool searchNamesByBisection_;
    Loader loader_;
    CheckedLoader checkedLoader_;
    VerifyPayload verifyPayload_;
    bool retainPacked_ = false;
    Statistics transferStatistics_;
    ImageProbe imageProbe_;
    ImageLoader imageLoader_;
    // Only the idle loader and the full-size viewer may fetch pixels during a draw.
    std::function<bool(const QString &)> loadOnDraw_;
    // One source bitmap pending a draw. The scaled pixels use the usual cache.
    std::unique_ptr<QImage> raster_;
    QString rasterName_;
    QSet<QString> nativeImages_;
    QMap<QString, QSize> imageSizes_;
    QSet<QString> readyImages_;
    QStringList pendingImages_;
    quint64 imageRevision_ = 0, unreadyImageRequests_ = 0, imageReleases_ = 0;
    std::function<bool()> cancelled_;
    std::map<QString, Entry> entries_;
    std::map<QString, QByteArray> fingerprints_;
    std::list<QString> recent_;
    QString error_;
    Failure failure_ = Failure::None;

    QMap<QString, QString> failedImages_;
    QMap<QString, int> retryTimeouts_;
    int failedImageIndex_ = -1;

    struct Decoded
    {
        QString name;
        QSize size;
        DecodedPixels pixels;
        // The spine item of the page that drew it, or empty when unknown.
        QString chapter;
    };

    // Most recently drawn first.
    std::list<Decoded> decoded_;
    qint64 decodedBudget_ = defaultDecodedBudgetBytes;
    qint64 decodedMemoryLimit_ = -1;
    bool keptPixelsPaused_ = false;
    // Shared with the caches that take over this one's decoded images, so
    // a new layout made during a build is paused too.
    std::shared_ptr<std::atomic_int> growthPauses_ = std::make_shared<std::atomic_int>(0);
    QHash<QString, bool> inversionVerdicts_;
    QSet<QString> preferredDecoded_;
    QString currentChapter_;
    qint64 decodedLimit() const;
    std::list<Decoded>::iterator decodedVictim(const QString &incoming);
    qint64 decodedBytes_ = 0, decodedHits_ = 0, decodedMisses_ = 0;
    void trimDecodedTo(qint64 target, const QString &incoming = {});
    void storeDecoded(const QString &name, QSize size, DecodedPixels pixels,
                      const QString &chapter = {}, bool growth = true);
    qint64 loadNs_ = 0;
    qint64 allocated_ = 0, peak_ = 0, transferred_ = 0, loads_ = 0, evictions_ = 0;
    bool fetchImage(const QString &name, const Current &current = {});
    Entry *ensure(const QString &name, qint64 limit = std::numeric_limits<qint64>::max(),
                  QImage *raster = nullptr, const Transfer *request = nullptr);
    void evict();
};
} // namespace kobalt
