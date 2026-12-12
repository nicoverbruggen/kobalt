#include "kosync_position.h"
#include <QRegularExpression>

namespace kobalt::kosync {
QString uploadPosition(const QString &position)
{
    static const QRegularExpression body(
            QStringLiteral("^/body\\[1\\]/DocFragment(\\[\\d+\\])/body\\[1\\](?=[/.]|$)"));
    return QString(position).replace(body, QStringLiteral("/body/DocFragment\\1/body"));
}

bool samePosition(const QString &a, const QString &b)
{
    if (a == b)
        return true;
    static const QString first = QStringLiteral("[1]");
    return QString(a).remove(first) == QString(b).remove(first);
}
} // namespace kobalt::kosync
