#include "chapter_xml.h"
#include "column_view.h"
#include "engine_document.h"
#include <epubfmt.h>
#include <lvdocview.h>
#include <QDir>
#include <QHash>
#include <QUrl>
#include <QXmlStreamReader>

namespace kobalt {
namespace {
// Even steps select elements. An odd final step selects a text chunk.
struct PassageStep
{
    int index;
    QString id;

    bool operator==(const PassageStep &other) const
    {
        return index == other.index && id == other.id;
    }
};

struct Passage
{
    QVector<PassageStep> package, content;
    int offset = -1;
    static Passage parse(const QString &location);
    QString chapter(const QByteArray &opf, const QString &opfPath) const;
};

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

Passage Passage::parse(const QString &location)
{
    const QString prefix = QStringLiteral("epubcfi(");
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
            && package[1].index == step) {
            const auto reference = attributes.value("idref");
            const auto id = attributes.value("id");
            // Some readers use the manifest ID when the itemref has no ID.
            if (package[1].id.isEmpty() || (id.isEmpty() ? reference : id) == package[1].id)
                idref = reference.toString();
        }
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

QString string(const lString32 &value)
{
    return QString::fromUtf8(UnicodeToUtf8(value).c_str());
}

ldomXPointer resolve(const Passage &passage, const chapterxml::Source &source, ldomNode *fragment)
{
    int sourceNode = source.root;
    auto *node = fragment;
    for (int i = 0; i < passage.content.size(); ++i) {
        const auto &step = passage.content[i];
        const auto &children = source.nodes[sourceNode].children;
        int elements = 0, selected = -1;
        QString chunk;
        for (const int child : children) {
            const auto &entry = source.nodes[child];
            if (entry.element) {
                if (++elements * 2 == step.index)
                    selected = child;
            } else if (entry.text && elements * 2 + 1 == step.index) {
                selected = child;
                chunk += source.textOf(child);
            }
        }
        if (selected < 0)
            return {};
        const auto &entry = source.nodes[selected];
        if (!step.id.isEmpty() && entry.id != step.id)
            return {};
        if (i == 0) {
            // Blaze retains the XHTML body and drops the head.
            if (selected != source.body())
                return {};
            node = node->getUnboxedFirstChild(true);
            while (node && !node->isNodeName("body"))
                node = node->getUnboxedNextSibling(true);
        } else if (entry.element) {
            node = node->getUnboxedFirstChild(true);
            for (int n = 2; node && n < step.index; n += 2)
                node = node->getUnboxedNextSibling(true);
        } else {
            QString engineText;
            ldomXPointer pointer;
            const int offset = qMax(0, passage.offset);
            int preceding = 0;
            for (auto *child = node->getUnboxedFirstChild(); child;
                 child = child->getUnboxedNextSibling()) {
                if (child->isElement()) {
                    if (2 * ++preceding > step.index)
                        break;
                } else if (child->isText() && 2 * preceding + 1 == step.index) {
                    const auto text = string(child->getText());
                    const int local = offset - engineText.size();
                    if (local >= 0 && local <= text.size()
                        && !(local < text.size() && text.at(local).isLowSurrogate()))
                        pointer = ldomXPointer(child, text.left(local).toUcs4().size());
                    engineText += text;
                }
            }
            return engineText == chunk ? pointer : ldomXPointer();
        }
        if (!node || string(node->getNodeName()) != entry.name)
            return {};
        const auto internal = string(node->getAttributeValue("id"));
        const auto prefix = string(fragment->getAttributeValue("id")) + "_ ";
        if ((internal.startsWith(prefix) ? internal.mid(prefix.size()) : internal) != entry.id)
            return {};
        sourceNode = selected;
    }
    return ldomXPointer(node, -1);
}
} // namespace

struct EpubCfiCache
{
    QByteArray opf;
    QString opfPath, path, packagePath;
    QVector<PassageStep> packageSteps;
    chapterxml::Source source;
};

// CREngine can generate a plausible CFI for normalized text or a synthetic node.
// Export it only if the original EPUB resolves it to the same engine position.
QString EngineDocument::currentEpubCfi(const QString &path) const
{
    if (!engine_)
        return {};
    auto pointer =
            engine_->getDocument()->createXPointer(Utf8ToUnicode(anchor_.toUtf8().constData()));
    if (pointer.isNull())
        return {};
    const auto cfi = string(ldomEPubCFI(pointer).toString());
    return epubCfiAnchor(cfi, path, false) == string(pointer.toString()) ? cfi : QString();
}

QString EngineDocument::epubCfiAnchor(const QString &cfi, const QString &expectedPath,
                                      bool chapterOnly) const
{
    if (!engine_)
        return {};
    const auto passage = Passage::parse(cfi);
    if (passage.package.isEmpty())
        return {};
    auto *doc = engine_->getDocument();
    if (!epubCfi_) {
        const auto container = doc->getContainer();
        if (container.isNull())
            return {};
        const auto path = EpubGetRootFilePath(container);
        auto stream = container->OpenStream(path.c_str(), LVOM_READ);
        if (stream.isNull() || stream->GetSize() > 2 * 1024 * 1024)
            return {};
        auto cache = std::make_shared<EpubCfiCache>();
        cache->opf.resize(int(stream->GetSize()));
        lvsize_t read = 0;
        if (stream->Read(cache->opf.data(), cache->opf.size(), &read) != LVERR_OK
            || read != lvsize_t(cache->opf.size()))
            return {};
        cache->opfPath = string(path);
        epubCfi_ = std::move(cache);
    }
    auto &cache = *epubCfi_;
    if (passage.package != cache.packageSteps) {
        cache.packagePath = passage.chapter(cache.opf, cache.opfPath);
        cache.packageSteps = passage.package;
    }
    const auto &path = cache.packagePath;
    const auto items = spineItems();
    const int index = items.indexOf(path);
    if (path.isEmpty() || (!expectedPath.isEmpty() && path != expectedPath) || index < 0
        || items.lastIndexOf(path) != index)
        return {};
    const auto xpath = QString("/body/DocFragment[%1]").arg(index + 1);
    auto *fragment = doc->nodeFromXPath(Utf8ToUnicode(xpath.toUtf8().constData()).c_str());
    if (!fragment || string(fragment->getAttributeValue("Source")) != path)
        return {};
    if (chapterOnly)
        return xpath;
    if (cache.path != path) {
        cache.path.clear();
        if (!chapterxml::readSource(doc, path, cache.source))
            return {};
        cache.path = path;
    }
    auto pointer = resolve(passage, cache.source, fragment);
    return pointer.isNull() ? QString() : string(pointer.toString());
}
} // namespace kobalt
