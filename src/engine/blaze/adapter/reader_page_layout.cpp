#include "reader_page_layout.h"
#include "stop_point.h"
#include "block_axes.h"
#include <fb2def.h>
#include <lvdocview.h>
#include <QString>
#include <vector>

namespace kobalt {
namespace {
ldomNode *leadingImage(ldomNode *root)
{
    if (!root)
        return nullptr;
    std::vector<ldomNode *> pending{ root };
    while (!pending.empty()) {
        stopPoint();
        auto *node = pending.back();
        pending.pop_back();
        if (node->isText()) {
            if (!QString::fromUtf8(UnicodeToUtf8(node->getText()).c_str()).trimmed().isEmpty())
                return nullptr;
            continue;
        }
        if (!node->isElement())
            continue;
        const auto tag = node->getNodeId();
        if (tag == el_img || tag == el_svg)
            return node;
        if (tag == el_head || tag == el_style || tag == el_script)
            continue;
        if (tag == el_hr || tag == el_br)
            return nullptr;
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            pending.push_back(node->getChildNode(i));
    }
    return nullptr;
}

// A full-page wrapper must own all visible content in its spine body.
// Inline images and tables next to prose keep their ordinary percentage sizing.
ldomNode *onlyContentChild(ldomNode *parent)
{
    ldomNode *result = nullptr;
    for (int i = 0; i < parent->getChildCount(); ++i) {
        auto *node = parent->getChildNode(i);
        if (node->isText()) {
            if (!QString::fromUtf8(UnicodeToUtf8(node->getText()).c_str()).trimmed().isEmpty()) {
                return nullptr;
            }
            continue;
        }
        if (!node->isElement() || node->isNodeName("head") || node->isNodeName("style")
            || node->isNodeName("script")
            || (!node->getStyle().isNull() && node->getStyle()->display == css_d_none)) {
            continue;
        }
        if (result) {
            return nullptr;
        }
        result = node;
    }
    return result;
}

bool fullExtent(ldomNode *node, const char *attribute, const css_length_t &length)
{
    if (length.type == css_val_percent) {
        return length.value == 100 * 256;
    }
    if (length.type != css_val_unspecified) {
        return false;
    }
    return QString::fromUtf8(UnicodeToUtf8(node->getAttributeValue(attribute)).c_str()).trimmed()
            == "100%";
}

void markFullPage(ldomNode *body, lUInt16 attribute)
{
    // The outer engine body contains fragments, not one EPUB page.
    auto *parent = body->getParentNode();
    if (!parent || !parent->isNodeName("DocFragment")) {
        return;
    }
    for (auto *node = onlyContentChild(body); node; node = onlyContentChild(node)) {
        const auto style = node->getStyle();
        if (style.isNull()) {
            return;
        }
        if (node->isNodeName("svg")) {
            if (fullExtent(node, "width", style->width)
                && fullExtent(node, "height", style->height)) {
                node->setAttributeValue(0, attribute, U"1");
            }
            return;
        }
        if (style->display == css_d_table) {
            if (style->height.type == css_val_percent && style->height.value == 100 * 256) {
                node->setAttributeValue(0, attribute, U"1");
            }
            return;
        }
        if (style->display != css_d_block) {
            return;
        }
    }
}

void mark(ldomNode *root, lUInt16 attribute)
{
    auto *image = leadingImage(root);
    if (!image)
        return;
    // Only a leading image with authored top spacing needs the body boundary.
    // Later illustrations keep their publisher layout.
    bool hasTopMargin = false;
    for (auto *node = image; node && leadingImage(node) == image; node = node->getParentNode()) {
        if (!node->isElement() || node->isNodeName("DocFragment"))
            break;
        const auto style = node->getStyle();
        hasTopMargin |= style->margin[blockAxes(node).marBS()].value > 0;
        if (!node->isNodeName("body") || hasTopMargin)
            node->setAttributeValue(0, attribute, U"1");
        if (node->isNodeName("body"))
            break;
        // A forced break inside the body would leave its padding on a page of its own.
        const auto before = style->page_break_before;
        if (style->display == css_d_block && before >= css_pb_always && before <= css_pb_verso)
            break;
    }
}
} // namespace

void markChapterLeadingImages(LVDocView *view)
{
    if (!view || !view->getDocument())
        return;
    auto *document = view->getDocument();
    const auto attribute = document->getAttrNameIndex("data-kobalt-leading-image");
    const auto fullPageAttribute = document->getAttrNameIndex("data-kobalt-fullpage");
    std::vector<ldomNode *> pending{ document->getRootNode() }, bodies;
    while (!pending.empty()) {
        stopPoint();
        auto *node = pending.back();
        pending.pop_back();
        if (!node)
            continue;
        if (!node->isElement())
            continue;
        if (node->hasAttribute(attribute))
            node->setAttributeValue(0, attribute, U"");
        if (node->hasAttribute(fullPageAttribute)) {
            node->setAttributeValue(0, fullPageAttribute, U"");
        }
        if (node->getNodeId() == el_body)
            bodies.push_back(node);
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            pending.push_back(node->getChildNode(i));
    }
    for (auto *body : bodies) {
        mark(body, attribute);
        markFullPage(body, fullPageAttribute);
    }
    // A contents entry can start a chapter partway through a spine file.
    // The view accessor paginates; inspect source anchors before initial layout.
    std::vector<LVTocItem *> chapters{ document->getToc() };
    while (!chapters.empty()) {
        auto *chapter = chapters.back();
        chapters.pop_back();
        if (!chapter)
            continue;
        mark(chapter->getXPointer().getNode(), attribute);
        for (int i = chapter->getChildCount() - 1; i >= 0; --i)
            chapters.push_back(chapter->getChild(i));
    }
}
} // namespace kobalt
