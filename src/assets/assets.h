#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QMap>
#include <memory>
#include <functional>

namespace kobalt {
class AssetBundle
{
public:
    // UntilInvalidated checks on first use and reuses a successful check
    // while the host owns storage. Deferred readers still check font bytes.
    enum class Verification { OnDemand, Explicit, UntilInvalidated };
    AssetBundle(QString root, QString expectedVersion,
                Verification verification = Verification::OnDemand);
    ~AssetBundle();
    AssetBundle(const AssetBundle &) = delete;
    AssetBundle &operator=(const AssetBundle &) = delete;
    bool available() const;
    Verification verification() const;
    // Identifies this bundle and its current storage lifecycle.
    quint64 generation() const;
    // Explicit bundles remain unavailable until this full check succeeds.
    // Run at storage lifecycle boundaries, on a worker, never on book opening.
    bool verify(const std::function<bool()> &current = {}, const QString &releaseVersion = {});
    bool hasFilesystemRecoveryFiles() const;
    void invalidate();
    // Whether this optional asset, named as in the manifest such as
    // "fonts/ebook-core/Libron-Regular.ttf", failed its check and is left out.
    bool setAside(const QString &name) const;
    QMap<QString, QByteArray> verifiedFontDigests() const;
    QString file(const QString &name) const;
    // Maps a dictionary ID such as English_US.pattern to its verified packed file.
    QMap<QString, QString> verifiedHyphenation() const;
    QByteArray fontData(const QString &name) const;
    // Capture verified metadata without retaining font bytes or this bundle.
    // The reader checks the file again when it is first needed.
    std::function<QByteArray()> deferredFontData(const QString &name) const;
    // Verify the whole bundle once for a batch. Each reader still verifies its
    // own file when called. A set-aside member is left out of the result; any
    // other missing member rejects the complete batch.
    // When requested, digests records the SHA-256 each reader must match.
    QMap<QString, std::function<QByteArray()>>
    deferredFontData(const QStringList &names, QMap<QString, QByteArray> *digests = nullptr) const;
    // Checks one font against the manifest without verifying the whole bundle
    // first. After a full verification, this is the same as fontData().
    QByteArray manifestFontData(const QString &name, QByteArray *digest = nullptr) const;
    // Read the opening faces from one manifest. Return no partial set.
    QMap<QString, QByteArray> manifestFonts(const QStringList &names,
                                            QMap<QString, QByteArray> *digests = nullptr) const;
    // Retain an independent manifest reader for text shown before full verification.
    std::function<QByteArray()> deferredManifestFontData(const QString &name) const;
    const QString &root() const;

private:
    // `current` returning false stops the check before the next file or block.
    bool verifyFiles(const std::function<bool()> &current = {}) const;
    struct Data;
    std::unique_ptr<Data> data;
};

// Keep this owner alive as long as Qt can retain registered font faces. Asset
// invalidation releases verification state, not these independent copies.
// Give each instance a single writer. The boot worker prepares its own
// copies. Register fonts with Qt on the GUI thread.
class FontCopies
{
public:
    FontCopies();
    ~FontCopies();
    FontCopies(const FontCopies &) = delete;
    FontCopies &operator=(const FontCopies &) = delete;
    QString file(const QString &name, const QByteArray &bytes);
    // Each path below this private directory starts with the SHA-256 of its contents.
    QString directory() const;

private:
    struct Data;
    std::unique_ptr<Data> data;
};
} // namespace kobalt
