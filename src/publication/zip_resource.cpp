#include "zip_resource.h"
#include "zip_directory.h"
#include "resource_cache.h"
#include <QFile>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#include <zlib.h>

namespace kobalt {
namespace {
quint16 u16(const QByteArray &b, int p)
{
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(b.constData() + p));
}

quint32 u32(const QByteArray &b, int p)
{
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(b.constData() + p));
}

QByteArray memberName(const QByteArray &directory, int offset)
{
    return QByteArray::fromRawData(directory.constData() + offset + 46,
                                   u16(directory, offset + 28));
}

} // namespace

struct ZipResourceIndex::Data
{
    QByteArray directory;
    std::vector<int> offsets;
    qint64 length = 0;
    quint64 directoryOffset = 0;
    const QIODevice *source = nullptr;
    zip::FileIdentity file{};
    bool hasIdentity = false;
    bool inspected = false;
    int inodePin = -1;

    ~Data()
    {
        if (inodePin >= 0)
            ::close(inodePin);
    }
};

bool ZipResourceIndex::inspected() const
{
    return data_ && data_->inspected;
}

bool ZipResourceIndex::matchesPath(const QString &path) const
{
    struct stat info{};
    return data_ && data_->hasIdentity && ::stat(QFile::encodeName(path).constData(), &info) == 0
            && info.st_dev == data_->file.device && info.st_ino == data_->file.inode;
}

bool ZipResourceIndex::matches(QIODevice &source) const
{
    if (!data_)
        return false;
    if (!data_->hasIdentity)
        return !qobject_cast<QFile *>(&source) && data_->source == &source
                && data_->length == source.size();
    zip::FileIdentity current{};
    return zip::identity(source, current) && current == data_->file;
}

bool ZipResourceIndex::prepare(QIODevice &source)
{
    if (matches(source))
        return true;
    // Only an independent stream can rebuild its index. A publication
    // must keep reading the file that passed inspection.
    if (inspected())
        return false;
    data_.reset();
    zip::Directory contents;
    if (!zip::readDirectory(source, contents))
        return false;
    const auto &directory = contents.entries;
    const int count = contents.count;
    std::vector<int> offsets;
    offsets.reserve(count);
    int at = 0;
    for (int i = 0; i < count; ++i) {
        if (at + 46 > directory.size() || u32(directory, at) != 0x02014b50U) {
            return false;
        }
        const int nameLength = u16(directory, at + 28);
        const int next = at + 46 + nameLength + u16(directory, at + 30) + u16(directory, at + 32);
        if (next > directory.size()) {
            return false;
        }
        offsets.push_back(at);
        at = next;
    }
    return at == directory.size() && assign(source, contents, std::move(offsets), false);
}

bool ZipResourceIndex::assign(QIODevice &source, const zip::Directory &contents,
                              std::vector<int> offsets, bool inspected)
{
    zip::FileIdentity after{};
    if (contents.hasIdentity && (!zip::identity(source, after) || !(contents.file == after)))
        return false;
    const auto &directory = contents.entries;
    // Only offsets are indexed. Names remain in the bounded directory buffer.
    // Stable ordering preserves the first match for duplicate names.
    std::stable_sort(offsets.begin(), offsets.end(), [&](int a, int b) {
        return memberName(directory, a) < memberName(directory, b);
    });
    auto parsed = std::make_shared<Data>();
    if (inspected && contents.hasIdentity) {
        // Linux FAT can assign a new inode after the last close. Keep the
        // inspected file alive, but still reopen and check the path on reads.
        parsed->inodePin = ::fcntl(static_cast<QFile &>(source).handle(), F_DUPFD_CLOEXEC, 3);
        if (parsed->inodePin < 0)
            return false;
    }
    parsed->offsets = std::move(offsets);
    parsed->directory = directory;
    parsed->directoryOffset = contents.offset;
    parsed->length = source.size();
    parsed->source = contents.hasIdentity ? nullptr : &source;
    parsed->file = contents.file;
    parsed->hasIdentity = contents.hasIdentity;
    parsed->inspected = inspected;
    data_ = std::move(parsed);
    return true;
}

struct ZipResource::Data
{
    QIODevice *source = nullptr;
    qint64 packed = 0, size = 0, emitted = 0;
    quint32 expectedCrc = 0, crc = 0;
    bool deflated = false, initialized = false, valid = true, finished = false;
    z_stream stream{};
    std::array<char, ResourceCache::blockBytes> input;

    ~Data()
    {
        if (initialized)
            inflateEnd(&stream);
    }
};

ZipResource::ZipResource() = default;
ZipResource::~ZipResource() = default;

void ZipResource::clear()
{
    data_.reset();
    ownedFile_.reset();
}

bool ZipResource::open(QIODevice &source, const QString &name, qint64 limit)
{
    ZipResourceIndex index;
    return open(source, name, index, limit);
}

bool ZipResource::open(QIODevice &source, const QString &name, ZipResourceIndex &index,
                       qint64 limit)
{
    clear();
    if (!index.prepare(source)) {
        return false;
    }
    return openMember(source, name.toUtf8(), index, limit);
}

bool ZipResource::openUnique(QIODevice &source, const QByteArray &suffix, qint64 limit)
{
    clear();
    ZipResourceIndex index;
    if (!index.prepare(source))
        return false;
    QByteArray wanted;
    for (int offset : index.data_->offsets) {
        const auto name = memberName(index.data_->directory, offset);
        if (name.startsWith("__MACOSX/") && name.mid(name.lastIndexOf('/') + 1).startsWith("._"))
            continue;
        if (name.right(suffix.size()).toLower() != suffix)
            continue;
        if (!wanted.isEmpty())
            return false;
        wanted = name;
    }
    return !wanted.isEmpty() && openMember(source, wanted, index, limit);
}

bool ZipResource::openMember(QIODevice &source, const QByteArray &wanted,
                             const ZipResourceIndex &index, qint64 limit)
{
    const auto &directory = index.data_->directory;
    const auto &offsets = index.data_->offsets;
    const auto found = std::lower_bound(
            offsets.begin(), offsets.end(), wanted,
            [&](int offset, const QByteArray &key) { return memberName(directory, offset) < key; });
    if (found == offsets.end() || memberName(directory, *found) != wanted) {
        return false;
    }
    const auto directoryOffset = index.data_->directoryOffset;
    const int at = *found;
    auto data = std::make_unique<Data>();
    data->source = &source;
    auto &file = source;
    const auto flags = u16(directory, at + 8), method = u16(directory, at + 10);
    zip::Member member;
    if (!zip::member(directory, at, member) || (flags & 0x41) || (method != 0 && method != 8)
        || limit < 0 || member.size > quint64(limit) || member.packed > quint64(limit)
        || member.local > directoryOffset || directoryOffset - member.local < 30
        || !file.seek(member.local))
        return false;
    const auto local = member.local;
    data->size = member.size;
    data->packed = member.packed;
    data->expectedCrc = u32(directory, at + 16);
    const auto header = file.read(30);
    if (header.size() != 30 || u32(header, 0) != 0x04034b50U || u16(header, 6) != flags
        || u16(header, 8) != method || u16(header, 26) != wanted.size()) {
        return false;
    }
    // Writers choose any version up to 4.5 for stored, deflated and ZIP64
    // members; the high byte names their system.
    if ((u16(header, 4) & 0xff) > 45)
        return false;
    const quint64 start = local + 30 + u16(header, 26) + u16(header, 28);
    if (start > directoryOffset || member.packed > directoryOffset - start
        || file.read(wanted.size()) != wanted || !file.seek(start)) {
        return false;
    }
    data->deflated = method == 8;
    if (!data->deflated && data->packed != data->size) {
        return false;
    }
    if (data->deflated) {
        if (inflateInit2(&data->stream, -MAX_WBITS) != Z_OK) {
            return false;
        }
        data->initialized = true;
    }
    data_ = std::move(data);
    return true;
}

QByteArray ZipResource::packedPayload() const
{
    // At most one input buffer. When the member fits, inflate never
    // overwrites those bytes. The completed stream also checked its CRC.
    if (!valid() || !finished() || !data_->deflated || data_->stream.total_in > data_->input.size())
        return {};
    return QByteArray(data_->input.data(), int(data_->stream.total_in));
}

bool ZipResource::samePayload(const QByteArray &before)
{
    if (!valid() || before.isEmpty() || !data_->deflated || data_->emitted
        || data_->packed != before.size() || size_t(before.size()) > data_->input.size())
        return false;
    return data_->source->peek(before.size()) == before;
}

QByteArray ZipResource::next()
{
    if (!valid() || finished())
        return {};
    auto &d = *data_;
    QByteArray output;
    if (!d.deflated) {
        const auto count = qMin<qint64>(ResourceCache::blockBytes, d.packed);
        output = d.source->read(count);
        if (output.size() != count) {
            d.valid = false;
            return {};
        }
        d.packed -= count;
        d.finished = !d.packed;
    } else {
        output.resize(ResourceCache::blockBytes);
        d.stream.next_out = reinterpret_cast<Bytef *>(output.data());
        d.stream.avail_out = output.size();
        // Consume at most one new input block per call, even for damaged input
        // which produces no output. The caller can yield before the next call.
        qint64 inputRead = 0;
        while (d.stream.avail_out) {
            if (!d.stream.avail_in && d.packed) {
                if (inputRead)
                    break;
                const auto count = qMin<qint64>(d.input.size(), d.packed);
                if (d.source->read(d.input.data(), count) != count) {
                    d.valid = false;
                    return {};
                }
                d.packed -= count;
                inputRead += count;
                d.stream.next_in = reinterpret_cast<Bytef *>(d.input.data());
                d.stream.avail_in = count;
            }
            const auto beforeIn = d.stream.avail_in, beforeOut = d.stream.avail_out;
            const int result = inflate(&d.stream, Z_NO_FLUSH);
            if (result == Z_STREAM_END) {
                d.finished = true;
                break;
            }
            if (result != Z_OK
                || (beforeIn == d.stream.avail_in && beforeOut == d.stream.avail_out)) {
                d.valid = false;
                return {};
            }
        }
        output.resize(output.size() - d.stream.avail_out);
    }
    d.emitted += output.size();
    d.crc = crc32(d.crc, reinterpret_cast<const Bytef *>(output.constData()), output.size());
    if (d.emitted > d.size
        || (d.finished
            && (d.emitted != d.size || d.packed || d.stream.avail_in || d.crc != d.expectedCrc))) {
        d.valid = false;
        return {};
    }
    // Check the stream trailer before delivering the declared final byte. A
    // corrupt resource must not look complete to the receiving cache.
    if (d.emitted == d.size && !d.finished) {
        char extra;
        d.stream.next_out = reinterpret_cast<Bytef *>(&extra);
        d.stream.avail_out = 1;
        if (!d.stream.avail_in && d.packed) {
            const auto count = qMin<qint64>(d.input.size(), d.packed);
            if (d.source->read(d.input.data(), count) != count) {
                d.valid = false;
                return {};
            }
            d.packed -= count;
            d.stream.next_in = reinterpret_cast<Bytef *>(d.input.data());
            d.stream.avail_in = count;
        }
        if (inflate(&d.stream, Z_NO_FLUSH) != Z_STREAM_END || !d.stream.avail_out || d.packed
            || d.stream.avail_in || d.crc != d.expectedCrc) {
            d.valid = false;
            return {};
        }
        d.finished = true;
    }
    return output;
}

qint64 ZipResource::size() const
{
    return data_ ? data_->size : -1;
}

quint32 ZipResource::crc() const
{
    return data_ ? data_->expectedCrc : 0;
}

bool ZipResource::valid() const
{
    return data_ && data_->valid;
}

bool ZipResource::finished() const
{
    return data_ && data_->finished;
}
} // namespace kobalt
