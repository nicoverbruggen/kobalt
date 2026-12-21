#include "font_catalog.h"
#include "font_discovery.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QMap>
#include <algorithm>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

namespace kobalt {
bool internationalSupplementalFont(const QString &family)
{
    static const QStringList specialistFamilies{ "Noto Naskh Arabic",   "Noto Sans Math",
                                                 "Noto Serif",          "Noto Serif Armenian",
                                                 "Noto Serif Bengali",  "Noto Serif Devanagari",
                                                 "Noto Serif Georgian", "Noto Serif Hebrew",
                                                 "Noto Serif Tamil",    "Noto Serif Thai" };
    return family.startsWith("Noto Serif CJK ") || specialistFamilies.contains(family);
}

FontSection fontSection(const ReadingFont &font)
{
    if (font.origin == FontOrigin::Recommended)
        return FontSection::Recommended;
    if (font.origin == FontOrigin::Sideloaded)
        return FontSection::Sideloaded;
    if (font.origin == FontOrigin::Interface
        && (font.family == "IBM Plex Mono" || font.family == "IBM Plex Sans"
            || font.family == "Kalam" || font.family == "Playpen Sans"))
        return FontSection::Ui;
    if (font.origin == FontOrigin::BuiltIn)
        return FontSection::BuiltIn;

    return internationalSupplementalFont(font.family) ? FontSection::International
                                                      : FontSection::Supplemental;
}

void sortFontSections(QVector<ReadingFont> &fonts, bool sideloadedFirst)
{
    std::stable_sort(fonts.begin(), fonts.end(), [=](const ReadingFont &a, const ReadingFont &b) {
        const auto left = fontSection(a), right = fontSection(b);
        if (left != right) {
            if (sideloadedFirst
                && (left == FontSection::Sideloaded || right == FontSection::Sideloaded))
                return left == FontSection::Sideloaded;
            return left < right;
        }
        return left == FontSection::Supplemental
                && fontDisplayName(a.family).compare(fontDisplayName(b.family), Qt::CaseInsensitive)
                < 0;
    });
}

QVector<ReadingFont> orderedReadingFonts(QVector<ReadingFont> fonts, const QStringList &selected)
{
    const auto available = fonts;
    fonts.erase(std::remove_if(fonts.begin(), fonts.end(),
                               [&](const ReadingFont &font) {
                                   if (!font.family.startsWith("KF ")
                                       || selected.contains(font.family, Qt::CaseInsensitive))
                                       return false;
                                   // ebook-fonts' Kobo preset replaces NV with KF. Its unprefixed
                                   // families also gain KF. Match complete family names, not display
                                   // labels or filenames, and require an available counterpart.
                                   const auto base = font.family.mid(3);
                                   const bool unprefixed = base == "Amaron" || base == "Libron"
                                           || base == "Sourcerer" || base == "Cartisse"
                                           || base == "Readerly";
                                   return std::any_of(
                                           available.cbegin(), available.cend(),
                                           [&](const ReadingFont &other) {
                                               return other.family.compare("NV " + base,
                                                                           Qt::CaseInsensitive)
                                                       == 0
                                                       || (unprefixed
                                                           && other.family.compare(
                                                                      base, Qt::CaseInsensitive)
                                                                   == 0);
                                           });
                               }),
                fonts.end());
    std::stable_sort(fonts.begin(), fonts.end(), [](const auto &a, const auto &b) {
        if (a.origin != b.origin)
            return a.origin < b.origin;
        if (a.origin == FontOrigin::Recommended && (a.family == "Libron") != (b.family == "Libron"))
            return a.family == "Libron";
        return a.family.compare(b.family, Qt::CaseInsensitive) < 0;
    });
    return fonts;
}

namespace {
// Sideloaded families often keep their own folder, and downloaded families
// often nest their files one level further, as in Family/static/. Hidden
// entries, such as macOS `._` files and `.Trashes`, are skipped.
constexpr int sideloadFolderDepth = 2;

void collectSideloadedFonts(const QDir &directory, int depth, QStringList &result)
{
    for (const auto &name : directory.entryList({ "*.ttf", "*.otf" }, QDir::Files, QDir::Name)) {
        const auto path = directory.filePath(name);
        QFile font(path);
        if (!font.open(QIODevice::ReadOnly)) {
            continue;
        }
        // Kobo can place its own wrapped fonts here, as in fonts/kobo/.
        // FreeType cannot read them, and only firmware fonts are decoded.
        const auto header = font.peek(3);
        if (header == "QTE" || header == "QTD") {
            continue;
        }
        result.append(path);
    }
    if (depth >= sideloadFolderDepth) {
        return;
    }
    for (const auto &name : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        collectSideloadedFonts(QDir(directory.filePath(name)), depth + 1, result);
    }
}
} // namespace

QStringList sideloadedFontFiles(const QString &directory)
{
    if (directory.isEmpty()) {
        return {};
    }
    QStringList result;
    collectSideloadedFonts(QDir(directory), 0, result);
    return result;
}

bool FontSources::operator==(const FontSources &other) const
{
    return bundled == other.bundled && systemDirectory == other.systemDirectory
            && sideloadDirectories == other.sideloadDirectories && systemFiles == other.systemFiles;
}

bool EngineFontInputs::operator==(const EngineFontInputs &other) const
{
    return sources == other.sources && fallbackFiles == other.fallbackFiles
            && hyphenationDirectory == other.hyphenationDirectory
            && excludedHyphenation == other.excludedHyphenation
            && verifiedFontDigests == other.verifiedFontDigests
            && compiledHyphenation == other.compiledHyphenation
            && contentAddressedFontDirectory == other.contentAddressedFontDirectory;
}

QString fontFamilyKey(const QString &family)
{
    auto key = family.normalized(QString::NormalizationForm_C).trimmed().toCaseFolded();
    // Earlier Kobalt builds shipped this family under its old collection name.
    if (key == "kf libron")
        key = "libron";
    return key;
}

FontWeightAxis fontWeightAxis(const QVector<ReadingFont> &fonts, const QString &family)
{
    for (const auto &font : fonts)
        if (fontFamilyKey(font.family) == fontFamilyKey(family))
            return font.weightAxis;
    return {};
}

double normalizedOpticalSize(const FontOpticalSizeAxis &axis, double points)
{
    if (!std::isfinite(points) || points <= 0)
        points = axis.defaultValue;
    if (!axis.available())
        return points > 0 ? std::round(points) : 0;
    return qBound(std::ceil(axis.minimum), std::round(points), std::floor(axis.maximum));
}

FontOpticalSizeAxis fontOpticalSizeAxis(const QVector<ReadingFont> &fonts, const QString &family)
{
    for (const auto &font : fonts)
        if (fontFamilyKey(font.family) == fontFamilyKey(family))
            return font.opticalSizeAxis;
    return {};
}

QVector<QPair<QString, FontOrigin>> candidateFontFiles(const FontSources &sources)
{
    QVector<QPair<QString, FontOrigin>> files;
    const auto core = [](const QString &path) {
        return path.contains("/ebook-core/") || path.contains("/ebook-core-");
    };
    for (const auto &path : sources.bundled)
        if (core(path))
            files.append({ path, FontOrigin::Recommended });
    for (const auto &path : sources.systemFiles)
        files.append({ path, FontOrigin::BuiltIn });
    if (!sources.systemDirectory.isEmpty()) {
        const QDir directory(sources.systemDirectory);
        for (const auto &name : directory.entryList({ "*.ttf", "*.otf" }, QDir::Files, QDir::Name))
            files.append({ directory.filePath(name), FontOrigin::BuiltIn });
    }
    for (const auto &directory : sources.sideloadDirectories)
        for (const auto &path : sideloadedFontFiles(directory))
            files.append({ path, FontOrigin::Sideloaded });
    // The UI family remains available for renderer-generated image notices,
    // but it is not a recommended reading font from the Core Collection.
    for (const auto &path : sources.bundled)
        if (!core(path))
            files.append({ path, FontOrigin::Interface });
    return files;
}

QByteArray fontDiscoveryStamp(const FontSources &sources)
{
    QByteArray stamp;
    for (const auto &candidate : candidateFontFiles(sources)) {
        const QFileInfo file(candidate.first);
        stamp += candidate.first.toUtf8() + '\0' + QByteArray::number(int(candidate.second)) + '\0'
                + QByteArray::number(file.exists() ? file.size() : -1) + '\0'
                + QByteArray::number(file.lastModified().toMSecsSinceEpoch()) + '\0';
    }
    return stamp;
}

QVector<ReadingFont> discoverReadingFonts(const FontSources &sources,
                                          const ReadingFontInspector &inspect)
{
    return discoverReadingFonts(sources, inspect, {});
}

QVector<ReadingFont> discoverReadingFonts(const FontSources &sources,
                                          const ReadingFontInspector &inspect,
                                          const FontLookup &lookup)
{
    FT_Library library = nullptr;
    if (FT_Init_FreeType(&library))
        return {};
    QVector<ReadingFont> result;
    QMap<QString, int> seen;
    const auto add = [&](const QString &path, FontOrigin origin) {
        FT_Face face = nullptr;
        auto description = lookup ? lookup(path) : FontDescription{};
        auto &family = description.family;
        if (family.isEmpty()) {
            if (FT_New_Face(library, path.toUtf8().constData(), 0, &face))
                return;
            family = QString::fromUtf8(face->family_name);
        }
        const auto key = fontFamilyKey(family);
        auto found = seen.constFind(key);
        if (family.isEmpty()
            || (found != seen.cend()
                && (result[*found].origin != origin || result[*found].files.contains(path)))) {
            if (face)
                FT_Done_Face(face);
            return;
        }
        auto &axis = description.weight;
        auto &optical = description.opticalSize;
        FT_MM_Var *variations = nullptr;
        if (face && !FT_Get_MM_Var(face, &variations) && variations) {
            for (FT_UInt i = 0; i < variations->num_axis; ++i) {
                const auto &value = variations->axis[i];
                if (value.tag == FT_MAKE_TAG('w', 'g', 'h', 't'))
                    axis = { int(value.minimum / 65536), int(value.maximum / 65536),
                             int(value.def / 65536) };
                if (value.tag == FT_MAKE_TAG('o', 'p', 's', 'z'))
                    optical = { value.minimum / 65536.0, value.maximum / 65536.0,
                                value.def / 65536.0 };
            }
            FT_Done_MM_Var(library, variations);
        }
        if (face) {
            if (inspect)
                inspect(path, face);
            FT_Done_Face(face);
        }
        const qint64 bytes = QFileInfo(path).size();
        QByteArray version;
        if (origin == FontOrigin::Sideloaded
            || (origin == FontOrigin::BuiltIn && !sources.systemFiles.contains(path))) {
            const QFileInfo file(path);
            version = path.toUtf8() + '\0' + QByteArray::number(file.size()) + ':'
                    + QByteArray::number(file.lastModified().toMSecsSinceEpoch()) + '\0';
        }
        if (found != seen.cend()) {
            auto &entry = result[*found];
            entry.files.append(path);
            entry.directoryFileVersions += version;
            entry.bytes += bytes;
            if (entry.opticalSizeAxis.available() && optical.available()) {
                auto &range = entry.opticalSizeAxis;
                range.minimum = qMax(range.minimum, optical.minimum);
                range.maximum = qMin(range.maximum, optical.maximum);
                if (range.available())
                    range.defaultValue = qBound(range.minimum, range.defaultValue, range.maximum);
                else
                    range = {};
            } else
                entry.opticalSizeAxis = {};
            if (entry.weightAxis.available() && axis.available()) {
                entry.weightAxis.minimum = qMax(entry.weightAxis.minimum, axis.minimum);
                entry.weightAxis.maximum = qMin(entry.weightAxis.maximum, axis.maximum);
                if (entry.weightAxis.available())
                    entry.weightAxis.defaultValue =
                            qBound(entry.weightAxis.minimum, entry.weightAxis.defaultValue,
                                   entry.weightAxis.maximum);
                else
                    entry.weightAxis = {};
            } else {
                entry.weightAxis = {};
            }
            return;
        }
        seen.insert(key, result.size());
        result.append({ family, { path }, origin, axis, optical, version, bytes });
    };
    for (const auto &file : candidateFontFiles(sources))
        add(file.first, file.second);
    FT_Done_FreeType(library);
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.origin == b.origin ? a.family.compare(b.family, Qt::CaseInsensitive) < 0
                                    : a.origin < b.origin;
    });
    return result;
}
} // namespace kobalt
