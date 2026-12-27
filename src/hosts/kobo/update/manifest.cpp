#include "manifest.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <array>
#include <cmath>

namespace kobalt::update {
namespace {
using Version = std::array<int, 5>;

bool parseVersion(const QString &tag, Version &version)
{
    static const QRegularExpression pattern(
            QStringLiteral("^v(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(?:\\.(0|[1-9][0-9]*))?"
                           "(?:-(nightly|alpha|beta|RC)\\.(0|[1-9][0-9]*))?\\z"));
    const auto match = pattern.match(tag);
    if (!match.hasMatch())
        return false;
    version = {};
    for (const int i : { 0, 1, 2, 4 }) {
        const auto digits = match.captured(i + 1);
        if (digits.isEmpty())
            continue;
        bool ok;
        version[i] = digits.toInt(&ok);
        if (!ok)
            return false;
    }
    const auto stage = match.captured(4);
    version[3] = stage == "nightly" ? -1
            : stage == "alpha"      ? 0
            : stage == "beta"       ? 1
            : stage == "RC"         ? 2
                                    : 3;
    return true;
}

} // namespace

bool acceptsTag(UpdateChannel channel, const QString &tag, bool emergency)
{
    if (channel == UpdateChannel::Trial || channel == UpdateChannel::Nightly)
        return !emergency;
    Version version;
    if (!parseVersion(tag, version))
        return false;
    if (channel == UpdateChannel::Stable)
        return !tag.contains('-');
    // Beta normally includes final releases and release candidates. Only a
    // genuine beta can replace its regular feed during a GitHub outage.
    return emergency ? tag.contains("-beta.") : !tag.contains("-nightly.");
}

bool newerRelease(const QString &tag, const QString &installed)
{
    Version a, b;
    return parseVersion(tag, a) && parseVersion(installed, b) && a > b;
}

int packageBuildNumber(const QJsonObject &metadata)
{
    if (!metadata.contains("buildNumber"))
        return 0;
    const int number = metadata.value("buildNumber").toInt(-1);
    return number > 0 && number <= 2100000000 ? number : -1;
}

bool newerPackage(const QString &tag, int offered, const QString &installed, int current)
{
    if (offered < 0 || current < 0)
        return false;
    if (offered && current)
        return offered > current;
    return newerRelease(tag, installed) || (offered && tag == installed && !current);
}

bool readManifest(const QByteArray &bytes, const QString &tag, int qtMajor, QJsonObject &files,
                  int *buildNumber)
{
    const auto root = QJsonDocument::fromJson(bytes).object();
    files = root.value("files").toObject();
    if (root.value("format").toInt() != 1 || root.value("product").toString() != "kobalt-kobo"
        || root.value("target").toString() != QStringLiteral("qt%1").arg(qtMajor) || tag.isEmpty()
        || root.value("tag").toString() != tag || !files.contains("libraries/kobalt.so")
        || !files.contains("assets/manifest.json"))
        return false;
    static const QRegularExpression sha(QStringLiteral("^[0-9a-f]{64}\\z"));
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto entry = it.value().toObject();
        const auto size = entry.value("size").toDouble(-1);
        if (size < 0 || size > 512 * 1024 * 1024 || size != std::floor(size)
            || !sha.match(entry.value("sha256").toString()).hasMatch())
            return false;
    }
    if (buildNumber)
        *buildNumber = packageBuildNumber(root);
    return true;
}
} // namespace kobalt::update
