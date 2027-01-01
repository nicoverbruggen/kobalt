#include "reader_font_scale.h"
#include "publisher_class_matches.h"
#include "reader_links.h"
#include "stop_point.h"
#include <lvtinydom.h>
#include <fb2def.h>
#include <QChar>
#include <QHash>
#include <QSet>
#include <QtGlobal>
#include <vector>

namespace kobalt {
namespace {
// Below this much body text, a chapter title page or a short preface would
// decide the size of the whole book.
constexpr qint64 minimumCharacters = 1000;
// At least half the eligible text must share a size. Ties use the smaller size.
constexpr double minimumShare = .5;
// From half to twice the default font.
constexpr int minimumSize = 128, maximumSize = 512;

const QRegularExpression &specialText()
{
    static const QRegularExpression pattern(
            "(?:^|[\\s_-])(?:verse|poem|poetry|stanza|caption|epigraph|"
            "dedication|quote|blockquote|quotation|list)(?:$|[\\s_-])",
            QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

class BodyFontTally
{
public:
    explicit BodyFontTally(ldomDocument *document);
    bool excluded(ldomNode *node);
    static int units(const css_length_t &size);
    void add(ldomNode *text, int size, bool skipMajority);
    int result() const; // -1 requires an exact recount.

    bool stable() const { return !unknown_; }

private:
    PublisherClassMatches special_;
    lUInt16 pageNote_, type_;
    QHash<int, qint64> sizes_;
    qint64 total_ = 0;
    int skipped_ = 0;
    bool unknown_ = false;
};

BodyFontTally::BodyFontTally(ldomDocument *document)
    : special_(specialText()),
      pageNote_(document->getAttrNameIndex("data-kobalt-page-note")),
      type_(document->getAttrNameIndex("type"))
{
}

bool BodyFontTally::excluded(ldomNode *node)
{
    // Alignment can apply to quotes and lists. They must not set the
    // reading size for the prose around them.
    static const QSet<lUInt16> separate{ el_blockquote, el_ul,    el_ol,    el_dl,      el_li,
                                         el_dt,         el_dd,    el_aside, el_address, el_nav,
                                         el_figure,     el_table, el_pre,   el_epigraph };
    return separate.contains(node->getNodeId())
            || (node->hasAttributes()
                && (noteContent(node, pageNote_) || special_.matchesClass(publisherClasses(node))
                    || special_.matches(node->getAttributeValue(LXML_NS_ANY, type_))));
}

int BodyFontTally::units(const css_length_t &size)
{
    switch (size.type) {
    case css_val_urem:
        return size.value;
    case css_val_px:
        return size.value / 16;
    default:
        // Viewport and line-height units cannot supply a stable root ratio.
        return 0;
    }
}

void BodyFontTally::add(ldomNode *text, int size, bool skipMajority)
{
    // Keep a lower bound for one size. Only a strict majority can skip
    // counting more text, since a tie must select the smaller size.
    if (size > 0 && skipMajority && (!skipped_ || skipped_ == size)
        && sizes_.value(size) * 2 > total_ + minimumCharacters) {
        skipped_ = size;
        return;
    }
    const auto value = text->getText();
    qint64 count = 0;
    for (int i = 0; i < value.length(); ++i) {
        const auto c = value[i];
        if (c > ' ' && (c < 0x80 || !QChar::isSpace(uint(c))))
            ++count;
    }
    total_ += count;
    if (size > 0)
        sizes_[size] += count;
    else if (count)
        unknown_ = true;
}

int BodyFontTally::result() const
{
    if (skipped_ && sizes_.value(skipped_) * 2 <= total_)
        return -1;
    if (total_ < minimumCharacters)
        return 0;
    int body = 0;
    qint64 most = 0;
    for (auto it = sizes_.cbegin(); it != sizes_.cend(); ++it) {
        if (it.value() > most || (it.value() == most && it.key() < body)) {
            body = it.key();
            most = it.value();
        }
    }
    return most >= total_ * minimumShare && validBodyFontSize(body) ? body : 0;
}

int measure(ldomDocument *document, bool &stable, bool skipMajority)
{
    const auto prose = document->getAttrNameIndex("data-kobalt-prose");
    BodyFontTally tally(document);

    struct Frame
    {
        ldomNode *node;
        bool inBody;
        int size;
    };

    std::vector<Frame> stack{ { document->getRootNode(), false, 0 } };
    while (!stack.empty()) {
        stopPoint();
        const auto frame = stack.back();
        stack.pop_back();
        auto *node = frame.node;
        if (node->isText()) {
            if (frame.inBody)
                tally.add(node, frame.size, skipMajority);
            continue;
        }
        const auto style = node->getStyle();
        if ((!style.isNull() && style->display == css_d_none) || tally.excluded(node))
            continue;
        const bool inBody = frame.inBody || node->getAttributeValue(prose) == U"1";
        const int size = inBody && !style.isNull() ? BodyFontTally::units(style->font_size) : 0;
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            stack.push_back({ node->getChildNode(i), inBody, size });
    }
    stable = tally.stable();
    return tally.result();
}

} // namespace

bool validBodyFontSize(int size)
{
    // Zero is a measured decision to preserve the publisher's sizes.
    return size == 0 || (size >= minimumSize && size <= maximumSize);
}

int bodyFontSize(ldomDocument *document, bool &stable)
{
    const int size = measure(document, stable, true);
    return size < 0 ? measure(document, stable, false) : size;
}

int rootFontPixels(int pixels, int bodyFontSize)
{
    if (bodyFontSize <= 0)
        return pixels;
    // Blaze draws urem text at (root * size) >> 8 pixels, rounded down. Pick
    // the smallest root that reaches the reading size, or the nearest size
    // when no root reaches it exactly.
    const auto drawn = [bodyFontSize](int root) { return (root * bodyFontSize) >> 8; };
    int best = qMax(1, pixels * 256 / bodyFontSize);
    for (int root = best + 1; root <= best + 2; ++root) {
        if (drawn(best) == pixels)
            break;
        if (qAbs(drawn(root) - pixels) < qAbs(drawn(best) - pixels))
            best = root;
    }
    return best;
}
} // namespace kobalt
