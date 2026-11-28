#pragma once
#include <cstdint>

// Where a hand drop's landing spot sits in the discard request, by the body
// length the request carries at +3. DROP.md has both layouts.
//
// 2.03.00 sent a 230-byte body: the inventory key, the slot and the amount,
// then the spot as three floats at +0x11. On 1.0.0.3840 the body is 234
// bytes. Key, slot and amount have not moved, but the transform behind them
// is a 222-byte block and the spot is its field at +0xC0, which is +0xD1 in
// the packet: the parser's reader (+0x279AD90) fills the block from +0x11 in
// order, and the drop routine's zero test (+0x279AC00) reads +0xC0 of it.
// At +0x11 that build carries something else, so reading it there handed the
// scan a spot that had nothing to do with the drop.
//
// 0 means the length is one nobody has read, and the scan then measures from
// where the player stood when it heard of the drop.
namespace ml::loot
{
    constexpr uint16_t kDiscardBody2030 = 230;
    constexpr uint16_t kDiscardBody3840 = 234;

    inline unsigned DiscardSpotOffset(uint16_t bodyLen)
    {
        if (bodyLen == kDiscardBody2030) return 0x11;
        if (bodyLen == kDiscardBody3840) return 0xD1;
        return 0;
    }
}
