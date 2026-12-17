#pragma once

#include <QDir>
#include <QFile>
#include <QVector>
#include <QtEndian>
#include <zlib.h>

namespace kobalt::test::dictionary {
inline void require(bool ok, const char *message)
{
    if (!ok)
        qFatal("%s", message);
}

inline void le16(QByteArray &b, quint16 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 2);
}

inline void le32(QByteArray &b, quint32 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 4);
}

inline void be32(QByteArray &b, quint32 v)
{
    v = qToBigEndian(v);
    b.append(reinterpret_cast<char *>(&v), 4);
}

inline void save(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    require(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
}

inline QByteArray dictzip(const QByteArray &body)
{
    constexpr int chunk = 24;
    QVector<QByteArray> blocks;
    z_stream stream{};
    require(deflateInit2(&stream, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
            "deflate init");
    for (int at = 0; at < body.size(); at += chunk) {
        QByteArray out(1024, '\0');
        stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(body.constData() + at));
        stream.avail_in = qMin(chunk, int(body.size()) - at);
        stream.next_out = reinterpret_cast<Bytef *>(out.data());
        stream.avail_out = out.size();
        require(deflate(&stream, Z_FULL_FLUSH) == Z_OK, "deflate chunk");
        out.resize(out.size() - stream.avail_out);
        blocks.append(out);
    }
    QByteArray tail(64, '\0');
    stream.next_in = nullptr;
    stream.avail_in = 0;
    stream.next_out = reinterpret_cast<Bytef *>(tail.data());
    stream.avail_out = tail.size();
    require(deflate(&stream, Z_FINISH) == Z_STREAM_END, "deflate finish");
    tail.resize(tail.size() - stream.avail_out);
    deflateEnd(&stream);
    QByteArray extra("RA");
    le16(extra, 6 + blocks.size() * 2);
    le16(extra, 1);
    le16(extra, chunk);
    le16(extra, blocks.size());
    for (const auto &block : blocks)
        le16(extra, block.size());
    QByteArray result = QByteArray::fromHex("1f8b0804000000000003");
    le16(result, extra.size());
    result += extra;
    for (const auto &block : blocks) {
        result += block;
    }
    result += tail;
    le32(result, crc32(0, reinterpret_cast<const Bytef *>(body.constData()), body.size()));
    le32(result, body.size());
    return result;
}

inline void singleEntry(const QString &folder, const QString &id, const QByteArray &word,
                        const QByteArray &definition)
{
    require(QDir().mkpath(folder), "make fixture dictionary directory");
    const auto prefix = QDir(folder).filePath(id);
    QByteArray index = word + '\0';
    be32(index, 0);
    be32(index, definition.size());
    save(prefix + ".idx", index);
    save(prefix + ".dict.dz", dictzip(definition));
    save(prefix + ".ifo",
         "StarDict's dict ifo file\nversion=2.4.2\nwordcount=1\nidxfilesize="
                 + QByteArray::number(index.size()) + "\nsametypesequence=h\n");
}
} // namespace kobalt::test::dictionary
