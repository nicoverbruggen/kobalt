#pragma once
#include "model/logical_word_counter.h"
#include <QByteArray>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

class QXmlStreamReader;

namespace kobalt {
// Resolve XHTML character names within the XML text token, without loading a DTD.
void useXhtmlEntities(QXmlStreamReader &reader);

struct PageEstimateBlock
{
    enum Kind : quint8 {
        // Prose: a paragraph or another block of running text.
        Text,
        // One line of verse: text that a line break ends, and the text after
        // the last line break of the same block.
        Line,
        // Text in a table cell.
        Cell,
        // A heading.
        Heading,
        Image,
        Rule
    };

    // The width of the text on one endless line, in units of the body font
    // size. It includes the larger font of a heading.
    float width = 0;
    // The characters of the item before the end of this block, with one
    // space between words. They place a slice of the engine on the blocks.
    qint32 end = 0;
    // The font size of the block relative to the body text.
    float scale = 1;
    // How many indented ancestors the block has: lists and quotations.
    quint8 depth = 0;
    Kind kind = Text;
    // The quotations, list items and table rows that start after the block
    // before this one and before the end of this one.
    quint8 quotes = 0, listItems = 0, rows = 0;
};

struct PageEstimateItem
{
    QVector<PageEstimateBlock> blocks;
    // The characters of the text, with one space between words.
    qint32 characters = 0;
    // Source text words, before CSS visibility is known.
    qint64 words = 0;
    // False when the XHTML is not well formed. The blocks then cover the
    // text before the error.
    bool parsed = false;
};

// The size of one part of the XHTML that the reader measures in one step,
// in bytes. On the desktop one part takes well under a millisecond.
constexpr int pageEstimatePart = 8 * 1024;

// Reads one spine item in parts, so that the reader can stop between them.
class PageEstimateMeasurer
{
public:
    PageEstimateMeasurer();
    ~PageEstimateMeasurer();
    PageEstimateMeasurer(const PageEstimateMeasurer &) = delete;
    PageEstimateMeasurer &operator=(const PageEstimateMeasurer &) = delete;

    // Reads the next part of the XHTML. `last` says that no more follows.
    void feed(const QByteArray &chunk, bool last);

    bool done() const { return done_; }

    // The result, complete when done() is true.
    const PageEstimateItem &item() const { return item_; }

private:
    void flush(PageEstimateBlock::Kind kind);
    void start(const QString &name);
    void end(const QString &name);
    void text(const QChar *text, int length);

    std::unique_ptr<QXmlStreamReader> parser_;
    PageEstimateItem item_;
    LogicalWordCounter wordCounter_;
    int wordSkip_ = 0;
    QVector<float> scales_{ 1 };
    float width_ = 0;
    qint32 characters_ = 0;
    int depth_ = 0, skip_ = 0, cells_ = 0, headings_ = 0;
    quint8 quotes_ = 0, listItems_ = 0, rows_ = 0;
    bool content_ = false, pendingSpace_ = false, broken_ = false, done_ = false;
};

// Reads one spine item at once.
PageEstimateItem measurePageEstimate(const QByteArray &xhtml);

// The part of the text of one spine item before a position, from 0 to 1,
// counted in its XHTML. `path` is the part of an engine position after its
// spine item, such as "/body[1]/div[2]/p/text()[1].12": the elements from
// <body>, each with its index among the siblings of the same name, counted
// from one, then a text node and the characters before the position in it.
// Where the XHTML does not have a step, the position is at the start of the
// deepest element found. Negative when the XHTML has no text in <body>.
double pageEstimateTextFraction(const QByteArray &xhtml, const QString &path, bool previous = false,
                                qint64 *wordsBefore = nullptr,
                                const std::function<bool()> &current = {});

struct PageEstimatePosition
{
    QString path;
    bool previous = false;
};

struct PageEstimateFraction
{
    double fraction = -1;
    qint64 wordsBefore = -1;
};

// Resolve positions in the same spine item in one read, in input order.
// An interrupted read leaves every fraction and word count at -1.
// Only a complete scan of a textless body sets emptyBody.
QVector<PageEstimateFraction>
pageEstimateTextFractions(const QByteArray &xhtml, const QVector<PageEstimatePosition> &positions,
                          const std::function<bool()> &current = {}, bool *emptyBody = nullptr);
} // namespace kobalt
