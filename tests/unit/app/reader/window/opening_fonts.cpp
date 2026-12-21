#include "storage/reader_storage.h"
#include "ui/controls/text.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "assets/assets.h"
#include "assets/font_catalog.h"
#include "reader_inputs.h"
#include "font_fixtures.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QFileInfo>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QFile>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPreparedOpeningFonts()
{
    using namespace kobalt;
    using namespace kobalt::ui;
    QTemporaryDir directory;
    const auto fonts = directory.filePath("fonts");
    const auto &installed = test::readerAssets();
    require(directory.isValid(), "Cannot create the opening font fixture");
    const auto faces = test::copyOpeningFontFixture(installed.root(), directory.path());
    require(!faces.isEmpty(), "Cannot copy the opening font fixture");
    const auto manifest = directory.filePath("manifest.json");
    AssetBundle splash(directory.path(), QStringLiteral(KOBALT_VERSION),
                       AssetBundle::Verification::UntilInvalidated);
    const auto early = readSplashFonts(splash);
    require(early && splash.verifiedFontDigests().isEmpty(),
            "The splash must not verify or repair the rest of the bundle");
    setPreparedOpeningFonts(splash, early);
    require(openingFontsPrepared(splash), "Cannot stage manifest-checked splash faces");
    splash.invalidate();
    require(!openingFontsPrepared(splash), "Invalidated splash faces stayed ready");
    qint64 faceBytes = 0;
    for (const auto &name : faces)
        faceBytes += QFileInfo(fonts + '/' + name).size();
    AssetBundle bundle(directory.path(), QStringLiteral(KOBALT_VERSION),
                       AssetBundle::Verification::Explicit);
    require(bundle.verify(), "Cannot verify the opening font fixture");
    const auto prepared = readOpeningFonts(bundle);
    require(bool(prepared), "Cannot prepare the verified opening faces");
    AssetBundle other(directory.path(), QStringLiteral(KOBALT_VERSION),
                      AssetBundle::Verification::Explicit);
    require(other.verify(), "Cannot verify the second owner of the same path");
    setPreparedOpeningFonts(other, prepared);
    require(!initializeOpeningFonts(other), "Another bundle accepted prepared faces");
    setPreparedOpeningFonts(bundle, prepared);
    for (const auto &name : faces)
        require(QFile::rename(fonts + '/' + name, fonts + '/' + name + ".away"),
                "Cannot move a prepared face");
    require(initializeOpeningFonts(bundle), "Opening reread a prepared face");
    bool changed = true;
    require(initializeInterfaceFonts(bundle, &changed) && !changed,
            "Full init reread or replaced the opening faces");
    require(privateInterfaceFontBytes() == faceBytes,
            "Full init did not keep the seven interface faces from the prepared bytes");
    for (const auto &name : faces) {
        auto font = name.startsWith("Instrument") ? brandFont(24)
                : name.contains("Mono")           ? chromeFont(24)
                                                  : interfaceFont(24);
        font.setBold(name.contains("Bold"));
        font.setItalic(name.contains("Italic"));
        const auto sample = renderPrivateText("Kobalt", font);
        require(!sample.image.isNull() && !sample.missingGlyphs,
                "Private text lost its prepared face");
    }
    require(privateInterfaceFontBytes() == faceBytes,
            "Private text did not reuse exactly the seven prepared faces");
    for (const auto &name : faces)
        require(QFile::rename(fonts + '/' + name + ".away", fonts + '/' + name),
                "Cannot restore a prepared face");

    bundle.invalidate();
    setPreparedOpeningFonts(bundle, prepared);
    require(!initializeOpeningFonts(bundle) && !initializeInterfaceFonts(bundle),
            "USB invalidation left fonts ready");
    const QString relative = "fonts/IBMPlexSans-Regular.ttf";
    QFile changedFace(directory.filePath(relative));
    require(changedFace.open(QIODevice::Append) && changedFace.write("x") == 1,
            "Cannot alter the font fixture");
    changedFace.close();
    require(!bundle.verify() && !initializeInterfaceFonts(bundle),
            "A corrupt required face passed verification or full initialization");
    auto document = storage::readJsonFile(manifest, 64 * 1024).object;
    auto entries = document.value("files").toArray();
    require(changedFace.open(QIODevice::ReadOnly), "Cannot read changed face");
    const auto bytes = changedFace.readAll();
    for (int i = 0; i < entries.size(); ++i) {
        auto entry = entries[i].toObject();
        if (entry.value("path").toString() == relative) {
            entry["size"] = bytes.size();
            entry["sha256"] = QString::fromLatin1(
                    QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
            entries[i] = entry;
            break;
        }
    }
    document["files"] = entries;
    require(storage::writeJson(manifest, document) && bundle.verify(),
            "Cannot verify changed manifest");
    setPreparedOpeningFonts(bundle, prepared);
    require(!initializeOpeningFonts(bundle),
            "A later verification accepted a stale prepared result");
    setPreparedOpeningFonts(bundle, readOpeningFonts(bundle));
    require(initializeInterfaceFonts(bundle, &changed) && changed,
            "Full init missed a changed face");
    require(initializeInterfaceFonts(bundle, &changed) && !changed,
            "Unchanged full init replaced faces");
}

// A panel can be built on its own before the reader attaches all the others.
