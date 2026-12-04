#pragma once
#include <lvtinydom.h>
#include <QXmlStreamReader>
#include <QVector>

namespace kobalt::chapterxml {
// Original chapter structure, including text and comments. Offsets count UTF-16 units.
struct Source
{
    struct Node
    {
        QString id, name;
        QVector<int> children;
        int begin = 0, end = 0, parent = -1;
        bool text = false, cdata = false, element = false;
    };

    QVector<Node> nodes;
    QString text;
    int root = -1;

    int body() const
    {
        for (const int child : nodes[root].children)
            if (nodes[child].element && nodes[child].name == QLatin1String("body"))
                return child;
        return -1;
    }

    QString textOf(int node) const
    {
        return text.mid(nodes[node].begin, nodes[node].end - nodes[node].begin);
    }
};

inline bool readSource(ldomDocument *doc, const QString &path, Source &source)
{
    const auto name = Utf8ToUnicode(path.toUtf8().constData());
    auto stream = doc->getContainer()->OpenStream(name.c_str(), LVOM_READ);
    if (stream.isNull() || stream->GetSize() > 16 * 1024 * 1024)
        return false;
    QByteArray xml(int(stream->GetSize()), '\0');
    lvsize_t read = 0;
    if (stream->Read(xml.data(), xml.size(), &read) != LVERR_OK || read != lvsize_t(xml.size()))
        return false;
    auto &nodes = source.nodes;
    auto &text = source.text;
    nodes = QVector<Source::Node>(1);
    text.clear();
    source.root = -1;
    QVector<int> stack{ 0 };
    bool adjacentText = false;
    QXmlStreamReader parser(xml);
    while (!parser.atEnd()) {
        parser.readNext();
        if (!parser.isCharacters())
            adjacentText = false;
        if (parser.isStartElement() || parser.isCharacters() || parser.isComment()) {
            const int parent = stack.last();
            // Adjacent character tokens belong to one DOM text node.
            if (parser.isCharacters() && adjacentText && !nodes[parent].children.isEmpty()
                && nodes[nodes[parent].children.last()].text && !parser.isCDATA()
                && !nodes[nodes[parent].children.last()].cdata) {
                text += parser.text();
                nodes[nodes[parent].children.last()].end = text.size();
                continue;
            }
            const int index = nodes.size();
            Source::Node node;
            node.begin = text.size();
            node.parent = parent;
            node.text = parser.isCharacters();
            node.cdata = parser.isCDATA();
            node.element = parser.isStartElement();
            if (parser.isStartElement()) {
                node.id = parser.attributes().value("id").toString();
                node.name = parser.name().toString();
            }
            if (parser.isCharacters())
                text += parser.text();
            adjacentText = parser.isCharacters();
            node.end = text.size();
            nodes.append(node);
            nodes[parent].children.append(index);
            if (parser.isStartElement()) {
                if (parent == 0)
                    source.root = index;
                stack.append(index);
            }
        } else if (parser.isEndElement()) {
            nodes[stack.takeLast()].end = text.size();
        }
    }
    return !parser.hasError() && source.root >= 0;
}
} // namespace kobalt::chapterxml
