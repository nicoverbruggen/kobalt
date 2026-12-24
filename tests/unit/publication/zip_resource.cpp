#include "publication/zip_resource.h"
#include "publication/zip_directory.h"
#include "support/qt_compat.h"
#include "publication/resource_cache.h"
#include <QCoreApplication>
#include <QFile>
#include <QBuffer>
#include <QTemporaryDir>
#include <QtEndian>
#include <zlib.h>
using namespace kobalt;

namespace {
void u16(QByteArray &b, quint16 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 2);
}

void u32(QByteArray &b, quint32 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 4);
}

void replace16(QByteArray &bytes, int offset, quint16 value)
{
    QByteArray encoded;
    u16(encoded, value);
    bytes.replace(offset, encoded.size(), encoded);
}

void replace32(QByteArray &bytes, int offset, quint32 value)
{
    QByteArray encoded;
    u32(encoded, value);
    bytes.replace(offset, encoded.size(), encoded);
}

void checkZip64MemberSize()
{
    QByteArray header(46, '\0');
    replace32(header, 24, 0xffffffff);
    replace16(header, 30, 12);
    QByteArray extra;
    u16(extra, 1);
    u16(extra, 8);
    u32(extra, 17);
    u32(extra, 1);

    zip::Member member{};
    for (int available = 0; available < extra.size(); ++available) {
        if (zip::member(header + extra.left(available), 0, member))
            qFatal("Accepted an incomplete ZIP64 size field");
    }
    if (!zip::member(header + extra, 0, member) || member.size != (quint64(1) << 32) + 17
        || member.packed != 0 || member.local != 0)
        qFatal("Failed to read a complete ZIP64 size field");

    replace16(extra, 2, 7);
    if (zip::member(header + extra, 0, member))
        qFatal("Read a ZIP64 size past its declared field boundary");
}

void checkZip64EndMetadata()
{
    if (!zip::matchesClassicEndField<quint16>(0, 0) || zip::matchesClassicEndField<quint16>(1, 0)
        || !zip::matchesClassicEndField<quint16>(7, 7) || zip::matchesClassicEndField<quint16>(6, 7)
        || !zip::matchesClassicEndField<quint16>(0xffff, 7)
        || !zip::matchesClassicEndField<quint32>(88, 88)
        || zip::matchesClassicEndField<quint32>(89, 88)
        || !zip::matchesClassicEndField<quint32>(0xffffffff, 88))
        qFatal("Incorrect agreement between classic and ZIP64 end fields");

    if (zip::zip64BodyLength(176, 100) != 44 || zip::zip64BodyLength(180, 100) != 48
        || zip::zip64BodyLength(176, 101) || zip::zip64BodyLength(176, 177)
        || zip::zip64BodyLength(75, 0))
        qFatal("Incorrect ZIP64 record extent relative to its locator");
}

void checkZip64MemberDisk()
{
    // An isolated central member header and its optional disk field. No archive is built.
    QByteArray header(46, '\0');
    replace16(header, 34, 0xffff);
    for (int diskBytes = 0; diskBytes <= 4; ++diskBytes) {
        QByteArray extra;
        u16(extra, 1);
        u16(extra, diskBytes);
        extra.append(QByteArray(diskBytes, '\0'));
        replace16(header, 30, extra.size());
        zip::Member member{};
        if (zip::member(header + extra, 0, member) != (diskBytes == 4))
            qFatal("ZIP64 member checked an incorrect number of bytes for its disk field");
    }
}

QByteArray makeZip(const QByteArray &source, bool deflated, bool badCrc = false,
                   bool truncated = false)
{
    QByteArray packed = source;
    if (deflated) {
        z_stream stream{};
        if (deflateInit2(&stream, 1, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
            qFatal("deflate init");
        packed.resize(compressBound(source.size()));
        stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(source.constData()));
        stream.avail_in = source.size();
        stream.next_out = reinterpret_cast<Bytef *>(packed.data());
        stream.avail_out = packed.size();
        if (deflate(&stream, Z_FINISH) != Z_STREAM_END)
            qFatal("deflate");
        packed.resize(stream.total_out);
        deflateEnd(&stream);
    }
    if (truncated)
        packed.chop(1);
    const quint32 crc = crc32(0, reinterpret_cast<const Bytef *>(source.constData()), source.size())
            ^ (badCrc ? 1U : 0U);
    const QByteArray name("image.png");
    QByteArray bytes, directory;
    u32(bytes, 0x04034b50);
    u16(bytes, 20);
    u16(bytes, 0);
    u16(bytes, deflated ? 8 : 0);
    u32(bytes, 0);
    u32(bytes, crc);
    u32(bytes, packed.size());
    u32(bytes, source.size());
    u16(bytes, name.size());
    u16(bytes, 0);
    bytes += name;
    bytes += packed;
    const auto offset = bytes.size();
    u32(directory, 0x02014b50);
    u16(directory, 20);
    u16(directory, 20);
    u16(directory, 0);
    u16(directory, deflated ? 8 : 0);
    u32(directory, 0);
    u32(directory, crc);
    u32(directory, packed.size());
    u32(directory, source.size());
    u16(directory, name.size());
    u16(directory, 0);
    u16(directory, 0);
    u16(directory, 0);
    u16(directory, 0);
    u32(directory, 0);
    u32(directory, 0);
    directory += name;
    bytes += directory;
    u32(bytes, 0x06054b50);
    u16(bytes, 0);
    u16(bytes, 0);
    u16(bytes, 1);
    u16(bytes, 1);
    u32(bytes, directory.size());
    u32(bytes, offset);
    u16(bytes, 0);
    return bytes;
}

QByteArray manyEntries(int count)
{
    QByteArray bytes, directory;
    for (int i = 0; i < count; ++i) {
        auto entry = makeZip(QByteArray::number(i), false);
        const int end = entry.size() - 22 - 46 - 9;
        auto central = entry.mid(end, 46 + 9);
        const auto name = QString("%1.bin").arg(i, 5, 10, QChar('0')).toUtf8();
        entry.replace(30, 9, name);
        central.replace(46, 9, name);
        replace32(central, 42, bytes.size());
        bytes += entry.left(end);
        directory += central;
    }
    const int offset = bytes.size();
    bytes += directory;
    u32(bytes, 0x06054b50);
    u16(bytes, 0);
    u16(bytes, 0);
    u16(bytes, count);
    u16(bytes, count);
    u32(bytes, directory.size());
    u32(bytes, offset);
    u16(bytes, 0);
    return bytes;
}

class CountingBuffer : public QBuffer
{
public:
    CountingBuffer(QByteArray bytes, int entries)
        : directoryStart(bytes.size() - 22 - entries * (46 + 9))
    {
        setData(std::move(bytes));
        if (!open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
            qFatal("open counted ZIP");
        }
    }

    qint64 directoryBytes = 0;

protected:
    qint64 readData(char *data, qint64 size) override
    {
        const auto start = pos();
        const auto count = QBuffer::readData(data, size);
        if (count > 0) {
            directoryBytes +=
                    qMax(qint64(0),
                         qMin(start + count, this->size() - 22) - qMax(start, directoryStart));
        }
        return count;
    }

private:
    qint64 directoryStart;
};

void checkDirectoryReuse()
{
    constexpr int count = 1024;
    CountingBuffer source(manyEntries(count), count);
    ZipResourceIndex index;
    for (int i = count - 1; i >= 0; --i) {
        ZipResource stream;
        const auto name = QString("%1.bin").arg(i, 5, 10, QChar('0'));
        if (!stream.open(source, name, index) || stream.next() != QByteArray::number(i)
            || !stream.valid() || !stream.finished()) {
            qFatal("indexed member lookup or CRC");
        }
    }
    // The first trailer probe overlaps the directory; its full read is the
    // only other directory access. Looking up more entries must read none.
    if (source.directoryBytes > 2 * count * (46 + 9)) {
        qFatal("Directory reads grew with the number of opened resources");
    }
    const auto readBytes = source.directoryBytes;
    ZipResource missing;
    if (missing.open(source, "missing.bin", index) || source.directoryBytes != readBytes) {
        qFatal("Missing indexed entry reread the directory");
    }
    CountingBuffer other(manyEntries(count), count);
    if (!missing.open(other, "00000.bin", index) || other.directoryBytes == 0) {
        qFatal("Index reused a different borrowed source");
    }
    auto excessive = manyEntries(4097);
    QBuffer tooMany(&excessive);
    tooMany.open(QIODevice::ReadOnly);
    if (missing.open(tooMany, "00000.bin", index)) {
        qFatal("ZIP index exceeded its entry budget");
    }
}

void save(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
        qFatal("write");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    checkZip64MemberSize();
    checkZip64EndMetadata();
    checkZip64MemberDisk();
    QTemporaryDir dir;
    if (!dir.isValid())
        qFatal("temporary directory");
    const auto path = dir.path() + "/book.zip";
    ZipResourceIndex index;
    checkDirectoryReuse();
    // The low byte is the version; the high byte names the writer's system.
    for (const quint16 version : { 46, 0x032e }) {
        auto unsupported = makeZip("chapter", false);
        replace16(unsupported, 4, version);
        const auto unsupportedPath = dir.path() + QString("/version-%1.zip").arg(version);
        save(unsupportedPath, unsupported);
        ZipResource unsupportedMember;
        if (unsupportedMember.open(unsupportedPath, "image.png", index))
            qFatal("Unsupported OCF extraction version");
    }
    for (const quint16 version : { 0, 14, 0x0314 }) {
        auto supported = makeZip("chapter", false);
        replace16(supported, 4, version);
        const auto supportedPath = dir.path() + QString("/version-%1.zip").arg(version);
        save(supportedPath, supported);
        ZipResource supportedMember;
        if (!supportedMember.open(supportedPath, "image.png", index))
            qFatal("Supported OCF extraction version");
    }

    for (bool deflated : { false, true })
        for (int length : { 0, 1, 65535, 65536, 65537, 196608, 2097171 }) {
            QByteArray original(length, 'a');
            quint32 state = 913;
            for (int i = 0; i < length; ++i) {
                state = state * 1664525U + 1013904223U;
                original[i] = char(state >> 24);
            }
            // The second pattern covers very small compressed input producing many blocks.
            for (bool compressible : { false, true }) {
                const auto input = compressible ? QByteArray(length, 'a') : original;
                save(path, makeZip(input, deflated));
                ZipResource first, second;
                if (!first.open(path, "image.png", index) || !second.open(path, "image.png", index)
                    || first.size() != length)
                    qFatal("open");
                QByteArray a, b;
                while (!first.finished() || !second.finished()) {
                    auto x = first.next(), y = second.next();
                    if (!first.valid() || !second.valid() || x.size() > ResourceCache::blockBytes
                        || y.size() > ResourceCache::blockBytes)
                        qFatal("bounded read");
                    a += x;
                    b += y;
                }
                if (a != input || b != input)
                    qFatal("bytes or concurrent positions");
            }
            for (bool truncated : { false, true }) {
                if (!length && truncated)
                    continue;
                save(path, makeZip(original, deflated, !truncated, truncated));
                ZipResource stream;
                if (stream.open(path, "image.png", index)) {
                    qint64 received = 0;
                    while (stream.valid() && !stream.finished())
                        received += stream.next().size();
                    if (stream.valid() || (length && received >= length))
                        qFatal("corrupt entry accepted as complete");
                }
            }
        }
    for (bool deflated : { false, true }) {
        QBuffer borrowed;
        borrowed.setData(makeZip("borrowed payload", deflated));
        if (!borrowed.open(QIODevice::ReadOnly))
            qFatal("open borrowed input");
        {
            ZipResource stream;
            if (!stream.open(borrowed, "image.png"))
                qFatal("open borrowed ZIP resource");
            QByteArray bytes;
            while (stream.valid() && !stream.finished())
                bytes += stream.next();
            if (!stream.valid() || bytes != "borrowed payload")
                qFatal("borrowed resource bytes");
        }
        if (!borrowed.isOpen() || !borrowed.seek(0) || borrowed.read(4) != QByteArray("PK\3\4", 4))
            qFatal("resource destroyed or closed borrowed input");
        borrowed.close();
        borrowed.setData(makeZip("corrupt", deflated, true));
        if (!borrowed.open(QIODevice::ReadOnly))
            qFatal("reopen borrowed input");
        ZipResource corrupt;
        if (!corrupt.open(borrowed, "image.png"))
            qFatal("open borrowed corrupt resource");
        while (corrupt.valid() && !corrupt.finished())
            corrupt.next();
        if (corrupt.valid())
            qFatal("borrowed input bypassed CRC validation");
    }
    save(path, makeZip("payload", false));
    ZipResource stream;
    if (stream.open(path, "absent.png", index))
        qFatal("missing entry accepted");
    {
        const auto original = makeZip("payload", false);
        const int directory = original.size() - 22 - 46 - QByteArray("image.png").size();
        auto reject = [&](QByteArray bytes, const char *reason) {
            save(path, original);
            if (!stream.open(path, "image.png", index))
                qFatal("valid stream did not open before rejection");
            save(path, bytes);
            if (stream.open(path, "image.png", index))
                qFatal("%s", reason);
            if (stream.valid() || stream.finished() || stream.size() != -1
                || !stream.next().isEmpty())
                qFatal("Failed reopen retained the previous resource");
        };
        auto changed = original;
        replace16(changed, 6, 8);
        reject(changed, "Local and central flags disagree");
        changed = original;
        replace16(changed, 8, 8);
        reject(changed, "Local and central compression methods disagree");
        changed = original;
        changed[30] = 'X';
        reject(changed, "Local and central member names disagree");
        changed = original;
        replace16(changed, directory + 10, 99);
        reject(changed, "Unsupported compression method accepted");
        changed = original;
        replace16(changed, directory + 8, 1);
        reject(changed, "Encrypted member accepted");
        changed = original;
        replace16(changed, directory + 34, 1);
        reject(changed, "Member from another disk accepted");
        changed = original;
        replace32(changed, directory + 42, quint32(directory));
        reject(changed, "Local header overlaps the central directory");
        changed = original;
        replace16(changed, 28, quint16(directory));
        reject(changed, "Local extra field moves payload into the directory");
        changed = original;
        replace16(changed, directory + 28, 65535);
        reject(changed, "Member name extends past the central directory");
        changed = original;
        replace32(changed, original.size() - 22 + 16, quint32(directory + 1));
        reject(changed, "Central directory does not end at the trailer");
        save(path, original);
        for (qint64 limit : { qint64(-1), qint64(6) }) {
            if (stream.open(path, "image.png", index, limit))
                qFatal("Invalid or undersized resource limit accepted");
        }
        if (!stream.open(path, "image.png", index, 7) || stream.next() != "payload"
            || !stream.finished() || !stream.valid())
            qFatal("Resource at its exact limit rejected");
        save(path, makeZip({}, false));
        if (!stream.open(path, "image.png", index, 0) || !stream.next().isEmpty()
            || !stream.finished() || !stream.valid())
            qFatal("Empty resource at a zero limit rejected");
    }
    // Some downloads and copies leave extra bytes after the archive.
    save(path, makeZip("payload", true) + QByteArray(8192, '\0'));
    if (ZipResource padded;
        !padded.open(path, "image.png", index) || padded.next() != "payload" || !padded.valid())
        qFatal("Extra bytes after the archive made it unreadable");
    // A stream can finish its original file after its path is replaced. The
    // next stream must use the replacement's directory, even at the same size.
    save(path, makeZip("before", false));
    ZipResource previous, replacement;
    if (!previous.open(path, "image.png", index) || !QFile::rename(path, path + ".old")) {
        qFatal("open original before replacement");
    }
    save(path, makeZip("after!", false));
    if (!replacement.open(path, "image.png", index) || replacement.next() != "after!"
        || !replacement.valid() || previous.next() != "before" || !previous.valid()) {
        qFatal("File replacement reused stale directory metadata or changed an existing stream");
    }
    qInfo("PASS: stored, deflated, boundaries, independent readers, CRC, truncation, header agreement, limits and bounded directory reuse");
}
