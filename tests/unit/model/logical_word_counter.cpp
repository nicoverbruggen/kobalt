#include "model/chapter.h"
#include "model/logical_word_counter.h"

#include "check.h"

#include <QString>
#include <QVector>

#include <string>

namespace {
qint64 words(const char *text)
{
    kobalt::LogicalWordCounter counter;
    for (const auto character : QString::fromUtf8(text).toUcs4()) {
        counter.append(char32_t(character));
    }
    return counter.words();
}
} // namespace

int main()
{
    // Exercise every ASCII value in a full batch, including connectors
    // split between calls. The final suffix checks the carried state.
    for (char32_t c = 0; c < 128; ++c) {
        std::u32string sample = U"word-one 0123456abcdefghijklmnop";
        sample += c;
        sample +=
                U"abcdefghijklmno AB cd'ef--gひらがな 中文 café\u0301\u00ad123 abcdefghijklmnopqrstuvwxyz";
        for (int split = 0; split <= int(sample.size()); ++split) {
            kobalt::LogicalWordCounter scalar, batch;
            batch.appendRun(sample.data(), split);
            for (int i = 0; i < split; ++i)
                scalar.append(sample[i]);
            require(batch.words() == scalar.words(), "Batched count changed a prefix");
            batch.appendRun(sample.data() + split, int(sample.size()) - split);
            for (int i = split; i < int(sample.size()); ++i)
                scalar.append(sample[i]);
            batch.append('-');
            batch.append('a');
            scalar.append('-');
            scalar.append('a');
            require(batch.words() == scalar.words(), "Batched count changed an inline word");
        }
    }
    require(words("") == 0 && words(" . -- ' ’  😀 ") == 0,
            "Punctuation or symbols counted as words");
    require(words("rainbow don't Reader’s café café co­operation A𐐀word 123") == 8,
            "Latin, marks, internal apostrophes, soft hyphens or supplementary letters split");
    require(words("one--two one-two one‑two") == 4, "Repeated punctuation joined separate words");
    require(words("日本語中文 عربي كلمتان עברית שלום 한국어 문장 ภาษาไทย") == 12,
            "The documented multilingual text-unit policy changed");
    kobalt::LogicalWordCounter counter;
    for (const char value : std::string("rain")) {
        counter.append(value);
    }
    for (const char value : std::string("bow")) {
        counter.append(value);
    }
    require(counter.words() == 1, "Inline text chunks split a word");
    counter.boundary();
    counter.append('x');
    require(counter.words() == 2, "Block boundary joined two words");
    puts("PASS: logical word counter preserves text chunks and the experimental Unicode policy");
}
