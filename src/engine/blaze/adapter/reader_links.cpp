#include "column_view.h"
#include "stop_point.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "engine_document.h"
#include "reader_links.h"
#include "reader_source.h"
#include "engine/engine_activity.h"
#include <lvdocview.h>
#include <fb2def.h>
#include <algorithm>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QXmlStreamReader>

namespace kobalt {
const lString32 &publisherClasses(ldomNode *node)
{
    // A KePub can wrap every sentence. Skip the regex and token checks only
    // for the marker by itself. A second class may still identify a note.
    const auto &classes = node->getAttributeValue(attr_class);
    return classes == U"koboSpan" ? lString32::empty_str : classes;
}

void EngineDocument::markKoboLinkDecorations()
{
    auto *document = engine_->getDocument();
    const auto attribute = document->getAttrNameIndex("data-kobalt-kobo-link");
    QVector<ldomNode *> pending{ document->getRootNode() };
    while (!pending.isEmpty()) {
        stopPoint();
        auto *node = pending.takeLast();
        if (!node || !node->isElement())
            continue;
        if (node->hasAttribute(attribute))
            node->setAttributeValue(0, attribute, U"");
        if (node->getNodeId() == el_a && !node->getAttributeValue(attr_href).empty()) {
            bool wrapped = false, otherContent = false;
            for (int i = 0; i < node->getChildCount(); ++i) {
                auto *child = node->getChildNode(i);
                if (child->isText()) {
                    otherContent |= !QString::fromUtf8(UnicodeToUtf8(child->getText()).c_str())
                                             .trimmed()
                                             .isEmpty();
                } else if (!child->isNodeName("se-span")) {
                    otherContent = true;
                } else {
                    static const QRegularExpression space(QStringLiteral("\\s+"));
                    const auto classes =
                            QString::fromUtf8(
                                    UnicodeToUtf8(child->getAttributeValue(attr_class)).c_str())
                                    .split(space, qt::skipEmptyParts);
                    const bool wrapper = classes.contains("kobo-link");
                    wrapped |= wrapper;
                    otherContent |= !wrapper;
                }
            }
            // Decorations propagate from the anchor through inline children.
            // Mark the anchor only when wrappers cover all its visible content.
            // This changes the in-memory DOM, never the publication bytes.
            if (wrapped && !otherContent)
                node->setAttributeValue(0, attribute, U"1");
        }
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            pending.append(node->getChildNode(i));
    }
}

namespace {
constexpr int noteNodeLimit = 8192;
constexpr int noteDepthLimit = 64;
constexpr int noteHtmlLimit = 128 * 1024;
constexpr int inferredNoteTextLimit = 10000;

QString text(const lString32 &value)
{
    return QString::fromUtf8(UnicodeToUtf8(value).c_str());
}

lString32 domText(const QString &value)
{
    return Utf8ToUnicode(value.toUtf8().constData());
}

bool popupNoteMarker(const QXmlStreamAttribute &attribute);

using Target = ReaderSource::LinkTarget;

void rememberTarget(ReaderSource &source, const QString &target, Target kind)
{
    if (source.linkTargets.size() >= ReaderSource::maxLinkTargets
        && !source.linkTargets.contains(target))
        source.linkTargets.clear();
    source.linkTargets.insert(target, kind);
}

// The XML scan can rule out note hints, but only the engine can apply the
// cascade. Keep this check bounded and let the engine handle imports.
bool mayStyleNotes(const QString &css)
{
    return css.contains("-cr-hint", Qt::CaseInsensitive)
            || css.contains("@import", Qt::CaseInsensitive);
}

bool sheetMayStyleNotes(ReaderSource &source, const QString &path, const QString &href)
{
    QUrl base;
    base.setPath(path);
    const auto url = base.resolved(QUrl(href));
    if (!url.isRelative() || !url.host().isEmpty() || url.path().isEmpty())
        return false;
    const auto name = url.path();
    if (const auto *known = source.noteStyles.object(name))
        return *known;
    stopPoint();
    auto stream = source.container->OpenStream(domText(name).c_str(), LVOM_READ);
    if (stream.isNull() || stream->GetSize() > 256 * 1024)
        return true;
    QByteArray bytes(int(stream->GetSize()), '\0');
    lvsize_t count = 0;
    if (stream->Read(bytes.data(), bytes.size(), &count) != LVERR_OK
        || count != lvsize_t(bytes.size()))
        return true;
    const bool possible = mayStyleNotes(QString::fromUtf8(bytes));
    source.noteStyles.insert(name, new bool(possible));
    return possible;
}

// An interrupted or unavailable source leaves the target unknown.
// A non-preview lookup can read the target marker without opening a chapter view.
ReaderSource::LinkTarget linkTargetKind(ReaderSource &source, const QString &path,
                                        const QString &id, const QString &target,
                                        const std::function<bool()> &interrupted)
{
    const auto known = source.linkTargets.constFind(target);
    if (known != source.linkTargets.cend())
        return known.value();
    if (source.container.isNull() || path.isEmpty())
        return Target::Unknown;
    auto stream = source.container->OpenStream(domText(path).c_str(), LVOM_READ);
    if (stream.isNull())
        return Target::Unknown;
    QXmlStreamReader xml;
    QVector<Target> noteParents;
    bool inStyle = false, styled = false;
    constexpr int nearbyLimit = 512, maxNearbyIdLength = 128;
    constexpr int chunkSize = 16384;
    const QString prefix = target.left(target.size() - id.size());
    // Only publish these when the scan succeeds. A missing chunk or interruption can retry.
    const int room = nearbyLimit - source.linkTargets.size();
    QHash<QString, Target> encountered;
    const auto remember = [&](Target kind) {
        for (auto it = encountered.constBegin(); it != encountered.constEnd(); ++it)
            source.linkTargets.insert(it.key(), it.value());
        rememberTarget(source, target, kind);
        return kind;
    };
    const lvsize_t total = stream->GetSize();
    lvsize_t received = 0;
    Target match = Target::Unknown;
    const auto incomplete = [&] {
        if (match != Target::Unknown)
            rememberTarget(source, target, match);
        return match;
    };
    while (received < total) {
        engineActivity().checkpoint();
        stopPoint();
        if (interrupted && interrupted())
            return incomplete();
        QByteArray chunk;
        chunk.resize(int(qMin<lvsize_t>(chunkSize, total - received)));
        lvsize_t count = 0;
        if (stream->Read(chunk.data(), chunk.size(), &count) != LVERR_OK || !count)
            return incomplete();
        received += count;
        chunk.resize(int(count));
        xml.addData(chunk);
        while (!xml.atEnd()) {
            stopPoint();
            xml.readNext();
            if (xml.isEndElement() && !noteParents.isEmpty()) {
                noteParents.removeLast();
                if (xml.name() == QLatin1String("style"))
                    inStyle = false;
            }
            if (inStyle && xml.isCharacters() && !styled)
                styled = mayStyleNotes(xml.text().toString());
            if (!xml.isStartElement())
                continue;
            const auto attributes = xml.attributes();
            if (xml.name() == QLatin1String("style"))
                inStyle = true;
            if (!styled && xml.name() == QLatin1String("link")
                && attributes.value("rel").toString().compare("stylesheet", Qt::CaseInsensitive)
                        == 0)
                styled = sheetMayStyleNotes(source, path, attributes.value("href").toString());
            auto kind = noteParents.isEmpty() ? Target::Passage : noteParents.last();
            if (std::any_of(attributes.cbegin(), attributes.cend(), popupNoteMarker))
                kind = Target::Footnote;
            else if (kind == Target::Passage
                     && (styled || mayStyleNotes(attributes.value("style").toString())))
                kind = Target::Styled;
            noteParents.append(kind);
            for (const auto &attribute : attributes) {
                if (attribute.name() != QLatin1String("id")
                    && !(xml.name() == QLatin1String("a")
                         && attribute.name() == QLatin1String("name")))
                    continue;
                if (match == Target::Unknown && attribute.value() == id) {
                    // Early targets cost no extra XML tokens. For a deeper target, finish
                    // this chunk so the next note can reuse its ID without another scan.
                    if (received <= chunkSize || encountered.size() >= room)
                        return remember(kind);
                    match = kind;
                }
                if (encountered.size() < room && !attribute.value().isEmpty()
                    && attribute.value().size() <= maxNearbyIdLength) {
                    const QString key = prefix + attribute.value().toString();
                    if (!source.linkTargets.contains(key) && !encountered.contains(key))
                        encountered.insert(key, kind);
                }
            }
        }
        if (match != Target::Unknown)
            return remember(match);
        if (xml.hasError() && xml.error() != QXmlStreamReader::PrematureEndOfDocumentError)
            return incomplete();
    }
    if (xml.hasError())
        return incomplete();
    return remember(match == Target::Unknown ? Target::Missing : match);
}

lString32 attributeOf(ldomNode *node, const char *name, bool anyNamespace = false)
{
    return anyNamespace
            ? node->getAttributeValue(LXML_NS_ANY,
                                      node->getDocument()->getAttrNameIndex(
                                              domText(QString::fromLatin1(name)).c_str()))
            : node->getAttributeValue(name);
}

// One of the words of an attribute, separated by white space. Most elements
// have no such attribute: those need no split.
bool hasToken(const lString32 &attribute, const char *value)
{
    if (attribute.empty())
        return false;
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return text(attribute)
            .split(space, kobalt::qt::skipEmptyParts)
            .contains(QString::fromLatin1(value), Qt::CaseInsensitive);
}

bool token(ldomNode *node, const char *name, const char *value, bool anyNamespace = false)
{
    return hasToken(attributeOf(node, name, anyNamespace), value);
}

bool semanticNote(ldomNode *node)
{
    const auto &type = node->getAttributeValue(attr_type);
    for (const auto *value : { "footnote", "endnote", "note", "rearnote" })
        if (hasToken(type, value))
            return true;
    const auto &role = node->getAttributeValue(attr_role);
    for (const auto *value : { "doc-footnote", "doc-endnote", "doc-note", "doc-rearnote" })
        if (hasToken(role, value))
            return true;
    return false;
}

// A class can style several paragraphs of one note. An EPUB type or role
// identifies the complete note, even when it is just one paragraph.
enum class NoteMarkup { None, Container, FootnoteParagraph, EndnoteParagraph };

NoteMarkup noteMarkup(ldomNode *node, bool includeInDesign = false)
{
    if (semanticNote(node))
        return NoteMarkup::Container;
    const auto &classes = publisherClasses(node);
    if (classes.empty())
        return NoteMarkup::None;
    // All supported note classes contain "note". Skip tokenization only
    // when the entire class list is ASCII and cannot contain that word.
    bool possible = false;
    for (int i = 0; i < classes.length(); ++i) {
        if (classes[i] >= 128
            || (i >= 3 && (classes[i] | 32) == 'e' && (classes[i - 1] | 32) == 't'
                && (classes[i - 2] | 32) == 'o' && (classes[i - 3] | 32) == 'n')) {
            possible = true;
            break;
        }
    }
    if (!possible)
        return NoteMarkup::None;
    // Split once: the body size measurement asks this of every element.
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const auto words = text(classes).split(space, kobalt::qt::skipEmptyParts);
    const auto has = [&words](const char *value) {
        return words.contains(QString::fromLatin1(value), Qt::CaseInsensitive);
    };
    if (has("footnote"))
        return node->isNodeName("p") ? NoteMarkup::FootnoteParagraph : NoteMarkup::Container;
    if (has("endnote"))
        return node->isNodeName("p") ? NoteMarkup::EndnoteParagraph : NoteMarkup::Container;
    if (includeInDesign && (has("_idFootnote") || has("_idFootnotes")))
        return NoteMarkup::Container;
    return NoteMarkup::None;
}

enum class NoteMatch { Unmarked, Explicit, Passage };

LinkKind remoteKind(NoteMatch reference, Target target)
{
    if (target == Target::Missing)
        return LinkKind::Unavailable;
    return reference == NoteMatch::Explicit
                    || (reference == NoteMatch::Unmarked && target == Target::Footnote)
            ? LinkKind::Footnote
            : LinkKind::Passage;
}

NoteMatch noteReference(ldomNode *node)
{
    const auto style = node->getStyle();
    if (!style.isNull()) {
        if (STYLE_HAS_CR_HINT(style, NOTEREF)) {
            return NoteMatch::Explicit;
        }
        if (STYLE_HAS_CR_HINT(style, NOTEREF_IGNORE)) {
            return NoteMatch::Passage;
        }
    }
    if (node->isNodeName("noteref") || token(node, "type", "noteref", true)
        || token(node, "role", "doc-noteref") || token(node, "rel", "footnote")
        || token(node, "type", "note")) {
        return NoteMatch::Explicit;
    }
    if (token(node, "type", "link", true) || token(node, "role", "doc-link")) {
        return NoteMatch::Passage;
    }
    return NoteMatch::Unmarked;
}

bool heading(ldomNode *node)
{
    const auto name = node->getNodeName();
    return name.length() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
}

// The same reference shapes as KOReader's normal popup detector. This is an
// independent implementation; the upstream rules and revision are in development.md.
bool noteMarker(const lString32 &label)
{
    int digits = 0, letters = 0, romans = 0;
    for (int i = 0; i < label.length(); ++i) {
        const auto c = label[i];
        if (lStr_isWordSeparator(c)) {
            continue;
        }
        const auto properties = lGetCharProps(c);
        if (properties & CH_PROP_DIGIT) {
            ++digits;
        } else if (properties & CH_PROP_ALPHA) {
            ++letters;
            if (c == 'i' || c == 'v' || c == 'x' || c == 'l' || c == 'c' || c == 'd' || c == 'm'
                || c == 'I' || c == 'V' || c == 'X' || c == 'L' || c == 'C' || c == 'D'
                || c == 'M') {
                ++romans;
            }
        } else {
            return false;
        }
    }
    return (digits >= 1 && digits <= 3 && letters == 0)
            || (letters >= 1 && letters <= 2 && digits <= 2)
            || (romans >= 1 && romans <= 10 && romans == letters && digits == 0);
}

// Read only enough text to compare the link with its containing paragraph.
// A traversal that reaches the node or depth limit cannot establish a match.
bool plainText(ldomNode *node, lString32 &value, int limit, int &visited, int depth = 0,
               bool replaceImages = false)
{
    engineActivity().checkpoint();
    if (++visited > noteNodeLimit || depth > noteDepthLimit) {
        visited = noteNodeLimit + 1;
        return false;
    }
    if (node->isText()) {
        const auto part = node->getText();
        if (part.length() > limit - value.length()) {
            return false;
        }
        value += part;
        return true;
    }
    if (replaceImages && (node->isNodeName("img") || node->isNodeName("svg"))) {
        if (value.length() == limit) {
            return false;
        }
        value += U"Z";
        return true;
    }
    for (int i = 0; i < node->getChildCount(); ++i) {
        if (!plainText(node->getChildNode(i), value, limit, visited, depth + 1, replaceImages)) {
            return false;
        }
    }
    return true;
}

bool shiftedReference(ldomNode *source, ldomNode *block)
{
    auto *parent = source->getParentNode();
    for (int i = 0; parent && i < 2; ++i, parent = parent->getParentNode()) {
        if (parent->isNodeName("sup") || parent->isNodeName("sub")) {
            return true;
        }
    }
    bool onlySupSub = false;
    for (int i = 0; i < source->getChildCount(); ++i) {
        auto *child = source->getChildNode(i);
        if (child->isText() && child->getText().trim().empty()) {
            continue;
        }
        if (!child->isNodeName("sup") && !child->isNodeName("sub")) {
            onlySupSub = false;
            break;
        }
        onlySupSub = true;
    }
    if (onlySupSub) {
        return true;
    }
    ldomXPointerEx current(source, 0), end(source, 0);
    end.lastInnerTextNode(true);
    int visited = 0;
    bool seen = false;
    while (current.nextText() && current.compare(end) <= 0) {
        engineActivity().checkpoint();
        if (++visited > noteNodeLimit) {
            return false;
        }
        if (current.getNode()->getText().trim().empty()) {
            continue;
        }
        seen = true;
        bool shifted = false;
        int ancestors = 0;
        for (auto *node = current.getNode()->getParentNode(); node; node = node->getParentNode()) {
            engineActivity().checkpoint();
            if (++ancestors > noteDepthLimit) {
                return false;
            }
            const auto style = node->getStyle();
            if (!style.isNull()) {
                const auto alignment = style->vertical_align;
                shifted = alignment.type == css_val_unspecified
                        ? alignment.value != css_va_inherit && alignment.value != css_va_baseline
                        : alignment.value != 0;
                if (shifted) {
                    break;
                }
            }
            if (node == block) {
                break;
            }
        }
        if (!shifted) {
            return false;
        }
    }
    return seen;
}

bool chapterTarget(LVTocItem *root, ldomNode *target)
{
    auto *item = root;
    int visited = 0;
    while (item) {
        engineActivity().checkpoint();
        if (++visited > noteNodeLimit || item->getXPointer().getNode() == target) {
            return true;
        }
        if (item->getChildCount()) {
            item = item->getChild(0);
            continue;
        }
        while (item && item != root && item->getIndex() + 1 == item->getParent()->getChildCount()) {
            item = item->getParent();
        }
        if (!item || item == root) {
            break;
        }
        item = item->getParent()->getChild(item->getIndex() + 1);
    }
    return false;
}

// Without a target, decide whether a tap needs the destination chapter.
// Once it is loaded, check the label of an unmarked symbol against the note.
bool noteLikeReference(ldomNode *source, bool moreFootnotes, ldomNode *target = nullptr)
{
    const ldomXPointerEx reference(source, 0);
    lString32 label, paragraph;
    int visited = 0;
    if (!plainText(source, label, inferredNoteTextLimit, visited)) {
        return false;
    }
    const auto marker = text(label).trimmed();
    const bool hasText = !marker.isEmpty();
    if (!hasText) {
        // Some books use an image for a reference. It supplies content for
        // the paragraph check, but needs superscript/subscript evidence.
        label.clear();
        visited = 0;
        if (!plainText(source, label, inferredNoteTextLimit, visited, 0, true)
            || text(label).trimmed().isEmpty()) {
            return false;
        }
    }
    auto *block = reference.getFinalNode();
    if (block) {
        visited = 0;
        const bool complete = plainText(block, paragraph, label.length(), visited, 0, !hasText);
        if (visited > noteNodeLimit || (complete && paragraph == label)) {
            return false;
        }
    }
    // An inline word can point to an index entry or a glossary definition.
    // Keep the content and whole-paragraph checks above in both modes.
    if ((hasText && (moreFootnotes || noteMarker(label))) || shiftedReference(source, block))
        return true;

    // Plain symbols can also be ordinary links. Some books repeat the
    // symbol at the start of the note without linking back to the text.
    if (marker.size() != 1 || !QStringLiteral("*†‡").contains(marker.at(0)))
        return false;
    if (!target)
        return true;
    lString32 body;
    visited = 0;
    if (!plainText(target, body, inferredNoteTextLimit, visited))
        return false;
    const auto note = text(body).trimmed();
    if (note.size() < 3 || !note.startsWith(marker) || !note.at(1).isSpace())
        return false;
    // A row of spaced asterisks is a divider.
    return std::any_of(note.cbegin() + 2, note.cend(),
                       [symbol = marker.at(0)](QChar c) { return !c.isSpace() && c != symbol; });
}

bool inferredNote(ldomNode *source, ldomNode *target, LVTocItem *toc, bool moreFootnotes)
{
    const ldomXPointerEx reference(source, 0), destination(target, 0);
    if (target->isNodeName("DocFragment") || target->isNodeName("body")
        || target->isNodeName("html") || (!moreFootnotes && reference.compare(destination) > 0)
        || (moreFootnotes
            && (source == target || token(source, "role", "doc-backlink")
                || noteReference(target) == NoteMatch::Explicit))) {
        return false;
    }
    // Check the reference first, so that a word or a chapter title needs no
    // TOC or target-subtree scan.
    if (!noteLikeReference(source, moreFootnotes, target) || chapterTarget(toc, target)) {
        return false;
    }
    int ancestors = 0;
    for (auto *parent = target; parent; parent = parent->getParentNode()) {
        engineActivity().checkpoint();
        if (++ancestors > noteDepthLimit) {
            return false;
        }
        if (heading(parent)) {
            return false;
        }
    }
    ldomXPointerEx current(target, 0), end(target, 0);
    end.lastInnerNode();
    int visited = 0;
    do {
        engineActivity().checkpoint();
        if (++visited > noteNodeLimit || heading(current.getNode())) {
            return false;
        }
    } while (current.nextElement() && current.compare(end) <= 0);
    return true;
}

bool pageBreak(css_page_break_t value)
{
    return value == css_pb_always || value == css_pb_left || value == css_pb_right;
}

bool noteBoundaryId(ldomNode *node)
{
    const auto id = node->getAttributeValue("id");
    if (id.empty())
        return false;
    // KePub marks individual sentences. Blaze can prefix their IDs with the spine item.
    if (!node->isNodeName("span") || !token(node, "class", "koboSpan"))
        return true;
    static const QRegularExpression sentence(
            QStringLiteral("^(?:_doc_fragment_[0-9]+_ )?kobo\\.[0-9]+\\.[0-9]+$"));
    return !sentence.match(text(id)).hasMatch();
}

// A block that starts another note or a new section.
bool endsNote(ldomNode *node, int &visited, bool &atStart, int depth = 0, bool descendants = true,
              NoteMarkup continuation = NoteMarkup::None)
{
    engineActivity().checkpoint();
    if (++visited > noteNodeLimit || depth > noteDepthLimit) {
        visited = noteNodeLimit + 1;
        return true;
    }
    const auto tag = text(node->getNodeName()).toLower();
    if (tag == "section" || tag == "aside" || tag == "hr"
        || (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6')
        || noteBoundaryId(node)
        || (node->isNodeName("a")
            && (!node->getAttributeValue("name").empty()
                || (atStart && token(node, "role", "doc-backlink"))))) {
        return true;
    }
    const auto markup = noteMarkup(node);
    if (markup != NoteMarkup::None && markup != continuation)
        return true;
    const auto style = node->getStyle();
    if (!style.isNull() && pageBreak(style->page_break_before)) {
        return true;
    }
    for (int i = 0; descendants && i < node->getChildCount(); ++i) {
        auto *child = node->getChildNode(i);
        // A backlink after the paragraph text belongs to this note.
        if (atStart && child->isText() && !child->getText().trim().empty())
            atStart = false;
        if (child->isElement() && endsNote(child, visited, atStart, depth + 1)) {
            return true;
        }
    }
    return false;
}

// markPageNotes records Gutenberg boundaries even when page notes are off.
bool labeledNote(ldomNode *node)
{
    return node->isNodeName("p") && node->getAttributeValue("data-kobalt-page-note") == U"start";
}

QVector<ldomNode *> noteParts(ldomNode *target, NoteMarkup markup, ldomNode *sourceBlock)
{
    auto *note = target;
    if (markup == NoteMarkup::None) {
        auto *block = ldomXPointerEx(target, 0).getFinalNode();
        if (block) {
            note = block;
        }
    }
    if (note == sourceBlock)
        return {};
    QVector<ldomNode *> parts;
    if (!note->isNodeName("body") && !note->isNodeName("DocFragment")
        && !note->isNodeName("html")) {
        parts.append(note);
    }
    if (markup == NoteMarkup::Container && labeledNote(note)) {
        auto *group = note->getParentNode();
        const int start = note->getNodeIndex();
        for (int i = start + 1; i < group->getChildCount(); ++i) {
            engineActivity().checkpoint();
            if (i - start >= noteNodeLimit)
                return {};
            auto *next = group->getChildNode(i);
            if (labeledNote(next))
                break;
            parts.append(next);
        }
        return parts;
    }
    // Hidden paragraphs have no final layout node, but still have preview text.
    if (markup == NoteMarkup::Container
        || (markup == NoteMarkup::None && note->getChildCount()
            && !ldomXPointerEx(note, 0).isFinalNode())) {
        return parts;
    }
    const bool styledParagraph = markup != NoteMarkup::None;
    ldomXPointerEx current(note, 0);
    const auto style = note->getStyle();
    if ((!style.isNull() && pageBreak(style->page_break_after)) || !current.nextOuterElement()) {
        return parts;
    }
    int visited = 0;
    ldomXPointerEx stop;
    do {
        engineActivity().checkpoint();
        auto *node = current.getNode();
        if (++visited > noteNodeLimit) {
            return {};
        }
        if (node == sourceBlock || (!stop.isNull() && current.compare(stop) >= 0)
            || node->isNodeName("DocFragment") || node->isNodeName("body")) {
            break;
        }
        // A styled paragraph can continue in its siblings, but never in the
        // next list item or outside the section that contains it.
        if (styledParagraph
            && (!node->isNodeName("p") || node->getUnboxedParent() != note->getUnboxedParent()))
            break;
        // Inspect a block before adding it, so an ID inside it starts the next
        // note. Plain wrappers can contain further paragraphs of this note.
        const bool block = styledParagraph || current.isFinalNode();
        bool atStart = true;
        if (endsNote(node, visited, atStart, 0, block, markup)) {
            if (visited > noteNodeLimit) {
                return {};
            }
            break;
        }
        if (block) {
            parts.append(node);
            const auto nextStyle = node->getStyle();
            if ((!nextStyle.isNull() && pageBreak(nextStyle->page_break_after))
                || !current.nextOuterElement()) {
                break;
            }
        } else {
            const auto wrapperStyle = node->getStyle();
            if (!wrapperStyle.isNull() && pageBreak(wrapperStyle->page_break_after)) {
                auto after = current;
                if (after.nextOuterElement() && (stop.isNull() || after.compare(stop) < 0)) {
                    stop = after;
                }
            }
            if (!current.nextElement()) {
                break;
            }
        }
    } while (true);
    return parts;
}

struct NoteBudget
{
    int nodes = 0, characters = 0;
    int textLimit = noteHtmlLimit;
    bool hasText = false;
    ldomNode *stopBefore = nullptr;
    bool stopped = false;
};

// Copy note text and basic structure only. Publisher styles, scripts and
// resources must not reach the popup's QTextDocument or start external I/O.
bool noteHtml(ldomNode *node, QString &html, NoteBudget &budget, int depth = 0)
{
    engineActivity().checkpoint();
    // The target can wrap both the definition and the paragraph that links to it.
    // Close the enclosing tags without copying any later siblings.
    if (node && node == budget.stopBefore) {
        budget.stopped = true;
        return true;
    }
    if (!node || ++budget.nodes > noteNodeLimit || depth > noteDepthLimit
        || html.size() > noteHtmlLimit) {
        return false;
    }
    if (node->isText()) {
        const auto value = node->getText();
        if (value.length() > budget.textLimit - budget.characters) {
            return false;
        }
        budget.characters += value.length();
        budget.hasText |= !text(value).trimmed().isEmpty();
        html += text(value).toHtmlEscaped();
        return html.size() <= noteHtmlLimit;
    }
    const auto tag = text(node->getNodeName()).toLower();
    if (tag == "script" || tag == "style" || tag == "head")
        return true;
    if (tag == "img" || tag == "svg") {
        const auto alt = text(node->getAttributeValue("alt")).left(1024);
        html += "["
                + (alt.isEmpty() ? strings::get("common.image").toHtmlEscaped()
                                 : alt.toHtmlEscaped())
                + "]";
        return html.size() <= noteHtmlLimit;
    }
    static const QSet<QString> allowed{ "p",     "div",   "span", "b",   "strong",     "i",
                                        "em",    "u",     "s",    "sub", "sup",        "br",
                                        "hr",    "ul",    "ol",   "li",  "blockquote", "pre",
                                        "code",  "table", "tr",   "td",  "th",         "thead",
                                        "tbody", "tfoot", "dl",   "dt",  "dd" };
    const auto output = allowed.contains(tag) ? tag
            : tag == "aside" || tag == "section"
                    || (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6')
            ? QStringLiteral("div")
            : QString();
    if (!output.isEmpty())
        html += "<" + output + ">";
    for (int i = 0; !budget.stopped && i < node->getChildCount(); ++i)
        if (!noteHtml(node->getChildNode(i), html, budget, depth + 1))
            return false;
    if (!output.isEmpty() && output != "br" && output != "hr")
        html += "</" + output + ">";
    return html.size() <= noteHtmlLimit;
}

// Store publication-relative URIs, so equal ids in different chapters stay distinct.
QString noteAddress(const QString &path, const QString &id)
{
    return path + QChar::Null + id;
}

bool xmlNoteMarker(const QXmlStreamAttribute &attribute, bool popup)
{
    const auto name = attribute.name();
    if (name != QLatin1String("type") && name != QLatin1String("role")
        && name != QLatin1String("class"))
        return false;
    const auto values = attribute.value().toString().simplified().split(' ');
    for (const auto &word : values) {
        // Popup lookup must agree with noteMarkup. Page layout uses exact CSS tokens.
        const auto value = popup ? word.toLower() : word;
        if (name == QLatin1String("type")
            && (value == "note" || value == "footnote" || value == "endnote"
                || value == "rearnote"))
            return true;
        if (name == QLatin1String("role")
            && (value == "doc-note" || value == "doc-footnote" || value == "doc-endnote"
                || value == "doc-rearnote"))
            return true;
        // A class-only endnote can open a popup without becoming a page note.
        if (name == QLatin1String("class")
            && (word == "_idFootnote" || value == "footnote" || (popup && value == "endnote")))
            return true;
    }
    return false;
}

bool popupNoteMarker(const QXmlStreamAttribute &attribute)
{
    return xmlNoteMarker(attribute, true);
}

bool pageNoteMarker(const QXmlStreamAttribute &attribute)
{
    return xmlNoteMarker(attribute, false);
}
} // namespace

bool noteContent(ldomNode *node, unsigned short pageNote)
{
    if (!node->hasAttribute(pageNote) && !node->hasAttribute(attr_type)
        && !node->hasAttribute(attr_role) && !node->hasAttribute(attr_class))
        return false;
    return !node->getAttributeValue(pageNote).empty() || noteMarkup(node, true) != NoteMarkup::None;
}

EngineDocument::PageNoteLayout EngineDocument::pageNoteLayout()
{
    if (!source_ || source_->parent || !engine_)
        return PageNoteLayout::Chapters;
    if (source_->hasLinkedPageNotes >= 0)
        return source_->hasLinkedPageNotes ? PageNoteLayout::WholeBook : PageNoteLayout::Chapters;
    // CREngine gathers a note's lines from the same layout as the reference.
    // A slice can omit its body even when both are in the same spine item.
    const auto interrupted = [this] {
        return (openInterrupt_ && openInterrupt_()) || (interrupt_ && interrupt_())
                || engineCancellationRequested()
                || (source_->resources
                    && source_->resources->failure() == ResourceCache::Failure::Cancelled);
    };
    QSet<QString> links, bodies;
    for (const auto &path : spineItems()) {
        auto stream = source_->container->OpenStream(domText(path).c_str(), LVOM_READ);
        if (stream.isNull())
            return interrupted() ? PageNoteLayout::Interrupted : PageNoteLayout::WholeBook;
        const auto total = stream->GetSize();
        QUrl base;
        base.setPath(path);
        QXmlStreamReader xml;
        int depth = 0, noteDepth = 0;
        QSet<QString> ids;
        bool content = false;
        for (lvsize_t received = 0; received < total;) {
            if (interrupted())
                return PageNoteLayout::Interrupted;
            engineActivity().checkpoint();
            QByteArray bytes;
            bytes.resize(int(qMin<lvsize_t>(16384, total - received)));
            lvsize_t count = 0;
            if (stream->Read(bytes.data(), bytes.size(), &count) != LVERR_OK || !count)
                return interrupted() ? PageNoteLayout::Interrupted : PageNoteLayout::WholeBook;
            received += count;
            bytes.resize(int(count));
            xml.addData(bytes);
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement()) {
                    ++depth;
                    const auto attributes = xml.attributes();
                    const auto element = xml.name();
                    if (element == QLatin1String("a")) {
                        const auto href = base.resolved(QUrl(attributes.value("href").toString()));
                        if (href.isRelative() && href.hasFragment() && !href.fragment().isEmpty()) {
                            const auto target = noteAddress(href.path(QUrl::FullyDecoded),
                                                            href.fragment(QUrl::FullyDecoded));
                            if (bodies.contains(target)) {
                                source_->hasLinkedPageNotes = 1;
                                return PageNoteLayout::WholeBook;
                            }
                            links.insert(target);
                        }
                    } else if (!noteDepth
                               && std::any_of(attributes.cbegin(), attributes.cend(),
                                              pageNoteMarker)) {
                        noteDepth = depth;
                        ids.clear();
                        content = false;
                    }
                    if (noteDepth) {
                        const auto id = attributes.value("id").toString();
                        if (!id.isEmpty())
                            ids.insert(noteAddress(path, id));
                        if (element == QLatin1String("img") || element == QLatin1String("svg")
                            || element == QLatin1String("math"))
                            content = true;
                    }
                } else if (xml.isCharacters() && noteDepth && !xml.isWhitespace()) {
                    content = true;
                } else if (xml.isEndElement()) {
                    if (depth == noteDepth) {
                        if (content) {
                            for (const auto &id : ids) {
                                if (links.contains(id)) {
                                    source_->hasLinkedPageNotes = 1;
                                    return PageNoteLayout::WholeBook;
                                }
                                bodies.insert(id);
                            }
                        }
                        noteDepth = 0;
                    }
                    --depth;
                }
            }
            // CREngine also accepts imperfect XHTML. Let its full parser decide
            // when this XML scan cannot establish which targets exist.
            if (xml.hasError() && xml.error() != QXmlStreamReader::PrematureEndOfDocumentError)
                return PageNoteLayout::WholeBook;
        }
    }
    source_->hasLinkedPageNotes = 0;
    return PageNoteLayout::Chapters;
}

void EngineDocument::markPageNotes()
{
    auto *document = engine_->getDocument();
    constexpr int markerVersion = 2;
    if (document->getProps()->getIntDef("kobalt.page-notes.version", 0) == markerVersion)
        return;
    const auto marker = document->getAttrNameIndex("data-kobalt-page-note");
    bool changed = false;
    QVector<ldomNode *> groups;
    QVector<ldomNode *> pending{ document->getRootNode() };
    while (!pending.isEmpty()) {
        stopPoint();
        engineActivity().checkpoint();
        auto *node = pending.takeLast();
        if (!node || !node->isElement())
            continue;
        // Source-supplied markers must not turn ordinary text into page notes.
        if (node->hasAttribute(marker)) {
            node->setAttributeValue(0, marker, U"");
            changed = true;
        }
        if (node->getNodeId() == el_div
            && hasToken(node->getAttributeValue(attr_class), "footnote")) {
            auto *parent = node->getParentNode();
            if (parent && hasToken(parent->getAttributeValue(attr_class), "footnotes"))
                groups.append(node);
        }
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            pending.append(node->getChildNode(i));
    }
    // Gutenberg sometimes puts several notes in one .footnote container.
    // A labeled paragraph starts each note. Lists and quotes can continue it
    // but their nested links must not start a new note.
    for (auto *group : groups) {
        bool started = false;
        for (int i = 0; i < group->getChildCount(); ++i) {
            auto *block = group->getChildNode(i);
            if (!block->isNodeName("p")) {
                if (started
                    && (block->isNodeName("ul") || block->isNodeName("ol")
                        || block->isNodeName("blockquote")))
                    block->setAttributeValue(0, marker, U"extend");
                continue;
            }
            bool label = false;
            QVector<ldomNode *> children{ block };
            while (!children.isEmpty()) {
                engineActivity().checkpoint();
                auto *child = children.takeLast();
                const auto href = child->getAttributeValue("href");
                if (child->isNodeName("a") && token(child, "class", "label")
                    && !child->getAttributeValue("id").empty() && !href.empty() && href[0] == '#')
                    label = true;
                for (int j = 0; j < child->getChildCount(); ++j)
                    children.append(child->getChildNode(j));
            }
            if (label || started) {
                block->setAttributeValue(0, marker, label ? U"start" : U"extend");
                changed = true;
                started = true;
                group->setAttributeValue(0, marker, U"box");
                group->getParentNode()->setAttributeValue(0, marker, U"box");
            }
        }
    }
    document->getProps()->setInt("kobalt.page-notes.version", markerVersion);
    document->setCacheFileStale(true);
    if (changed) {
        document->forceReinitStyles();
        engine_->requestRender();
    }
}

static QUrl websiteUrl(ldomNode *node)
{
    const QUrl url(text(node->getAttributeValue("href")));
    if (url.isValid() && !url.host().isEmpty()
        && (url.scheme() == "https" || url.scheme() == "http"))
        return url;
    return {};
}

static LinkKind sourceLinkKind(ldomNode *node, const lString32 &href)
{
    if (href[0] != '#')
        return websiteUrl(node).isEmpty() ? LinkKind::Unavailable : LinkKind::Website;
    switch (noteReference(node)) {
    case NoteMatch::Explicit:
        return LinkKind::Footnote;
    case NoteMatch::Passage:
        return LinkKind::Passage;
    case NoteMatch::Unmarked:
        return LinkKind::Unresolved;
    }
    return LinkKind::Unresolved;
}

QVector<PageLink> EngineDocument::pageLinks()
{
    QVector<PageLink> result;
    if (!engine_)
        return result;
    ldomXRangeList links;
    engine_->getCurrentPageLinks(links);
    // CREngine's page range contains the main flow only. Include links from
    // the note fragments that it draws below that flow, including backlinks.
    if (inpageFootnotes_) {
        class NoteLinks : public ldomNodeCallback
        {
        public:
            explicit NoteLinks(ldomXRangeList &links) : links(links) { }

            bool onElement(ldomXPointerEx *pointer) override
            {
                add(pointer->getNode());
                return true;
            }

            void onText(ldomXRange *range) override { add(range->getStart().getNode()); }

        private:
            void add(ldomNode *node)
            {
                while (node && !node->isNodeName("a"))
                    node = node->getParentNode();
                if (!node || !node->hasChildren())
                    return;
                for (int i = 0; i < links.length(); ++i)
                    if (links[i]->getStart().getNode() == node)
                        return;
                links.add(new ldomXRange(node, true));
            }

            ldomXRangeList &links;
        } collect(links);

        const int screen = engine_->getCurPage();
        const int first = engine_->firstColumn(screen);
        for (int column = 0; column < engine_->columnCount(screen); ++column) {
            const auto &page = *engine_->getPageList()->operator[](first + column);
            for (int i = 0; i < page.footnotes.length(); ++i) {
                const auto &note = page.footnotes[i];
                auto *doc = engine_->getDocument();
                ldomXPointerEx start(doc->createXPointer(lvPoint(0, note.start),
                                                         PT_DIR_SCAN_FORWARD_LOGICAL_FIRST));
                ldomXPointerEx end(doc->createXPointer(
                        lvPoint(engine_->columnWidth(), note.start + note.height - 1),
                        PT_DIR_SCAN_BACKWARD_LOGICAL_LAST));
                if (start.isNull() || end.isNull())
                    continue;
                if (end.isText())
                    end.setOffset(end.getNode()->getText().length());
                ldomXRange range(start, end);
                range.forEach(&collect);
            }
        }
    }
    for (int i = 0; i < links.length(); ++i) {
        engineActivity().checkpoint();
        auto *range = links[i];
        ldomXPointer source;
        const auto href = range->getHRef(source);
        if (href.empty() || source.isNull())
            continue;
        // Source positions cannot preserve endpoints in CSS-generated content.
        QVector<QRect> rectangles;
        appendRangeRects(*range, true, rectangles);
        if (rectangles.isEmpty())
            continue;
        const auto position = text(source.toString());
        const auto kind = sourceLinkKind(source.getNode(), href);
        result.append({ position, std::move(rectangles), kind });
    }
    return result;
}

QString EngineDocument::linkDestination(ldomNode *target)
{
    ldomXPointer destination(target, 0);
    const auto position = text(destination.toString());
    if (hasLayout(destination))
        return position;
    // A passage outside the current slice has no coordinates until the jump.
    if (!slices())
        return {};
    const int offset = textBefore(position);
    if (offset < 0 || (offset >= sliceFirst_ && offset < sliceEnd_))
        return {};
    for (auto *parent = target; parent; parent = parent->getParentNode()) {
        const auto style = parent->getStyle();
        if (!style.isNull() && style->display == css_d_none)
            return {};
    }
    return position;
}

LinkDetails EngineDocument::linkDetails(const QString &source, bool preview,
                                        const std::function<bool()> &current, LinkLookup lookup)
{
    LinkDetails result;
    if (!engine_ || (current && !current()))
        return result;
    auto *doc = engine_->getDocument();
    auto pointer = doc->createXPointer(domText(source));
    ldomXPointer link;
    const auto href = pointer.getHRef(link);
    if (href.empty() || link.isNull())
        return result;
    auto *node = link.getNode();
    if (preview) {
        result.label = text(node->getText(' ', 256)).trimmed();
        const auto style = node->getStyle();
        result.vertical = !style.isNull() && css_wm_is_vertical(style->writing_mode);
    }
    result.kind = LinkKind::Unavailable;
    result.error = strings::get("error.this_passage_is_unavailable");
    if (href[0] != '#') {
        // getHRef decodes external URLs, including escaped path and query separators.
        const auto url = websiteUrl(node);
        if (!url.isEmpty()) {
            result.kind = LinkKind::Website;
            result.target = url.toString(QUrl::FullyEncoded);
            result.error.clear();
        }
        return result;
    }
    auto match = noteReference(node);
    // Compare the decoded URI fragment with the Unicode ID from XHTML.
    const auto id = DecodeHTMLUrlString(href.substr(1));
    auto *target = doc->getNodeById(doc->findAttrValueIndex(id.c_str()));
    // In chapter mode the target can be in a spine item that is not loaded.
    // The engine names a link into spine item n "#_doc_fragment_n_ id".
    EngineDocument *targetDocument = this;
    std::unique_ptr<EngineDocument> sideWindow;
    int item = -1, prefixLength = 0;
    if (!target) {
        static const QRegularExpression fragment(QStringLiteral("^(_doc_fragment_(\\d+))_ "));
        const auto found = fragment.match(text(id));
        item = found.hasMatch() ? found.captured(2).toInt() : -1;
        if (item < 0 || item == spineItemIndex(source) || found.capturedLength() >= id.length())
            return result;
        prefixLength = found.capturedLength(1);
    }
    if (!target && windowFirst_ >= 0 && (item < windowFirst_ || item > windowLast_)) {
        // A lookup without a preview needs no side-window layout. A missing target
        // stays unavailable; a note without markup remains a guess.
        // A tap on an ordinary word can skip layout when the target markup
        // rules out a note. Leave possible CSS hints to the styled document.
        const bool markupDecides = lookup.noteOnly && match != NoteMatch::Explicit
                && !noteLikeReference(node, lookup.moreFootnotes);
        if (!preview || markupDecides) {
            const auto target = text(id);
            Target kind = Target::Unknown;
            if (source_ && !source_->pendingFallback(item)) {
                kind = source_->linkTargets.value(target, Target::Unknown);
                if (kind == Target::Unknown) {
                    const auto rawId = target.mid(prefixLength + 2);
                    kind = linkTargetKind(*source_, source_->selectedSpine.value(item), rawId,
                                          target, interrupt_);
                }
            }
            const bool decided = !preview || kind == Target::Missing || kind == Target::Passage;
            if (decided) {
                result.kind = remoteKind(match, kind);
                if (result.kind == LinkKind::Unavailable)
                    return result;
                result.error.clear();
                return result;
            }
        }
        if (slicePages_ > 0) {
            targetDocument = openLookupUnit(item, current);
        } else {
            sideWindow = openSide(windowSettings(item, item), current, nullptr);
            targetDocument = sideWindow.get();
        }
        if (!targetDocument || !targetDocument->engine_)
            return result;
        auto *other = targetDocument->engine_->getDocument();
        target = other->getNodeById(other->findAttrValueIndex(id.c_str()));
    }
    if (!target) {
        // Use the loaded fragment itself. A chapter window can contain empty
        // placeholders, and an unreadable spine item can have an error page.
        if (preview && !lookup.noteOnly) {
            auto *book = targetDocument->engine_->getDocument();
            const auto sectionId = id.substr(0, prefixLength);
            auto *section = book->getNodeById(book->findAttrValueIndex(sectionId.c_str()));
            if (section && section->isNodeName("DocFragment")
                && section->getAttributeValue(attr_T) != U"SpineItemUnsupported")
                result.sectionStart = targetDocument->linkDestination(section);
        }
        return result;
    }
    auto *note = target;
    const auto targetStyle = target->getStyle();
    if (match == NoteMatch::Unmarked && !targetStyle.isNull()) {
        if (STYLE_HAS_CR_HINT(targetStyle, FOOTNOTE)) {
            match = NoteMatch::Explicit;
        } else if (STYLE_HAS_CR_HINT(targetStyle, FOOTNOTE_IGNORE)) {
            match = NoteMatch::Passage;
        }
    }
    auto markup = node->isNodeName("noteref") && target->isNodeName("note") ? NoteMarkup::Container
                                                                            : NoteMarkup::None;
    int ancestors = 0;
    for (auto *parent = target;
         match != NoteMatch::Passage && parent && !parent->isNodeName("DocFragment");
         parent = parent->getParentNode()) {
        engineActivity().checkpoint();
        if (++ancestors > noteDepthLimit) {
            break;
        }
        // A paragraph class inside an explicit note describes its formatting.
        // The enclosing EPUB element gives us the complete note.
        if (markup != NoteMarkup::None) {
            if (!semanticNote(parent))
                continue;
            note = parent;
            markup = NoteMarkup::Container;
            break;
        }
        const auto style = parent->getStyle();
        markup = noteMarkup(parent);
        if (labeledNote(parent) || (!style.isNull() && STYLE_HAS_CR_HINT(style, FOOTNOTE)))
            markup = NoteMarkup::Container;
        if (markup == NoteMarkup::None)
            continue;
        note = parent;
        match = NoteMatch::Explicit;
        if (markup == NoteMarkup::Container)
            break;
    }
    result.target = targetDocument->linkDestination(target);
    if (preview && !result.target.isEmpty()) {
        if (targetDocument != this)
            targetDocument->setChapters(contents_, graph_);
        result.chapter = targetDocument->chapterTitle(result.target);
    }
    if (!result.target.isEmpty()) {
        result.kind = LinkKind::Passage;
        result.error.clear();
    }
    const bool inferred = match == NoteMatch::Unmarked
            && inferredNote(node, target, target->getDocument()->getToc(), lookup.moreFootnotes);
    if (match != NoteMatch::Explicit && !inferred) {
        return result;
    }
    // Explicit notes need no serialization for a lookup without a preview.
    // Inferred notes still use the same bounded-content check as the popup.
    if (!preview && match == NoteMatch::Explicit) {
        result.kind = LinkKind::Footnote;
        result.error.clear();
        return result;
    }
    // A definition earlier on the page must stop before the paragraph that links to it.
    auto *sourceBlock =
            inferred && lookup.moreFootnotes ? ldomXPointerEx(node, 0).getFinalNode() : nullptr;
    const auto parts = noteParts(note, markup, sourceBlock);
    NoteBudget budget;
    budget.stopBefore = sourceBlock;
    budget.textLimit = inferred ? inferredNoteTextLimit : noteHtmlLimit;
    bool complete = true;
    QString html;
    for (auto *part : parts) {
        complete = noteHtml(part, html, budget);
        if (!complete || budget.stopped)
            break;
    }
    if (inferred && (!complete || parts.isEmpty() || !budget.hasText)) {
        return result;
    }
    result.kind = LinkKind::Footnote;
    result.error.clear();
    if (parts.isEmpty()) {
        result.error = strings::get("error.this_note_has_no_separate_preview");
    } else if (!complete) {
        result.error = strings::get("error.this_note_is_too_long_to_preview");
    } else if (html.trimmed().isEmpty()) {
        result.error = strings::get("error.this_note_has_no_text_to_preview");
    } else {
        result.html = html;
    }
    return result;
}
} // namespace kobalt
