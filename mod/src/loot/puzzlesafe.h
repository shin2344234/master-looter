#pragma once
#include <cstddef>

// The puzzle safes under /00_common/treasurebox/ and the prize inside them.
// Kept apart from the engine so the names can be checked without a game
// (tests/ml_tests.cpp).
namespace ml::loot
{
    // `word`, in lower case, anywhere in `node`, whatever case that is in.
    inline bool SafeWord(const char* node, const char* word)
    {
        const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c | 0x20) : c; };
        for (const char* p = node; *p; ++p)
        {
            size_t i = 0;
            while (word[i] && low(p[i]) == word[i]) ++i;
            if (!word[i]) return true;
        }
        return false;
    }

    // erikem007, Nexus posts tab, 21 December 2026, issue #259: the mod took
    // the Dagger of Radiance and its puzzle was solved for them. The Dagger's
    // own prefab says "quest" and is refused everywhere, but a safe does not
    // hold that prefab. It holds gimmick_item_dropset_treasurebox_01, one
    // object that stands for any of 33 prizes and names none of them until it
    // is taken, so the quest rule had nothing to read and the Containers
    // switch alone decided. Every parent named for that object in the saved
    // logs is one of these safes. With Unidentified nodes on, the dials,
    // buttons and drawing pieces were armed and gathered as well.
    //
    // The game's own groups for these prefabs are all Puzzle_TreasureBox_*.
    // The plain chests beside them, gimmick_treasurebox_01 to _07, the plain
    // safe gimmick_treasurebox_safe_01 and the item boxes, are in none of
    // those groups and are not matched. Neither is the worn helm prefab
    // gimmick_equip_treasurebox_finder.
    //
    // `prizes` is the LootSafePrizes switch. It lets the prize object through
    // and nothing else, so the parts of a lock are refused either way.
    inline bool SafePrize(const char* node) { return node && SafeWord(node, "gimmick_item_dropset_treasurebox_"); }
    inline bool PuzzleSafe(const char* node, bool prizes = false)
    {
        if (!node) return false;
        if (SafePrize(node)) return !prizes;
        static const char* const kWords[] = {
            "gimmick_treasurebox_dial_safe_", "gimmick_treasurebox_allbutton_",
            "gimmick_treasurebox_padlock_", "gimmick_treasurebox_jigsaw_",
            "gimmick_treasurebox_fitnumber_", "gimmick_treasurebox_musicbox_",
            "gimmick_treasurebox_onetouchdrawing_", "gimmick_treasurebox_scroll_" };
        for (const char* w : kWords) if (SafeWord(node, w)) return true;
        return false;
    }
}
