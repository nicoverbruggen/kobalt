#include "style_sample_cache.h"
#include <QFileInfo>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QJsonArray>
#include <QJsonDocument>
#include <utility>

namespace kobalt {
namespace {
qint64 imageBytes(const QImage &image)
{
    return qint64(image.bytesPerLine()) * image.height();
}

void keepProperties(const QImage &from, QImage &to)
{
    to.setDevicePixelRatio(from.devicePixelRatio());
    to.setDotsPerMeterX(from.dotsPerMeterX());
    to.setDotsPerMeterY(from.dotsPerMeterY());
    for (const auto &key : from.textKeys())
        to.setText(key, from.text(key));
}

// Indexed8 marks a packed page: the renderer never produces that format.
QImage packed(const QImage &image)
{
    if (image.format() != QImage::Format_RGB32 || !image.allGray())
        return image;
    QImage grey(image.size(), QImage::Format_Indexed8);
    if (grey.isNull())
        return image;
    QVector<QRgb> table(256);
    for (int level = 0; level < 256; ++level)
        table[level] = qRgb(level, level, level);
    grey.setColorTable(table);
    for (int y = 0; y < image.height(); ++y) {
        const auto *from = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        auto *to = grey.scanLine(y);
        for (int x = 0; x < image.width(); ++x)
            to[x] = uchar(qRed(from[x]));
    }
    keepProperties(image, grey);
    return grey;
}

QImage unpacked(const QImage &image)
{
    if (image.format() != QImage::Format_Indexed8)
        return image;
    QImage page(image.size(), QImage::Format_RGB32);
    if (page.isNull())
        return {};
    for (int y = 0; y < image.height(); ++y) {
        const auto *from = image.constScanLine(y);
        auto *to = reinterpret_cast<QRgb *>(page.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            to[x] = qRgb(from[x], from[x], from[x]);
    }
    keepProperties(image, page);
    return page;
}

template <class Convert>
qint64 convert(StyleSample &sample, Convert change)
{
    qint64 bytes = 0;
    bool failed = false;
    const auto each = [&](QImage &image) {
        if (failed || image.isNull())
            return;
        image = change(image);
        failed = image.isNull();
        bytes += imageBytes(image);
    };
    for (auto &spread : sample.spreads)
        for (auto &image : spread)
            each(image);
    for (auto &image : sample.crops)
        each(image);
    for (auto &image : sample.details)
        each(image);
    return failed ? -1 : bytes;
}

QStringList fontFiles(const QStringList &paths)
{
    QStringList files;
    for (const auto &path : paths) {
        // FontCopies puts each decoded system font under its content digest.
        // Only the temporary directory above the digest changes on restart.
        const auto parts = path.split('/');
        const int count = parts.size();
        if (count >= 4 && parts[count - 4].startsWith("kobalt-assets-")
            && parts[count - 3].size() == 64 && parts[count - 2] == "system") {
            files.append(parts[count - 3] + "/system/" + parts.last());
            continue;
        }
        const QFileInfo file(path);
        files.append(file.fileName() + '|' + QString::number(file.size()));
    }
    return files;
}

// The font inputs a sample's pixels depend on, the same on every start.
void streamFonts(QDataStream &stream, const EngineFontInputs &fonts,
                 const QVector<ReadingFont> &catalog)
{
    stream << fonts.sources.bundled << fonts.sources.systemDirectory
           << fonts.sources.sideloadDirectories.value(0) << fontFiles(fonts.sources.systemFiles)
           << fontFiles(fonts.fallbackFiles) << fonts.hyphenationDirectory;
    // Keep existing single-directory preview keys.
    if (fonts.sources.sideloadDirectories.size() > 1)
        stream << fonts.sources.sideloadDirectories.mid(1);
    for (const auto &font : catalog)
        if (!font.directoryFileVersions.isEmpty())
            stream << font.family << font.directoryFileVersions;
}
} // namespace

QByteArray styleSampleKey(const EngineFontInputs &fonts, const StyleSampleRequest &request,
                          const QVector<ReadingFont> &catalog)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QDataStream stream(&buffer);
    // The same bytes on every Qt version are not needed. The key must be
    // the same on every start, because samples are kept in storage.
    QJsonArray values;
    for (const auto &value : request.values)
        values.append(value);
    // The renderer replaces this setting with each option in turn.
    auto settings = request.settings;
    settings.remove(request.key);
    stream << QByteArray(KOBALT_RENDERING_POLICY)
           << QJsonDocument(settings).toJson(QJsonDocument::Compact) << request.key
           << QJsonDocument(values).toJson(QJsonDocument::Compact) << request.page
           << request.thumbnail << request.crop << request.cropOrigin << request.marginGuides
           << double(request.cropRatio) << request.readingArea << request.detail
           << request.boldHeading << request.firstPageOnly;
    streamFonts(stream, fonts, catalog);
    buffer.close();
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

QByteArray textSampleKey(const EngineFontInputs &fonts, const TextSampleRequest &request,
                         const QVector<ReadingFont> &catalog)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QDataStream stream(&buffer);
    stream << QByteArray(KOBALT_RENDERING_POLICY) << QByteArray("text-sample") << request.face
           << request.pixels << request.lineSpacing << request.alignment << request.hyphenate
           << request.weight << request.extraWeight << request.opticalSize << request.ppi
           << request.canvas << request.margin << request.heading << request.paragraphs;
    streamFonts(stream, fonts, catalog);
    buffer.close();
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool StyleSampleCache::find(bool landscape, const QByteArray &key, StyleSample *sample)
{
    auto &list = entries[landscape];
    for (int index = 0; index < list.size(); ++index) {
        if (list[index].key != key)
            continue;
        auto unpackedSample = list[index].sample;
        if (convert(unpackedSample, unpacked) < 0)
            return false;
        list.move(index, 0);
        *sample = std::move(unpackedSample);
        return true;
    }
    return false;
}

void StyleSampleCache::insert(bool landscape, const QByteArray &key, const StyleSample &sample)
{
    if (!sample.valid())
        return;
    auto &list = entries[landscape];
    for (int index = 0; index < list.size(); ++index)
        if (list[index].key == key) {
            list.removeAt(index);
            break;
        }
    Entry entry{ key, sample, 0 };
    entry.bytes = convert(entry.sample, packed);
    if (entry.bytes < 0 || entry.bytes > limit)
        return;
    list.prepend(std::move(entry));
    while (bytes(landscape) > limit)
        list.removeLast();
}

void StyleSampleCache::clear()
{
    entries[0].clear();
    entries[1].clear();
}

qint64 StyleSampleCache::bytes(bool landscape) const
{
    qint64 total = 0;
    for (const auto &entry : entries[landscape])
        total += entry.bytes;
    return total;
}
} // namespace kobalt
