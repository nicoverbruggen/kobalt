#include "passage.h"
#include <QDir>
#include <QHash>
#include <QUrl>
#include <QXmlStreamReader>

namespace kobalt::pocketbook {
namespace {
bool number(const QString &s, int &cursor, int &result)
{
    const int start = cursor;
    while (cursor < s.size() && s[cursor] >= '0' && s[cursor] <= '9')
        ++cursor;
    bool ok = false;
    result = s.mid(start, cursor - start).toInt(&ok);
    return ok && (cursor - start == 1 || s[start] != '0');
}

bool steps(const QString &s, int &cursor, QVector<PassageStep> &path)
{
    while (cursor < s.size() && s[cursor] == '/') {
        ++cursor;
        PassageStep step{};
        if (!number(s, cursor, step.index) || step.index <= 0 || path.size() >= 256
            || (!path.isEmpty() && path.last().index % 2))
            return false;
        if (cursor < s.size() && s[cursor] == '[') {
            if (step.index % 2)
                return false;
            ++cursor;
            const QString reserved = QStringLiteral("^[](),;=");
            while (cursor < s.size() && s[cursor] != ']') {
                if (s[cursor] == '^') {
                    if (++cursor == s.size() || !reserved.contains(s[cursor]))
                        return false;
                } else if (reserved.contains(s[cursor])) {
                    return false;
                }
                step.id += s[cursor++];
            }
            if (cursor == s.size() || step.id.isEmpty())
                return false;
            ++cursor;
        }
        path.append(step);
    }
    return !path.isEmpty();
}

bool matches(const PassageStep &step, int index, const QXmlStreamAttributes &attributes)
{
    return step.index == index && (step.id.isEmpty() || attributes.value("id") == step.id);
}
} // namespace

Passage Passage::parse(const QString &location)
{
    const QString prefix = QStringLiteral("pbr:/webkit?##epubcfi(");
    if (location.size() > 8192 || !location.startsWith(prefix) || !location.endsWith(')'))
        return {};
    int cursor = prefix.size();
    Passage passage;
    if (!steps(location, cursor, passage.package) || passage.package.size() != 2
        || passage.package[1].index % 2 || location.at(cursor) != '!')
        return {};
    ++cursor;
    if (!steps(location, cursor, passage.content))
        return {};
    if (location.at(cursor) == ':') {
        ++cursor;
        if (!(passage.content.last().index % 2) || !number(location, cursor, passage.offset))
            return {};
    }
    return cursor == location.size() - 1 ? passage : Passage{};
}

QString Passage::chapter(const QByteArray &opf, const QString &opfPath) const
{
    if (package.size() != 2)
        return {};
    QXmlStreamReader xml(opf);
    QHash<QString, QString> manifest;
    QString idref;
    QVector<int> childCounts;
    bool inManifest = false, inSpine = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            childCounts.removeLast();
            if (childCounts.size() == 1)
                inManifest = inSpine = false;
            continue;
        }
        if (!xml.isStartElement())
            continue;
        const auto attributes = xml.attributes();
        if (attributes.hasAttribute(QStringLiteral("http://www.w3.org/XML/1998/namespace"),
                                    QStringLiteral("base")))
            return {};
        const int depth = childCounts.size();
        const int step = depth ? 2 * ++childCounts.last() : 0;
        childCounts.append(0);
        if (!depth && xml.name() != QLatin1String("package"))
            return {};
        if (depth == 1) {
            inManifest = xml.name() == QLatin1String("manifest");
            inSpine = xml.name() == QLatin1String("spine") && matches(package[0], step, attributes);
        }
        if (depth == 2 && inManifest && xml.name() == QLatin1String("item")) {
            const auto id = attributes.value("id").toString();
            if (id.isEmpty() || manifest.contains(id))
                return {};
            manifest.insert(id, attributes.value("href").toString());
        }
        if (depth == 2 && inSpine && xml.name() == QLatin1String("itemref")
            && matches(package[1], step, attributes))
            idref = attributes.value("idref").toString();
    }
    const QUrl href(manifest.value(idref), QUrl::StrictMode);
    if (xml.hasError() || href.isEmpty() || !href.isValid() || !href.isRelative()
        || !href.authority().isEmpty() || href.hasQuery() || href.hasFragment())
        return {};
    const auto path = href.path(QUrl::FullyDecoded);
    if (path.startsWith('/') || path.contains('\\') || path.contains(QChar::Null))
        return {};
    const int slash = opfPath.lastIndexOf('/');
    const auto resolved = QDir::cleanPath(opfPath.left(slash + 1) + path);
    return resolved == ".." || resolved.startsWith("../") ? QString() : resolved;
}
} // namespace kobalt::pocketbook
