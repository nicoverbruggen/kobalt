#include "assets/assets.h"
#include "assets/font_catalog.h"
#include "assets/system_fonts.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/extensions/shared_face.h"
#include "engine/interface_fonts.h"
#include "reader_inputs.h"
#include "font_fixtures.h"
#include "tools/fonts/font_metadata.h"
#include "support/qt_compat.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <lvfntman.h>
#include <hb-ft.h>
#include FT_MULTIPLE_MASTERS_H
#include <algorithm>
#include <vector>
#ifdef Q_OS_MACOS
#  include <libproc.h>
#  include <unistd.h>
#endif

using namespace kobalt;

static void expect(bool value, const char *message)
{
    if (!value)
        qFatal("%s", message);
}

// Kobo storage cannot unmount for USB while this process maps a file on it.
static int mappings(const QString &file)
{
    const auto path = QFileInfo(file).canonicalFilePath().toUtf8();
    expect(!path.isEmpty(), "find the font file");
#ifdef Q_OS_MACOS
    proc_regionwithpathinfo region;
    uint64_t address = 0;
    int count = 0;
    while (proc_pidinfo(getpid(), PROC_PIDREGIONPATHINFO, address, &region, sizeof(region)) > 0) {
        if (path == region.prp_vip.vip_path)
            ++count;
        address = region.prp_prinfo.pri_address + region.prp_prinfo.pri_size;
    }
    return count;
#else
    QFile maps("/proc/self/maps");
    expect(maps.open(QIODevice::ReadOnly), "read the memory map");
    return maps.readAll().count(path);
#endif
}

// A font on a shared face must measure every glyph as FreeType does.
static void checkSharedFace(const QString &file, bool variable)
{
    const auto path = QFile::encodeName(file);
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    expect(!FT_Init_FreeType(&library) && !FT_New_Face(library, path.constData(), 0, &face),
           "open the font with FreeType");
    auto *blob = hb_blob_create_from_file_or_fail(path.constData());
    expect(blob, "map the font");
    auto *shared = hb_face_create(blob, 0);
    for (int pixels : { 19, 47 }) {
        expect(!FT_Set_Pixel_Sizes(face, 0, pixels), "set the size");
        if (variable) {
            FT_MM_Var *axes = nullptr;
            expect(!FT_Get_MM_Var(face, &axes), "read the axes");
            std::vector<FT_Fixed> place;
            for (unsigned i = 0; i < axes->num_axis; ++i)
                place.push_back((axes->axis[i].def + axes->axis[i].maximum) / 2);
            expect(!FT_Set_Var_Design_Coordinates(face, axes->num_axis, place.data()),
                   "move away from the default instance");
            FT_Done_MM_Var(library, axes);
        }
        const auto create = [&] {
            auto *font = hb_ft_font_create(face, nullptr);
            hb_ft_font_set_load_flags(font, FT_LOAD_NO_AUTOHINT | FT_LOAD_NO_HINTING);
            hb_font_set_ppem(font, 24, 26);
            hb_font_set_ptem(font, 13.5f);
            return font;
        };
        auto *expected = create();
        auto *font = blaze::onSharedFace(create(), shared);
        unsigned x = 0, y = 0;
        hb_font_get_ppem(font, &x, &y);
        expect(x == 24 && y == 26 && hb_font_get_ptem(font) == 13.5f,
               "retain font sizes for device tables");
        expect(hb_font_get_face(font) == shared, "use the shared face");
        const auto metrics = [](hb_font_t *font, hb_codepoint_t glyph) {
            hb_position_t x = 0, y = 0;
            hb_glyph_extents_t box{};
            hb_font_get_glyph_v_origin(font, glyph, &x, &y);
            hb_font_get_glyph_extents(font, glyph, &box);
            return QVector<int>{ hb_font_get_glyph_h_advance(font, glyph),
                                 hb_font_get_glyph_v_advance(font, glyph),
                                 x,
                                 y,
                                 box.x_bearing,
                                 box.y_bearing,
                                 box.width,
                                 box.height };
        };
        for (hb_codepoint_t glyph = 0; glyph < qMin<FT_Long>(face->num_glyphs, 3000); ++glyph)
            expect(metrics(font, glyph) == metrics(expected, glyph),
                   "a shared face changed the metrics of a glyph");
        hb_font_destroy(font);
        hb_font_destroy(expected);
    }
    hb_face_destroy(shared);
    hb_blob_destroy(blob);
    FT_Done_Face(face);
    FT_Done_FreeType(library);
}

static void checkFontRegistration()
{
    auto inputs = test::readerFonts();
    QVector<ReadingFont> inspected;
    QStringList faces;
    lUInt32 hash;
    {
        auto dynamic = inputs;
        dynamic.verifiedFontDigests.clear();
        EngineDocument model(dynamic);
        inspected = model.fontCatalog();
        faces = model.fontFaces();
        expect(!inspected.isEmpty(), "discover the shipped fonts with FreeType");
        hash = fontMan->GetFontListHash(-1);
    }
    {
        EngineDocument model(inputs);
        const auto compiled = model.fontCatalog();
        expect(compiled.size() == inspected.size() && model.fontFaces() == faces
                       && fontMan->GetFontListHash(-1) == hash,
               "compiled registration preserves the engine font list");
        for (int i = 0; i < compiled.size(); ++i) {
            const auto &a = compiled[i];
            const auto &b = inspected[i];
            const auto sameAxis = [](auto x, auto y) {
                return x.minimum == y.minimum && x.maximum == y.maximum
                        && x.defaultValue == y.defaultValue;
            };
            expect(a.family == b.family && a.origin == b.origin && a.files == b.files
                           && a.bytes == b.bytes && sameAxis(a.weightAxis, b.weightAxis)
                           && sameAxis(a.opticalSizeAxis, b.opticalSizeAxis),
                   "compiled discovery preserves family grouping, order and axes");
        }
    }

    // Substitute an absent path after verification to prove that registration
    // needs no file open. The next manager must reject an unknown digest even
    // though the candidate path and its filesystem stamp have not changed.
    QTemporaryDir directory;
    expect(directory.isValid(), "create isolated font source");
    const auto path = directory.filePath("ebook-core/test.ttf");
    const auto digest = inputs.verifiedFontDigests.value(inputs.sources.bundled.first());
    inputs.sources = { { path }, {}, {} };
    inputs.verifiedFontDigests = { { path, digest } };
    const auto catalog = discoverInterfaceFonts(inputs);
    expect(catalog.size() == 1 && catalog.first().files == QStringList{ path }
                   && !catalog.first().family.isEmpty(),
           "discover the verified interface family without opening the file");
    {
        EngineDocument model(inputs);
        expect(model.initializeFonts(), "register verified metadata without opening the file");
    }
    inputs.verifiedFontDigests[path] = QByteArray(64, '0');
    expect(discoverInterfaceFonts(inputs).isEmpty(),
           "an unknown interface digest needs a readable font");
    EngineDocument unknown(inputs);
    expect(!unknown.initializeFonts(), "unknown digest requires real font discovery");
}

// Checks font-source precedence, KF/NV collection pairs and hidden KF rows that still render under their saved name.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    expect(argc == 4, "supply a font fixture, book and bundled font table");
    QMap<QString, QByteArray> digests;
    const auto verified = test::readerFonts().verifiedFontDigests;
    for (auto it = verified.cbegin(); it != verified.cend(); ++it) {
        if (it.key().endsWith(".ttf") || it.key().endsWith(".otf"))
            digests.insert(it.key(), it.value());
    }
    QFile table(QString::fromLocal8Bit(argv[3]));
    expect(table.open(QIODevice::ReadOnly) && table.readAll() == bundledFontTable(digests),
           "generated metadata matches the reader's verified fonts");
    checkFontRegistration();
    for (const char *name :
         { "NotoSerif-Regular.ttf", "NotoSerifCJK-Regular.ttc", "IBMPlexSans-Regular.ttf" })
        checkSharedFace(test::readerAssets().file(QStringLiteral("fonts/") + name), false);
    checkSharedFace(QString::fromLocal8Bit(argv[1]), true);
    checkSharedFace(test::readerAssets().file("fonts/PlaypenSans.ttf"), true);
    const QVector<ReadingFont> unordered{ { "Zeta", {}, FontOrigin::Recommended, {}, {} },
                                          { "Personal", {}, FontOrigin::Sideloaded, {}, {} },
                                          { "Alpha", {}, FontOrigin::Recommended, {}, {} },
                                          { "Libron", {}, FontOrigin::Recommended, {}, {} },
                                          { "System", {}, FontOrigin::BuiltIn, {}, {} },
                                          { "Mono", {}, FontOrigin::Interface, {}, {} } };
    const auto ordered = orderedReadingFonts(unordered);
    const QStringList expectedOrder{ "Libron", "Alpha", "Zeta", "System", "Personal", "Mono" };
    for (int index = 0; index < ordered.size(); ++index)
        expect(ordered[index].family == expectedOrder[index],
               "font pickers share source groups and Libron-first ordering");
    const QVector<ReadingFont> variants{ { "NV Bitter", {}, FontOrigin::Interface, {}, {} },
                                         { "KF Bitter", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "Amaron", {}, FontOrigin::Recommended, {}, {} },
                                         { "KF Amaron", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "Sourcerer", {}, FontOrigin::Recommended, {}, {} },
                                         { "KF Sourcerer", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "KF Unique", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "Other KF Bitter", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "KF Unrelated", {}, FontOrigin::Sideloaded, {}, {} },
                                         { "Unrelated", {}, FontOrigin::Sideloaded, {}, {} } };
    const auto families = [](const QVector<ReadingFont> &fonts) {
        QStringList result;
        for (const auto &font : fonts)
            result.append(font.family);
        return result;
    };
    const auto filtered = families(orderedReadingFonts(variants));
    expect(!filtered.contains("KF Bitter") && !filtered.contains("KF Amaron")
                   && !filtered.contains("KF Sourcerer"),
           "equivalent NV and unprefixed collection counterparts hide KF rows");
    expect(filtered.contains("KF Unique") && filtered.contains("Other KF Bitter")
                   && filtered.contains("KF Unrelated") && filtered.contains("Unrelated"),
           "KF-only and unrelated names remain available");
    expect(families(orderedReadingFonts(variants, { "KF Bitter" })).contains("KF Bitter"),
           "selected KF family remains an exact selectable row");
    expect(families(orderedReadingFonts(variants, { "KF Bitter", "KF Sourcerer" }))
                   .contains("KF Sourcerer"),
           "reading and default selections can both remain visible");
    expect(variants.size() == 10 && fontFamilyKey("KF Bitter") != fontFamilyKey("NV Bitter"),
           "picker filtering neither mutates the catalog nor aliases saved font identity");
    QTemporaryDir temporary;
    expect(temporary.isValid(), "temporary directory");
    const auto root = temporary.path();
    for (const auto &directory : { "ebook-core", "system", "sideload" }) {
        expect(QDir().mkpath(root + '/' + directory), "font source directory");
        expect(QFile::copy(QString::fromLocal8Bit(argv[1]),
                           root + '/' + directory + "/Regular.ttf"),
               "copy bundled font fixture");
    }
    const auto previous = QDir::currentPath();
    expect(QDir::setCurrent(root + "/system"), "select populated working directory");
    expect(discoverReadingFonts(FontSources{}).isEmpty(),
           "empty font sources must not scan working directory");
    expect(QDir::setCurrent(previous), "restore working directory");
    FontSources sources{ { root + "/ebook-core/Regular.ttf" },
                         root + "/system",
                         { root + "/sideload" } };
    const auto file = sources.bundled.first();
    const lString8 fontPath(file.toUtf8().constData());
    expect(InitFontManager(lString8()) && fontMan->RegisterFont(fontPath),
           "register variable font directly");
    const auto eagerHash = fontMan->GetFontListHash(-1);
    {
        const auto small = fontMan->GetFont(20, 400, false, css_ff_serif, lString8());
        const auto large = fontMan->GetFont(40, 400, false, css_ff_serif, lString8());
        expect(!small.isNull() && !large.isNull() && small->getSize() != large->getSize(),
               "load two sizes of one font file");
        expect(mappings(file) == 1, "all sizes of a font map its file once");
    }
    {
        const auto cjk = test::readerAssets().file("fonts/NotoSerifCJK-Regular.ttc");
        expect(fontMan->RegisterFont(lString8(cjk.toUtf8().constData())), "register a collection");
        const auto japanese =
                fontMan->GetFont(20, 400, false, css_ff_serif, lString8("Noto Serif CJK JP"));
        const auto korean =
                fontMan->GetFont(20, 400, false, css_ff_serif, lString8("Noto Serif CJK KR"));
        expect(!japanese.isNull() && !korean.isNull()
                       && japanese->getTypeFace() != korean->getTypeFace(),
               "load two faces of one collection");
        expect(mappings(cjk) == 1, "the faces of a collection map its file once");
    }
    ShutdownFontManager();
    expect(!mappings(file), "the font manager releases every font file when it shuts down");
    expect(InitFontManager(lString8()), "initialize registration from catalog metadata");
    std::shared_ptr<const LVFontFace> metadata;
    QStringList inspectedFiles;
    auto repeatedSources = sources;
    repeatedSources.bundled += sources.bundled;
    const auto catalog =
            discoverReadingFonts(repeatedSources, [&](const QString &path, FT_FaceRec_ *face) {
                metadata = fontMan->InspectOpenFont(lString8(path.toUtf8().constData()), face);
                inspectedFiles.append(path);
            });
    expect(inspectedFiles == sources.bundled,
           "only the selected copy of each file is passed to the engine");
    expect(QFile::remove(file), "remove the test copy after catalog discovery");
    expect(metadata && fontMan->RegisterInspectedFont(*metadata),
           "register inspected metadata after the font file and catalog library are gone");
    expect(fontMan->GetFontListHash(-1) == eagerHash,
           "catalog and direct registration give the same variable-font cache hash");
    ShutdownFontManager();
    expect(catalog.size() == 1, "duplicate families respect source precedence");
    expect(catalog.first().origin == FontOrigin::Recommended,
           "bundled reading font takes precedence");
    expect(catalog.first().files == sources.bundled,
           "lower-priority files do not mix with bundled family");
    sources.bundled.clear();
    auto system = discoverReadingFonts(sources);
    expect(system.size() == 1 && system.first().origin == FontOrigin::BuiltIn,
           "explicit system source takes precedence over sideload");
    QFile original(root + "/system/Regular.ttf");
    expect(original.open(QIODevice::ReadOnly), "read system font before wrapping");
    const auto wrapped = "QTD" + qCompress(original.readAll());
    original.close();
    expect(original.open(QIODevice::WriteOnly | QIODevice::Truncate)
                   && original.write(wrapped) == wrapped.size(),
           "wrap system font as Kobo firmware does");
    original.close();
    kobalt::FontCopies copies;
    sources.systemFiles = systemFontFiles(sources.systemDirectory, copies);
    sources.systemDirectory.clear();
    system = discoverReadingFonts(sources);
    expect(system.size() == 1 && system.first().origin == FontOrigin::BuiltIn
                   && system.first().files == sources.systemFiles,
           "decoded firmware font remains built-in and takes precedence over sideload");
    const auto systemFamily = system.first().family;
    auto inputs = test::readerFonts();
    inputs.sources.systemFiles = sources.systemFiles;
    const auto kfDirectory = root + "/kf-fonts";
    expect(QDir().mkpath(kfDirectory), "create KF font fixture directory");
    expect(test::renamedFontFixture(
                   test::readerAssets().file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                   kfDirectory + "/KF_Bitter.ttf", "NV Bitter", "KF Bitter"),
           "create name-only KF catalog fixture");
    expect(test::renamedFontFixture(
                   test::readerAssets().file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                   kfDirectory + "/KF_Libron.ttf", "NV Bitter", "KF Libron"),
           "create registered legacy family for a live font choice");
    // Optional core fonts can be absent from the installed bundle.
    auto &bundled = inputs.sources.bundled;
    bundled.erase(std::remove_if(bundled.begin(), bundled.end(),
                                 [](const QString &path) {
                                     return QFileInfo(path).fileName().startsWith("Libron-");
                                 }),
                  bundled.end());
    {
        // A font manager restart reuses the last discovery only while the font files are unchanged.
        QTemporaryDir sideloads;
        expect(sideloads.isValid(), "create sideload directory for restarts");
        const auto bitter =
                test::readerAssets().file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf");
        auto restarted = inputs;
        QTemporaryDir deviceFonts;
        expect(deviceFonts.isValid(), "create the device font folder");
        restarted.sources.sideloadDirectories = QStringList{ sideloads.path(), deviceFonts.path() };
        const auto catalog = [&] {
            EngineDocument document(restarted);
            return families(document.fontCatalog());
        };
        expect(test::renamedFontFixture(bitter, sideloads.filePath("one.ttf"), "NV Bitter",
                                        "Side Font"),
               "create first sideloaded font");
        expect(catalog().contains("Side Font"), "first start finds the sideloaded font");
        expect(test::renamedFontFixture(bitter, deviceFonts.filePath("two.ttf"), "NV Bitter",
                                        "Side Next"),
               "add a sideloaded font between starts");
        const auto added = catalog();
        expect(added.contains("Side Font") && added.contains("Side Next"),
               "restart finds a sideloaded font added after the last start");
        expect(catalog() == added, "restart without changes keeps the catalog");
        expect(QFile::remove(deviceFonts.filePath("two.ttf"))
                       && test::renamedFontFixture(bitter, deviceFonts.filePath("two.ttf"),
                                                   "NV Bitter", "Side Swap"),
               "replace a sideloaded font in place");
        const auto replaced = catalog();
        expect(replaced.contains("Side Swap") && !replaced.contains("Side Next"),
               "restart reads a sideloaded font replaced under the same name and size");
    }
    inputs.sources.sideloadDirectories = QStringList{ kfDirectory };
    EngineDocument model(inputs);
    bool registered = false;
    for (const auto &font : model.fontCatalog()) {
        if (font.family == systemFamily) {
            registered = font.origin == FontOrigin::BuiltIn && font.files == sources.systemFiles;
        }
    }
    for (const auto *family : { monospaceFontFace, mathFontFace }) {
        bool previewable = false;
        for (const auto &font : model.fontCatalog())
            previewable |= font.family == family && !font.files.isEmpty();
        expect(previewable, "bundled fallback family has files for its font-name preview");
    }
    expect(registered, "engine registers the prepared font as built-in");
    QFile book(QString::fromLocal8Bit(argv[2]));
    expect(book.open(QIODevice::ReadOnly), "open book fixture");
    QString error;
    expect(model.open(book.readAll(), QSize(800, 1000),
                      qt::object({ { "font_face", systemFamily } }), &error),
           qPrintable(error));
    expect(model.fontFace() == systemFamily && !model.image(model.page()).isNull(),
           "prepared firmware font can be selected and render a book page");
    expect(families(model.fontCatalog()).contains("KF Bitter")
                   && !families(orderedReadingFonts(model.fontCatalog())).contains("KF Bitter"),
           "hidden KF family remains registered in the rendering catalog");
    book.seek(0);
    expect(model.open(book.readAll(), QSize(800, 1000),
                      qt::object({ { "font_face", "KF Bitter" },
                                   { "default_font_face", "KF Bitter" } }),
                      &error),
           qPrintable(error));
    expect(model.fontFace() == "KF Bitter"
                   && model.state().value("font_face").toString() == "KF Bitter"
                   && !model.image(model.page()).isNull(),
           "saved KF choice retains its identity and renders");
    expect(model.fontFaces().contains("KF Libron"), "legacy font is available in this bundle");
    EngineDocument preview(inputs);
    const appearance::Patch liveFont({ { "font_face", "KF Libron" } });
    if (!preview.openPreview(model, QSize(800, 1000), &error, liveFont)) {
        expect(preview.openPreview(model, QSize(800, 1000), &error), qPrintable(error));
        expect(preview.applyAppearance(liveFont), "apply the registered face after opening");
    }
    expect(preview.fontFace() == "KF Libron", "cold preview preserves a live legacy font choice");
    auto changed = sources;
    changed.systemFiles.clear();
    expect(!(changed == sources), "prepared font paths participate in source identity");
    sources.systemFiles.clear();
    auto sideload = discoverReadingFonts(sources);
    expect(sideload.size() == 1 && sideload.first().origin == FontOrigin::Sideloaded,
           "disabled system source leaves sideload");
    const auto interfaceFonts = discoverInterfaceFonts({ sources, {}, {} });
    expect(interfaceFonts.size() == 1 && interfaceFonts.first().family == sideload.first().family
                   && interfaceFonts.first().files == sideload.first().files,
           "interface discovery reads sideloaded fonts without a verified digest");
    qint64 sideloadBytes = 0;
    for (const auto &file : sideload.first().files)
        sideloadBytes += QFileInfo(file).size();
    expect(sideloadBytes > 0 && sideload.first().bytes == sideloadBytes,
           "a family reports the size of all its files");

    const auto nested = root + "/nested";
    QFile fixture(QString::fromLocal8Bit(argv[1]));
    expect(fixture.open(QIODevice::ReadOnly), "read font fixture for nested folders");
    const auto fontBytes = fixture.readAll();
    const auto place = [&](const QString &relative, const QByteArray &bytes) {
        const auto path = nested + '/' + relative;
        expect(QDir().mkpath(QFileInfo(path).absolutePath()), "create nested font folder");
        QFile file(path);
        expect(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
               "write nested font");
        return path;
    };
    const QStringList found{ place("Root.ttf", fontBytes), place("Family/Regular.otf", fontBytes),
                             place("Family/static/Bold.ttf", fontBytes) };
    place("Family/static/deeper/Italic.ttf", fontBytes);
    place(".hidden/Regular.ttf", fontBytes);
    place("Family/._Regular.otf", fontBytes);
    place("kobo/Encrypted.ttf", "QTE" + QByteArray(32, 'x'));
    place("kobo/Compressed.ttf", "QTD" + qCompress(fontBytes));
    expect(sideloadedFontFiles(nested) == found,
           "sideload scan reaches two folder levels and skips hidden and wrapped fonts");
    expect(QDir::setCurrent(nested), "select populated working directory");
    expect(sideloadedFontFiles({}).isEmpty(),
           "empty sideload source never scans working directory");
    expect(QDir::setCurrent(previous), "restore working directory");
    const auto nestedCatalog = discoverReadingFonts(FontSources{ {}, {}, { nested } });
    expect(nestedCatalog.size() == 1 && nestedCatalog.first().origin == FontOrigin::Sideloaded
                   && nestedCatalog.first().files == found,
           "nested sideloaded files join one family");
}
