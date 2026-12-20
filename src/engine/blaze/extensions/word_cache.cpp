// SPDX-License-Identifier: GPL-2.0-or-later
#include "crsetup.h"
#if USE_FREETYPE == 1 && USE_HARFBUZZ == 1
#include "word_cache.h"
#include <cassert>
#include <utility>

namespace blaze {

void WordCache::clear()
{
    others.clear();
    active = Language{};
}

void WordCache::selectLanguage(hb_language_t language)
{
    constexpr size_t max_inactive_languages = 8;
    constexpr unsigned int max_words = 50000;
    if ( active.language != language ) {
        size_t slot = 0;
        while ( slot < others.size() && others[slot].language != language )
            slot++;
        if ( slot == others.size() ) {
            if ( others.size() >= max_inactive_languages )
                others.erase(others.begin());
            others.emplace_back();
            slot = others.size() - 1;
            others[slot].language = language;
        }
        std::swap(active, others[slot]);
    }
    if (active.count > max_words) {
        active = Language{};
        active.language = language;
    }
}

WordCache::Lookup WordCache::findOrAdd(const lChar32 * text, int len, unsigned int hash)
{
    using namespace word;
    assert(len > 0 && len <= KW_MAX_LEN);
    if ( active.table.empty() )
        active.table.assign(4096, 0);
    const unsigned int slot = slotFor(text, len, hash);
    if ( active.table[slot] )
        return { active.table[slot] - 1, false };
    // A new word.
    const unsigned int needed = KW_TEXT + 4 * len;
    const unsigned int used = active.next % blockSize;
    if ( used && needed > blockSize - used )
        active.next += blockSize - used;
    if ( active.next % blockSize == 0 )
        active.blocks.emplace_back(std::unique_ptr<int[]>(new int[blockSize]()));
    const unsigned int offset = active.next;
    active.next += needed;
    int * word = record(offset);
    word[KW_HASH] = (int)hash;
    word[KW_LEN] = len;
    word[KW_KERN_AFTER] = KW_UNKNOWN;
    word[KW_KERN_BEFORE] = KW_UNKNOWN;
    for ( int k = 0; k < len; k++ )
        word[KW_TEXT + 4 * k] = (int)text[k];
    active.table[slot] = offset + 1;
    active.count++;
    if ( active.count * 2 > active.table.size() ) {
        std::vector<unsigned int> table(active.table.size() * 2, 0);
        const unsigned int mask = (unsigned int)table.size() - 1;
        for ( size_t old = 0; old < active.table.size(); old++ ) {
            if ( !active.table[old] )
                continue;
            unsigned int to = (unsigned int)record(active.table[old] - 1)[KW_HASH] & mask;
            while ( table[to] )
                to = (to + 1) & mask;
            table[to] = active.table[old];
        }
        active.table.swap(table);
    }
    return { offset, true };
}

} // namespace blaze
#endif
