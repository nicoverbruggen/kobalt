#include "platforms/pocketbook/associations.h"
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

// Restore both EPUB defaults and preserve changes made in PocketBook.
int main()
{
    QTemporaryDir directory;
    if (!directory.isValid())
        qFatal("Could not create fixture directory");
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
                false, false, [](bool) { return true; }, era, eraRecord, firmware)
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

    QVector<bool> modeWrites;
    auto saveMode = [&modeWrites](bool on) {
        modeWrites.append(on);
        return true;
    };
    if (selectIntegration(
                true, false, [](bool) { return false; }, manual, history, firmware)
                != IntegrationResult::PreferencesError
        || get(manual) != before)
        qFatal("A failed preference write must leave the EPUB defaults intact");
    if (selectIntegration(true, false, saveMode, manual, history, firmware)
                != IntegrationResult::AssociationError
        || modeWrites != QVector<bool>({ false, true }))
        qFatal("A failed registration must restore Standalone Mode");
    if (selectIntegration(
                true, false, [](bool on) { return !on; }, manual, history, firmware)
        != IntegrationResult::RestoreError)
        qFatal("Report a failure to restore Standalone Mode");
    if (selectIntegration(false, true, saveMode, manual, history, firmware)
                != IntegrationResult::Saved
        || get(manual) != before)
        qFatal("Entering Standalone Mode must preserve EPUB defaults");
}
