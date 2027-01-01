/***************************************************************************
 *   crengine-ng                                                           *
 *   Copyright (C) 2022,2024 Aleksey Chernov <valexlin@gmail.com>          *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or         *
 *   modify it under the terms of the GNU General Public License           *
 *   as published by the Free Software Foundation; either version 2        *
 *   of the License, or (at your option) any later version.                *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the Free Software           *
 *   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,            *
 *   MA 02110-1301, USA.                                                   *
 ***************************************************************************/

#include "crsetup.h"

#if (USE_MD4C == 1)

#include "lvtinydom.h"
#include "mdfmt.h"

#include <climits>
#include <string>

#include <md4c-html.h>

bool DetectMarkdownFormat(LVStreamRef stream, const lString32& fileName) {
    // Check file extension
    lString32 nm = fileName;
    nm = nm.lowercase();
    if (!nm.endsWith(".md"))
        return false;
    // Check file size
    lvsize_t sz = stream->GetSize();
    if (sz < 5 || sz > INT_MAX)
        return false;
    // Checking for compliance with the text format
    LVTextParser textParser(stream, NULL, true);
    bool res = textParser.CheckFormat();
    stream->SetPos(0);
    return res;
}

namespace {
// Blaze: keep a named fragment even in a one-document book. Shared locations,
// highlights and chapter boundaries can then address its text like any other
// reading section. Markdown documents have no host-provided image resources.
class MarkdownWriter final : public ldomDocumentFragmentWriter {
public:
    explicit MarkdownWriter(ldomDocumentWriter *writer)
        : ldomDocumentFragmentWriter(writer, cs32("body"), cs32("DocFragment"), lString32::empty_str) {}

    void OnAttribute(const lChar32 *ns, const lChar32 *name, const lChar32 *value) override {
        if (lStr_cmp(name, "src") != 0)
            ldomDocumentFragmentWriter::OnAttribute(ns, name, value);
    }
};

struct MarkdownOutput {
    size_t limit;
    std::string html;
    bool overflow = false;
};

void appendMarkup(const MD_CHAR *chunk, MD_SIZE size, void *context) {
    auto &output = *static_cast<MarkdownOutput *>(context);
    if (output.overflow || size > output.limit - output.html.size()) {
        output.overflow = true;
        return;
    }
    output.html.append(chunk, size);
}
} // namespace

bool ImportMarkdownDocument(LVStreamRef stream, const lString32 &fileName, ldomDocument *doc,
                            LVDocViewCallback *progressCallback, CacheLoadingCallback *formatCallback, int byteLimit,
                            bool *limitExceeded) {
    const auto overBudget = [limitExceeded] {
        if (limitExceeded)
            *limitExceeded = true;
        return false;
    };
    const auto length = stream->GetSize();
    if (!length)
        return false;
    if (byteLimit <= 0 || length > lvsize_t(byteLimit))
        return overBudget();
    // Blaze: a cache written with more free memory must still fit today.
    const char *htmlBytes = "koblaze.markdown.html.bytes";
    if (doc->openFromCache(formatCallback)) {
        const int size = doc->getProps()->getIntDef(htmlBytes, 0);
        return size > byteLimit ? overBudget() : size > 0;
    }

    MarkdownOutput output;
    output.limit = size_t(byteLimit);
    output.html.reserve(length);
    static const char header[] = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"/></head><body>";
    appendMarkup(header, sizeof(header) - 1, &output);
    {
        std::string rawData(length, '\0');
        lvsize_t count = 0;
        stream->SetPos(0);
        if (stream->Read(&rawData[0], length, &count) != LVERR_OK || count != length)
            return false;
        // Raw HTML must remain text. Only MD4C can introduce markup.
        if (md_html(rawData.c_str(), rawData.length(), appendMarkup, &output,
                    MD_DIALECT_GITHUB | MD_FLAG_NOHTML, MD_HTML_FLAG_XHTML | MD_HTML_FLAG_SKIP_UTF8_BOM))
            return false;
    }
    static const char footer[] = "</body></html>";
    appendMarkup(footer, sizeof(footer) - 1, &output);
    if (output.overflow)
        return overBudget();
    doc->getProps()->setInt(htmlBytes, int(output.html.size()));
    // The parser consumes the generated document before this buffer goes away.
    LVStreamRef markup = LVCreateMemoryStream(&output.html[0], (int)output.html.size(), false, LVOM_READ);
    if (markup.isNull())
        return false;
    ldomDocumentWriter writer(doc);
    MarkdownWriter fragment(&writer);
    fragment.setCodeBase(fileName, cs32("_doc_fragment_0"));
    writer.OnStart(NULL);
    writer.OnTagOpenNoAttr(U"", U"body");
    LVHTMLParser parser(markup, &fragment);
    parser.setProgressCallback(progressCallback);
    bool parsed = parser.CheckFormat() && parser.Parse() && fragment.hasMetBaseTag();
    writer.OnTagClose(U"", U"body");
    writer.OnStop();
    if (!parsed)
        return false;
    // LVExtractFilenameWithoutExtension keeps suffixes longer than six
    // characters, which would leave ".markdown" in the book title.
    lString32 title = LVExtractFilename(fileName);
    for (int i = title.length() - 1; i > 0; --i) {
        if (title[i] == U'.') {
            title = title.substr(0, i);
            break;
        }
    }
    doc->getProps()->setString(DOC_PROP_TITLE, title);
    doc->buildTocFromHeadings();
    return true;
}

#endif
