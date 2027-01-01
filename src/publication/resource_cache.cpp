#include "support/qt_compat.h"
#include "support/strings.h"
#include "resource_cache.h"
#include <QElapsedTimer>
#include <QImage>
#include <QScopedValueRollback>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <zlib.h>

namespace kobalt {
ResourceCache::~ResourceCache() = default;

ResourceCache::ResourceCache(QStringList names, Loader loader,
                             std::shared_ptr<std::atomic_bool> cancelled,
                             Statistics transferStatistics, ImageProbe imageProbe)
    : ResourceCache(std::move(names),
                    Access{ std::move(loader),
                            [cancelled] { return cancelled && cancelled->load(); },
                            std::move(transferStatistics), std::move(imageProbe) })
{
}

ResourceCache::ResourceCache(QStringList names, Access access)
    : format_(access.format),
      document_(std::move(access.document)),
      byteBudget_(qBound(blockBytes, access.byteBudget, budgetBytes) / blockBytes * blockBytes),
      wholeBookLimit_(access.wholeBookLimit),
      names_(std::move(names)),
      searchNamesByBisection_(names_.size() >= 64
                              && std::is_sorted(names_.cbegin(), names_.cend())),
      loader_(std::move(access.loader)),
      transferStatistics_(std::move(access.statistics)),
      imageProbe_(std::move(access.imageProbe)),
      cancelled_(std::move(access.cancelled))
{
}

bool ResourceCache::contains(const QString &name) const
{
    // File and device providers supply sorted map keys. Archive-order callers
    // retain their original enumeration without a second copy of the directory.
    if (searchNamesByBisection_)
        return std::binary_search(names_.cbegin(), names_.cend(), name);
    return names_.contains(name);
}

std::shared_ptr<ResourceCache> ResourceCache::fresh() const
{
    auto result = std::make_shared<ResourceCache>(names_,
                                                  Access{ loader_, cancelled_, transferStatistics_,
                                                          imageProbe_, format_, document_,
                                                          byteBudget_, wholeBookLimit_ });
    result->checkedLoader_ = checkedLoader_;
    result->positionMapper_ = positionMapper_;
    result->verifyPayload_ = verifyPayload_;
    result->setProviderCachePolicy(providerCacheKey_, diskCacheAllowed_);
    result->imageLoader_ = imageLoader_;
    result->nativeImages_ = nativeImages_;
    result->fingerprints_ = fingerprints_;
    return result;
}

std::shared_ptr<ResourceCache> ResourceCache::forPagination() const
{
    auto other = fresh();
    if (!verifyPayload_ || !error_.isEmpty())
        return other;
    for (const auto &name : recent_) {
        const auto &entry = entries_.at(name);
        if (entry.packed.isEmpty())
            continue;
        other->recent_.push_back(name);
        auto copy = entry;
        copy.recent = std::prev(other->recent_.end());
        copy.borrowed = true;
        other->entries_.emplace(name, std::move(copy));
        other->allocated_ += entry.capacity;
    }
    other->peak_ = other->allocated_;
    return other;
}

bool ResourceCache::rebind(const ResourceCache &fresh)
{
    // A retained document can still own a mapped disk cache after closing.
    if (this == &fresh || format_ != fresh.format_ || document_ != fresh.document_
        || providerCacheKey_ != fresh.providerCacheKey_
        || diskCacheAllowed_ != fresh.diskCacheAllowed_ || names_ != fresh.names_
        || !fresh.error_.isEmpty() || (fresh.cancelled_ && fresh.cancelled_()))
        return false;
    // A fresh readability probe must agree with any previously read member.
    for (const auto &entry : fresh.fingerprints_) {
        const auto previous = fingerprints_.find(entry.first);
        if (previous != fingerprints_.end() && previous->second != entry.second)
            return false;
    }
    releaseBytes();
    imageSizes_.clear();
    document_ = fresh.document_;
    byteBudget_ = fresh.byteBudget_;
    wholeBookLimit_ = fresh.wholeBookLimit_;
    loader_ = fresh.loader_;
    checkedLoader_ = fresh.checkedLoader_;
    positionMapper_ = fresh.positionMapper_;
    verifyPayload_ = fresh.verifyPayload_;
    cancelled_ = fresh.cancelled_;
    transferStatistics_ = fresh.transferStatistics_;
    imageProbe_ = fresh.imageProbe_;
    imageLoader_ = fresh.imageLoader_;
    error_.clear();
    failure_ = Failure::None;
    loadNs_ = 0;
    peak_ = transferred_ = loads_ = evictions_ = 0;
    fingerprints_.insert(fresh.fingerprints_.begin(), fresh.fingerprints_.end());
    nativeImages_ += fresh.nativeImages_;
    return true;
}

QSize ResourceCache::deferredImageSize(const QString &name)
{
    if ((cancelled_ && cancelled_()) || !imageProbe_ || !contains(name))
        return {};
    auto found = imageSizes_.constFind(name);
    if (found != imageSizes_.constEnd())
        return found.value();
    const auto size = imageProbe_(name);
    if (cancelled_ && cancelled_())
        return {};
    imageSizes_.insert(name, size);
    return size;
}

bool ResourceCache::imageReady(const QString &name)
{
    failedImageIndex_ = -1;
    if (cancelled_ && cancelled_()) {
        ++unreadyImageRequests_;
        return false;
    }
    if (!failedImages_.contains(name)) {
        if (name == rasterName_ || entries_.find(name) != entries_.end())
            return true;
        if (loadOnDraw_ && loadOnDraw_(name))
            return true;
    }
    if (failedImages_.contains(name)) {
        failedImageIndex_ = names_.indexOf(name);
        ++unreadyImageRequests_;
        return false;
    }
    if (!pendingImages_.contains(name))
        pendingImages_.append(name);
    ++unreadyImageRequests_;
    return false;
}

static int nextTimeoutMs(int timeoutMs)
{
    // Stay within QTimer's signed millisecond range.
    return timeoutMs > std::numeric_limits<int>::max() - ResourceCache::initialTimeoutMs
            ? timeoutMs
            : timeoutMs + ResourceCache::initialTimeoutMs;
}

void ResourceCache::imageDecodeFailed(const QString &name)
{
    if (!error_.isEmpty() || (cancelled_ && cancelled_()))
        return;
    if (!failedImages_.contains(name))
        failedImages_.insert(name, strings::get("image.unavailable"));
    readyImages_.remove(name);
    failedImageIndex_ = names_.indexOf(name);
    ++unreadyImageRequests_;
}

bool ResourceCache::retryImage(int index)
{
    if (index < 0 || index >= names_.size() || !error_.isEmpty() || (cancelled_ && cancelled_()))
        return false;
    const auto &name = names_.at(index);
    if (!failedImages_.remove(name))
        return false;
    retryTimeouts_.insert(name, nextTimeoutMs(retryTimeouts_.value(name, initialTimeoutMs)));
    // A transfer can succeed yet leave bytes the decoder cannot read.
    // Retry from the provider. Keep the original fingerprint for validation.
    const auto entry = entries_.find(name);
    if (entry != entries_.end()) {
        allocated_ -= entry->second.capacity;
        recent_.erase(entry->second.recent);
        entries_.erase(entry);
    }
    readyImages_.remove(name);
    pendingImages_.prepend(name);
    ++imageRevision_;
    return true;
}

bool ResourceCache::loadNextImage(const Current &current, const std::function<void()> &redraw)
{
    if (pendingImages_.isEmpty() || !error_.isEmpty() || (cancelled_ && cancelled_()))
        return false;
    const auto name = pendingImages_.takeFirst();
    ++imageRevision_;
    if (redraw && (imageLoader_ || readyImages_.contains(name))) {
        // A native bitmap or evicted byte stream can displace an earlier
        // image on the same page. Consume them in draw order in one pass.
        QScopedValueRollback<decltype(loadOnDraw_)> restore(loadOnDraw_);
        loadOnDraw_ = [&](const QString &image) {
            if ((image != name && !readyImages_.contains(image)) || (current && !current()))
                return false;
            pendingImages_.removeOne(image);
            return fetchImage(image, current);
        };
        redraw();
        return readyImages_.contains(name) && !failedImages_.contains(name);
    }
    return fetchImage(name, current);
}

bool ResourceCache::drawPreview(const std::function<void()> &draw)
{
    const auto before = unreadyImageRequests_;
    // A failed full-size preview has no retry button on the loaded page.
    // Keep page failures, but let another hold try the preview again.
    QScopedValueRollback<decltype(failedImages_)> restoreFailures(failedImages_);
    QScopedValueRollback<decltype(loadOnDraw_)> restore(loadOnDraw_);
    loadOnDraw_ = [this](const QString &name) { return loadImage(name); };
    draw();
    return before == unreadyImageRequests_ && error_.isEmpty();
}

bool ResourceCache::loadImage(const QString &name)
{
    if (!error_.isEmpty() || (cancelled_ && cancelled_()) || failedImages_.contains(name))
        return false;
    if (name == rasterName_ || entries_.find(name) != entries_.end())
        return true;
    pendingImages_.removeOne(name);
    ++imageRevision_;
    const bool loaded = fetchImage(name);
    // Contents can request an image before drawPreview() starts. Let it
    // retry on the next request. During a draw, imageReady() needs to see
    // the failure until drawPreview() restores the page failures.
    if (!loaded && !loadOnDraw_)
        failedImages_.remove(name);
    return loaded;
}

QImage ResourceCache::nativeRaster(const QString &name)
{
    if (!nativeImages_.contains(name) || (cancelled_ && cancelled_()))
        return {};
    return raster_ && name == rasterName_ ? *raster_ : QImage();
}

bool ResourceCache::fetchImage(const QString &name, const Current &current)
{
    QImage raster;
    // A prepared layout can outlive the source that supplied its dimensions.
    if (nativeImages_.contains(name))
        deferredImageSize(name);
    const Transfer request{ current, retryTimeouts_.value(name, initialTimeoutMs) };
    const bool bytes = ensure(name, budgetBytes, &raster, &request) != nullptr;
    const bool loaded = bytes || !raster.isNull();
    if (loaded) {
        if (!raster.isNull()) {
            rasterName_ = name;
            raster_ = std::make_unique<QImage>(std::move(raster));
        }
        readyImages_.insert(name);
    } else if (current && !current() && failure_ == Failure::None) {
        // A turn superseded this draw. Keep it eligible for the next idle pass.
        pendingImages_.append(name);
        return false;
    } else if (failure_ == Failure::Transfer || failure_ == Failure::Limit) {
        // Keep the failure local to this image until an explicit retry.
        failedImages_.insert(name, error_);
        error_.clear();
        failure_ = Failure::None;
    }
    return loaded;
}

void ResourceCache::releaseBytes()
{
    raster_ = {};
    rasterName_.clear();
    entries_.clear();
    recent_.clear();
    allocated_ = 0;
    readyImages_.clear();
    pendingImages_.clear();
    failedImages_.clear();
    retryTimeouts_.clear();
    failedImageIndex_ = -1;
    clearDecoded();
    ++imageRevision_;
    ++imageReleases_;
}

qint64 ResourceCache::purgeDecoded(qint64 bytes)
{
    const auto before = decodedBytes_;
    trimDecodedTo(bytes < 0 ? 0 : before - bytes);
    return before - decodedBytes_;
}

void ResourceCache::clearDecoded()
{
    trimDecodedTo(0);
    inversionVerdicts_.clear();
}

int ResourceCache::inversionVerdict(const QString &name) const
{
    const auto found = inversionVerdicts_.constFind(name);
    return found == inversionVerdicts_.constEnd() ? -1 : int(found.value());
}

void ResourceCache::keepInversionVerdict(const QString &name, bool invert)
{
    if (inversionVerdicts_.size() >= 1024)
        inversionVerdicts_.clear();
    inversionVerdicts_.insert(name, invert);
}

ResourceCache::DecodedPixels ResourceCache::decodedImage(const QString &name, QSize size)
{
    if (!decodedBudget_ || keptPixelsPaused_)
        return {};
    for (auto it = decoded_.begin(); it != decoded_.end(); ++it) {
        if (it->name != name || it->size != size)
            continue;
        if (it != decoded_.begin())
            decoded_.splice(decoded_.begin(), decoded_, it);
        ++decodedHits_;
        return decoded_.front().pixels;
    }
    return {};
}

void ResourceCache::keepDecodedImage(const QString &name, QSize size, DecodedPixels pixels,
                                     const QString &chapter)
{
    // Each image offered here was decoded: a draw that found none kept.
    if (pixels && !pixels->empty())
        ++decodedMisses_;
    storeDecoded(name, size, std::move(pixels), chapter);
    if (name == rasterName_ && !decoded_.empty() && decoded_.front().name == name
        && decoded_.front().size == size) {
        raster_ = {};
        rasterName_.clear();
    }
}

void ResourceCache::storeDecoded(const QString &name, QSize size, DecodedPixels pixels,
                                 const QString &chapter, bool growth)
{
    if (growth && growthPauses_->load() > 0)
        return;
    const qint64 bytes = pixels ? qint64(pixels->size()) * 4 : 0;
    if (!bytes || bytes > decodedLimit())
        return;
    for (auto it = decoded_.begin(); it != decoded_.end(); ++it) {
        if (it->name == name && it->size == size) {
            decodedBytes_ -= qint64(it->pixels->size()) * 4;
            decoded_.erase(it);
            break;
        }
    }
    trimDecodedTo(decodedLimit() - bytes, name);
    decoded_.push_front({ name, size, std::move(pixels), chapter });
    decodedBytes_ += bytes;
}

void ResourceCache::keepDecodedImages(const ResourceCache &other)
{
    if (this == &other || names_ != other.names_ || !decodedBudget_)
        return;
    preferredDecoded_ += other.preferredDecoded_;
    for (auto it = other.inversionVerdicts_.constBegin(); it != other.inversionVerdicts_.constEnd();
         ++it)
        if (!inversionVerdicts_.contains(it.key()))
            inversionVerdicts_.insert(it.key(), it.value());
    decodedMemoryLimit_ = other.decodedMemoryLimit_;
    // Oldest first, so the most recently drawn image stays in front.
    for (auto it = other.decoded_.rbegin(); it != other.decoded_.rend(); ++it) {
        const bool known = std::any_of(decoded_.begin(), decoded_.end(), [&](const Decoded &d) {
            return d.name == it->name && d.size == it->size;
        });
        // Moving images over is not growth: a build does not stop it.
        if (!known)
            storeDecoded(it->name, it->size, it->pixels, it->chapter, false);
    }
    growthPauses_ = other.growthPauses_;
}

void ResourceCache::setDecodedBudget(qint64 bytes)
{
    decodedBudget_ = qMax(qint64(0), bytes);
    trimDecodedTo(decodedLimit());
}

void ResourceCache::setDecodedMemoryLimit(qint64 bytes)
{
    decodedMemoryLimit_ = bytes;
    trimDecodedTo(decodedLimit());
}

void ResourceCache::setPreferredDecodedImages(QSet<QString> names)
{
    preferredDecoded_ = std::move(names);
}

qint64 ResourceCache::decodedLimit() const
{
    return decodedMemoryLimit_ < 0 ? decodedBudget_
                                   : qMin(decodedBudget_, qMax(qint64(0), decodedMemoryLimit_));
}

// The image to drop first: one kept at another size than a newer copy of
// it, as after a change of margins, also of a bookmarked image; then the
// least recently drawn outside the current spine item, then inside it;
// images on bookmarked pages last. `incoming` is an
// image about to be kept at a new size.
std::list<ResourceCache::Decoded>::iterator ResourceCache::decodedVictim(const QString &incoming)
{
    QSet<QString> seen;
    if (!incoming.isEmpty())
        seen.insert(incoming);
    auto older = decoded_.end();
    for (auto it = decoded_.begin(); it != decoded_.end(); ++it) {
        if (seen.contains(it->name)) {
            older = it;
        } else {
            seen.insert(it->name);
        }
    }
    if (older != decoded_.end())
        return older;
    // The least recently drawn image of another spine item, then of this one.
    for (const bool elsewhere : { true, false }) {
        for (auto it = decoded_.end(); it != decoded_.begin();) {
            --it;
            if (preferredDecoded_.contains(it->name))
                continue;
            if (!elsewhere || it->chapter.isEmpty() || it->chapter != currentChapter_)
                return it;
        }
    }
    return std::prev(decoded_.end());
}

void ResourceCache::trimDecodedTo(qint64 target, const QString &incoming)
{
    // A full purge needs no eviction order.
    // Keep inversion decisions across memory pressure and whole-book retries.
    if (target <= 0) {
        decoded_.clear();
        decodedBytes_ = 0;
        return;
    }
    while (decodedBytes_ > target) {
        const auto victim = decodedVictim(incoming);
        decodedBytes_ -= qint64(victim->pixels->size()) * 4;
        decoded_.erase(victim);
    }
}

void ResourceCache::evict()
{
    const auto name = recent_.back();
    recent_.pop_back();
    auto entry = entries_.find(name);
    allocated_ -= entry->second.capacity;
    entries_.erase(entry);
    ++evictions_;
}

void ResourceCache::retryAfterFailure()
{
    if (failure_ != Failure::Transfer && failure_ != Failure::Limit)
        return;
    error_.clear();
    failure_ = Failure::None;
}

ResourceCache::Entry *ResourceCache::ensure(const QString &name, qint64 limit, QImage *raster,
                                            const Transfer *request)
{
    // Keep the first failure: a cancel after a real failure must not hide it.
    if (!error_.isEmpty())
        return nullptr;
    if (cancelled_ && cancelled_()) {
        error_ = strings::get("error.reading_session_closed");
        failure_ = Failure::Cancelled;
        return nullptr;
    }
    if (failedImages_.contains(name))
        return nullptr;
    // A standalone stream already owns the complete document. Its size
    // follows the whole-book budget, independent of the EPUB member cache.
    if (!document_.isNull()) {
        if (names_.size() != 1 || names_.first() != name)
            return nullptr;
        if (document_.size() > limit) {
            error_ = strings::get("error.resource_exceeds_inspection_limit");
            failure_ = Failure::Limit;
            return nullptr;
        }
        documentEntry_.size = document_.size();
        return &documentEntry_;
    }
    limit = qBound(qint64(0), limit, byteBudget_);
    auto found = entries_.find(name);
    if (found != entries_.end() && found->second.borrowed) {
        auto &entry = found->second;
        if (verifyPayload_(name, entry.packed)) {
            entry.borrowed = false;
            allocated_ -= entry.packed.size();
            entry.capacity -= entry.packed.size();
            entry.packed.clear();
        } else {
            // Let the regular loader and fingerprint checks handle a change.
            allocated_ -= entry.capacity;
            recent_.erase(entry.recent);
            entries_.erase(found);
            found = entries_.end();
        }
    }
    if (found != entries_.end()) {
        if (found->second.size > limit) {
            error_ = strings::get("error.resource_exceeds_inspection_limit");
            failure_ = Failure::Limit;
            return nullptr;
        }
        if (found->second.recent != recent_.begin())
            recent_.splice(recent_.begin(), recent_, found->second.recent);
        return &found->second;
    }
    if (!contains(name))
        return nullptr;
    Entry pending;
    // The fingerprint tells a changed member from the one read before: its
    // CRC-32 and its size. It is no defence against a crafted file. A loader
    // that already checked the bytes against a CRC-32 supplies that value,
    // which is the same number. For every other loader the cache computes it.
    MemberCrc member;
    member.retainPacked = retainPacked_ && bool(verifyPayload_);
    uLong computed = crc32(0L, Z_NULL, 0);
    QString failure;
    Failure cause = Failure::None;
    ++loads_;
    QElapsedTimer transfer;
    transfer.start();
    const Sink sink = [&](const char *data, qint64 count) {
        if (!failure.isEmpty())
            return false;
        if (count < 0 || count > limit - pending.size) {
            failure = limit == budgetBytes
                    ? strings::get("error.a_book_resource_exceeds_the_32_mib_limit")
                    : strings::get("error.resource_exceeds_inspection_limit");
            cause = Failure::Limit;
            return false;
        }
        if (cancelled_ && cancelled_()) {
            failure = strings::get("error.reading_session_closed");
            cause = Failure::Cancelled;
            return false;
        }
        // The limit above keeps count far below the range of uInt.
        if (!member.known)
            computed = crc32(computed, reinterpret_cast<const Bytef *>(data), uInt(count));
        transferred_ += count;
        while (count) {
            const auto offset = pending.size % blockBytes;
            if (!offset) {
                while (allocated_ + blockBytes > byteBudget_ && !recent_.empty())
                    evict();
                // Reads stop at size; unused bytes need no initialization.
                pending.blocks.emplace_back(new char[size_t(blockBytes)],
                                            std::default_delete<char[]>());
                pending.capacity += blockBytes;
                allocated_ += blockBytes;
                peak_ = qMax(peak_, allocated_);
            }
            const auto length = qMin(count, blockBytes - offset);
            std::memcpy(pending.blocks.back().get() + offset, data, size_t(length));
            data += length;
            count -= length;
            pending.size += length;
        }
        return true;
    };
    QImage pixels;
    const bool useRaster = raster && imageLoader_ && imageSizes_.value(name).isValid();
    if (useRaster && raster_) {
        raster_ = {};
        rasterName_.clear();
    }
    const Transfer ordinary;
    auto &transferRequest = request ? *request : ordinary;
    const auto &current = transferRequest.current;
    const bool loaded = useRaster ? imageLoader_(name, sink, &error_, pixels, transferRequest)
            : checkedLoader_      ? checkedLoader_(name, sink, &error_, &member, transferRequest)
                                  : loader_(name, sink, &error_);
    QByteArray digest(12, Qt::Uninitialized);
    auto *digestBytes = reinterpret_cast<uchar *>(digest.data());
    if (!pixels.isNull()) {
        if (pending.size || pixels.size() != imageSizes_.value(name)) {
            failure = strings::get("error.a_book_resource_changed_during_reading");
            cause = Failure::Changed;
        } else {
            // Hash only the pixels. Padding can differ between native decodes.
            if (pixels.format() != QImage::Format_ARGB32 && pixels.format() != QImage::Format_RGB32)
                pixels = pixels.convertToFormat(QImage::Format_ARGB32);
            if (pixels.isNull()) {
                failure = strings::get("error.could_not_load_a_book_resource");
                cause = Failure::Transfer;
            }
            for (int y = 0; y < pixels.height(); ++y) {
                if (current && !current())
                    break;
                computed = crc32(computed, pixels.constScanLine(y), uInt(pixels.width()) * 4);
            }
            qToLittleEndian<quint32>(quint32(computed), digestBytes);
            qToLittleEndian<quint32>(quint32(pixels.width()), digestBytes + 4);
            qToLittleEndian<quint32>(quint32(pixels.height()), digestBytes + 8);
        }
    } else {
        qToLittleEndian<quint32>(member.known ? member.crc : quint32(computed), digestBytes);
        qToLittleEndian<quint64>(quint64(pending.size), digestBytes + 4);
    }
    if (cancelled_ && cancelled_()) {
        failure = strings::get("error.reading_session_closed");
        cause = Failure::Cancelled;
    } else if (request && current && !current()) {
        allocated_ -= pending.capacity;
        error_.clear();
        return nullptr;
    }
    const auto previous = fingerprints_.find(name);
    if (loaded && failure.isEmpty() && previous != fingerprints_.end()
        && previous->second != digest) {
        failure = strings::get("error.a_book_resource_changed_during_reading");
        cause = Failure::Changed;
    }
    if (!loaded || !failure.isEmpty() || !error_.isEmpty()) {
        loadNs_ += transfer.nsecsElapsed();
        allocated_ -= pending.capacity;
        if (!failure.isEmpty())
            error_ = failure;
        if (error_.isEmpty())
            error_ = strings::get("error.could_not_load_a_book_resource");
        failure_ = cause == Failure::None ? Failure::Transfer : cause;
        return nullptr;
    }
    if (!pixels.isNull()) {
        nativeImages_.insert(name);
        fingerprints_[name] = digest;
        *raster = std::move(pixels);
        loadNs_ += transfer.nsecsElapsed();
        return nullptr;
    }
    const auto tail = pending.size % blockBytes;
    // Small chapters and stylesheets should not retain a whole block. Keep the
    // temporary copy within the budget without evicting another resource for it.
    if (tail && allocated_ + tail <= byteBudget_) {
        std::shared_ptr<char> compact(new char[size_t(tail)], std::default_delete<char[]>());
        std::memcpy(compact.get(), pending.blocks.back().get(), size_t(tail));
        peak_ = qMax(peak_, allocated_ + tail);
        pending.blocks.back() = std::move(compact);
        pending.capacity -= blockBytes - tail;
        allocated_ -= blockBytes - tail;
    }
    if (member.known && !member.packed.isEmpty()
        && allocated_ + member.packed.size() <= byteBudget_) {
        allocated_ += member.packed.size();
        pending.capacity += member.packed.size();
        pending.packed = std::move(member.packed);
        peak_ = qMax(peak_, allocated_);
    }
    loadNs_ += transfer.nsecsElapsed();
    fingerprints_[name] = digest;
    recent_.push_front(name);
    pending.recent = recent_.begin();
    return &entries_.emplace(name, std::move(pending)).first->second;
}

QByteArray ResourceCache::readBounded(const QString &name, qint64 limit, ReadBatch *batch)
{
    const Transfer request{ {}, initialTimeoutMs, batch };
    auto *entry = ensure(name, limit, nullptr, &request);
    if (!entry)
        return {};
    if (entry == &documentEntry_)
        return document_;
    QByteArray bytes(entry->size, Qt::Uninitialized);
    if (read(name, 0, bytes.data(), bytes.size()) != bytes.size())
        return {};
    return bytes;
}

QByteArray ResourceCache::readOptional(const QString &name, qint64 limit, ReadBatch *batch)
{
    if (!error_.isEmpty())
        return {};
    const auto bytes = readBounded(name, limit, batch);
    if (failure_ == Failure::Transfer || failure_ == Failure::Limit) {
        error_.clear();
        failure_ = Failure::None;
    }
    return bytes;
}

qint64 ResourceCache::size(const QString &name)
{
    auto *entry = ensure(name);
    return entry ? entry->size : -1;
}

qint64 ResourceCache::read(const QString &name, qint64 offset, void *buffer, qint64 count)
{
    if (offset < 0 || count < 0 || (count && !buffer))
        return -1;
    auto *entry = ensure(name);
    if (!entry || offset > entry->size)
        return -1;
    const auto length = qMin(count, entry->size - offset);
    if (entry == &documentEntry_) {
        if (length)
            std::memcpy(buffer, document_.constData() + offset, size_t(length));
        return length;
    }
    auto *output = static_cast<char *>(buffer);
    for (qint64 copied = 0; copied < length;) {
        if (cancelled_ && cancelled_())
            return -1;
        const auto at = offset + copied;
        const auto take = qMin(length - copied, blockBytes - at % blockBytes);
        std::memcpy(output + copied, entry->blocks[size_t(at / blockBytes)].get() + at % blockBytes,
                    size_t(take));
        copied += take;
    }
    return cancelled_ && cancelled_() ? -1 : length;
}

QJsonObject ResourceCache::statistics() const
{
    QJsonObject result = kobalt::qt::object(
            { { "budget_bytes", byteBudget_ },
              { "allocated_bytes", allocated_ },
              { "peak_bytes", peak_ },
              { "transferred_bytes", transferred_ },
              { "loads", loads_ },
              { "evictions", evictions_ },
              { "pending_images", pendingImages_.size() },
              { "ready_images", readyImages_.size() },
              { "failed_images", failedImages_.size() },
              { "image_error",
                failedImages_.isEmpty() ? QString() : failedImages_.constBegin().value() },
              { "resource_count", names_.size() },
              { "loaded_resources", qint64(fingerprints_.size()) },
              { "load_ms", double(loadNs_) / 1000000.0 },
              { "decoded_images", qint64(decoded_.size()) },
              { "decoded_bytes", decodedBytes_ },
              { "decoded_hits", decodedHits_ },
              { "decoded_misses", decodedMisses_ },
              { "decoded_limit",
                decodedLimit() == std::numeric_limits<qint64>::max() ? qint64(-1)
                                                                     : decodedLimit() },
              { "decoded_paused", growthPauses_->load() > 0 },
              { "decoded_preferred", qint64(preferredDecoded_.size()) },
              { "decoded_elsewhere",
                qint64(std::count_if(decoded_.begin(), decoded_.end(), [this](const Decoded &d) {
                    return !d.chapter.isEmpty() && d.chapter != currentChapter_;
                })) } });
    if (transferStatistics_) {
        const auto transfer = transferStatistics_();
        for (auto at = transfer.begin(); at != transfer.end(); ++at)
            result.insert(at.key(), at.value());
    }
    return result;
}
} // namespace kobalt
