#pragma once
#include "storage/reader_storage.h"
#include "support/qt_compat.h"

namespace kobalt::nickel {
// Keep the receipt with the release, outside both the verified payload and
// userdata. A pending OTA token always takes precedence over a receipt.
struct Installation
{
    QString directory, version, revision;

    QString receipt() const { return directory + QStringLiteral("/.validated"); }

    bool validated(const QString &token) const
    {
        if (!token.isEmpty())
            return false;
        const auto saved = storage::readJson(receipt());
        return saved.value("version").toString() == version
                && saved.value("revision").toString() == revision;
    }

    bool record() const
    {
        return storage::writeJson(receipt(),
                                  qt::object({ { "version", version }, { "revision", revision } }));
    }
};

enum class Validation { CheckingAssets, Pending, Rendering, Saving, Ready, Failed };
} // namespace kobalt::nickel
