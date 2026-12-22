#pragma once

#include "lvtinydom.h"
#include "lvxml.h"

#include <memory>
#include <vector>

namespace blaze {
class NcxPageListWriter : public ldomDocumentWriter
{
public:
    using ldomDocumentWriter::ldomDocumentWriter;

    ldomNode *OnTagOpen(const lChar32 *ns, const lChar32 *name) override
    {
        if (!skipped.empty()) {
            skipped.push_back(_document->getElementNameIndex(name));
            return nullptr;
        }
        auto *node = ldomDocumentWriter::OnTagOpen(ns, name);
        if (node && !lStr_cmp(name, U"navMap")) {
            auto *parent = node->getParentNode();
            if (parent && parent->getNodeName() == U"ncx"
                && parent->getParentNode() == _document->getRootNode())
                skipped.push_back(node->getNodeId());
        }
        return node;
    }

    void OnAttribute(const lChar32 *ns, const lChar32 *name, const lChar32 *value) override
    {
        if (skipped.size() <= 1)
            ldomDocumentWriter::OnAttribute(ns, name, value);
    }

    void OnTagBody() override
    {
        if (skipped.size() <= 1)
            ldomDocumentWriter::OnTagBody();
    }

    void OnText(const lChar32 *text, int len, lUInt32 flags) override
    {
        if (skipped.empty())
            ldomDocumentWriter::OnText(text, len, flags);
    }

    void OnTagClose(const lChar32 *ns, const lChar32 *name, bool selfClosing) override
    {
        if (!skipped.empty()) {
            // The DOM writer can recover mismatched tags by popping intervening
            // elements. Let it rebuild the full document if this happens here.
            if (skipped.back() != _document->getElementNameIndex(name)) {
                _parser->Stop();
                return;
            }
            skipped.pop_back();
            if (!skipped.empty())
                return;
        }
        ldomDocumentWriter::OnTagClose(ns, name, selfClosing);
    }

    bool needsFullParse() const { return !skipped.empty(); }

private:
    std::vector<lUInt16> skipped;
};

// Most books have no page list. An element name cannot be escaped in XML, so a
// search of the bytes is enough for every encoding that keeps ASCII as it is.
inline bool mayHaveNcxPageList(LVStreamRef stream)
{
    static const char name[] = "pagelist";
    const size_t length = sizeof(name) - 1;
    size_t matched = 0;
    lUInt8 bytes[4096];
    lvsize_t count = 0;
    while (stream->Read(bytes, sizeof(bytes), &count) == LVERR_OK && count > 0) {
        for (lvsize_t i = 0; i < count; ++i) {
            if (!bytes[i])
                return true; // UTF-16 or UTF-32
            const char byte = char(bytes[i] >= 'A' && bytes[i] <= 'Z' ? bytes[i] + 32 : bytes[i]);
            // No start of the name occurs again inside it, except for its first letter.
            matched = byte == name[matched] ? matched + 1 : byte == name[0] ? 1 : 0;
            if (matched == length)
                return true;
        }
    }
    return false;
}

inline ldomDocument *parseNcxPageList(LVStreamRef stream)
{
    if (!mayHaveNcxPageList(stream))
        return nullptr;
    if (stream->SetPos(0) != 0)
        return nullptr;
    if (ldomDocument::koblazeFreeDocumentSlots() <= 0)
        return nullptr;
    {
        std::unique_ptr<ldomDocument> doc(new ldomDocument());
        doc->setDocFlags(0);
        NcxPageListWriter writer(doc.get());
        LVXMLParser parser(stream, &writer);
        if (!parser.CheckFormat())
            return nullptr;
        const bool parsed = parser.Parse();
        if (!writer.needsFullParse())
            return parsed ? doc.release() : nullptr;
    }
    return LVParseXMLStream(stream);
}
} // namespace blaze
