#pragma once
#include <QByteArray>
#include <QString>

namespace kobalt::library::transfer {
inline QString url(const QString &host, quint16 port)
{
    const auto base = QStringLiteral("http://") + host;
    return port == 80 ? base : base + ':' + QString::number(port);
}

// Compare complete authorities. A browser can omit the default HTTP port.
// A request to the alias must still originate from that same alias.
inline bool matches(const QString &url, const QByteArray &host, const QByteArray *origin)
{
    if (url.isEmpty())
        return false;
    const auto base = url.toLatin1();
    const auto authority = base.mid(7);
    const bool standard = !authority.contains(':');
    if (host != authority && !(standard && host == authority + ":80"))
        return false;
    return !origin || *origin == base || (standard && *origin == base + ":80");
}

enum class Publication { Waiting, Published, Withdrawn };

inline Publication publication(const QByteArray &line)
{
    if (line == "Established under name 'kobalt.local'")
        return Publication::Published;
    if (line.startsWith("Name collision") || line.startsWith("Failed")
        || line.startsWith("Established under name"))
        return Publication::Withdrawn;
    return Publication::Waiting;
}
} // namespace kobalt::library::transfer
