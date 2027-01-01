#include "engine_document.h"
#include "reader_source.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "stop_point.h"
#include "publication/publication.h"
#include "publication/image_policy.h"
#include <QSet>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QXmlStreamReader>
#include <cstring>
#include "xml_entities.h"

namespace kobalt {
namespace {
enum Boundary { Start = 1, After = 2, Prologue = 4, Epilogue = 8 };

int semantics(const QStringList &types)
{
    if (types.contains("bodymatter"))
        return Start;
    if (types.contains("backmatter") || types.contains("appendix") || types.contains("index")
        || types.contains("bibliography") || types.contains("glossary"))
        return After;
    return 0;
}

int narrativeType(const QStringList &types)
{
    if (types.contains("prologue"))
        return Prologue;
    if (types.contains("epilogue"))
        return Epilogue;
    return 0;
}

QString fragment(int item)
{
    return QString("/body/DocFragment[%1]").arg(item + 1);
}

const QString ops = QStringLiteral("http://www.idpf.org/2007/ops");

QByteArray resource(ReaderSource &source, const QString &path,
                    ResourceCache::ReadBatch *batch = nullptr)
{
    // The resource cache finds members through its own index; opening an
    // engine stream for each spine file costs more than reading it.
    if (source.resources && source.resources->contains(path))
        return source.resources->readOptional(path, Publication::maxResource, batch);
    const auto stream = source.container->OpenStream(
            Utf8ToUnicode(path.toUtf8().constData()).c_str(), LVOM_READ);
    if (stream.isNull() || stream->GetSize() > Publication::maxResource)
        return {};
    QByteArray bytes(int(stream->GetSize()), '\0');
    lvsize_t count = 0;
    if (stream->Read(bytes.data(), bytes.size(), &count) != LVERR_OK
        || count != lvsize_t(bytes.size()))
        return {};
    return bytes;
}

// Stop at a DTD whose entities could grow without limit on Qt 5.2.
void nextToken(QXmlStreamReader &xml)
{
    if (xml.readNext() == QXmlStreamReader::DTD && unsafeEntities(xml))
        xml.raiseError(QStringLiteral("Entity declarations"));
}

// Only an OPS-namespaced type attribute can mark a boundary, and an attribute
// in a namespace always has a prefix, as in epub:type.
bool mayHaveNamespacedType(const QByteArray &bytes)
{
    for (int at = bytes.indexOf(":type"); at >= 0; at = bytes.indexOf(":type", at + 5)) {
        int next = at + 5;
        while (next < bytes.size() && QChar::isSpace(uchar(bytes[next])))
            ++next;
        if (next < bytes.size() && bytes[next] == '=')
            return true;
    }
    return false;
}

// Many publishers mark every chapter body as bodymatter. Once the start is
// known, another such body only contributes its position to the order index.
// Check every prefixed type, including aliases for epub:type. Ambiguous bytes
// or a second structural anchor need the full XML walk.
bool repeatedBodyMatter(const QByteArray &bytes)
{
    if (bytes.contains("<!ENTITY") || bytes.contains("<!ATTLIST"))
        return false;
    bool body = false;
    const char *p = bytes.constData();
    const char *end = p + bytes.size();
    while (p < end) {
        p = static_cast<const char *>(std::memchr(p, ':', end - p));
        if (!p)
            break;
        ++p;
        if (end - p < 5 || std::memcmp(p, "type", 4) != 0)
            continue;
        p += 4;
        while (p < end && QChar::isSpace(uchar(*p)))
            ++p;
        if (p == end || *p != '=')
            continue;
        ++p;
        while (p < end && QChar::isSpace(uchar(*p)))
            ++p;
        if (p == end || (*p != '"' && *p != '\''))
            return false;
        const char quote = *p++;
        const auto *close = static_cast<const char *>(std::memchr(p, quote, end - p));
        if (!close || close - p > 256 || std::memchr(p, '&', close - p))
            return false;
        const auto types = QString::fromUtf8(p, int(close - p)).simplified().split(' ');
        const int boundary = semantics(types);
        if (narrativeType(types) || boundary == After || (body && boundary == Start))
            return false;
        body |= boundary == Start;
        // Keep looking inside the match too. A comment can resemble an attribute.
    }
    if (!body)
        return false;

    // Let Qt check the namespace and element. If the opening body tag
    // falls outside the prefix, scan the complete item instead.
    QXmlStreamReader xml(bytes.left(1024));
    while (!xml.atEnd()) {
        nextToken(xml);
        if (xml.isStartElement() && xml.name() == QLatin1String("body")) {
            const auto type = xml.attributes().value(ops, QStringLiteral("type")).toString();
            return semantics(type.simplified().split(' ')) == Start;
        }
    }
    return false;
}

struct Reference
{
    QString path, id;
    int boundary;
};

struct Element
{
    QString name;
    int ordinal;
    QHash<QString, int> children;
    qint64 begin;
    int textNodes;
    bool inText;
    bool narrativeSection;
    QString precedingEnd;
};

QString sourcePath(int item, const QVector<Element> &elements)
{
    auto position = fragment(item);
    for (const auto &element : elements)
        position += QString("/%1[%2]").arg(element.name).arg(element.ordinal);
    return position;
}

Reference reference(const QString &base, const QString &href, int boundary)
{
    const QUrl url(href);
    if (!url.isRelative() || !url.authority().isEmpty() || url.path().startsWith('/')
        || href.isEmpty())
        return { {}, {}, boundary };
    const QString path = url.path().isEmpty()
            ? base
            : QDir::cleanPath(QFileInfo(base).path() + "/" + url.path());
    return { path, url.fragment(QUrl::FullyDecoded), boundary };
}

void record(QPair<QString, QString> &result, int flags, const QString &path)
{
    if ((flags & Start) && result.first.isEmpty()) {
        result.first = path;
        // A guide index before the body is front matter.
        result.second.clear();
    }
    if ((flags & After) && result.second.isEmpty())
        result.second = path;
}

struct FragmentAnchors
{
    QHash<int, QString> positions;
    QHash<QString, int> order;

    void publish(ReaderSource::Boundaries &index) const
    {
        for (auto it = positions.constBegin(); it != positions.constEnd(); ++it)
            index.tocAnchors[it.key()].position = it.value();
        for (auto it = order.constBegin(); it != order.constEnd(); ++it)
            index.elementOrder.insert(it.key(), it.value());
    }
};

// Counts source content between anchors, independent of pagination. Equal offsets
// mean that only container tags and whitespace separate the two positions.
struct NarrativeRange
{
    int type;
    qint64 begin, end;
    QString position, after;
};

struct NarrativeScan
{
    qint64 offset = 0;
    QVector<NarrativeRange> ranges;
    QHash<QString, qint64> boundaries;
    QString epilogueBoundary;

    bool finishRange(const QString &publisherEnd)
    {
        auto &range = ranges.last();
        if (offset == range.begin) {
            ranges.removeLast();
            return false;
        }
        range.end = offset;
        if (range.type != Epilogue)
            return false;
        if (boundaries.value(publisherEnd, -1) == range.begin)
            epilogueBoundary = publisherEnd;
        return true;
    }

    void extend(QPair<QString, QString> &result) const
    {
        auto start = boundaries.value(result.first, -1);
        for (int i = ranges.size() - 1; i >= 0; --i) {
            const auto &range = ranges[i];
            if (range.type == Prologue && range.end == start) {
                result.first = range.position;
                start = range.begin;
            }
        }
        auto end = boundaries.value(result.second, -1);
        for (const auto &range : ranges) {
            if (range.type == Epilogue && range.begin == end && !range.after.isNull()) {
                result.second = range.after;
                end = range.end;
            }
        }
    }
};

void scanSpineItem(FragmentAnchors &anchors, int item, const QByteArray &bytes,
                   const QHash<QString, int> &targets, const QMultiHash<QString, int> &ids,
                   bool epub3, QPair<QString, QString> &result, NarrativeScan *narrative = nullptr,
                   int fileFlags = 0, const QString &nextFile = {})
{
    QXmlStreamReader xml(bytes);
    QVector<Element> elements;
    const auto before = result;
    int elementOrder = 0;
    bool chapterBody = false;
    int narrativeDepth = 0, nextAnchor = -1;
    bool headingScope = false;
    const auto priorEpilogue = narrative ? narrative->epilogueBoundary : QString();
    const int firstRange = narrative ? narrative->ranges.size() : 0;
    const auto fileOffset = narrative ? narrative->offset : 0;
    while (!xml.atEnd()) {
        stopPoint();
        nextToken(xml);
        if (xml.isStartElement()) {
            if (elements.isEmpty() && xml.name() != QLatin1String("body"))
                continue;
            ++elementOrder;
            const auto name = xml.name().toString();
            const int ordinal = elements.isEmpty() ? 1 : ++elements.last().children[name];
            if (!elements.isEmpty())
                elements.last().inText = false;
            elements.append(Element{ name,
                                     ordinal,
                                     {},
                                     narrative ? narrative->offset : 0,
                                     0,
                                     false,
                                     name == "section" || name == "article",
                                     {} });
            const auto attrs = xml.attributes();
            const auto id =
                    targets.isEmpty() && ids.isEmpty() ? QString() : attrs.value("id").toString();
            int flags = id.isEmpty() ? 0 : targets.value(id);
            const bool headingLandmark = (flags & (Prologue | Epilogue)) && name.size() == 2
                    && name[0] == QLatin1Char('h') && name[1] >= QLatin1Char('1')
                    && name[1] <= QLatin1Char('6');
            if (elements.size() == 1)
                flags |= fileFlags & (Prologue | Epilogue);
            const auto type = attrs.value(ops, QStringLiteral("type"));
            if (epub3 && !type.isEmpty()) {
                const auto types = type.toString().simplified().split(' ');
                flags |= narrativeType(types);
                if (semantics(types) || types.contains("frontmatter"))
                    elements.last().narrativeSection = false;
                if (name == "body" || name == "section" || name == "div" || name == "article") {
                    if (elements.size() == 1)
                        chapterBody = types.contains("chapter");
                    // A glossary inside a chapter is local to that chapter. Only a
                    // partition of the publication or a landmark can end the main text.
                    if (types.contains("backmatter") || types.contains("bodymatter")
                        || elements.size() == 1 || (elements.size() == 2 && !chapterBody))
                        flags |= semantics(types);
                    const bool inEpilogue = narrative
                            && ((flags & Epilogue)
                                || (narrativeDepth && narrative->ranges.last().type == Epilogue));
                    if ((types.contains("chapter") || types.contains("part")) && !inEpilogue
                        && !result.second.isEmpty()
                        && (!narrative || result.second != narrative->epilogueBoundary)) {
                        // The first heading may still identify this chapter as the epilogue.
                        if (narrative
                            && narrative->boundaries.value(result.second, -1) == narrative->offset)
                            elements.last().precedingEnd = result.second;
                        result.second.clear();
                    }
                }
            }
            const auto rows = id.isEmpty() ? QList<int>() : ids.values(id);
            if (flags || !rows.isEmpty() || nextAnchor >= 0) {
                // Only anchors need paths, but their ordinals include every sibling.
                const auto position = sourcePath(item, elements);
                for (const int row : rows)
                    anchors.positions.insert(row, position);
                anchors.order.insert(position, elementOrder);
                if (nextAnchor >= 0) {
                    narrative->ranges[nextAnchor].after = position;
                    nextAnchor = -1;
                }
                if (narrative && (flags & (Start | After)))
                    narrative->boundaries.insert(position, narrative->offset);
                if (headingScope && (flags & Prologue)
                    && narrative->ranges.last().type == Epilogue) {
                    // An opening heading names the enclosing section only up to
                    // a more specific narrative boundary inside that section.
                    if (narrative->finishRange(result.second))
                        narrative->ranges.last().after = position;
                    narrativeDepth = 0;
                    headingScope = false;
                }
                if (narrative && !narrativeDepth && (flags & (Prologue | Epilogue))) {
                    narrativeDepth = elements.size();
                    // A landmark on the opening heading names the enclosing section.
                    // A partition can contain several works, so keep its heading local.
                    if (headingLandmark && narrativeDepth > 1) {
                        const auto &parent = elements.at(narrativeDepth - 2);
                        if (parent.narrativeSection && parent.begin == narrative->offset) {
                            --narrativeDepth;
                            headingScope = true;
                            if ((flags & Epilogue) && result.second.isEmpty())
                                result.second = parent.precedingEnd;
                        }
                    }
                    narrative->ranges.append(NarrativeRange{
                            flags & (Prologue | Epilogue), narrative->offset, 0, position, {} });
                }
                if (flags)
                    record(result, flags, position);
            }
            if (narrative
                && (name == "img" || name == "svg" || name == "math" || name == "hr" || name == "br"
                    || name == "object" || name == "audio" || name == "video" || name == "canvas"))
                ++narrative->offset;
        } else if (xml.isCharacters() && !elements.isEmpty() && !xml.isWhitespace()) {
            auto &parent = elements.last();
            if (!parent.inText) {
                ++elementOrder;
                ++parent.textNodes;
                parent.inText = true;
            }
            if (nextAnchor >= 0) {
                const auto position =
                        sourcePath(item, elements) + QString("/text()[%1]").arg(parent.textNodes);
                narrative->ranges[nextAnchor].after = position + ".0";
                anchors.order.insert(position, elementOrder);
                nextAnchor = -1;
            }
            if (narrative)
                ++narrative->offset;
        } else if (xml.isEndElement() && !elements.isEmpty()) {
            if (narrativeDepth && narrativeDepth == elements.size()) {
                if (narrative->finishRange(result.second))
                    nextAnchor = narrative->ranges.size() - 1;
                narrativeDepth = 0;
                headingScope = false;
            }
            elements.removeLast();
        }
    }
    if (xml.hasError()) {
        result = before;
        if (narrative) {
            narrative->ranges.resize(firstRange);
            narrative->offset = fileOffset + 1;
            narrative->epilogueBoundary = priorEpilogue;
        }
    } else if (nextAnchor >= 0)
        narrative->ranges[nextAnchor].after = nextFile;
}

QPair<QString, QString> detect(ReaderSource &source, const QStringList &locations,
                               const QVector<bool> &nonLinear, ReaderSource::Boundaries &index,
                               bool tocOnly = false)
{
    ResourceCache::ReadBatch batch;
    const auto read = [&](const QString &path) {
        auto bytes = resource(source, path, &batch);
        if (bytes.isEmpty())
            index.status = ReaderSource::Boundaries::Incomplete;
        return bytes;
    };
    QString nav, ncxId;
    QHash<QString, QString> ncx;
    const auto package = Publication::packagePath(read("META-INF/container.xml"));
    if (package.isEmpty()) {
        index.status = ReaderSource::Boundaries::Incomplete;
        return {};
    }
    // Compare the archive index with the selected package during the existing scan.
    // Other renditions can have their own resources, so this is informational only.
    QSet<QString> unlisted;
    QUrl packageUrl;
    if (!tocOnly && diagnosticsActive()) {
        packageUrl.setPath("/" + package);
        for (auto it = source.sizes.cbegin(); it != source.sizes.cend(); ++it) {
            if (imageFileName(it.key()) && !it.key().startsWith("META-INF/"))
                unlisted.insert(it.key());
        }
    }
    QXmlStreamReader opf(read(package));
    QVector<Reference> refs;
    bool epub3 = false, guide = false;
    while (!opf.atEnd()) {
        nextToken(opf);
        const auto name = opf.name().toString();
        if (name == "guide")
            guide = opf.isStartElement();
        if (!opf.isStartElement())
            continue;
        const auto attrs = opf.attributes();
        const auto href = attrs.value("href").toString();
        if (name == "package")
            epub3 = attrs.value("version").toString().startsWith("3.");
        if (name == "item" && !unlisted.isEmpty()) {
            const QUrl url(href);
            if (url.isRelative() && url.authority().isEmpty())
                unlisted.remove(packageUrl.resolved(url).path().mid(1));
        }
        if (epub3 && name == "item"
            && attrs.value("properties").toString().simplified().split(' ').contains("nav"))
            nav = reference(package, href, 0).path;
        if (name == "item"
            && attrs.value("media-type") == QStringLiteral("application/x-dtbncx+xml"))
            ncx.insert(attrs.value("id").toString(), reference(package, href, 0).path);
        if (name == "spine")
            ncxId = attrs.value("toc").toString();
        if (!epub3 && guide && name == "reference") {
            const auto type = attrs.value("type").toString();
            if (type == "text" || type == "bibliography" || type == "glossary" || type == "index")
                refs.append(reference(package, href, type == "text" ? Start : After));
        }
    }
    if (opf.hasError()) {
        index.status = ReaderSource::Boundaries::Incomplete;
        return {};
    }
    if (!unlisted.isEmpty())
        diagnostic("epub-unlisted-images", { { "count", int(unlisted.size()) } }, false);
    if (!nav.isEmpty()) {
        QXmlStreamReader xml(read(nav));
        bool landmarks = false, toc = false;
        QVector<int> parents;
        while (!xml.atEnd()) {
            stopPoint();
            nextToken(xml);
            QStringList types;
            if (xml.isStartElement()
                && (xml.name() == QStringLiteral("nav")
                    || (landmarks && xml.name() == QStringLiteral("a"))))
                types = xml.attributes()
                                .value(ops, QStringLiteral("type"))
                                .toString()
                                .simplified()
                                .split(' ');
            if (xml.name() == QStringLiteral("nav")) {
                landmarks = xml.isStartElement() && types.contains("landmarks");
                toc = xml.isStartElement() && types.contains("toc");
            }
            if (toc && xml.name() == QStringLiteral("li")) {
                if (xml.isStartElement()) {
                    if (index.tocAnchors.size() < maximumChapterEntries) {
                        parents.append(index.tocAnchors.size());
                        index.tocAnchors.append(ReaderSource::TocAnchor{});
                    } else
                        parents.append(-1);
                } else if (xml.isEndElement() && !parents.isEmpty())
                    parents.removeLast();
            }
            if (toc && !parents.isEmpty() && parents.last() >= 0 && xml.isStartElement()
                && xml.name() == QStringLiteral("a")) {
                const auto ref = reference(nav, xml.attributes().value("href").toString(), 0);
                auto &anchor = index.tocAnchors[parents.last()];
                anchor.path = ref.path;
                anchor.id = ref.id;
            }
            if (landmarks && xml.isStartElement() && xml.name() == QStringLiteral("a")
                && (semantics(types) || narrativeType(types)))
                refs.append(reference(nav, xml.attributes().value("href").toString(),
                                      semantics(types) | narrativeType(types)));
        }
        if (xml.hasError()) {
            index.status = ReaderSource::Boundaries::Incomplete;
            refs.clear();
            index.tocAnchors.clear();
        }
    }

    if (index.tocAnchors.isEmpty() && ncx.contains(ncxId)) {
        const auto path = ncx.value(ncxId);
        QXmlStreamReader xml(read(path));
        QVector<int> parents;
        while (!xml.atEnd()) {
            stopPoint();
            nextToken(xml);
            const auto name = xml.name().toString();
            if (xml.isStartElement() && name == "navPoint") {
                if (index.tocAnchors.size() >= maximumChapterEntries)
                    break;
                parents.append(index.tocAnchors.size());
                index.tocAnchors.append(ReaderSource::TocAnchor{});
            } else if (xml.isEndElement() && name == "navPoint" && !parents.isEmpty())
                parents.removeLast();
            else if (!parents.isEmpty() && xml.isStartElement()) {
                auto &anchor = index.tocAnchors[parents.last()];
                if (name == "content") {
                    const auto ref = reference(path, xml.attributes().value("src").toString(), 0);
                    anchor.path = ref.path;
                    anchor.id = ref.id;
                }
            }
        }
        if (xml.hasError()) {
            index.status = ReaderSource::Boundaries::Incomplete;
            index.tocAnchors.clear();
        }
    }
    // A guide, landmark or TOC link can name the original spine item or its
    // replacement. Prefer direct paths, then manifest choices, then retries.
    const auto &spine = source.selectedSpine;
    QHash<QString, int> aliases;
    if (locations != spine) {
        for (int i = 0; i < spine.size(); ++i) {
            const int previous = aliases.value(spine[i], -1);
            if (spine[i] != locations[i]
                && (previous < 0
                    || (source.retriedFallback(previous) && !source.retriedFallback(i))))
                aliases.insert(spine[i], i);
        }
        for (const auto &path : locations)
            aliases.remove(path);
    }
    const auto location = [&](const QString &path) {
        return locations.value(aliases.value(path, -1), path);
    };
    QHash<QString, QMultiHash<QString, int>> anchors;
    for (int row = 0; row < index.tocAnchors.size(); ++row) {
        auto &anchor = index.tocAnchors[row];
        anchor.path = location(anchor.path);
        if (!anchor.id.isEmpty())
            anchors[anchor.path].insert(anchor.id, row);
    }
    QHash<QString, QHash<QString, int>> references;
    for (const auto &ref : refs)
        references[location(ref.path)][ref.id] |= ref.boundary;
    QPair<QString, QString> result;
    NarrativeScan narrative;
    for (int i = 0; i < spine.size(); ++i) {
        stopPoint();
        const auto &path = locations[i];
        auto targets = references.value(path);
        const int flags = targets.take(QString());
        const bool linear = epub3 && !nonLinear.value(i);
        const auto before = narrative.offset;
        if (flags) {
            const auto position = fragment(i);
            record(result, flags, position);
            if (linear && (flags & (Start | After)))
                narrative.boundaries.insert(position, before);
        }
        const auto ids = anchors.value(path);
        if (!tocOnly && (epub3 || !targets.isEmpty())) {
            const auto bytes = read(spine[i]);
            // A namespace URI can contain character references. Include any
            // candidate prefixed type when TOC links used to force this parse.
            const bool wide = bytes.contains(char(0));
            const bool mayHaveSemantics = wide
                    || ((!ids.isEmpty() || bytes.contains("http://www.idpf.org/2007/ops"))
                        && mayHaveNamespacedType(bytes))
                    || (!ids.isEmpty() && bytes.contains("<!ENTITY"));
            if (!targets.isEmpty() || mayHaveSemantics || (flags & (Prologue | Epilogue))) {
                // A chapter or part can cancel a tentative end. Landmarks
                // and TOC fragments also need their exact nested positions.
                if (epub3 && !flags && targets.isEmpty() && ids.isEmpty() && !result.first.isEmpty()
                    && result.second.isEmpty() && !wide && repeatedBodyMatter(bytes)) {
                    index.elementOrder.insert(fragment(i) + QStringLiteral("/body[1]"), 1);
                    // Across files only adjacency matters. The full scan
                    // advances by at least one, even for an empty body.
                    ++narrative.offset;
                    continue;
                }
                FragmentAnchors found;
                scanSpineItem(found, i, bytes, targets, ids, epub3, result,
                              linear ? &narrative : nullptr, flags,
                              i + 1 < spine.size() ? fragment(i + 1) : QStringLiteral(""));
                if (narrative.offset == before)
                    ++narrative.offset;
                found.publish(index);
                continue;
            }
        }
        ++narrative.offset;
        if (!ids.isEmpty()) {
            auto &pending = index.pendingTocFragments[path];
            pending.ids = ids;
            pending.items.append(i);
        }
    }
    narrative.extend(result);
    return result;
}
} // namespace

bool EngineDocument::mainTextScanPending() const
{
    return deferOpeningScans && mainTextMarks.isEmpty() && source_ && !source_->parent
            && !source_->container.isNull() && !source_->singleDocument() && partOfBook()
            && source_->boundaries.status == ReaderSource::Boundaries::Unchecked;
}

bool EngineDocument::prepareMainTextHints(const std::function<bool()> &current)
{
    if (!current())
        return false;
    try {
        StopCheck check(current);
        mainTextHints(true);
    } catch (const KoblazeRenderCancelled &) {
        return false;
    }
    return current();
}

// Version 2 used the first available replacement, which might have no body.
// Rebuild fallback boundaries after parse recovery, keeping ordinary books intact.
static int hintVersion(const EngineDocument &book, const ReaderSource &source)
{
    return source.selectedSpine == book.spineLocationNames() ? 1 : 3;
}

QJsonObject EngineDocument::mainTextHintRecord() const
{
    if (!source_ || source_->pendingFallbacks())
        return {};
    // The last pending chapter may have confirmed its path after the scan.
    auto &index = source_->boundaries;
    if (index.record.isEmpty() && index.status == ReaderSource::Boundaries::Complete
        && !cacheFingerprint_.isEmpty() && !source_->singleDocument()) {
        // An empty pair is a complete result too. Preserve source order
        // when the main text starts and ends inside one spine item.
        const auto order = [&](const QString &position) {
            return index.elementOrder.value(ReaderSource::Boundaries::orderKey(position), -1);
        };
        index.record = qt::object({ { "version", hintVersion(*this, *source_) },
                                    { "fingerprint", QString::fromLatin1(cacheFingerprint_) },
                                    { "spine_items", spineItemCount_ },
                                    { "start", index.hints.first },
                                    { "end", index.hints.second },
                                    { "start_order", order(index.hints.first) },
                                    { "end_order", order(index.hints.second) } });
    }
    return index.record;
}

void EngineDocument::restoreMainTextHints(const QJsonObject &record)
{
    if (cacheFingerprint_.isEmpty() || source_->singleDocument() || source_->pendingFallbacks()
        || record.value("fingerprint").toString().toLatin1() != cacheFingerprint_
        || record.value("spine_items").toInt(-1) != spineItemCount_
        || record.value("version").toInt() != hintVersion(*this, *source_))
        return;
    ReaderSource::Boundaries restored;
    const auto load = [&](const char *key, QString &position) {
        const auto value = record.value(key);
        if (!value.isString())
            return false;
        position = value.toString();
        if (position.isEmpty())
            return true;
        const int item = spineItemIndex(position);
        if (item < 0 || item >= spineItemCount_)
            return false;
        const auto root = fragment(item);
        if (position != root && !position.startsWith(root + QStringLiteral("/body[1]")))
            return false;
        const int order = record.value(QString(key) + "_order").toInt(-1);
        const auto node = ReaderSource::Boundaries::orderKey(position);
        if (order < 0 && node != position)
            return false;
        if (order >= 0)
            restored.elementOrder.insert(node, order);
        return true;
    };
    if (!load("start", restored.hints.first) || !load("end", restored.hints.second))
        return;
    restored.status = ReaderSource::Boundaries::Complete;
    restored.tocPending = true;
    restored.record = record;
    source_->boundaries = std::move(restored);
    diagnostic("main-text-hints-restored", {}, false);
}

// Restoring the two source positions skips both the package and chapter scans.
// Editing a mark can still need the exact fragment of a TOC link. Read the
// navigation files then and resolve only the requested chapter.
bool EngineDocument::ensureBoundaryToc() const
{
    auto &index = source_->boundaries;
    if (!index.tocPending)
        return true;
    ReaderSource::Boundaries toc;
    toc.status = ReaderSource::Boundaries::Complete;
    detect(*source_, spineLocationNames(), nonLinearSpineItems(), toc, true);
    if (toc.status != ReaderSource::Boundaries::Complete)
        return false;
    index.tocAnchors = std::move(toc.tocAnchors);
    index.pendingTocFragments = std::move(toc.pendingTocFragments);
    index.tocPending = false;
    return true;
}

bool EngineDocument::resolveTocFragments(int item) const
{
    if (!source_ || source_->boundaries.pendingTocFragments.isEmpty())
        return true;
    const auto path = spineLocationNames().value(item);
    const auto pending = source_->boundaries.pendingTocFragments.value(path);
    if (pending.items.isEmpty())
        return true;
    const auto scan = [&] {
        const auto bytes = resource(*source_, source_->selectedSpine.value(item));
        if (bytes.isEmpty() || engineCancellationRequested())
            return false;
        FragmentAnchors found;
        QPair<QString, QString> unused;
        for (const int index : pending.items)
            scanSpineItem(found, index, bytes, {}, pending.ids, false, unused);
        if (engineCancellationRequested())
            return false;
        found.publish(source_->boundaries);
        source_->boundaries.pendingTocFragments.remove(path);
        return true;
    };
    try {
        return scan();
    } catch (const KoblazeRenderCancelled &) {
        return false;
    }
}

QString EngineDocument::chapterBoundaryPosition(const QVector<ChapterLink> &links, int index,
                                                bool *deferred) const
{
    const auto &link = links[index];
    if (source_ && !externalChapters_ && !ensureBoundaryToc()) {
        if (deferred)
            *deferred = true;
        return {};
    }
    if (!source_ || source_->boundaries.tocAnchors.isEmpty() || externalChapters_)
        return link.position;
    const int item = spineItemIndex(link.position);
    const bool unloaded = windowFirst_ >= 0 && (item < windowFirst_ || item > windowLast_);
    if (source_->boundaries.tocAnchors.size() == links.size()) {
        // A group without its own link inherits the destination of its first child.
        int target = index;
        while (source_->boundaries.tocAnchors.at(target).path.isEmpty() && target + 1 < links.size()
               && links[target + 1].depth > link.depth)
            ++target;
        const auto &anchor = source_->boundaries.tocAnchors.at(target);
        if (!anchor.path.isEmpty() && spineLocationNames().value(item) == anchor.path) {
            if (anchor.id.isEmpty())
                return link.position;
            if (!resolveTocFragments(item)) {
                if (deferred)
                    *deferred = true;
                return {};
            }
            const auto &position = source_->boundaries.tocAnchors.at(target).position;
            if (!position.isEmpty())
                return position;
        }
    }
    // A window placeholder cannot establish which fragment the publisher targeted.
    return unloaded ? QString() : link.position;
}

QPair<QString, QString> EngineDocument::mainTextHints(bool forFrame) const
{
    if (!source_ || source_->parent || source_->container.isNull())
        return {};
    if (source_->boundaries.status == ReaderSource::Boundaries::Unchecked) {
        if (forFrame && !mainTextMarks.isEmpty()) {
            const auto start = mainTextMarks.value("start").toObject().value("anchor");
            const auto end = mainTextMarks.value("end").toObject().value("anchor");
            if (start.isString() && end.isString()) {
                const auto first = start.toString();
                const auto after = end.toString();
                // Same-item ranges can depend on the publisher's anchor table. Separate
                // spine items and an explicit end of book only need their spine order.
                if (!first.isEmpty()
                    && (after.isEmpty() || spineItemIndex(first) != spineItemIndex(after))
                    && validMainTextRange(first, after))
                    return {};
            }
        }
        ReaderSource::Boundaries index;
        index.status = ReaderSource::Boundaries::Complete;
        DiagnosticOperation scan("main-text-scan");
        index.hints = detect(*source_, spineLocationNames(), nonLinearSpineItems(), index);
        // A cancelled scan must leave the source unchecked for the next idle job.
        if (engineCancellationRequested())
            return {};
        source_->boundaries = std::move(index);
    }
    return source_->boundaries.hints;
}
} // namespace kobalt
