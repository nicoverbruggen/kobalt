#include "xhtml_scan.h"
#include "support/qt_compat.h"
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QXmlStreamReader>
#include <algorithm>
#include <climits>

namespace kobalt {
namespace {
// The advance of one character in units of the font size. These are typical
// values for a book face, not measurements of the reading font. Real glyph
// advances were measured and were not more precise once the model weights
// were fitted; see doc/engines/page-estimate.md.
float advance(char32_t c)
{
    if (c == U' ')
        return 0.26f;
    if (c < 0x80) {
        switch (c) {
        case 'i':
        case 'j':
        case 'l':
        case 'I':
        case 'f':
        case 't':
        case 'r':
        case '.':
        case ',':
        case ';':
        case ':':
        case '\'':
        case '!':
        case '|':
        case '`':
        case '(':
        case ')':
        case '[':
        case ']':
            return 0.3f;
        case 'm':
        case 'w':
        case 'M':
        case 'W':
        case '@':
            return 0.85f;
        default:
            break;
        }
        if (c >= 'A' && c <= 'Z')
            return 0.68f;
        if (c >= '0' && c <= '9')
            return 0.52f;
        return 0.5f;
    }
    if (c == 0x2014)
        return 1.0f;
    if (c == 0x2018 || c == 0x2019)
        return 0.3f;
    // CJK and other full-width scripts.
    if (c >= 0x2E80 && c <= 0xD7FF)
        return 1.0f;
    if (c >= 0xF900 && c <= 0xFAFF)
        return 1.0f;
    if (c >= 0xFF00 && c <= 0xFFEF)
        return 1.0f;
    if (c >= 0x20000)
        return 1.0f;
    return 0.55f;
}

bool whitespace(QChar c)
{
    const auto unit = c.unicode();
    return unit == ' ' || unit == '\t' || unit == '\n' || unit == '\r' || unit == '\f';
}

bool heading(const QString &name)
{
    return name.size() == 2 && name[0] == QLatin1Char('h') && name[1] >= QLatin1Char('1')
            && name[1] <= QLatin1Char('6');
}

float headingScale(const QString &name)
{
    if (!heading(name))
        return 1;
    switch (name[1].unicode()) {
    case '1':
        return 1.6f;
    case '2':
        return 1.4f;
    case '3':
        return 1.2f;
    default:
        return 1;
    }
}

const QSet<QString> &blockNames()
{
    static const QSet<QString> names{
        "p",       "div",     "h1",     "h2",     "h3",      "h4",   "h5",     "h6",
        "li",      "ul",      "ol",     "dl",     "dt",      "dd",   "pre",    "blockquote",
        "section", "article", "header", "footer", "aside",   "nav",  "figure", "figcaption",
        "table",   "tr",      "td",     "th",     "caption", "body", "hgroup", "address"
    };
    return names;
}

bool indents(const QString &name)
{
    return name == QLatin1String("blockquote") || name == QLatin1String("ul")
            || name == QLatin1String("ol") || name == QLatin1String("dd");
}

bool cell(const QString &name)
{
    return name == QLatin1String("td") || name == QLatin1String("th");
}

bool listItem(const QString &name)
{
    return name == QLatin1String("li") || name == QLatin1String("dt")
            || name == QLatin1String("dd");
}

bool skipped(const QString &name)
{
    return name == QLatin1String("head") || name == QLatin1String("script")
            || name == QLatin1String("style") || name == QLatin1String("title");
}

quint8 add(quint8 count)
{
    return count < 255 ? quint8(count + 1) : count;
}
} // namespace

PageEstimateMeasurer::PageEstimateMeasurer() : parser_(new QXmlStreamReader) { }

PageEstimateMeasurer::~PageEstimateMeasurer() = default;

void PageEstimateMeasurer::flush(PageEstimateBlock::Kind kind)
{
    if (content_ || kind != PageEstimateBlock::Text) {
        PageEstimateBlock block;
        block.width = width_;
        block.scale = scales_.last();
        block.depth = quint8(qBound(0, depth_, 255));
        block.end = characters_;
        block.quotes = quotes_;
        block.listItems = listItems_;
        block.rows = rows_;
        quotes_ = listItems_ = rows_ = 0;
        block.kind = kind;
        if (kind == PageEstimateBlock::Text || kind == PageEstimateBlock::Line) {
            if (cells_ > 0)
                block.kind = PageEstimateBlock::Cell;
            else if (headings_ > 0)
                block.kind = PageEstimateBlock::Heading;
            else if (broken_ || kind == PageEstimateBlock::Line)
                block.kind = PageEstimateBlock::Line;
        }
        item_.blocks.append(block);
    }
    // Text after a line break in the same block is the next line of verse.
    broken_ = kind == PageEstimateBlock::Line;
    width_ = 0;
    content_ = pendingSpace_ = false;
}

void PageEstimateMeasurer::start(const QString &name)
{
    if (skip_ || skipped(name)) {
        ++skip_;
        return;
    }
    // The SVG subtree uses skip_ alone, including its closing tag.
    if (name != QLatin1String("svg")
        && (wordSkip_ || name == QLatin1String("rt") || name == QLatin1String("rp")))
        ++wordSkip_;
    if (!wordSkip_
        && (blockNames().contains(name) || name == QLatin1String("br")
            || name == QLatin1String("hr")))
        wordCounter_.boundary();
    if (name == QLatin1String("br")) {
        flush(PageEstimateBlock::Line);
    } else if (name == QLatin1String("hr")) {
        flush(PageEstimateBlock::Text);
        flush(PageEstimateBlock::Rule);
    } else if (name == QLatin1String("img") || name == QLatin1String("svg")
               || name == QLatin1String("image")) {
        flush(PageEstimateBlock::Text);
        flush(PageEstimateBlock::Image);
        // An image inside an SVG is the same picture.
        if (name == QLatin1String("svg"))
            ++skip_;
    } else if (blockNames().contains(name)) {
        flush(PageEstimateBlock::Text);
        scales_.append(scales_.last() * headingScale(name));
        depth_ += indents(name);
        cells_ += cell(name);
        headings_ += heading(name);
        if (name == QLatin1String("blockquote"))
            quotes_ = add(quotes_);
        else if (listItem(name))
            listItems_ = add(listItems_);
        else if (name == QLatin1String("tr"))
            rows_ = add(rows_);
    }
}

void PageEstimateMeasurer::end(const QString &name)
{
    if (skip_) {
        --skip_;
        return;
    }
    if (wordSkip_)
        --wordSkip_;
    if (!wordSkip_ && blockNames().contains(name))
        wordCounter_.boundary();
    if (blockNames().contains(name)) {
        flush(PageEstimateBlock::Text);
        if (scales_.size() > 1)
            scales_.removeLast();
        depth_ -= indents(name);
        cells_ -= cell(name);
        headings_ -= heading(name);
    }
}

void PageEstimateMeasurer::text(const QString &text)
{
    const float scale = scales_.last();
    for (int i = 0; i < text.size(); ++i) {
        const QChar unit = text[i];
        if (whitespace(unit)) {
            if (!wordSkip_)
                wordCounter_.append(unit.unicode());
            pendingSpace_ = content_;
            continue;
        }
        char32_t c = unit.unicode();
        if (unit.isHighSurrogate() && i + 1 < text.size())
            c = QChar::surrogateToUcs4(unit, text[++i]);
        if (!wordSkip_)
            wordCounter_.append(c);
        if (pendingSpace_) {
            width_ += advance(U' ') * scale;
            ++characters_;
        }
        pendingSpace_ = false;
        width_ += advance(c) * scale;
        content_ = true;
        ++characters_;
    }
}

void PageEstimateMeasurer::feed(const QByteArray &chunk, bool last)
{
    if (done_)
        return;
    parser_->addData(chunk);
    while (!parser_->atEnd()) {
        parser_->readNext();
        if (parser_->isStartElement())
            start(parser_->name().toString());
        else if (parser_->isEndElement())
            end(parser_->name().toString());
        else if (parser_->isCharacters() && !skip_)
            text(parser_->text().toString());
    }
    const bool waiting = parser_->error() == QXmlStreamReader::PrematureEndOfDocumentError;
    if (waiting && !last)
        return;
    flush(PageEstimateBlock::Text);
    item_.characters = characters_;
    item_.words = wordCounter_.words();
    item_.parsed = !parser_->hasError();
    done_ = true;
    parser_.reset();
}

PageEstimateItem measurePageEstimate(const QByteArray &xhtml)
{
    PageEstimateMeasurer measurer;
    measurer.feed(xhtml, true);
    return measurer.item();
}

QVector<PageEstimateFraction>
pageEstimateTextFractions(const QByteArray &xhtml, const QVector<PageEstimatePosition> &positions,
                          const std::function<bool()> &current)
{
    QVector<PageEstimateFraction> result(positions.size());
    if (positions.isEmpty())
        return result;

    struct Prefix
    {
        qint64 characters = -1, words = -1;
    };

    struct PathNode
    {
        QHash<QPair<QString, int>, int> children;
        QVector<QPair<int, int>> endpoints; // (text offset, result index)
        Prefix start;
        int parent = 0, requests = 0;
    };

    // Share the requested path prefixes. The XML walk follows one edge per
    // element, regardless of how many positions are in other branches.
    QVector<PathNode> paths(1);
    paths[0].start = { 0, 0 };
    QVector<int> leaf;
    for (int i = 0; i < positions.size(); ++i) {
        if (i && i % 128 == 0 && current && !current())
            return result;
        QString rest = positions[i].path;
        int offset = 0;
        const int dot = rest.lastIndexOf('.');
        if (dot > rest.lastIndexOf('/')) {
            offset = qMax(0, rest.mid(dot + 1).toInt());
            rest.truncate(dot);
        }
        int node = 0;
        for (const auto &part : rest.split('/', qt::skipEmptyParts)) {
            const int open = part.indexOf('[');
            const auto name = open < 0 ? part : part.left(open);
            const int index =
                    open < 0 ? 1 : qMax(1, part.mid(open + 1, part.size() - open - 2).toInt());
            const auto key = qMakePair(name, index);
            int next = paths[node].children.value(key, -1);
            if (next < 0) {
                next = paths.size();
                paths[node].children.insert(key, next);
                paths.append(PathNode{});
                paths[next].parent = node;
            }
            node = next;
            ++paths[node].requests;
        }
        paths[node].endpoints.append(qMakePair(offset, i));
        leaf.append(node);
    }
    for (auto &node : paths)
        std::sort(node.endpoints.begin(), node.endpoints.end());

    QVector<Prefix> textOffsets(positions.size());
    qint64 characters = 0;
    LogicalWordCounter wordCounter;
    int wordSkip = 0;
    bool interrupted = false;
    unsigned work = 0;
    bool space = false;
    const auto count = [&](const QString &value, int &i, int codePoints) {
        while (i < value.size() && codePoints-- > 0) {
            if (++work % 4096 == 0 && current && !current()) {
                interrupted = true;
                return;
            }
            const auto unit = value.at(i++);
            char32_t c = unit.unicode();
            if (unit.isHighSurrogate() && i < value.size() && value.at(i).isLowSurrogate())
                c = QChar::surrogateToUcs4(unit, value.at(i++));
            if (!wordSkip)
                wordCounter.append(c);
            if (QChar::isSpace(c)) {
                space = characters > 0;
            } else {
                characters += space ? 2 : 1;
                space = false;
            }
        }
    };

    struct Element
    {
        int path = -1, texts = 0, resolvedOnEntry = 0;
        QHash<QString, int> children;
    };

    QVector<Element> stack(1);
    stack[0].path = 0;
    int resolved = 0;
    bool positiveTarget = false;
    bool body = false;
    QXmlStreamReader reader(xhtml);
    while (!reader.atEnd()) {
        if (interrupted || (++work % 128 == 0 && current && !current()))
            return result;
        const auto token = reader.readNext();
        auto &parent = stack.last();
        if (token == QXmlStreamReader::StartElement) {
            const auto name = reader.name().toString().toLower();
            if (stack.size() == 1 && name == QLatin1String("html"))
                continue;
            if (wordSkip || skipped(name) || name == QLatin1String("svg")
                || name == QLatin1String("rt") || name == QLatin1String("rp"))
                ++wordSkip;
            if (!wordSkip
                && (blockNames().contains(name) || name == QLatin1String("br")
                    || name == QLatin1String("hr")))
                wordCounter.boundary();
            body = body || (stack.size() == 1 && name == QLatin1String("body"));
            Element opened;
            if (parent.path >= 0 && !paths[parent.path].children.isEmpty()) {
                const int index = ++parent.children[name];
                opened.path = paths[parent.path].children.value(qMakePair(name, index), -1);
            }
            if (opened.path >= 0) {
                auto &node = paths[opened.path];
                node.start = { characters, wordCounter.words() };
                opened.resolvedOnEntry = resolved;
                resolved += node.endpoints.size();
                if (!node.endpoints.isEmpty() && characters > 0)
                    positiveTarget = true;
            }
            stack.append(opened);
        } else if (token == QXmlStreamReader::EndElement && stack.size() > 1) {
            if (parent.path >= 0) {
                const auto &node = paths[parent.path];
                // Requests still missing a deeper step use this element's start.
                const int after = parent.resolvedOnEntry + node.requests;
                if (resolved < after && node.start.characters > 0)
                    positiveTarget = true;
                resolved = after;
            }
            if (!wordSkip && blockNames().contains(reader.name().toString().toLower()))
                wordCounter.boundary();
            if (wordSkip)
                --wordSkip;
            stack.removeLast();
        } else if (token == QXmlStreamReader::Characters && body && stack.size() > 1) {
            const auto value = reader.text().toString();
            int at = 0;
            if (value.isEmpty() || reader.isWhitespace()) {
                count(value, at, INT_MAX);
                continue;
            }
            if (parent.path >= 0) {
                const auto key = qMakePair(QStringLiteral("text()"), ++parent.texts);
                const int text = paths[parent.path].children.value(key, -1);
                if (text >= 0) {
                    int previousOffset = 0;
                    for (const auto &endpoint : paths[text].endpoints) {
                        count(value, at, endpoint.first - previousOffset);
                        previousOffset = endpoint.first;
                        textOffsets[endpoint.second] = { characters, wordCounter.words() };
                        ++resolved;
                        positiveTarget = positiveTarget || characters > 0;
                    }
                }
            }
            count(value, at, INT_MAX);
            if (resolved == positions.size() && !positiveTarget && characters > 0)
                break;
        }
    }
    if (interrupted || (current && !current()) || !body || characters <= 0)
        return result;
    // Parents precede children. Propagate the deepest matched start to paths
    // whose element or text node did not exist.
    for (int i = 1; i < paths.size(); ++i)
        if (paths[i].start.characters < 0)
            paths[i].start = paths[paths[i].parent].start;
    for (int i = 0; i < positions.size(); ++i) {
        const auto prefix = textOffsets[i].characters >= 0 ? textOffsets[i] : paths[leaf[i]].start;
        const qint64 target = prefix.characters - (positions[i].previous && prefix.characters > 0);
        result[i] = { qBound(0.0, double(target) / characters, 1.0), prefix.words };
    }
    return result;
}

double pageEstimateTextFraction(const QByteArray &xhtml, const QString &path, bool previous,
                                qint64 *wordsBefore, const std::function<bool()> &current)
{
    const auto result = pageEstimateTextFractions(xhtml, { { path, previous } }, current).first();
    if (result.wordsBefore >= 0 && wordsBefore)
        *wordsBefore = result.wordsBefore;
    return result.fraction;
}
} // namespace kobalt
