#pragma once
#include <QMap>
#include <QPair>
#include <QStringList>
#include <QVector>
#include <cmath>
#include <functional>

struct FT_FaceRec_;

namespace kobalt {
enum class FontOrigin { Recommended, BuiltIn, Sideloaded, Interface };

struct FontWeightAxis
{
    int minimum = 0, maximum = 0, defaultValue = 400;

    bool available() const { return minimum < maximum; }
};

struct FontOpticalSizeAxis
{
    double minimum = 0, maximum = 0, defaultValue = 0;

    bool available() const
    {
        return minimum < maximum && std::ceil(minimum) <= std::floor(maximum);
    }
};

struct ReadingFont
{
    QString family;
    QStringList files;
    FontOrigin origin;
    FontWeightAxis weightAxis;
    FontOpticalSizeAxis opticalSizeAxis;
    QByteArray directoryFileVersions = {};
    // Total size of the family's files.
    qint64 bytes = 0;
};

// The interface keeps the faces of a family it uses in memory, so drawing
// never waits for or fails on a storage read. Larger families cannot be
// interface fonts.
inline constexpr qint64 interfaceFontByteLimit = 5LL * 1024 * 1024;

inline bool fitsInterfaceFont(const ReadingFont &font)
{
    return font.bytes < interfaceFontByteLimit;
}

struct FontSources
{
    QStringList bundled;
    QString systemDirectory;
    QStringList sideloadDirectories;
    QStringList systemFiles = {};
    bool operator==(const FontSources &other) const;
};

struct EngineFontInputs
{
    FontSources sources;
    QStringList fallbackFiles;
    QString hyphenationDirectory;
    // Pattern files in that directory that failed their check; the engine
    // does not load them.
    QStringList excludedHyphenation = {};
    QMap<QString, QByteArray> verifiedFontDigests = {};
    QMap<QString, QString> compiledHyphenation = {};
    // Files below this temporary root are named by content digest and logical filename.
    QString contentAddressedFontDirectory = {};
    bool operator==(const EngineFontInputs &other) const;
};

// The files that discovery opens, in the order it opens them: bundled Core
// Collection files, system files, the system directory, sideloaded files and
// the remaining bundled files.
QVector<QPair<QString, FontOrigin>> candidateFontFiles(const FontSources &sources);
// Path, origin, size and modification time of every candidate file. Equal
// stamps mean that discovery would open the same unchanged files.
QByteArray fontDiscoveryStamp(const FontSources &sources);
// Each source owns all styles of a family. Lower-priority copies are ignored.
// Empty directories disable discovery for that source.
// The callback borrows the open face of each selected file during discovery.
using ReadingFontInspector = std::function<void(const QString &, FT_FaceRec_ *)>;
QVector<ReadingFont> discoverReadingFonts(const FontSources &sources,
                                          const ReadingFontInspector &inspect = {});
// Plain font files in the directory and up to two folder levels below it.
// Kobo's wrapped fonts are skipped. An empty directory returns no files.
QStringList sideloadedFontFiles(const QString &directory);

inline QString fontDisplayName(const QString &family)
{
    return family.startsWith("NV ") ? family.mid(3) : family;
}

// Filter eligible picker rows only, never the registration catalog. Selected
// families remain visible. Use source groups, Libron first, then family name.
QVector<ReadingFont> orderedReadingFonts(QVector<ReadingFont> fonts,
                                         const QStringList &selected = {});
enum class FontSection { Recommended, Supplemental, BuiltIn, Ui, Sideloaded, International };
FontSection fontSection(const ReadingFont &font);
void sortFontSections(QVector<ReadingFont> &fonts, bool sideloadedFirst);
bool internationalSupplementalFont(const QString &family);
QString fontFamilyKey(const QString &family);
double normalizedOpticalSize(const FontOpticalSizeAxis &axis, double points);
FontOpticalSizeAxis fontOpticalSizeAxis(const QVector<ReadingFont> &fonts, const QString &family);
FontWeightAxis fontWeightAxis(const QVector<ReadingFont> &fonts, const QString &family);
} // namespace kobalt
