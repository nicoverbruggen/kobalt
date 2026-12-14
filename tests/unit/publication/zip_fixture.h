#pragma once
#include "check.h"
#include <QByteArray>
#include <QMap>
#include <QString>
#include <QtEndian>
#include <zlib.h>

namespace kobalt::test::zipFixture {
inline void u16(QByteArray &bytes, quint16 value)
{
    value = qToLittleEndian(value);
    bytes.append(reinterpret_cast<const char *>(&value), 2);
}

inline void u32(QByteArray &bytes, quint32 value)
{
    value = qToLittleEndian(value);
    bytes.append(reinterpret_cast<const char *>(&value), 4);
}

inline QByteArray zip(const QMap<QString, QByteArray> &files, const QString &badCrcEntry = {},
                      bool deflated = false)
{
    QByteArray bytes, directory;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const auto name = it.key().toUtf8(), data = it.value();
        QByteArray packed = data;
        if (deflated) {
            z_stream stream{};
            require(deflateInit2(&stream, 1, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
                    "deflate init");
            packed.resize(compressBound(data.size()));
            stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
            stream.avail_in = data.size();
            stream.next_out = reinterpret_cast<Bytef *>(packed.data());
            stream.avail_out = packed.size();
            require(deflate(&stream, Z_FINISH) == Z_STREAM_END, "deflate fixture");
            packed.resize(stream.total_out);
            deflateEnd(&stream);
        }
        const quint32 offset = bytes.size();
        const auto crc = crc32(0, reinterpret_cast<const Bytef *>(data.constData()), data.size())
                ^ (!badCrcEntry.isEmpty() && it.key() == badCrcEntry ? 1U : 0U);
        u32(bytes, 0x04034b50);
        u16(bytes, 20);
        u16(bytes, 0);
        u16(bytes, deflated ? 8 : 0);
        u32(bytes, 0);
        u32(bytes, crc);
        u32(bytes, packed.size());
        u32(bytes, data.size());
        u16(bytes, name.size());
        u16(bytes, 0);
        bytes += name;
        bytes += packed;
        u32(directory, 0x02014b50);
        u16(directory, 20);
        u16(directory, 20);
        u16(directory, 0);
        u16(directory, deflated ? 8 : 0);
        u32(directory, 0);
        u32(directory, crc);
        u32(directory, packed.size());
        u32(directory, data.size());
        u16(directory, name.size());
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u32(directory, 0);
        u32(directory, offset);
        directory += name;
    }
    const quint32 offset = bytes.size();
    bytes += directory;
    u32(bytes, 0x06054b50);
    u16(bytes, 0);
    u16(bytes, 0);
    u16(bytes, files.size());
    u16(bytes, files.size());
    u32(bytes, directory.size());
    u32(bytes, offset);
    u16(bytes, 0);
    return bytes;
}
} // namespace kobalt::test::zipFixture
