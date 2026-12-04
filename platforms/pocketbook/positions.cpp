#include "positions.h"
#include "passage.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/chapter_xml.h"
#include <epubfmt.h>
#include <lvdocview.h>

namespace kobalt::pocketbook {
namespace {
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

struct PassageCache
{
    QByteArray opf;
    QString opfPath, path, packagePath;
    QVector<PassageStep> packageSteps;
    chapterxml::Source source;
};

class PocketBookPositionCodec
{
public:
    static QString resolvePassage(const Engine &other, const QString &location, bool chapterOnly)
    {
        if (qstrcmp(other.name(), "crengine") != 0)
            return {};
        const auto &engine = static_cast<const EngineDocument &>(other);
        if (!engine.engine_)
            return {};
        const auto passage = Passage::parse(location);
        if (passage.package.isEmpty())
            return {};
        auto *doc = engine.engine_->getDocument();
        if (!engine.pocketbookPositions_) {
            const auto container = doc->getContainer();
            if (container.isNull())
                return {};
            const auto path = EpubGetRootFilePath(container);
            auto stream = container->OpenStream(path.c_str(), LVOM_READ);
            if (stream.isNull() || stream->GetSize() > 2 * 1024 * 1024)
                return {};
            auto cache = std::make_shared<PassageCache>();
            cache->opf.resize(int(stream->GetSize()));
            lvsize_t read = 0;
            if (stream->Read(cache->opf.data(), cache->opf.size(), &read) != LVERR_OK
                || read != lvsize_t(cache->opf.size()))
                return {};
            cache->opfPath = string(path);
            engine.pocketbookPositions_ = std::move(cache);
        }
        auto &cache = *engine.pocketbookPositions_;
        if (passage.package != cache.packageSteps) {
            cache.packagePath = passage.chapter(cache.opf, cache.opfPath);
            cache.packageSteps = passage.package;
        }
        const auto &path = cache.packagePath;
        const auto items = engine.spineItems();
        const int index = items.indexOf(path);
        if (path.isEmpty() || index < 0 || items.lastIndexOf(path) != index)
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

    static QString decode(const Engine &engine, const QString &location, QString *)
    {
        return resolvePassage(engine, location, false);
    }

    static QString encode(const Engine &other, QString *)
    {
        if (qstrcmp(other.name(), "crengine") != 0)
            return {};
        const auto &engine = static_cast<const EngineDocument &>(other);
        if (!engine.engine_)
            return {};
        auto pointer = engine.engine_->getDocument()->createXPointer(
                Utf8ToUnicode(engine.anchor_.toUtf8().constData()));
        if (pointer.isNull())
            return {};
        const auto cfi = string(ldomEPubCFI(pointer).toString());
        const auto location = QStringLiteral("pbr:/webkit?##") + cfi;
        // A synthetic element, changed XML text or nonstandard OPF layout
        // can produce a plausible CFI for a different passage.
        const auto anchor = decode(other, location, nullptr);
        if (anchor.isEmpty() || anchor != string(pointer.toString()))
            return {};
        return location;
    }
};

PositionCodec positionCodec()
{
    return { PocketBookPositionCodec::decode, PocketBookPositionCodec::encode,
             [](const QString &) { return QString(); },
             [](const Engine &engine, const QString &location) {
                 return PocketBookPositionCodec::resolvePassage(engine, location, true);
             } };
}
} // namespace kobalt::pocketbook
