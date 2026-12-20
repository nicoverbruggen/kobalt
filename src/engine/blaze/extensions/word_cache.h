// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef BLAZE_WORD_CACHE_H
#define BLAZE_WORD_CACHE_H

#include "lvtypes.h"
#include <hb.h>
#include <climits>
#include <memory>
#include <unordered_map>
#include <vector>

namespace blaze {

namespace word {
// Layout of a shaped word. After KW_TEXT each character takes four ints:
// code point, 26.6 advance, pixel advance and flags.
enum {
    KW_HASH, KW_LEN, KW_USABLE,
    KW_FIRST_GLYPH, KW_FIRST_END,   // the first glyph and the end of its cluster
    KW_LAST_GLYPH, KW_LAST_CLUSTER, // the last glyph and the character holding its advance
    KW_LAST_ADVANCE,
    KW_KERN_AFTER, KW_KERN_BEFORE,  // kerning with a following or preceding space
    KW_TEXT
};
enum { KW_MAX_LEN = 48 };
enum { KW_UNKNOWN = INT_MIN, KW_UNUSABLE = INT_MIN + 1 };

} // namespace word

// One history per face and run length class. Counting skipped runs as failures
// would keep a class disabled even if every later probe succeeded.
class PairKerningHistory {
public:
    bool shouldTry()
    {
        if (attempts < 16 || failures * 4 < attempts * 3)
            return true;
        if (++skipped < 32)
            return false;
        skipped = 0;
        return true;
    }

    void record(bool usable)
    {
        if (attempts == 1024) {
            attempts /= 2;
            failures /= 2;
        }
        ++attempts;
        if (!usable)
            ++failures;
    }

private:
    unsigned short attempts = 0;
    unsigned short failures = 0;
    unsigned char skipped = 0;
};

class WordCache {
public:
    struct Glyphs {
        std::vector<int> space_kern[2];
        std::vector<int> char_glyph;
        std::vector<int> char_advance;
        std::vector<int> ascii_kern;
        std::unordered_map<unsigned int, int> pair_kern;
    };

    void selectLanguage(hb_language_t language);
    void clear();
    hb_language_t language() const { return active.language; }
    Glyphs & glyphs() { return active.glyphs; }

    // Offsets and pointers survive insertions in the selected language.
    // Selecting a language can discard even the current one at its word limit.
    struct Lookup { unsigned int offset; bool inserted; };
    Lookup findOrAdd(const lChar32 * text, int len, unsigned int hash);
    int * record(unsigned int offset)
    {
        return active.blocks[offset / blockSize].get() + offset % blockSize;
    }

    // Misses must still pass character checks before insertion.
    const int * lookup(const lChar32 * text, int len, unsigned int hash)
    {
        if ( active.table.empty() )
            return nullptr;
        const unsigned int entry = active.table[slotFor(text, len, hash)];
        return entry ? record(entry - 1) : nullptr;
    }

private:
    // Return the slot holding this exact word, or the first free slot.
    unsigned int slotFor(const lChar32 * text, int len, unsigned int hash)
    {
        using namespace word;
        const unsigned int mask = (unsigned int)active.table.size() - 1;
        unsigned int slot = hash & mask;
        for ( ; active.table[slot]; slot = (slot + 1) & mask ) {
            const int * word = record(active.table[slot] - 1);
            if ( word[KW_HASH] != (int)hash || word[KW_LEN] != len )
                continue;
            int k = 0;
            while ( k < len && word[KW_TEXT + 4 * k] == (int)text[k] )
                k++;
            if ( k == len )
                break;
        }
        return slot;
    }

    // Each offset names a block and the position of a complete word in it.
    static constexpr unsigned blockSize = 4096;
    static_assert(word::KW_TEXT + 4 * word::KW_MAX_LEN <= blockSize, "A word must fit in one block");
    struct Language {
        Language() = default;
        Language(Language &&) = default;
        Language &operator=(Language &&) = default;
        hb_language_t language = HB_LANGUAGE_INVALID;
        std::vector<std::unique_ptr<int[]>> blocks;
        unsigned next = 0;
        std::vector<unsigned int> table; // record offset plus one, zero for an empty slot
        unsigned int count = 0;
        Glyphs glyphs;
    };
    Language active;
    std::vector<Language> others;
};

} // namespace blaze
#endif
