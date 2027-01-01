#include "hosts/pocketbook/associations.h"
#include <QFile>
#include <QTemporaryDir>
#include <QVector>

using namespace kobalt::pocketbook;

static void put(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        qFatal("Could not write fixture");
}

static QByteArray get(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Could not read fixture");
    return file.readAll();
}

// An Era Lite had no line break between its EPUB3 and PDF associations.
static void joinedPdfRow(const QTemporaryDir &directory)
{
    const auto cfg = directory.filePath("joined.cfg");
    const auto record = directory.filePath("joined.json");
    const auto firmware = directory.filePath("missing.cfg");
    const QByteArray epub =
            "epub:@EPUB_file:1:koreader.app,eink-reader_with_blink.app,eink-reader_with_epub2.app:ICON_EPUB";
    const QByteArray epub3 = "epub3:@EPUB_file:1:koreader.app:ICON_EPUB";
    const QByteArray pdf =
            "pdf:@PDF_file:1:koreader.app,eink-reader_with_pdfium.app,eink-reader_with_rmsdk.app:ICON_PDF";
    const auto joined = epub + '\n' + epub3 + pdf;
    auto expected = joined;
    expected.replace("@EPUB_file:1:", "@EPUB_file:1:kobalt.app,");

    put(cfg, joined);
    if (defaultForEpub(cfg, firmware) || get(cfg) != joined)
        qFatal("Checking the default must not rewrite the associations");
    const auto finish = selectIntegration(
            { false, false }, { true, false }, [](bool) { return true; }, cfg, record, firmware);
    const bool librarySaved = finish == IntegrationResult::Saved && get(cfg) == expected;
    put(cfg, QByteArray(joined).replace("\n", "\r\n"));
    expected.replace("\n", "\r\n");
    const bool settingsSaved =
            setDefaultForEpub(cfg, record, true, firmware) && get(cfg) == expected;
    if (!librarySaved || !settingsSaved)
        qFatal("Joined EPUB3 and PDF rows: Finish saved=%d, Settings saved=%d", librarySaved,
               settingsSaved);
    auto restored = joined;
    restored.replace(":ICON_EPUB", ",kobalt.app:ICON_EPUB").replace("\n", "\r\n");
    if (!defaultForEpub(cfg, firmware) || !setDefaultForEpub(cfg, record, false, firmware)
        || defaultForEpub(cfg, firmware) || get(cfg) != restored)
        qFatal("Restore both previous EPUB readers without changing the PDF entry");
}

// InkView matches extensions without regard to case and reads through the fourth colon.
static void inkViewEntries(const QTemporaryDir &directory)
{
    const auto cfg = directory.filePath("custom.cfg");
    const auto record = directory.filePath("custom.json");
    const auto firmware = directory.filePath("missing.cfg");
    const QByteArray custom =
            "# edited by hand\r\n"
            "EpUb:@EPUB_file:01: kobalt.app,other.app, ,stock.app,:CUSTOM:icon\r\n"
            "EPUB3:@EPUB_file:1:,kobalt.app,reader.app::\r\n"
            "fb2:@FB2_file:1:other.app:ICON_FB2";
    put(cfg, custom);
    put(record,
        R"({"schema":1,"phase":"installed","previous":{"epub":" kobalt.app","epub3":"old.app"}})");
    if (defaultForEpub(cfg, firmware)
        || selectIntegration(
                   { false, false }, { true, false }, [](bool) { return true; }, cfg, record,
                   firmware)
                != IntegrationResult::Saved
        || !defaultForEpub(cfg, firmware)
        || get(cfg)
                != QByteArray(custom)
                           .replace(" kobalt.app,other.app, ,stock.app,",
                                    "kobalt.app,other.app,stock.app")
                           .replace(":,kobalt.app,reader.app:", ":kobalt.app,reader.app:"))
        qFatal("Change only EPUB program lists, preserving custom icons and line endings");
    if (!setDefaultForEpub(cfg, record, false, firmware)
        || get(cfg)
                != QByteArray(custom)
                           .replace(" kobalt.app,other.app, ,stock.app,",
                                    "other.app,stock.app,kobalt.app")
                           .replace(":,kobalt.app,reader.app:", ":reader.app,kobalt.app:"))
        qFatal("Restore mixed-case entries without duplicating them");

    // A user can add an EPUB3 override after an EPUB-only installation.
    // Older builds stored spaces around program names in the restore record.
    put(record, R"({"schema":1,"phase":"installed","previous":{"epub":"stock.app "}})");
    put(cfg,
        "EpUb:@EPUB:1:kobalt.app,other.app,stock.app :ICON\n"
        "EPUB3:@EPUB:1:kobalt.app,third.app:ICON\n");
    if (!setDefaultForEpub(cfg, record, false, firmware)
        || get(cfg)
                != "EpUb:@EPUB:1:stock.app,other.app,kobalt.app:ICON\n"
                   "EPUB3:@EPUB:1:third.app,kobalt.app:ICON\n")
        qFatal("Keep the saved EPUB default and use the next EPUB3 reader when history is missing");
}

// Keep the full program list in one InkView read, or leave both files untouched.
static void inkViewLimits(const QTemporaryDir &directory)
{
    const auto cfg = directory.filePath("limits.cfg");
    const auto record = directory.filePath("limits.json");
    const auto firmware = directory.filePath("missing.cfg");
    const QByteArray prefix = "epub:@EPUB_file:1:";
    const QByteArray suffix = ".app:ICON_EPUB";
    const auto fits = prefix
            + QByteArray(127 - prefix.size() - QByteArray("kobalt.app,.app:").size(), 'x') + suffix;
    put(cfg, fits);
    if (!setDefaultForEpub(cfg, record, true, firmware) || !defaultForEpub(cfg, firmware)
        || get(cfg).indexOf(":ICON_EPUB") != 126)
        qFatal("The fourth colon may occupy the last byte InkView reads");
    const auto saved = get(record);
    for (const auto &invalid :
         { prefix + "x" + fits.mid(prefix.size()), prefix + "reader.app", prefix + " ,,:ICON_EPUB",
           fits + "\nEPUB:@EPUB:1:second.app:ICON",
           prefix + "reader.app:" + QByteArray(96, 'x') + "fb2:@FB2:1:other.app:ICON" }) {
        put(cfg, invalid);
        if (setDefaultForEpub(cfg, record, true, firmware) || get(cfg) != invalid
            || get(record) != saved)
            qFatal("Unsafe or incomplete entries must leave both files untouched");
    }
}

// Restore both EPUB defaults and preserve changes made in PocketBook.
static void firstLaunch()
{
    QTemporaryDir directory;
    if (!directory.isValid())
        qFatal("Could not create launcher profile");
    const auto profile = directory.path();
    const auto extensions = directory.filePath("extensions.cfg");
    const auto record = directory.filePath("reader-associations.json");
    const auto firmware = directory.filePath("firmware.cfg");
    const QByteArray original = "epub:@EPUB_file:1:reader.app:ICON_EPUB\n";
    put(extensions, original);
    const auto offer = [&](bool launcher) {
        return takeIntegrationOffer(profile, launcher && !hasPriorProfile(profile), extensions,
                                    record, firmware);
    };
    if (!offer(true) || offer(true) || get(extensions) != original || QFile::exists(record))
        qFatal("Offer integration once without changing defaults, even after dismissal");

    const auto fresh = [&] {
        if (!QFile::remove(directory.filePath(".launcher-started")))
            qFatal("Missing first-launch marker");
    };
    fresh();
    if (offer(false) || offer(true))
        qFatal("Opening a book first must skip setup on both launches");
    for (const auto *name : { "config", ".reader-build", "diagnostics" }) {
        fresh();
        put(directory.filePath(name), {});
        if (offer(true) || !QFile::remove(directory.filePath(name)) || offer(true))
            qFatal("An existing profile must never be treated as a first launch");
    }
    fresh();
    put(record, "{}");
    if (offer(true) || !QFile::remove(record) || offer(true))
        qFatal("Respect previous reader choices");
    fresh();
    put(extensions, "epub:@EPUB_file:1:kobalt.app,reader.app:ICON_EPUB\n");
    if (offer(true))
        qFatal("Skip setup when Kobalt is already the default");
    put(extensions, original);
    if (offer(true))
        qFatal("Changing defaults later must not trigger setup");
}

int main()
{
    QTemporaryDir directory;
    if (!directory.isValid())
        qFatal("Could not create fixture directory");
    firstLaunch();
    joinedPdfRow(directory);
    inkViewEntries(directory);
    inkViewLimits(directory);
    const auto cfg = directory.filePath("extensions.cfg");
    const auto record = directory.filePath("associations.json");
    const QByteArray installed = "epub:@EPUB:1:kobalt.app,koreader.app,stock.app:ICON\r\n"
                                 "pdf:@PDF:1:pdf.app:ICON\r\n"
                                 "epub3:@EPUB:1:kobalt.app,other.app:ICON\r\n";
    const QByteArray restored = "epub:@EPUB:1:koreader.app,stock.app,kobalt.app:ICON\r\n"
                                "pdf:@PDF:1:pdf.app:ICON\r\n"
                                "epub3:@EPUB:1:other.app,kobalt.app:ICON\r\n";
    put(cfg, installed);
    put(record,
        R"({"schema":1,"phase":"installed","previous":{"epub":"koreader.app","epub3":"other.app"}})");
    if (!defaultForEpub(cfg) || !setDefaultForEpub(cfg, record, false) || defaultForEpub(cfg)
        || get(cfg) != restored)
        qFatal("Disabling must restore each original default and leave Kobalt in Open with");
    auto newChoice = restored;
    newChoice.replace("koreader.app,stock.app", "stock.app,koreader.app");
    put(cfg, newChoice);
    if (!setDefaultForEpub(cfg, record, true) || !setDefaultForEpub(cfg, record, false)
        || get(cfg) != newChoice)
        qFatal("Enabling must remember a default changed in the meantime");
    const auto duplicate = installed + installed;
    put(cfg, duplicate);
    if (setDefaultForEpub(cfg, record, true) || get(cfg) != duplicate)
        qFatal("Duplicate rows must leave the firmware configuration intact");

    const auto firmware = directory.filePath("firmware.cfg");
    const auto manual = directory.filePath("manual.cfg");
    const auto history = directory.filePath("installation/associations.json");
    const auto era = directory.filePath("era.cfg");
    const auto eraRecord = directory.filePath("era.json");
    const QByteArray stock =
            "fb2:@FB2_file:1:eink-reader.app:ICON_FB2\n"
            "epub:@EPUB_file:1:eink-reader_with_blink.app,eink-reader_with_epub2.app:ICON_EPUB";
    put(era, stock);
    if (!setDefaultForEpub(era, eraRecord, true, firmware) || !defaultForEpub(era)
        || get(era)
                != QByteArray(stock).replace(":1:eink-reader_with",
                                             ":1:kobalt.app,eink-reader_with")
        || !setDefaultForEpub(era, eraRecord, false, firmware) || defaultForEpub(era)
        || get(era) != QByteArray(stock).replace(":ICON_EPUB", ",kobalt.app:ICON_EPUB"))
        qFatal("Register and restore the PB710 EPUB readers without a separate EPUB3 entry");
    put(firmware, stock);
    if (!setDefaultForEpub(directory.filePath("fresh-era.cfg"),
                           directory.filePath("fresh-era.json"), true, firmware))
        qFatal("A firmware EPUB entry alone is sufficient for a fresh install");

    put(firmware, "epub:@EPUB:1:stock.app:ICON\nepub3:@EPUB:1:other.app:ICON\n");
    put(era, QByteArray(stock).replace(":1:eink-reader_with", ":1:kobalt.app,eink-reader_with"));
    if (selectIntegration(
                { false, false }, { true, false }, [](bool) { return true; }, era, eraRecord,
                firmware)
                != IntegrationResult::Saved
        || !get(era).contains("epub3:@EPUB:1:kobalt.app,other.app:ICON")
        || !setDefaultForEpub(era, eraRecord, false, firmware)
        || !get(era).contains("epub3:@EPUB:1:other.app,kobalt.app:ICON"))
        qFatal("Finish must register and restore an EPUB3 reader inherited from firmware");
    if (!setDefaultForEpub(manual, history, true, firmware) || !defaultForEpub(manual)
        || !setDefaultForEpub(manual, history, false, firmware)
        || get(manual)
                != "epub:@EPUB:1:stock.app,kobalt.app:ICON\nepub3:@EPUB:1:other.app,kobalt.app:ICON\n")
        qFatal("A manual install must register and restore the firmware defaults");

    put(manual, "pdf:unchanged\nepub:@EPUB:1:third.app:ICON\n");
    if (!setDefaultForEpub(manual, history, true, firmware)
        || !setDefaultForEpub(manual, history, false, firmware)
        || get(manual)
                != "pdf:unchanged\nepub:@EPUB:1:third.app,kobalt.app:ICON\nepub3:@EPUB:1:other.app,kobalt.app:ICON\n")
        qFatal("Keep unrelated formats and the reader from an existing override");

    const auto handCopied = directory.filePath("copied.cfg");
    put(handCopied, "epub:@EPUB:1:kobalt.app:ICON\nepub3:@EPUB:1:kobalt.app:ICON\n");
    if (!defaultForEpub(handCopied)
        || !setDefaultForEpub(handCopied, directory.filePath("copied.json"), false, firmware)
        || get(handCopied)
                != "epub:@EPUB:1:stock.app,kobalt.app:ICON\nepub3:@EPUB:1:other.app,kobalt.app:ICON\n")
        qFatal("Recognize a copied override and restore the firmware readers");

    const auto before = get(manual);
    put(history, "invalid");
    if (setDefaultForEpub(manual, history, true, firmware) || get(manual) != before
        || get(history) != "invalid")
        qFatal("An unreadable restore record must be preserved");

    QVector<bool> libraryWrites;
    auto saveLibrary = [&libraryWrites](bool on) {
        libraryWrites.append(on);
        return true;
    };
    const IntegrationChoices onlyLibrary{ false, true }, onlyDefault{ true, false };
    const IntegrationChoices both{ true, true }, neither{ false, false };
    if (selectIntegration(
                onlyLibrary, onlyDefault, [](bool) { return false; }, manual, history, firmware)
                != IntegrationResult::PreferencesError
        || get(manual) != before)
        qFatal("A failed preference write must leave the EPUB defaults intact");
    if (selectIntegration(onlyLibrary, onlyDefault, saveLibrary, manual, history, firmware)
                != IntegrationResult::AssociationError
        || libraryWrites != QVector<bool>({ false, true }))
        qFatal("A failed registration must restore the Library setting");
    if (selectIntegration(
                onlyLibrary, onlyDefault, [](bool on) { return !on; }, manual, history, firmware)
        != IntegrationResult::RestoreError)
        qFatal("Report a failure to restore the Library setting");
    libraryWrites.clear();
    if (selectIntegration(neither, onlyLibrary, saveLibrary, manual, history, firmware)
                != IntegrationResult::Saved
        || selectIntegration(onlyLibrary, neither, saveLibrary, manual, history, firmware)
                != IntegrationResult::Saved
        || get(manual) != before || get(history) != "invalid"
        || libraryWrites != QVector<bool>({ true, false }))
        qFatal("A Library-only change must leave the EPUB associations untouched");
    libraryWrites.clear();
    if (selectIntegration(neither, both, saveLibrary, era, eraRecord, firmware)
                != IntegrationResult::Saved
        || !defaultForEpub(era, firmware)
        || selectIntegration(both, onlyLibrary, saveLibrary, era, eraRecord, firmware)
                != IntegrationResult::Saved
        || defaultForEpub(era, firmware) || libraryWrites != QVector<bool>({ true }))
        qFatal("Turning off automatic opening must leave the Library visible");
}
