#pragma once
#include <cstdint>
#include <limits>

// GroupItemLog, issue #253. ColMoutarde sent a patch against 1.6.68 that
// folds a pickup line into one of the same item still waiting in the game's
// item log queue, so fifty stones queue as one "Stone x50" line instead of
// fifty lines and fifty pickup sounds. This is that idea, kept free of game
// memory so the tests can drive it.
//
// The queue is the ring at panel+0x158 that the push at the redirected call
// fills and the panel's update empties, read from exe 1.0.0.3850:
//
//   push (+0xFAB0B0)   slot = tail % capacity; tail += 1; array[slot] = line; count += 1
//   pop  (+0xFA516B)   slot = head % capacity; head += 1; take array[slot]; count -= 1,
//                      and head and tail both go back to 0 when count reaches 0
//
// so the lines waiting, oldest first, are array[(head + i) % capacity] for i
// below count. The line on screen has already been popped and is never in
// the ring, so it is never changed.
//
// A line is an ItemLogData, built by +0xFA4020 or +0xFA40C0: kind byte at +8
// (0 for an item), the item struct copied in at +0x18 with its row at +0x20
// and its count at +0x28, a second copy of that count at +0xE0, a qword at
// +0xE8 that the first builder zeroes and the second fills, a category byte
// at +0xF0, a u16 at +0xF2, and a u16 at +0xF4 the builders set to 0xFFFF.
namespace ml::loot::itemlog
{
    struct Queue
    {
        uint32_t head = 0, tail = 0, count = 0, capacity = 0;
    };

    struct Line
    {
        uintptr_t address = 0;
        uint16_t  row = 0xFFFF;
        uint8_t   kind = 0xFF;
        uint8_t   category = 0;
        uint16_t  qualifier = 0;
        uint16_t  relatedRow = 0xFFFF;
        uint64_t  annotation = 0;
        int64_t   count = 0;
        int64_t   countMirror = 0;
    };

    // A plain item line as the first builder makes it, with both counts the
    // same and positive. Anything else keeps its own line.
    inline bool Ordinary(const Line& l)
    {
        return l.address && l.kind == 0 && l.row != 0xFFFF && l.relatedRow == 0xFFFF
            && l.annotation == 0 && l.count > 0 && l.count == l.countMirror;
    }

    inline bool Sane(const Queue& q)
    {
        return q.capacity && q.capacity <= 65536 && q.count <= q.capacity
            && (uint64_t{q.head} + q.count) % q.capacity == q.tail % q.capacity;
    }

    // Why a line was not folded into one already waiting.
    enum class Result { Merged, NotOrdinary, EmptyQueue, BadQueue, NoMatch, Overflow, WriteFailed };

    inline const char* Why(Result r)
    {
        switch (r)
        {
        case Result::Merged:      return "merged";
        case Result::NotOrdinary: return "it is not a plain item line";
        case Result::EmptyQueue:  return "nothing is waiting in the queue";
        case Result::BadQueue:    return "the queue does not read the way the push writes it";
        case Result::NoMatch:     return "no waiting line is the same item";
        case Result::Overflow:    return "the total would overflow";
        case Result::WriteFailed: return "the waiting line changed or could not be written";
        }
        return "?";
    }

    // read(slot, line) fills a waiting line and answers false when it cannot.
    // write(slot, line, total) sets both counts on that line and answers false
    // when the line is no longer the one read. The first waiting line of the
    // same item, category and qualifier takes the count, so different items
    // keep their order. On Merged, *slotOut and *totalOut say where and what.
    template <class Read, class Write>
    Result MergePending(const Queue& q, const Line& incoming, Read&& read, Write&& write,
                        uint32_t* slotOut = nullptr, int64_t* totalOut = nullptr, Line* pendingOut = nullptr)
    {
        if (!Ordinary(incoming)) return Result::NotOrdinary;
        if (!q.count) return Result::EmptyQueue;
        if (!Sane(q)) return Result::BadQueue;
        for (uint32_t i = 0; i < q.count; ++i)
        {
            const uint32_t slot = static_cast<uint32_t>((uint64_t{q.head} + i) % q.capacity);
            Line p;
            if (!read(slot, p) || !Ordinary(p) || p.address == incoming.address) continue;
            if (p.row != incoming.row || p.category != incoming.category || p.qualifier != incoming.qualifier) continue;
            if (incoming.count > (std::numeric_limits<int64_t>::max)() - p.count) return Result::Overflow;
            const int64_t total = p.count + incoming.count;
            if (!write(slot, p, total)) return Result::WriteFailed;
            if (slotOut) *slotOut = slot;
            if (totalOut) *totalOut = total;
            if (pendingOut) *pendingOut = p;
            return Result::Merged;
        }
        return Result::NoMatch;
    }
}
