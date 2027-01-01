#pragma once
#include <QDataStream>
#include <QDateTime>
#include <QIODevice>
#include <QVector>

namespace kobalt::library::transfer {
// STORE with a signed data descriptor (bit 3). The snapshot supplies sizes,
// so the browser knows the exact length without a first pass over book data.
// Keep only shared paths, file attributes, CRCs and offsets between writes.
struct ZipEntry
{
    QString path;
    qint64 size, modified;
    quint64 offset = 0;
    quint32 crc = 0;

    static constexpr quint64 limit = 0xffffffff;

    bool large() const { return quint64(size) >= limit; }

    int extraSize(bool central) const
    {
        const int fields = (large() ? 16 : 0) + (central && offset >= limit ? 8 : 0);
        return fields ? 4 + fields : 0;
    }

    QByteArray header(const QByteArray &name, bool central) const
    {
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        const auto timestamp = QDateTime::fromMSecsSinceEpoch(modified);
        const auto date = timestamp.date();
        const auto time = timestamp.time();
        const quint16 day = date.year() < 1980 || date.year() > 2107
                ? 33
                : ((date.year() - 1980) << 9) | (date.month() << 5) | date.day();
        const auto extra = extraSize(central);
        const quint32 length = large() ? quint32(limit) : quint32(size);
        if (central)
            out << quint32(0x02014b50) << quint16(45);
        else
            out << quint32(0x04034b50);
        out << quint16(extra ? 45 : 20) << quint16(0x808) << quint16(0)
            << quint16((time.hour() << 11) | (time.minute() << 5) | (time.second() / 2)) << day
            << quint32(central ? crc : 0) << length << length << quint16(name.size())
            << quint16(extra);
        if (central)
            out << quint16(0) << quint16(0) << quint16(0) << quint32(0)
                << quint32(qMin(offset, limit));
        out.writeRawData(name.constData(), int(name.size()));
        if (extra) {
            out << quint16(1) << quint16(extra - 4);
            if (large())
                out << quint64(size) << quint64(size);
            if (central && offset >= limit)
                out << offset;
        }
        return bytes;
    }

    QByteArray descriptor() const
    {
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out << quint32(0x08074b50) << crc;
        if (large())
            out << quint64(size) << quint64(size);
        else
            out << quint32(size) << quint32(size);
        return bytes;
    }
};

struct ZipPlan
{
    QString root, label;
    // The root download includes the displayed root name. Siblings retain
    // their own names, dropping only their common parent.
    QString prefix;
    int strip = 0;
    QVector<ZipEntry> entries;
    quint64 directory = 0, directorySize = 0;

    QByteArray name(const ZipEntry &entry) const
    {
        return (prefix + entry.path.mid(strip)).toUtf8();
    }

    bool append(ZipEntry entry)
    {
        const auto bytes = name(entry).size();
        if (bytes > 65535)
            return false;
        entry.offset = directory;
        directory += 30 + bytes + entry.extraSize(false) + entry.size + (entry.large() ? 24 : 16);
        directorySize += 46 + bytes + entry.extraSize(true);
        entries.append(entry);
        return true;
    }

    QByteArray end() const
    {
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        const quint64 count = entries.size();
        if (count >= 65535 || directory >= ZipEntry::limit || directorySize >= ZipEntry::limit) {
            out << quint32(0x06064b50) << quint64(44) << quint16(45) << quint16(45) << quint32(0)
                << quint32(0) << count << count << directorySize << directory;
            out << quint32(0x07064b50) << quint32(0) << quint64(directory + directorySize)
                << quint32(1);
        }
        const quint16 shortCount = quint16(qMin<quint64>(count, 65535));
        out << quint32(0x06054b50) << quint16(0) << quint16(0) << shortCount << shortCount
            << quint32(qMin(directorySize, ZipEntry::limit))
            << quint32(qMin(directory, ZipEntry::limit)) << quint16(0);
        return bytes;
    }

    quint64 length() const { return directory + directorySize + end().size(); }
};
} // namespace kobalt::library::transfer
