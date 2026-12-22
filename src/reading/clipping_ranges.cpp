#include "crosspoint.h"
#include "publication/publication.h"
#include "publication/zip_resource.h"
#include "sync/kosync_progress.h"
#include <QFile>
#include <QRegularExpression>
#include "support/qt_compat.h"
#include "sync/kosync_position.h"
#include <QCryptographicHash>
#include <QUrl>
#include <algorithm>
#include <QXmlStreamReader>
#include <QUuid>

namespace kobalt::crosspoint {
namespace {
QByteArray member(QFile &file, ZipResourceIndex &index, const QString &name)
{
    ZipResource zip;
    if (!zip.open(file, name, index, 4 * 1024 * 1024))
        return {};
    QByteArray bytes;
    while (!zip.finished() && zip.valid())
        bytes += zip.next();
    return zip.valid() ? bytes : QByteArray();
}

QStringList spineNames(QFile &file, ZipResourceIndex &index)
{
    const auto package = Publication::packagePath(member(file, index, "META-INF/container.xml"));
    QXmlStreamReader xml(member(file, index, package));
    QHash<QString, QString> names;
    QStringList ids;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement)
            continue;
        const auto attributes = xml.attributes();
        if (xml.name() == QLatin1String("item")) {
            const auto href = QUrl(attributes.value("href").toString());
            names.insert(attributes.value("id").toString(),
                         QUrl("/" + package).resolved(href).path(QUrl::FullyDecoded).mid(1));
        } else if (xml.name() == QLatin1String("itemref")) {
            ids.append(attributes.value("idref").toString());
        }
    }
    if (xml.hasError())
        return {};
    for (auto &id : ids)
        id = names.value(id);
    return ids;
}

int spineOf(const QString &position)
{
    static const QRegularExpression fragment("/DocFragment\\[(\\d+)\\]");
    return fragment.match(position).captured(1).toInt() - 1;
}

// Keep one entry per non-space source character. CrossPoint counts whitespace
// and supplementary characters in the source. Blaze can collapse spaces and
// uses Unicode code point offsets inside each lString32 text node.
struct Chapter
{
    struct Character
    {
        int node, offset, source;
    };

    QStringList paths;
    QVector<Character> characters;
    QVector<uint> letters;

    Chapter(const QByteArray &bytes, int spine)
    {
        struct Element
        {
            QString path;
            QHash<QString, int> counts;
        };

        QVector<Element> stack;
        int source = 0, hidden = 0;
        QXmlStreamReader xml(bytes);
        while (!xml.atEnd()) {
            const auto token = xml.readNext();
            if (token == QXmlStreamReader::StartElement) {
                const auto name = xml.name().toString().toLower();
                if (stack.isEmpty()) {
                    if (name == "body")
                        stack.append(
                                { QString("/body[1]/DocFragment[%1]/body[1]").arg(spine + 1), {} });
                    continue;
                }
                if (hidden || name == "style" || name == "script" || name == "title"
                    || name == "head" || name == "rp")
                    ++hidden;
                if (stack.size() > 128 || name.size() > 256 || stack.last().path.size() > 4096) {
                    letters.clear();
                    return;
                }
                auto &parent = stack.last();
                const int number = ++parent.counts[name];
                stack.append({ parent.path + "/" + name + QString("[%1]").arg(number), {} });
            } else if (token == QXmlStreamReader::EndElement && !stack.isEmpty()) {
                stack.removeLast();
                if (hidden)
                    --hidden;
            } else if (token == QXmlStreamReader::Characters && !stack.isEmpty() && !hidden) {
                const auto text = xml.text().toString().toUcs4();
                if (xml.isWhitespace()) {
                    source += text.size();
                    continue;
                }
                auto &parent = stack.last();
                paths.append(parent.path + QString("/text()[%1].").arg(++parent.counts["text()"]));
                int offset = 0;
                bool space = false;
                for (auto c : text) {
                    if (!QChar::isSpace(c)) {
                        characters.append({ int(paths.size() - 1), offset, source });
                        letters.append(c);
                    }
                    const bool collapse = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                    if (!collapse || !space)
                        ++offset;
                    space = collapse;
                    ++source;
                }
            }
        }
        if (xml.hasError())
            letters.clear();
    }

    // Prefer exact endpoints. A quotation by itself is safe only when unique.
    int locate(Highlight &row, int start, int end, bool incoming, QJsonObject *wire) const
    {
        auto quote = row.text.toUcs4();
        quote.erase(std::remove_if(quote.begin(), quote.end(),
                                   [](uint c) { return QChar::isSpace(c); }),
                    quote.end());
        if (quote.isEmpty() || quote.size() > letters.size())
            return -1;
        int found = -1;
        auto pointer = [this](int i, bool after) {
            const auto &c = characters[i];
            return paths[c.node] + QString::number(c.offset + (after ? 1 : 0));
        };
        auto it = letters.cbegin();
        while ((it = std::search(it, letters.cend(), quote.cbegin(), quote.cend()))
               != letters.cend()) {
            const int pos = int(it - letters.cbegin());
            const int last = pos + quote.size() - 1;
            const bool exact = incoming
                    ? characters[pos].source == start && characters[last].source + 1 == end
                    : pointer(pos, false) == row.start && pointer(last, true) == row.end;
            if (exact) {
                found = pos;
                break;
            }
            found = found == -1 ? pos : -2;
            ++it;
        }
        if (found < 0)
            return -1;
        const int last = found + quote.size() - 1;
        if (incoming) {
            row.start = pointer(found, false);
            row.end = pointer(last, true);
        }
        wire->insert("start_offset", characters[found].source);
        wire->insert("end_offset", characters[last].source + 1);
        return found;
    }
};

QString wireId(const QString &id)
{
    if (id.startsWith("cp:"))
        return id.mid(3);
    const QUuid uuid(id);
    return uuid.isNull() ? id : uuid.toString().mid(1, 36).remove(QLatin1Char('-'));
}

QString hash(const QString &value)
{
    return QString::fromLatin1(
            QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString localRange(const Highlight &h)
{
    return hash(h.start + QChar(0) + h.end + QChar(0) + h.text);
}

QString wireRange(const QJsonObject &item)
{
    return hash(QString("%1:%2:%3:")
                        .arg(item["spine"].toInt(-1))
                        .arg(item["start_offset"].toInt(-1))
                        .arg(item["end_offset"].toInt(-1))
                + item["text"].toString());
}

QJsonObject baseline(const Highlight &h, const QJsonObject &item)
{
    return qt::object({ { "local", localRange(h) },
                        { "remote", wireRange(item) },
                        { "note", hash(h.note) },
                        { "color", h.color } });
}

QJsonObject deletion(const QString &id)
{
    return qt::object({ { "id", id }, { "deleted", 1 } });
}
} // namespace

ClippingPlan planClippings(const QString &path, const QByteArray &digest, QVector<Highlight> local,
                           const QJsonArray &remote, QJsonObject state)
{
    ClippingPlan plan;
    plan.state = state;
    QFile file(path);
    ZipResourceIndex index;
    QStringList names;
    if (file.open(QIODevice::ReadOnly) && kosync::documentDigest(file) == digest)
        names = spineNames(file, index);
    if (names.isEmpty()) {
        plan.local = local;
        plan.skipped = local.size() + remote.size();
        return plan;
    }
    QHash<QString, QJsonObject> existing;
    for (const auto &item : remote)
        existing.insert(item.toObject().value("id").toString(), item.toObject());
    QHash<int, QList<int>> outgoing;
    QHash<int, QList<QJsonObject>> incoming;
    QHash<QString, QString> original;
    QHash<QString, QJsonObject> rangeEdits;
    for (auto h : local) {
        const auto id = wireId(h.id), key = "h" + id;
        const auto match = existing.take(id);
        const auto old = state.value(key).toObject();
        if (match["deleted"].toInt() || old["deleted"].toInt()) {
            plan.changed = true;
            plan.state[key] = deletion(id);
            if (!match.isEmpty() && !match["deleted"].toInt())
                plan.uploads.append(deletion(id));
            continue;
        }
        if (h.style != "shaded" && isHighlightStyle(h.style)) {
            h.style = "shaded";
            plan.changed = true;
        }
        const int i = plan.local.size();
        plan.local.append(h);
        original.insert(id, h.id);
        if (id.isEmpty() || id.size() > 32 || h.text.toUtf8().size() > 4096
            || h.note.toUtf8().size() > 4096) {
            ++plan.skipped;
            continue;
        }
        if (!match.isEmpty()) {
            const auto serverColor = highlightDisplayColor(match["color"].toString());
            const auto serverNote = match["note"].toString();
            const auto remoteRange = wireRange(match);
            const bool echoed = old["pendingRemote"].toString() == remoteRange;
            const auto priorRange = old[echoed ? "pendingLocal" : "local"].toString();
            const bool moved = old.isEmpty() ? match["text"].toString() != h.text
                                             : !echoed && old["remote"].toString() != remoteRange;
            if (moved) {
                const int spine = match["spine"].toInt(-1);
                if (names.value(spine).isEmpty())
                    ++plan.skipped;
                else
                    incoming[spine].append(match);
                continue;
            }
            // The PATCH and PUT are independent. Compare each field against
            // both the last pull and the value sent before a lost reply.
            auto pending = qt::object({ { "local", priorRange },
                                        { "remote", remoteRange },
                                        { "note", hash(serverNote) },
                                        { "color", serverColor } });
            if (serverNote != h.note) {
                const auto received = hash(serverNote);
                if (old["note"].toString() == received
                    || old["pendingNote"].toString() == received) {
                    pending["pendingNote"] = hash(h.note);
                    plan.patches.append(
                            qt::object({ { "id", id },
                                         { "revision", match["revision"] },
                                         { "note",
                                           h.note.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                            : QJsonValue(h.note) } }));
                } else {
                    // An incoming edit is not confirmed until the local save.
                    pending["note"] = old["note"];
                    h.note = serverNote;
                    plan.changed = true;
                }
            }
            const bool recolor = serverColor != h.color
                    && (old["color"].toString() == serverColor
                        || old["pendingColor"].toString() == serverColor);
            if (!recolor && serverColor != h.color) {
                pending["color"] = old["color"];
                h.color = serverColor;
                plan.changed = true;
            }
            plan.local[i] = h;
            const bool sameRange = old.isEmpty() || priorRange == localRange(h);
            if (pending.contains("pendingNote"))
                plan.pending[key] = pending;
            if (recolor)
                pending["pendingColor"] = h.color;
            if (!sameRange) {
                // Even if the range cannot be sent, a note PATCH and incoming
                // fields can still commit. Keep the last paired range in that case.
                plan.state[key] = qt::object({ { "local", priorRange },
                                               { "remote", remoteRange },
                                               { "note", hash(h.note) },
                                               { "color", serverColor } });
                rangeEdits.insert(id, pending);
            } else {
                if (recolor) {
                    plan.pending[key] = pending;
                    auto update = match;
                    update.remove("note");
                    update["color"] = h.color;
                    plan.uploads.append(update);
                }
                plan.state[key] = baseline(h, match);
                continue;
            }
        }
        const int spine = spineOf(h.start);
        if (spine < 0 || spine != spineOf(h.end) || names.value(spine).isEmpty()) {
            ++plan.skipped;
            continue;
        }
        outgoing[spine].append(i);
    }
    for (auto it = existing.cbegin(); it != existing.cend(); ++it) {
        const auto item = it.value();
        const auto key = "h" + it.key();
        // Only a previously paired row can represent a local deletion.
        if (item["deleted"].toInt() || state.contains(key)) {
            if (!item["deleted"].toInt())
                plan.uploads.append(deletion(it.key()));
            plan.state[key] = deletion(it.key());
            continue;
        }
        const int spine = item["spine"].toInt(-1);
        if (names.value(spine).isEmpty())
            ++plan.skipped;
        else
            incoming[spine].append(item);
    }
    for (int spine = 0; spine < names.size(); ++spine) {
        if (!incoming.contains(spine) && !outgoing.contains(spine))
            continue;
        Chapter chapter(member(file, index, names[spine]), spine);
        for (int i : outgoing.value(spine)) {
            const auto &h = plan.local[i];
            const auto id = wireId(h.id);
            auto item = qt::object({ { "id", id },
                                     { "spine", spine },
                                     { "text", h.text },
                                     { "chapter", h.chapter.left(64) },
                                     { "created_at", double(h.created.toMSecsSinceEpoch() / 1000) },
                                     { "color", h.color } });
            auto pending = rangeEdits.take(id);
            if (pending.isEmpty())
                item["note"] = h.note;
            if (chapter.locate(plan.local[i], -1, -1, false, &item) < 0) {
                ++plan.skipped;
                continue;
            }
            plan.uploads.append(item);
            const auto key = "h" + id;
            const auto sent = baseline(h, item);
            if (pending.isEmpty()) {
                // A previous attempt may not have reached the server.
                plan.pending[key] = sent;
            } else {
                pending["pendingRemote"] = sent.value("remote");
                pending["pendingLocal"] = sent.value("local");
                plan.pending[key] = pending;
            }
            plan.state[key] = sent;
        }
        for (auto item : incoming.value(spine)) {
            Highlight h;
            const auto id = item.value("id").toString();
            h.id = original.value(id, "cp:" + id);
            h.text = item.value("text").toString();
            h.chapter = item.value("chapter").toString();
            h.note = item.value("note").toString();
            h.color = highlightDisplayColor(item.value("color").toString());
            const double created = item.value("created_at").toDouble();
            if (created < 0 || created > 253402300799.) {
                ++plan.skipped;
                continue;
            }
            h.created = QDateTime::fromMSecsSinceEpoch(qint64(created) * 1000).toUTC();
            const auto source = item;
            if (h.text.toUtf8().size() > 4096 || h.note.toUtf8().size() > 4096
                || chapter.locate(h, item.value("start_offset").toInt(-1),
                                  item.value("end_offset").toInt(-1), true, &item)
                        < 0
                || !validHighlight(h)) {
                ++plan.skipped;
                continue;
            }
            plan.incoming.append(h);
            plan.state["h" + id] = baseline(h, source);
        }
    }
    return plan;
}

void planBookmarks(ClippingPlan &plan, QVector<Bookmark> local, const QJsonArray &remote,
                   const QHash<QString, double> &percent)
{
    QHash<QString, QJsonObject> rows;
    QHash<QString, QString> ids;
    for (const auto &value : remote) {
        const auto row = value.toObject();
        const auto id = row["id"].toString();
        rows.insert(id, row);
        if (!row["deleted"].toInt())
            ids.insert(kosync::uploadPosition(row["xpath"].toString()), id);
    }
    for (auto it = plan.state.begin(); it != plan.state.end(); ++it)
        if (it.key().startsWith("b"))
            ids.insert(it.value().toObject().value("position").toString(), it.key().mid(1));
    auto remember = [&](const Bookmark &mark, const QString &id) {
        plan.state["b" + id] = qt::object({ { "position", kosync::uploadPosition(mark.position) },
                                            { "name", hash(mark.name) } });
        plan.bookmarks.append(mark);
    };
    for (auto mark : local) {
        const auto position = kosync::uploadPosition(mark.position),
                   id = ids.value(position, hash(position).left(16)), key = "b" + id;
        const auto old = plan.state.value(key).toObject();
        // A bookmark added after both sides observed deletion is a new edit.
        // Keep the lookup const. Reading a missing field with mutable operator[]
        // would insert it and make a new bookmark look like a server record.
        const auto remoteRow = rows.take(id);
        const auto row =
                old["deleted"].toInt() && remoteRow["deleted"].toInt() ? QJsonObject() : remoteRow;
        if (row["deleted"].toInt()) {
            plan.state[key] = deletion(id);
            continue;
        }
        if (position.size() > 512 || mark.name.toUtf8().size() > 128) {
            plan.bookmarks.append(mark);
            ++plan.skipped;
            continue;
        }
        const auto name = row["name"].toString();
        const bool rename = mark.name != name
                && (old["name"].toString() == hash(name)
                    || old["pendingName"].toString() == hash(name));
        if (row.isEmpty() || rename) {
            auto item = row.isEmpty() ? qt::object({ { "id", id },
                                                     { "xpath", position },
                                                     { "percentage", percent.value(mark.position) },
                                                     { "summary", mark.excerpt.left(256) } })
                                      : row;
            item["name"] = mark.name;
            plan.bookmarkUploads.append(item);
        } else
            mark.name = name;
        remember(mark, id);
        if (row.isEmpty() || rename) {
            auto pending = plan.state.value(key).toObject();
            if (row.isEmpty()) {
                if (old["deleted"].toInt())
                    pending["deleted"] = 1;
            } else {
                pending["name"] = hash(name);
                pending["pendingName"] = hash(mark.name);
            }
            plan.pending[key] = pending;
        }
    }
    for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
        const auto &row = it.value();
        const auto key = "b" + it.key();
        // A live row after an acknowledged tombstone is a new bookmark at the same position.
        const auto previous = plan.state.value(key).toObject();
        if (row["deleted"].toInt()
            || (!previous.isEmpty()
                && (!previous["deleted"].toInt() || previous.contains("position")))) {
            if (!row["deleted"].toInt())
                plan.bookmarkUploads.append(deletion(it.key()));
            plan.state[key] = deletion(it.key());
            continue;
        }
        const auto position = row["xpath"].toString();
        if (!position.startsWith("/body") || position.size() > 512
            || row["name"].toString().toUtf8().size() > 128
            || plan.bookmarks.size() >= BookmarkStore::maxBookmarks) {
            ++plan.skipped;
            continue;
        }
        remember({ position,
                   {},
                   row["summary"].toString().left(256),
                   QDateTime::currentDateTimeUtc(),
                   row["name"].toString(),
                   {} },
                 it.key());
    }
}
} // namespace kobalt::crosspoint
