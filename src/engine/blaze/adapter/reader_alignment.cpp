#include "support/qt_compat.h"
#include "reader_alignment.h"
#include "publisher_class_matches.h"
#include "reader_links.h"
#include "stop_point.h"
#include "block_axes.h"
#include <lvtinydom.h>
#include <fb2def.h>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <cstring>
#include <vector>

namespace kobalt {
namespace {
QString text(const lString32 &value)
{
    return QString::fromUtf8(UnicodeToUtf8(value).c_str());
}

constexpr int separatorLimit = 25;

bool hasText(ldomNode *node, bool &tooLongForSeparator)
{
    const auto bytes = node->getText8();
    // Blaze consumes at most four bytes per character and stops at NUL.
    constexpr int prefixBytes = 4 * separatorLimit;
    tooLongForSeparator =
            bytes.length() >= prefixBytes && !std::memchr(bytes.c_str(), 0, prefixBytes);
    for (int i = 0; i < bytes.length(); ++i) {
        const auto c = static_cast<unsigned char>(bytes[i]);
        // Keep the existing Unicode and malformed-input handling.
        if (c >= 0x80) {
            // U+2010 to U+201F includes common dashes and quotation marks.
            const auto *s = reinterpret_cast<const unsigned char *>(bytes.c_str()) + i;
            if (c == 0xe2 && bytes.length() - i >= 3 && s[1] == 0x80 && s[2] >= 0x90
                && s[2] <= 0x9f)
                return true;
            // A quotation mark often starts a long paragraph. If the prefix
            // already contains text, there is no need to convert the rest.
            if (tooLongForSeparator
                && !text(Utf8ToUnicode(bytes.c_str(), separatorLimit)).trimmed().isEmpty())
                return true;
            return !text(Utf8ToUnicode(bytes)).trimmed().isEmpty();
        }
        if (c == 0)
            return false;
        if (c != ' ' && (c < '\t' || c > '\r'))
            return true;
    }
    return false;
}

bool heading(ldomNode *node, lUInt16 tag, const lString32 &type, PublisherClassMatches &classesSeen)
{
    static const QSet<lUInt16> headings{ el_h1, el_h2, el_h3, el_h4, el_h5, el_h6 };
    if (headings.contains(tag))
        return true;
    const auto &role = node->getAttributeValue(attr_role);
    if (!role.empty() && text(role).split(' ', kobalt::qt::skipEmptyParts).contains("heading"))
        return true;
    if (!type.empty()) {
        const auto tokens = text(type).split(' ', kobalt::qt::skipEmptyParts);
        for (const auto *value : { "title", "subtitle", "fulltitle", "covertitle", "halftitle" })
            if (tokens.contains(value))
                return true;
    }
    const auto &classes = publisherClasses(node);
    return classesSeen.matchesClass(classes);
}

bool preserve(ldomNode *node, lUInt16 tag, const lString32 &type, bool isHeading)
{
    static const QSet<lUInt16> elements{ el_header, el_figure, el_figcaption, el_caption, el_table,
                                         el_img,    el_image,  el_svg,        el_picture, el_object,
                                         el_video,  el_audio,  el_canvas,     el_iframe,  el_pre,
                                         el_code,   el_head,   el_style,      el_script };
    // Computed publisher styles cover arbitrary class names and inherited centering.
    const auto style = node->getStyle();
    return isHeading || elements.contains(tag)
            || (!style.isNull() && style->text_align == css_ta_center)
            || (!type.empty()
                && text(type).split(' ', kobalt::qt::skipEmptyParts).contains("titlepage"));
}

bool semanticSection(ldomNode *node, lUInt16 tag, const lString32 &type)
{
    if (tag != el_section && tag != el_article && tag != el_div && tag != el_body)
        return false;
    static const QRegularExpression section(
            "(?:^|\\s)(?:chapter|subchapter|section|division|part|volume|prologue|epilogue|appendix|doc-chapter|doc-part)(?:$|\\s)");
    const auto &role = node->getAttributeValue(attr_role);
    return (!type.empty() && section.match(text(type)).hasMatch())
            || (!role.empty() && section.match(text(role)).hasMatch());
}

QSet<ldomNode *> contentsTargets(ldomDocument *document)
{
    QSet<ldomNode *> targets;
    if (!document->getProps()->getIntDef("kobalt.epub.authored_toc", 0))
        return targets;
    std::vector<LVTocItem *> pending{ document->getToc() };
    while (!pending.empty()) {
        stopPoint();
        auto *item = pending.back();
        pending.pop_back();
        if (!item)
            continue;
        if (auto *node = item->getXPointer().getNode())
            targets.insert(node);
        for (int i = 0; i < item->getChildCount(); ++i)
            pending.push_back(item->getChild(i));
    }
    return targets;
}

bool namedSceneBreak(ldomNode *node, const lString32 &type, PublisherClassMatches &names)
{
    return names.matchesClass(node->getAttributeValue(attr_class)) || names.matches(type)
            || names.matches(node->getAttributeValue(attr_role));
}

// A negative result means the unit cannot be compared against the fixed reference.
double referenceEms(const css_length_t &length)
{
    if (length.value <= 0)
        return 0;
    const double value = length.value / 256.0;
    // Use a fixed reference for mixed units. These marks survive size changes and cache reopening.
    switch (length.type) {
    case css_val_em:
    case css_val_rem:
        return value;
    case css_val_px:
        return value / 16;
    case css_val_pt:
        return value / 12;
    default:
        return -1;
    }
}

bool extraLeadingLength(const css_length_t &length, const css_length_t *previous,
                        const css_length_t *next)
{
    if (length.value <= 0)
        return false;
    const auto size = referenceEms(length);
    if (!previous || !next) {
        // An adjacent-paragraph rule can add an ordinary gap at the end of a prose run.
        // With one reference, require a larger difference before treating it as a break.
        const auto *neighbor = previous ? previous : next;
        if (neighbor && length.type == css_val_percent
            && (neighbor->type == css_val_percent || neighbor->value <= 0)) {
            // Compare percentage points. The containing block is not laid out yet.
            return length.value - qMax(0, neighbor->value) >= 5 * 256;
        }
        const auto base = neighbor ? referenceEms(*neighbor) : -1;
        return base >= 0 && size > base + 1;
    }
    if (*previous == *next && previous->value > 0 && length.type != previous->type
        && (length.type == css_val_percent || previous->type == css_val_percent)) {
        // A percentage needs the containing block width. Keep an isolated mixed-unit
        // gap when both neighbors use the same spacing and the ordering is unknown.
        return true;
    }
    const auto larger = [&](const css_length_t &neighbor) {
        if (neighbor.value <= 0 || length.type == neighbor.type)
            return length.value > neighbor.value;
        const auto base = referenceEms(neighbor);
        return base >= 0 && size > base;
    };
    return larger(*previous) && larger(*next);
}

bool hasExtraLeadingSpace(ldomNode *node, ldomNode *previousParagraph)
{
    const auto current = node->getStyle();
    if (current.isNull())
        return false;
    // The side before the paragraph: the top, or the right of a vertical column.
    const int before = blockAxes(node).marBS();
    if (current->margin[before].value <= 0 && current->padding[before].value <= 0)
        return false;
    const auto repeatsSpacing = [&](const css_style_ref_t &neighbor) {
        return !neighbor.isNull() && current->margin[before] == neighbor->margin[before]
                && current->padding[before] == neighbor->padding[before];
    };
    const auto previous = previousParagraph ? previousParagraph->getStyle() : css_style_ref_t();
    if (repeatsSpacing(previous))
        return false;

    auto *nextParagraph = node->getUnboxedNextSibling(true);
    const auto next = nextParagraph && nextParagraph->getNodeId() == el_p
            ? nextParagraph->getStyle()
            : css_style_ref_t();
    if (repeatsSpacing(next) || (previous.isNull() && next.isNull()))
        return false;

    return extraLeadingLength(current->margin[before],
                              previous.isNull() ? nullptr : &previous->margin[before],
                              next.isNull() ? nullptr : &next->margin[before])
            || extraLeadingLength(current->padding[before],
                                  previous.isNull() ? nullptr : &previous->padding[before],
                                  next.isNull() ? nullptr : &next->padding[before]);
}

bool gapOpensScene(ldomNode *node, ldomNode *previous, bool extraLeadingSpace)
{
    const auto style = node->getStyle();
    if (!extraLeadingSpace || style.isNull() || style->text_indent.value != 0)
        return false;
    // A publisher may signal a new scene only with whitespace and a flush
    // opening. Require both a substantial gap and a contrast with nearby prose.
    const auto substantial = [](const css_length_t &length) {
        return referenceEms(length) >= .75
                || (length.type == css_val_percent && length.value >= 5 * 256);
    };
    const int before = blockAxes(node).marBS();
    if (!substantial(style->margin[before]) && !substantial(style->padding[before]))
        return false;
    const auto indented = [](ldomNode *paragraph) {
        return paragraph && paragraph->getNodeId() == el_p && !paragraph->getStyle().isNull()
                && paragraph->getStyle()->text_indent.value > 0;
    };
    return indented(previous) || indented(node->getUnboxedNextSibling(true));
}

bool separator(ldomNode *node, lUInt16 typeAttribute)
{
    const auto raw = node->getText(0, separatorLimit);
    if (raw.length() >= separatorLimit)
        return false;
    const auto label = text(raw).trimmed();
    if (!label.isEmpty()) {
        static const QRegularExpression ornament(
                QStringLiteral("^(?:[\\s*⁕⁂✦✧❦❧•·⋆★☆~#♦◆—–―]{2,}|[⁂❦❧✦✧♦◆])$"));
        return ornament.match(label).hasMatch();
    }
    static const QRegularExpression name(
            "(?:^|[\\s:])(?:scene|(?:scene|section|text)[_-]?break|(?:doc-)?separator|ornament|dinkus)(?:$|\\s)",
            QRegularExpression::CaseInsensitiveOption);
    const auto matches = [&](const lString32 &value) {
        return !value.empty() && name.match(text(value)).hasMatch();
    };
    return matches(node->getAttributeValue(attr_class))
            || matches(node->getAttributeValue(attr_role))
            || matches(node->getAttributeValue(LXML_NS_ANY, typeAttribute));
}

struct Frame
{
    ldomNode *node;
    int child = 0;
    bool blocked = false, words = false, protectedChild = false, blockChild = false, block = false;
    bool paragraphBlocked = false, paragraph = false, sceneBreak = false,
         tooLongForSeparator = false;
    bool boundaryBlocked = false, heading = false, fragment = false;
    bool section = false, outerOpening = false, hasParagraph = false;
    ldomNode *previousParagraph = nullptr;
};
} // namespace

// Some FB2 exporters emit a title or annotation containing only empty
// paragraphs. Its margins and forced break can consume an entire first page.
// Keep the original nodes for positions and preserve images and intentional gaps.
static bool plainFictionBookBlock(ldomNode *node, bool emptyOnly)
{
    for (int i = 0; i < node->getChildCount(); ++i) {
        auto *child = node->getChildNode(i);
        if (child->isText()) {
            if (emptyOnly && !child->getText().trim().empty())
                return false;
        } else if (!child->isElement() || child->getNodeId() != el_p
                   || !plainFictionBookBlock(child, emptyOnly)) {
            return false;
        }
    }
    return true;
}

static ldomNode *skipEmptyFictionBookBlocks(ldomNode *node)
{
    while (node && (node->getNodeId() == el_title || node->getNodeId() == el_annotation)
           && plainFictionBookBlock(node, true))
        node = node->getUnboxedNextSibling(true);
    return node;
}

static void markFictionBookHeading(ldomDocument *document, ldomNode *node)
{
    const auto hidden = document->getAttrNameIndex("data-kobalt-hidden-fb2");
    if (plainFictionBookBlock(node, true)) {
        node->setAttributeValue(0, hidden, U"1");
        return;
    }
    if (node->getNodeId() != el_title)
        return;
    auto *parent = node->getUnboxedParent();
    auto *section = skipEmptyFictionBookBlocks(node->getUnboxedNextSibling(true));
    if (!parent || skipEmptyFictionBookBlocks(parent->getUnboxedFirstChild(true)) != node
        || !section || section->getNodeId() != el_section)
        return;
    auto *next = skipEmptyFictionBookBlocks(section->getUnboxedFirstChild(true));
    // Untitled sections can group the opening chapter. Stop at the first
    // other element so prose, an epigraph or an illustration stays separate.
    while (next && next->getNodeId() == el_section)
        next = skipEmptyFictionBookBlocks(next->getUnboxedFirstChild(true));
    if (!next || next->getNodeId() != el_title)
        return;

    // Preserve the section title as the navigation target. Only suppress a
    // repeated book heading when the outer copy has no links or artwork.
    if (parent->getNodeId() == el_body && plainFictionBookBlock(node, false)
        && text(node->getText(U' ')).simplified() == text(next->getText(U' ')).simplified()) {
        node->setAttributeValue(0, hidden, U"1");
    } else {
        next->setAttributeValue(0, document->getAttrNameIndex("data-kobalt-following-fb2"), U"1");
    }
}

void markBodyAlignment(ldomDocument *document, bool fictionBook)
{
    if (!document || !document->getRootNode())
        return;
    const auto attribute = document->getAttrNameIndex("data-kobalt-prose");
    const auto paragraphAttribute = document->getAttrNameIndex("data-kobalt-paragraph");
    const auto spacingAttribute = document->getAttrNameIndex("data-kobalt-paragraph-spacing");
    const auto openingAttribute = document->getAttrNameIndex("data-kobalt-paragraph-opening");
    const auto typeAttribute = document->getAttrNameIndex("type");
    const auto starts = contentsTargets(document);
    // Vellum's "element-with-heading" wraps the whole chapter. A separate
    // "heading" or "chapter-heading" class still identifies a heading.
    static const QRegularExpression headingClass(
            "(?:^|[\\s_-])(?:title|subtitle|(?<!\\bwith-)heading)(?:$|[\\s_-])",
            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression paragraphName(
            "(?:^|[\\s_-])(?:scene|break|separator)(?:$|[\\s_-])",
            QRegularExpression::CaseInsensitiveOption);
    // A container called "scene" can hold a complete scene with ordinary paragraphs.
    static const QRegularExpression containerName("(?:^|[\\s_-])(?:break|separator)(?:$|[\\s_-])",
                                                  QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression specialClass(
            "(?:^|[\\s_-])(?:verse|poem|poetry|stanza|caption|epigraph|dedication|footnote|endnote)(?:$|[\\s_-])",
            QRegularExpression::CaseInsensitiveOption);
    PublisherClassMatches headings(headingClass), paragraphNames(paragraphName),
            containerNames(containerName), specialNames(specialClass);
    bool opening = false;
    static const QSet<lUInt16> blocks{ el_p,          el_li,  el_dt,      el_dd,
                                       el_blockquote, el_div, el_section, el_article };
    std::vector<Frame> stack{ { document->getRootNode() } };
    while (!stack.empty()) {
        stopPoint();
        auto &frame = stack.back();
        auto *node = frame.node;
        if (!frame.child && node->isElement()) {
            const auto tag = node->getNodeId();
            if (fictionBook && (tag == el_title || tag == el_annotation))
                markFictionBookHeading(document, node);
            frame.paragraph = tag == el_p;
            // A bare paragraph has no heading, scene or note attributes.
            // Its inherited style and TOC target can still affect alignment.
            const bool plain = frame.paragraph && !node->hasAttributes();
            frame.block = frame.paragraph || blocks.contains(tag);
            const auto style = node->getStyle();
            if (!style.isNull() && style->display == css_d_none)
                frame.boundaryBlocked = true;
            // A plain span or KePub wrapper cannot introduce a heading or
            // a section. Keep inherited centering and clear supplied markers.
            const bool wrapper = tag == el_span && publisherClasses(node).empty()
                    && node->getAttributeValue(attr_role).empty()
                    && node->getAttributeValue(LXML_NS_ANY, typeAttribute).empty();
            if (plain || wrapper) {
                if (!style.isNull() && style->text_align == css_ta_center)
                    frame.blocked = true;
                frame.paragraphBlocked = frame.paragraphBlocked || frame.blocked;
            } else {
                const auto &type = node->getAttributeValue(LXML_NS_ANY, typeAttribute);
                frame.heading = heading(node, tag, type, headings);
                frame.blocked = frame.blocked || preserve(node, tag, type, frame.heading);
                frame.sceneBreak = frame.sceneBreak
                        || (frame.block
                            && namedSceneBreak(node, type,
                                               frame.paragraph ? paragraphNames : containerNames));
                frame.fragment = tag == el_DocFragment;
                if (frame.fragment)
                    opening = false;
                // Paragraph gaps must not flatten verse, quotations, lists or notes.
                // Alignment has a broader scope, so keep this safeguard separate.
                static const QSet<lUInt16> special{ el_blockquote, el_ul,    el_ol,
                                                    el_dl,         el_aside, el_address };

                const bool specialBlock = special.contains(tag)
                        || specialNames.matchesClass(publisherClasses(node))
                        || specialNames.matches(type);
                frame.paragraphBlocked = frame.paragraphBlocked || frame.blocked || specialBlock;
                static const QSet<lUInt16> separateContent{ el_nav,   el_figure, el_figcaption,
                                                            el_table, el_pre,    el_code,
                                                            el_head,  el_footer, el_style,
                                                            el_script };
                frame.boundaryBlocked =
                        frame.boundaryBlocked || specialBlock || separateContent.contains(tag);
                if (!frame.boundaryBlocked) {
                    frame.section = semanticSection(node, tag, type);
                    frame.outerOpening = frame.section && opening;
                }
            }
            if (!frame.boundaryBlocked && (frame.section || starts.contains(node)))
                opening = true;
            // Publisher exports can leave a border style on a zero-width frame.
            // Only borders with width need to protect the text inside it.
            if (!style.isNull())
                frame.paragraphBlocked = frame.paragraphBlocked || style->white_space == css_ws_pre
                        || style->white_space == css_ws_pre_wrap || style->float_ != css_f_none
                        || (style->border_style_top != css_border_none
                            && style->border_width[0].value > 0)
                        || (style->border_style_right != css_border_none
                            && style->border_width[1].value > 0)
                        || (style->border_style_bottom != css_border_none
                            && style->border_width[2].value > 0)
                        || (style->border_style_left != css_border_none
                            && style->border_width[3].value > 0)
                        || (frame.paragraph
                            && lUInt32(style->background_color.value) != CSS_COLOR_TRANSPARENT);
            if (!plain && node->hasAttribute(attribute))
                node->setAttributeValue(0, attribute, U"");
            if (!plain && node->hasAttribute(paragraphAttribute))
                node->setAttributeValue(0, paragraphAttribute, U"");
            if (!plain && node->hasAttribute(spacingAttribute))
                node->setAttributeValue(0, spacingAttribute, U"");
            if (!plain && node->hasAttribute(openingAttribute))
                node->setAttributeValue(0, openingAttribute, U"");
        }
        if (frame.child < node->getChildCount()) {
            auto *child = node->getChildNode(frame.child++);
            // A text leaf only contributes these two facts. Keep its stop
            // point in the same position as a full frame would have.
            if (child->isText()) {
                stopPoint();
                if (!frame.words || !frame.tooLongForSeparator) {
                    bool tooLong = false;
                    frame.words |= hasText(child, tooLong);
                    frame.tooLongForSeparator |= tooLong;
                }
                continue;
            }
            Frame next{ child, 0, frame.blocked };
            next.paragraphBlocked = frame.paragraphBlocked;
            next.sceneBreak = frame.sceneBreak;
            next.boundaryBlocked = frame.boundaryBlocked;
            stack.push_back(next);
            continue;
        }
        const bool block = frame.block;
        if (block && frame.words && !frame.blocked && !frame.protectedChild && !frame.blockChild)
            node->setAttributeValue(0, attribute, U"1");
        const bool paragraph = frame.paragraph && frame.words && !frame.paragraphBlocked
                && !frame.protectedChild && !frame.blockChild;
        const bool sceneSeparator = node->isElement() && !frame.boundaryBlocked
                && (node->getNodeId() == el_hr
                    || ((frame.paragraph || node->getNodeId() == el_div) && !frame.blockChild
                        && !frame.tooLongForSeparator && separator(node, typeAttribute)));
        if (paragraph) {
            node->setAttributeValue(0, paragraphAttribute, U"1");
            auto *previous = stack.size() > 1 ? stack[stack.size() - 2].previousParagraph : nullptr;
            const bool extraLeadingSpace = hasExtraLeadingSpace(node, previous);
            if (!frame.sceneBreak && !extraLeadingSpace)
                node->setAttributeValue(0, spacingAttribute, U"1");
            if (!frame.boundaryBlocked && !sceneSeparator) {
                frame.hasParagraph = true;
                if (opening || gapOpensScene(node, previous, extraLeadingSpace))
                    node->setAttributeValue(0, openingAttribute, U"1");
                opening = false;
            }
        }
        if (!frame.boundaryBlocked && (frame.heading || sceneSeparator))
            opening = true;
        if (frame.section)
            opening = frame.outerOpening && !frame.hasParagraph;
        if (frame.fragment)
            opening = false;
        const auto finished = frame;
        stack.pop_back();
        if (!stack.empty()) {
            auto &parent = stack.back();
            parent.words |= finished.words;
            parent.tooLongForSeparator |= finished.tooLongForSeparator;
            parent.protectedChild |= finished.blocked || finished.protectedChild;
            parent.blockChild |= block || finished.blockChild;
            parent.hasParagraph |= finished.hasParagraph;
            if (node->isElement())
                parent.previousParagraph = paragraph ? node : nullptr;
        }
    }
}
} // namespace kobalt
