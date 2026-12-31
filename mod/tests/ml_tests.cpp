// Checks that need no game: the break verdict's timing, the protected-tag
// rule against the shipped item table, and how [NotVeins] lines load.
//
//   ninja -C build ml_tests && build\ml_tests.exe
//
// Exit code 0 when every check passes. Settings::Load refreshes the settings
// copy under LOCALAPPDATA, so the test points LOCALAPPDATA at a folder of its
// own before anything reads it, and the player's real copy is never touched.
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "core/creaturedb.h"
#include "core/itemdb.h"
#include "core/paths.h"
#include "core/rules.h"
#include "core/faultregs.h"
#include "core/settings.h"
#include "loot/breakjudge.h"
#include "loot/discardlayout.h"
#include "loot/farhook.h"
#include "loot/itemlog_merge.h"
#include "loot/puzzlesafe.h"
#include "loot/scanretry.h"
#include "loot/respawn.h"

using namespace ml;
using loot::BreakVerdict;
using loot::JudgeBreak;
using loot::NextScanRetryMs;
using loot::IsRespawnOf;
using loot::DiscardSpotOffset;

static int g_failed = 0, g_passed = 0;

static void Check(bool ok, const char* what)
{
    if (ok) { ++g_passed; return; }
    ++g_failed;
    printf("FAIL  %s\n", what);
}

static bool Prot(const Rules::Verdict& v) { return v.rule && strcmp(v.rule, "protected") == 0; }

static void BreakTiming()
{
    // LuxDragon, 28 October 2026, rock_b_0011 eid B01000D0, times from the
    // queue: the old clock judged it at +1634, the break ran at +1712 and the
    // drop landed at +1768.
    const uint32_t q = 1000000;
    Check(JudgeBreak(q + 1634, q, 0, false) == BreakVerdict::Wait, "a queued break that has not run yet is not judged");
    Check(JudgeBreak(q + 1740, q, q + 1712, false) == BreakVerdict::Wait, "28 ms after the break ran is too soon to judge");
    Check(JudgeBreak(q + 1768, q, q + 1712, true) == BreakVerdict::Vein, "the drop at +1768 makes it a vein");
    Check(JudgeBreak(q + 3211, q, q + 1712, false) == BreakVerdict::Wait, "1499 ms after the run is still inside the window");
    Check(JudgeBreak(q + 3212, q, q + 1712, false) == BreakVerdict::NotVein, "1500 ms of silence after the run is not a vein");
    Check(JudgeBreak(q + 9999, q, 0, false) == BreakVerdict::Wait, "a break still queued at 9999 ms is waited on");
    Check(JudgeBreak(q + 10000, q, 0, false) == BreakVerdict::NeverRan, "a break that never ran in 10 s teaches nothing");
    Check(JudgeBreak(q + 10000, q, 0, true) == BreakVerdict::Vein, "a drop with no recorded run still counts");
    Check(JudgeBreak(q + 2000, q, q - 50, false) == BreakVerdict::Wait, "a run time from an earlier break of the same entity is ignored");
    // GetTickCount wraps every 49.7 days.
    const uint32_t w = 0xFFFFFF00u;
    Check(JudgeBreak(w + 1549, w, w + 50, false) == BreakVerdict::Wait, "wrap: 1499 ms after the run is still waited on");
    Check(JudgeBreak(w + 1550, w, w + 50, false) == BreakVerdict::NotVein, "wrap: judged across the tick counter wrapping");
}

static void DiscardLayout()
{
    // Demon9886, issue #248: items dropped out of the bag went straight back
    // in. The spot is where 2.03.00 put it and where 1.0.0.3840 puts it now.
    Check(DiscardSpotOffset(230) == 0x11, "a 230-byte discard body has its spot at +0x11");
    Check(DiscardSpotOffset(234) == 0xD1, "a 234-byte discard body has its spot at +0xD1");
    Check(DiscardSpotOffset(234) + 12 <= 5u + 234u, "the 3840 spot ends inside the packet");
    Check(DiscardSpotOffset(0) == 0 && DiscardSpotOffset(229) == 0 && DiscardSpotOffset(240) == 0,
          "a body length nobody has read gives no spot");

    // thricereckless-SS, issue #252: every body search on 3840 was left
    // unjudged because the context had moved from +0x250. The bytes are the
    // drop routine's own, +0x2FB30A9 and +0x2FB2D6F on 1.0.0.3850.
    const uint8_t ctxLoad[] = { 0xB9, 0x60, 0x02, 0x00, 0x00, 0x48, 0x8D, 0x95, 0xA0, 0x00, 0x00, 0x00,
                                0x48, 0x8B, 0x75, 0x80, 0x48, 0x8B, 0x0C, 0x31 };
    const uint8_t worldByte[] = { 0xB9, 0xFB, 0x01, 0x00, 0x00, 0x48, 0x8B, 0x1D, 0xF5, 0xE1, 0x43, 0x04,
                                  0x80, 0x3C, 0x01, 0x00, 0x48, 0x0F, 0x45, 0x1D };
    Check(loot::ContextOffsetIn(ctxLoad, sizeof ctxLoad) == 0x260, "the 3840 drop routine loads its context at +0x260");
    Check(loot::ContextOffsetIn(worldByte, sizeof worldByte) == 0, "the world-root byte test is not taken for the context");
    std::vector<uint8_t> both(worldByte, worldByte + sizeof worldByte);
    both.insert(both.end(), ctxLoad, ctxLoad + sizeof ctxLoad);
    Check(loot::ContextOffsetIn(both.data(), both.size()) == 0x260, "the context is found past the world-root byte");
    Check(loot::ContextOffsetIn(ctxLoad, sizeof ctxLoad - 1) == 0, "a load cut off by the end of the code is not read");
}

// GroupItemLog, issue #253, ColMoutarde. A ring laid out the way the game's
// push fills it: slot = tail % capacity.
struct FakeLog
{
    loot::itemlog::Queue q;
    std::vector<loot::itemlog::Line> slots;
    uintptr_t next = 0x1000;
    explicit FakeLog(uint32_t cap) { q.capacity = cap; slots.resize(cap); }
    loot::itemlog::Line Make(uint16_t row, int64_t n)
    {
        loot::itemlog::Line l;
        l.address = next += 0x100; l.kind = 0; l.row = row; l.count = n; l.countMirror = n;
        return l;
    }
    void Push(const loot::itemlog::Line& l) { slots[q.tail % q.capacity] = l; ++q.tail; ++q.count; }
    void Pop() { ++q.head; if (!--q.count) q.head = q.tail = 0; }
    loot::itemlog::Result Offer(const loot::itemlog::Line& in)
    {
        auto r = loot::itemlog::MergePending(q, in,
            [&](uint32_t s, loot::itemlog::Line& p) { p = slots[s]; return true; },
            [&](uint32_t s, const loot::itemlog::Line& p, int64_t total)
            {
                if (slots[s].address != p.address) return false;
                slots[s].count = slots[s].countMirror = total;
                return true;
            });
        if (r != loot::itemlog::Result::Merged) Push(in);
        return r;
    }
    const loot::itemlog::Line& Waiting(uint32_t i) const { return slots[(q.head + i) % q.capacity]; }
};

static void ItemLogGrouping()
{
    using loot::itemlog::Result;
    FakeLog log(8);
    Check(log.Offer(log.Make(1319, 1)) == Result::EmptyQueue, "the first stone queues on its own");
    for (int i = 0; i < 199; ++i) log.Offer(log.Make(1319, 1));
    Check(log.q.count == 1 && log.Waiting(0).count == 200 && log.Waiting(0).countMirror == 200,
          "200 stones picked up while one waits make one line of 200");

    FakeLog mix(8);
    mix.Offer(mix.Make(1319, 1));
    mix.Offer(mix.Make(1338, 2));
    Check(mix.Offer(mix.Make(1319, 3)) == Result::Merged, "a stone joins the waiting stone line past a timber line");
    Check(mix.q.count == 2 && mix.Waiting(0).row == 1319 && mix.Waiting(0).count == 4 && mix.Waiting(1).row == 1338
          && mix.Waiting(1).count == 2, "different items keep their own lines in their order");
    mix.Pop();
    Check(mix.Offer(mix.Make(1319, 1)) == Result::NoMatch, "a stone after the stone line left the queue gets a new line");
    Check(mix.q.count == 2 && mix.Waiting(1).row == 1319 && mix.Waiting(1).count == 1, "the new stone line waits behind timber");

    FakeLog wrap(4);
    for (int i = 0; i < 3; ++i) { wrap.Offer(wrap.Make(static_cast<uint16_t>(10 + i), 1)); }
    wrap.Pop(); wrap.Pop();
    wrap.Offer(wrap.Make(20, 1));
    wrap.Offer(wrap.Make(21, 1));
    Check(wrap.q.tail == 5 && wrap.q.head == 2, "the ring has wrapped past its capacity");
    Check(wrap.Offer(wrap.Make(21, 5)) == Result::Merged && wrap.Waiting(2).count == 6, "a line in the wrapped part is found");

    FakeLog odd(8);
    odd.Offer(odd.Make(1319, 1));
    auto other = odd.Make(1319, 1); other.category = 3;
    Check(odd.Offer(other) == Result::NoMatch, "a line of another category keeps its own line");
    auto noted = odd.Make(1319, 1); noted.annotation = 7;
    Check(odd.Offer(noted) == Result::NotOrdinary, "a line with an annotation keeps its own line");
    auto split = odd.Make(1319, 2); split.countMirror = 1;
    Check(odd.Offer(split) == Result::NotOrdinary, "a line whose two counts disagree keeps its own line");
    auto none = odd.Make(0xFFFF, 1);
    Check(odd.Offer(none) == Result::NotOrdinary, "a line with no item row keeps its own line");
    auto zero = odd.Make(1319, 0);
    Check(odd.Offer(zero) == Result::NotOrdinary, "a line of zero keeps its own line");

    FakeLog big(4);
    big.Offer(big.Make(1319, (std::numeric_limits<int64_t>::max)() - 1));
    Check(big.Offer(big.Make(1319, 2)) == Result::Overflow, "a total past the largest count is not written");
    Check(big.Waiting(0).count == (std::numeric_limits<int64_t>::max)() - 1, "the waiting line is untouched on overflow");

    loot::itemlog::Queue bad; bad.capacity = 4; bad.count = 2; bad.head = 0; bad.tail = 3;
    Check(!loot::itemlog::Sane(bad), "a ring whose head, count and tail disagree is refused");
    loot::itemlog::Queue none0; none0.capacity = 0; none0.count = 1;
    Check(!loot::itemlog::Sane(none0), "a ring with no capacity is refused");
}

static void ScanRetry()
{
    // SoulCaliburSK, bug 1166149: one fault used to leave looting off until a
    // restart. The wait after a fault never runs past five minutes now.
    Check(NextScanRetryMs(0, 0) == 5000, "the first fault waits 5 s");
    Check(NextScanRetryMs(5000, 6000) == 10000, "a second fault soon after doubles the wait");
    Check(NextScanRetryMs(160000, 170000) == 300000, "the wait stops at 5 minutes");
    Check(NextScanRetryMs(300000, 310000) == 300000, "and stays there while faults keep coming");
    Check(NextScanRetryMs(300000, 600000) == 5000, "ten clean minutes put it back to 5 s");
    uint32_t w = 0, total = 0;
    for (int i = 0; i < 40; ++i) { w = NextScanRetryMs(w, w + 1); total += w; }
    Check(w == 300000 && total < 40u * 300000u, "forty faults in a row never wait longer than 5 minutes each");
}

static void Respawns()
{
    // omegadragonr2, issue #232: at the Hernand teleport rat B010016A was
    // caught at 26.861 and B0100252 turned up on the same spot 3.4 s later,
    // then a new one every 0.6 s. The replacement is left alone.
    const uint32_t caught = 26861, next = 30268;
    Check(IsRespawnOf(0xB0100252, next, next, 0xB010016A, caught, 0.0f), "a rat listed on the caught one's spot after the catch is a respawn");
    Check(IsRespawnOf(0xB0100259, 30884, 30884, 0xB0100252, next - 1, 1.0f), "and so is the next one 0.6 s later");
    Check(IsRespawnOf(0xB0100252, caught, caught + 600, 0xB010016A, caught, 0.0f), "one listed in the same pass as the catch counts too");
    Check(!IsRespawnOf(0xB0100252, caught - 600, next, 0xB010016A, caught, 0.0f), "a creature listed before the catch was already there");
    Check(!IsRespawnOf(0xB010016A, next, next, 0xB010016A, caught, 0.0f), "the caught creature is not its own respawn");
    Check(!IsRespawnOf(0xB0100252, next, next, 0xB010016A, caught, 4.0f * 4.0f), "4 m away is a different creature");
    Check(!IsRespawnOf(0xB0100252, caught + 20001, caught + 20001, 0xB010016A, caught, 0.0f), "twenty seconds on, the catch no longer counts");
    const uint32_t w = 0xFFFFF000u;
    Check(IsRespawnOf(1, w + 0x2000, w + 0x2000, 2, w, 0.0f), "judged across the tick counter wrapping");
    Check(!IsRespawnOf(1, w - 1, w + 0x2000, 2, w, 0.0f), "and a creature listed before a catch near the wrap is still old");
}

// Issue #235. The sea creatures the game lets you ride are marked in the
// shipped creature table and nothing else is, so a registered manta ray or a
// wild shark is never caught while the small fish still are.
static void SeaMounts()
{
    Check(CreatureDb::Load(), "the creature table loads");
    const char* mounts[] = { "Animal_MantaRay_Wild_1", "Animal_Giant_MantaRay_Wild_1", "Animal_pink_MantaRay_Wild_1",
                             "Animal_EagleRay_Wild_1", "Animal_LightningRay_Wild_1", "Animal_Shark_Wild_1",
                             "Animal_hammerhead_shark_Wild_1", "Animal_Giant_Shark_Wild_1", "Animal_gold_Shark_Wild_1",
                             "Animal_Orca_Wild_1", "Animal_Dolphin_Wild_1", "Animal_Pink_Dolphin_Wild_1",
                             "Animal_OceanSunfish_Wild_1", "Animal_Big_Sturgeon_Wild_1", "Animal_PaddleFish_Wild_39101",
                             "Animal_SevenGill_Wild_39102" };
    int marked = 0;
    for (const char* k : mounts)
    {
        const Creature* cr = CreatureDb::ByKey(k);
        Check(cr && cr->mount, k);
        if (cr && cr->mount) ++marked;
    }
    Check(marked == 16, "all sixteen sea mounts are marked");
    // Small fish stay catchable, and the striped marlin, which carries no ride
    // interaction, is left to the switches. The cat carries Shark_Ride in its
    // record and is not a fish, so it is not marked either.
    const char* notMounts[] = { "Animal_Insect_Lobster", "Animal_Normal_Mackerel_Wild_1", "Animal_Middle_Red_Seabream_Wild_1",
                                "Animal_Middle_Pikefish_Wild_1", "Animal_Electric_Eel_Wild_35234", "Animal_ClownFish_Wild_1",
                                "Animal_VeryBig_Marlin_Wild_1", "Animal_Tricolor_Cat_Domestic" };
    for (const char* k : notMounts)
    {
        const Creature* cr = CreatureDb::ByKey(k);
        Check(cr && !cr->mount, k);
    }
}

static void ProtectedTags()
{
    Check(ItemDb::Load(), "the item table loads");
    const Config cfg;   // defaults, no tag or item rules

    const Item* tw = ItemDb::ByStringKey("Item_gimmick_tumbleweed_0001");
    Check(tw != nullptr, "Item_gimmick_tumbleweed_0001 is in the table");
    if (tw)
    {
        Check(tw->HasTag("gimmick") && tw->HasTag("material"), "the Tumbleweed carries both gimmick and material");
        const Rules::Verdict v = Rules::Decide(*tw, cfg);
        Check(!Prot(v), "the Tumbleweed is not refused as protected");
        Check(v.loot, "the Tumbleweed is looted on default settings");
        Config never = cfg;
        never.tagRule["material"] = -1;
        Check(!Rules::Decide(*tw, never).loot, "a never on material still refuses the Tumbleweed");
    }

    int gimmick = 0, letThrough = 0, protectedGimmick = 0;
    for (const Item& it : ItemDb::All())
    {
        if (!it.HasTag("gimmick")) continue;
        ++gimmick;
        const Rules::Verdict v = Rules::Decide(it, cfg);
        if (Prot(v)) ++protectedGimmick;
        else if (it.stringKey != "Item_gimmick_tumbleweed_0001") ++letThrough;
    }
    printf("      %d gimmick items, %d protected\n", gimmick, protectedGimmick);
    Check(gimmick > 400, "the table holds the gimmick items");
    Check(letThrough == 0, "no gimmick item other than the Tumbleweed loses its protection");

    Config always = cfg;
    always.tagRule["gimmick"] = 1;
    const Item* core = nullptr;
    for (const Item& it : ItemDb::All())
        if (it.HasTag("gimmick") && !it.HasTag("material") && !it.HasTag("memory-fragment") && !it.HasTag("housing-only"))
        { core = &it; break; }
    if (core) printf("      gimmick part used: %s\n", core->stringKey.c_str());
    Check(core && Prot(Rules::Decide(*core, cfg)), "a gimmick part without material stays protected");
    Check(core && !Prot(Rules::Decide(*core, always)), "an always on gimmick still lifts the protection");
}

// sherlucky1, Nexus posts tab, issue #129: SkipCarriedGear judges weapons,
// armour, bows, accessories and damaged gear that do not stack, and nothing else.
static void CarriedGearKinds()
{
    Check(ItemDb::Load(), "the item table loads");
    const Item* sword = ItemDb::ByStringKey("Taoria_OneHandSword");
    const Item* bow = ItemDb::ByStringKey("Robinhood_OneHandBow");
    const Item* ring = ItemDb::ByStringKey("Legendary_Titan_Ring");
    const Item* mail = ItemDb::ByStringKey("Luksa_ChainMail_Armor");
    const Item* bag = ItemDb::ByStringKey("Inventory_Expansion_1");
    const Item* copper = ItemDb::ByStringKey("Money_Copper");
    const Item* porridge = ItemDb::ByStringKey("Vegetable_Porridge");
    Check(sword && Rules::IsUnstackableGear(*sword), "a Tauria Curved Sword is gear the switch judges");
    Check(bow && Rules::IsUnstackableGear(*bow), "a bow is gear the switch judges");
    Check(ring && Rules::IsUnstackableGear(*ring), "a ring is gear the switch judges");
    Check(mail && Rules::IsUnstackableGear(*mail), "damaged chain mail is gear the switch judges");
    Check(bag && !Rules::IsUnstackableGear(*bag), "a bag stacks and is left to the other rules");
    Check(copper && !Rules::IsUnstackableGear(*copper), "money is not gear");
    Check(porridge && !Rules::IsUnstackableGear(*porridge), "food is not gear");
    Check(!Config{}.skipCarriedGear, "SkipCarriedGear is off by default");
}

// erikem007, Nexus bugs tab, issue #242: the chimney quest asks for the Broom
// to be taken by hand, and the Greymane camp cooking quest stalled on a looted
// Clear Soup recipe. Neither carries the game's quest tag, so the override
// table gives them one and the Quest items switch keeps the mod off them.
static void QuestStepItems()
{
    Check(ItemDb::Load(), "the item table loads");
    Config cfg;
    const Item* broom = ItemDb::ByStringKey("Equip_Broom");
    const Item* recipe = ItemDb::ByStringKey("Recipe_Meat_Porridge");
    const Item* sturdy = ItemDb::ByStringKey("Equip_Sturdy_Broom");
    const Item* skewers = ItemDb::ByStringKey("Recipe_Meat_Sanjeok");
    Check(broom && broom->HasTag("quest") && broom->klass == "tool", "the Broom carries the quest tag and stays a tool");
    Check(recipe && recipe->HasTag("quest") && recipe->klass == "recipe-food", "Recipe: Clear Soup carries the quest tag and stays a cooking recipe");
    Check(broom && std::strcmp(Rules::Decide(*broom, cfg).rule, "quest item") == 0, "the Broom is refused as a quest item by default");
    Check(recipe && std::strcmp(Rules::Decide(*recipe, cfg).rule, "quest item") == 0, "Recipe: Clear Soup is refused as a quest item by default");
    Check(sturdy && Rules::Decide(*sturdy, cfg).loot, "the Sturdy Broom is still taken");
    Check(skewers && Rules::Decide(*skewers, cfg).loot, "another cooking recipe is still taken");
    Config off; off.skipQuestItems = false;
    Check(broom && Rules::Decide(*broom, off).loot, "with Quest items off the Broom is taken again");
    Config lifted; if (broom) lifted.itemRule[broom->key] = 1;
    Check(broom && Rules::Decide(*broom, lifted).loot, "an Always on the Broom lifts it");
}

// Sov, Discord, 1 October 2026, issue #95: a floor on food by how much it
// heals, so the 400 health dishes come in and the 120 ones stay behind.
static void FoodHealthFloor()
{
    Check(ItemDb::Load(), "the item table loads");
    Check(ItemDb::HealCount() > 250, "the table carries a health value for the dishes");
    const Item* hearty = ItemDb::ByStringKey("Gungjung_Tteokbokki_XLarge");
    const Item* porridge = ItemDb::ByStringKey("Vegetable_Porridge");
    const Item* choc = ItemDb::ByStringKey("Item_Chocolate");
    const Item* copper = ItemDb::ByStringKey("Money_Copper");
    Check(hearty && hearty->heal == 860, "Hearty Pan-Fried Rice Cakes heal 860");
    Check(porridge && porridge->heal == 200, "Vegetable Porridge heals 200");
    Check(choc && choc->heal == 0, "Chocolate heals by a percentage and carries no health value");
    Check(copper && copper->heal == 0, "copper carries no health value");
    if (!hearty || !porridge || !choc || !copper) return;

    Config off;
    Check(off.minFoodHealth == 0, "MinFoodHealth is off by default");
    Check(Rules::Decide(*porridge, off).loot, "with the floor off the porridge is taken as before");

    Config cfg;
    cfg.minFoodHealth = 300;
    const Rules::Verdict low = Rules::Decide(*porridge, cfg);
    Check(!low.loot && strcmp(low.rule, "below health floor") == 0, "a 300 floor leaves the 200 porridge");
    Check(low.detail == "200 health, floor 300", "the refusal names the dish's health and the floor");
    Check(Rules::Decide(*hearty, cfg).loot, "a 300 floor takes the 860 rice cakes");
    Check(Rules::Decide(*choc, cfg).loot, "food with no health value is not judged by the floor");

    Config copperFloor = cfg;
    copperFloor.minValueCopper = 1000;
    Check(Rules::Decide(*hearty, copperFloor).loot, "the health floor replaces the copper floor for a dish");
    Check(!Rules::Decide(*choc, copperFloor).loot, "the copper floor still judges food with no health value");

    // Issue #243: the floor compares the list price, and the refusal says so.
    const Item* shield = ItemDb::ByStringKey("Old_Wood_OneHandShield");
    Check(shield && shield->value == 151, "the Bekker Shield lists at 151 copper");
    if (shield)
    {
        Config listFloor;
        listFloor.minValueCopper = 200;
        const Rules::Verdict cheap = Rules::Decide(*shield, listFloor);
        Check(!cheap.loot && strcmp(cheap.rule, "below value floor") == 0, "a 200 floor leaves the 151 shield");
        Check(cheap.detail == "list price 151 copper", "the refusal names the list price");
        listFloor.classFloor[shield->klass] = 300;
        Check(Rules::Decide(*shield, listFloor).detail == "list price 151 copper, shield floor 300", "a class floor is named after the list price");
    }

    Config skipped = cfg;
    skipped.classRule[hearty->klass] = 0;
    Check(!Rules::Decide(*hearty, skipped).loot, "a skipped class still refuses a dish over the floor");
    Config always = cfg;
    always.itemRule[porridge->key] = 1;
    Check(Rules::Decide(*porridge, always).loot, "an item Always still takes a dish under the floor");
}

// LuxDragon, 9 November 2026: an Always on flower pots did nothing with
// Furniture off. stinkfire, bug 1172278: shop tables are housing-only and must
// never be taken, whatever the player sets.
static void AlwaysOverSwitch()
{
    const Config cfg;
    const Item* pot = ItemDb::ByStringKey("Collection_Prop_FlowerPot_0005");
    Check(pot && pot->HasTag("furniture"), "the Red Rose Flower Pot is in the table and tagged furniture");
    if (pot)
    {
        Check(!Rules::ExplicitAlways(*pot, cfg).loot, "no rule set: the Furniture switch still decides a pot");
        Config item = cfg; item.itemRule[pot->key] = 1;
        const Rules::Verdict a = Rules::ExplicitAlways(*pot, item);
        Check(a.loot && strcmp(a.rule, "item override") == 0, "an item Always on the pot lifts the switch");
        Config tag = cfg; tag.tagRule["flower-pot"] = 1;
        Check(Rules::ExplicitAlways(*pot, tag).loot, "a tag Always on flower-pot lifts the switch");
        Config cls = cfg; cls.classRule["flower-pot"] = 1;
        Check(!Rules::ExplicitAlways(*pot, cls).loot, "a ticked class does not lift the switch");
        Config veto = tag; veto.tagRule["collectible"] = -1;
        Check(!Rules::ExplicitAlways(*pot, veto).loot, "a never on another of its tags wins over the Always");
        Config never = cfg; never.itemRule[pot->key] = -1;
        Check(!Rules::ExplicitAlways(*pot, never).loot, "an item Never is not an Always");
    }
    static const char* fixtures[] = {
        "Item_cd_in_dff_standing_table_02_housing", "Item_Background_Breakable_Wood_176",
        "Item_Background_Breakable_Wood_259", "Item_gimmick_wood_bench_0001", "Item_me_00_str_sawmill_000_0001",
    };
    for (const char* key : fixtures)
    {
        const Item* it = ItemDb::ByStringKey(key);
        Check(it != nullptr, key);
        if (!it) continue;
        Config c = cfg;
        c.itemRule[it->key] = 1;
        c.tagRule["furniture"] = 1;
        c.tagRule["housing-only"] = 1;
        Check(!Rules::ExplicitAlways(*it, c).loot, "a housing-only shop fixture never lifts a switch, even with Always on it and its tags");
    }
    // Population: Always on the furniture tag, how many furnishings lift the
    // switch and how many stay behind it.
    Config fur = cfg; fur.tagRule["furniture"] = 1;
    int furn = 0, lifted = 0, held = 0, quest = 0;
    for (const Item& it : ItemDb::All())
    {
        const bool ok = Rules::ExplicitAlways(it, fur).loot;
        if (it.HasTag("quest") && ok) ++quest;
        if (!it.HasTag("furniture")) { Check(!ok, "an Always on furniture lifts nothing outside the tag"); continue; }
        ++furn;
        if (ok) ++lifted;
        else ++held;
        if (ok && it.HasTag("housing-only")) Check(false, it.stringKey.c_str());
    }
    printf("      Always on furniture: %d of %d furnishings lift the switch, %d stay behind it\n", lifted, furn, held);
    Check(quest == 0, "no quest item ever lifts a switch");
}

// Game 2.07.02: 8,369 rows, our 7,073 base rows in place and the 1,296
// DLC-only items after them, where the shipped table gives them no row. The
// live table is laid out the same way here, with one base row unreadable.
static void LiveRows()
{
    std::vector<std::string> keys;
    std::vector<const Item*> dlc;
    for (const Item& it : ItemDb::All())
    {
        if (it.row < 0) { dlc.push_back(&it); continue; }
        if (keys.size() <= static_cast<size_t>(it.row)) keys.resize(it.row + 1);
        keys[it.row] = it.stringKey;
    }
    const size_t base = keys.size();
    printf("      %zu base rows, %zu DLC-only items\n", base, dlc.size());
    Check(base == 7073 && dlc.size() == 1296, "the shipped table has 7,073 base rows and 1,296 DLC-only items");
    const Item* hidden = ItemDb::ByRow(5);
    keys[5].clear();
    for (const Item* it : dlc) keys.push_back(it->stringKey);
    Check(ItemDb::ByRow(static_cast<int>(base)) == nullptr, "before the live rows, the first DLC row names nothing");
    const ItemDb::LiveRows lr = ItemDb::SetLiveRows(keys);
    Check(lr.readable == 8368 && lr.sameRow == 7072 && lr.byKey == 1296 && lr.unknown == 0, "every readable row is found, the DLC ones by key");
    bool all = true;
    for (size_t i = 0; i < dlc.size(); ++i)
    {
        const int row = static_cast<int>(base + i);
        if (ItemDb::ByRow(row) != dlc[i] || ItemDb::GameRow(*dlc[i]) != row) all = false;
    }
    Check(all, "every DLC item is named by its live row, and its live row is what gets sent back");
    Check(hidden && ItemDb::ByRow(5) == hidden && ItemDb::GameRow(*hidden) == 5, "an unreadable row keeps the shipped mapping");
    const Item* copper = ItemDb::ByStringKey("Money_Copper");
    Check(copper && ItemDb::ByRow(copper->row) == copper && ItemDb::GameRow(*copper) == copper->row, "a base item keeps its row");
    Check(ItemDb::ByRow(static_cast<int>(base + dlc.size())) == nullptr, "a row past the table names nothing");
}

static bool WriteText(const std::wstring& path, const char* text)
{
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

static void NotVeins()
{
    const std::wstring ini = Paths::File(L"MasterLooter.ini");
    Check(WriteText(ini,
        "[MasterLooter]\r\nConfigVersion=9\r\n\r\n"
        "[NotVeins]\r\n"
        "object/gimmick/mine/gimmick_mine_copperstone_place_01.prefab=1\r\n"
        "object/gimmick/mine/rock_b_0011.prefab=2\r\n"
        "object/gimmick/mine/rock_b_0012.prefab=0\r\n"), "the test ini is written");
    Settings::Load();
    const Config c = Settings::Snapshot();
    Check(!c.notVeins.count("object/gimmick/mine/gimmick_mine_copperstone_place_01.prefab"),
          "a =1 line from an older build is forgotten, so copper gets another break");
    Check(c.notVeins.count("object/gimmick/mine/rock_b_0011.prefab") == 1, "a =2 line is kept");
    Check(!c.notVeins.count("object/gimmick/mine/rock_b_0012.prefab"), "a =0 line is ignored");
    Check(!c.pauseAtHome, "PauseAtHome is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nPauseAtHome=1\r\n"), "the second test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().pauseAtHome, "PauseAtHome=1 in the ini turns it on");
    Check(!Settings::Snapshot().pauseMounted, "PauseWhenMounted is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nPauseWhenMounted=1\r\n"), "the third test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().pauseMounted, "PauseWhenMounted=1 in the ini turns it on");
    Check(!Settings::Snapshot().lootSafePrizes, "LootSafePrizes is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nLootSafePrizes=1\r\n"), "the LootSafePrizes test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().lootSafePrizes, "LootSafePrizes=1 in the ini turns it on");
    Check(!Settings::Snapshot().lootContainers, "LootSafePrizes=1 leaves Containers off");
    Check(!Settings::Snapshot().dropRefusedChests, "DropRefusedChests is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nDropRefusedChests=1\r\n"), "the DropRefusedChests test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().dropRefusedChests, "DropRefusedChests=1 in the ini turns it on");
    Check(!Settings::Snapshot().dropRefused, "DropRefusedChests=1 leaves Drop refused loot from bodies off");
    Check(Settings::Snapshot().minFoodHealth == 0, "MinFoodHealth is 0 when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nMinFoodHealth=300\r\n"), "the MinFoodHealth test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().minFoodHealth == 300, "MinFoodHealth=300 in the ini sets the floor");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nMinFoodHealth=-5\r\n"), "the negative MinFoodHealth test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().minFoodHealth == 0, "a negative MinFoodHealth reads as off");
    Check(!Settings::Snapshot().hideItemLog, "HideItemLog is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nHideItemLog=1\r\n"), "the HideItemLog test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().hideItemLog, "HideItemLog=1 in the ini turns it on");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\n\r\n[Items]\r\nHideItemLog=1\r\n"), "the misplaced HideItemLog ini is written");
    Settings::Load();
    Check(!Settings::Snapshot().hideItemLog, "HideItemLog outside [MasterLooter] does nothing");
    Check(!Settings::Snapshot().groupItemLog, "GroupItemLog is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nGroupItemLog=1\r\n"), "the GroupItemLog test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().groupItemLog, "GroupItemLog=1 in the ini turns it on");
    Check(!Settings::Snapshot().hideItemLog, "GroupItemLog=1 leaves HideItemLog off");
    Check(!Settings::Snapshot().skipCarriedGear, "SkipCarriedGear is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nSkipCarriedGear=1\r\n"), "the SkipCarriedGear test ini is written");
    Settings::Load();
    Check(Settings::Snapshot().skipCarriedGear, "SkipCarriedGear=1 in the ini turns it on");
    Check(!Settings::Snapshot().logFolder && !Settings::PeekLogFolder(), "LogFolder is off when the ini does not name it");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\nLogFolder=1\r\n"), "the LogFolder test ini is written");
    Check(Settings::PeekLogFolder(), "the early peek reads LogFolder=1 before any load");
    Settings::Load();
    Check(Settings::Snapshot().logFolder, "LogFolder=1 in the ini turns it on");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\n\r\n[Items]\r\nLogFolder=1\r\n"), "the misplaced LogFolder ini is written");
    Check(!Settings::PeekLogFolder(), "the early peek ignores LogFolder outside [MasterLooter], as Load does");
    DeleteFileW(ini.c_str());
}

static void ClassMultipliers()
{
    const std::wstring ini = Paths::File(L"MasterLooter.ini");
    Check(WriteText(ini, "[MasterLooter]\r\nConfigVersion=9\r\n"), "the multiplier-free ini is written");
    Settings::Load();
    Check(Settings::Snapshot().classMult.empty(), "no class is multiplied when the ini names none");
    Check(WriteText(ini,
        "[MasterLooter]\r\nConfigVersion=9\r\n\r\n"
        "[ClassMultipliers]\r\n"
        "ore=3\r\n"
        "stone=1\r\n"
        "jewel=50\r\n"
        "herb=0\r\n"), "the multiplier ini is written");
    Settings::Load();
    Config c = Settings::Snapshot();
    Check(c.classMult.count("ore") && c.classMult["ore"] == 3, "ore=3 loads as x3");
    Check(!c.classMult.count("stone"), "x1 is the same as off and is not kept");
    Check(c.classMult.count("jewel") && c.classMult["jewel"] == 10, "a multiplier above 10 is held at 10");
    Check(!c.classMult.count("herb"), "x0 is not a multiplier");

    // A preset is the whole config written out, so it shows what the ini
    // writer puts under [ClassMultipliers] and that the reader takes it back.
    Check(Settings::SavePreset("multtest"), "the preset is written");
    {
        std::lock_guard<std::recursive_mutex> lk(Settings::Mutex());
        Settings::Get().classMult.clear();
    }
    Check(Settings::LoadPreset("multtest"), "the preset loads back");
    c = Settings::Snapshot();
    Check(c.classMult.size() == 2 && c.classMult["ore"] == 3 && c.classMult["jewel"] == 10,
          "the multipliers survive a write and a read");
    Settings::DeletePreset("multtest");
    DeleteFileW(ini.c_str());
}

// LlexX, posts tab, 15 November 2026: the mod gathered a Greymane Dwelling
// Tent whatever the filter said. The node table has no row for the prefab, so
// the item table's placed_prefab column is what names it. Game 1.0.0.3840
// cleared the housing-only flag on nine DLC pieces, the Oak Barrel Stool,
// Captain's Bed of Dignity and three Ancient Runic Stone Sconces among them,
// so 572 became 563.
static void PlacedHousing()
{
    const Config cfg;
    Check(ItemDb::PlacedCount() == 563, "every housing-only item names the prefab it is placed as");
    const Item* tent = ItemDb::ByPlacedPrefab("gimmick_tent_graymane_01");
    Check(tent && tent->stringKey == "tent_graymane_01", "gimmick_tent_graymane_01 is the Greymane Dwelling Tent");
    if (tent)
    {
        Check(tent->HasTag("furniture"), "the tent answers to the Furniture switch");
        Check(Prot(Rules::Decide(*tent, cfg)), "the tent is protected as housing-only by default");
        Config item = cfg; item.itemRule[tent->key] = 1;
        Check(Rules::Decide(*tent, item).loot, "an item Always on the tent still takes it");
    }
    Check(!ItemDb::ByPlacedPrefab("gimmick_tent_bandit_01"), "a bandit camp tent places no item");
    Check(!ItemDb::ByPlacedPrefab(""), "an empty prefab names nothing");
}

// erikem007, issue #259: the Dagger of Radiance came out of a puzzle safe the
// player had not solved. Names are from the game's gimmickinfo on 1.0.0.4090.
static void PuzzleSafes()
{
    using loot::PuzzleSafe;
    const char* refused[] = {
        "/object/cd_gimmick/00_common/item/gimmick_item_dropset_treasurebox_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_dial_safe_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_allbutton_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_allbutton_03_part_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_padlock_safe_02.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_padlock_01_dial.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_jigsaw_safe_03.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_jigsaw_move_safe_04.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_fitnumber_safe_01_button.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_musicbox_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_onetouchdrawing_01_part_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_scroll_01_dial.prefab",
        "/Object/CD_Gimmick/00_common/treasurebox/Gimmick_TreasureBox_Dial_Safe_01.prefab" };
    for (const char* n : refused) Check(PuzzleSafe(n), n);
    const char* kept[] = {
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_07.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_treasurebox_safe_01.prefab",
        "/object/cd_gimmick/00_common/treasurebox/gimmick_itembox_a_0001.prefab",
        "/object/cd_gimmick/00_common/item/gimmick_item_dropset_cabinet_01.prefab",
        "/object/cd_gimmick/00_common/equip/gimmick_equip_treasurebox_finder.prefab",
        "" };
    for (const char* n : kept) Check(!PuzzleSafe(n), n);
    Check(!PuzzleSafe(nullptr), "no prefab is not a safe");
    // LootSafePrizes lifts the refusal for the prize, refused[0], alone.
    Check(loot::SafePrize(refused[0]) && !PuzzleSafe(refused[0], true), "the switch lets the prize through");
    for (size_t i = 1; i < sizeof refused / sizeof refused[0]; ++i)
        Check(!loot::SafePrize(refused[i]) && PuzzleSafe(refused[i], true), refused[i]);
    for (const char* n : kept) Check(!loot::SafePrize(n) && !PuzzleSafe(n, true), n);
    Check(!loot::SafePrize(nullptr) && !PuzzleSafe(nullptr, true), "no prefab is not a prize");
}

// Issue #239: stacking on another mod's MinHook detour changes the address in
// its relay and leaves the game function's entry alone, because True Flight
// refuses a movement tick whose jump lands inside the game image.
typedef int (*FnInt)(int);
static FnInt g_relayOrig = nullptr;
static int RelayTheirs(int v) { return v + 1; }
static int RelayOurs(int v) { return g_relayOrig(v) * 10; }

static void PutAbsJump(unsigned char* at, uintptr_t to)
{
    const unsigned char head[6] = { 0xFF, 0x25, 0, 0, 0, 0 };
    memcpy(at, head, 6);
    memcpy(at + 6, &to, 8);
}

static void RelayStack()
{
    using namespace farhook;
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(page != nullptr, "a page for the relay");
    if (!page) return;
    unsigned char* relay = page + 256;
    page[0] = 0xE9;
    const int32_t rel = static_cast<int32_t>(relay - (page + 5));
    memcpy(page + 1, &rel, 4);
    memset(page + 5, 0x90, 27);
    PutAbsJump(relay, reinterpret_cast<uintptr_t>(&RelayTheirs));
    unsigned char before[32];
    memcpy(before, page, 32);
    const FnInt fn = reinterpret_cast<FnInt>(page);
    Check(fn(4) == 5, "the other mod's detour runs before ours goes in");

    Check(RelayTarget(reinterpret_cast<uintptr_t>(relay)) == reinterpret_cast<uintptr_t>(&RelayTheirs), "the relay names their detour");
    Check(RelayTarget(reinterpret_cast<uintptr_t>(page + 5)) == 0, "code that is not a jump is not a relay");
    Check(RelayTarget(0) == 0, "no address is not a relay");
    static unsigned char s_inModule[16];
    PutAbsJump(s_inModule, reinterpret_cast<uintptr_t>(&RelayTheirs));
    Check(AbsJumpTarget(reinterpret_cast<uintptr_t>(s_inModule)) != 0, "the module's bytes do read as a jump");
    Check(RelayTarget(reinterpret_cast<uintptr_t>(s_inModule)) == 0, "a jump inside a loaded module is left alone");

    char why[96];
    Check(InstallOverAbsJump("test", reinterpret_cast<uintptr_t>(relay), reinterpret_cast<void*>(&RelayOurs),
                             reinterpret_cast<void**>(&g_relayOrig), why, sizeof why), "ours goes into the relay");
    Check(memcmp(before, page, 32) == 0, "the entry is byte for byte what the other mod wrote");
    Check(fn(4) == 50, "ours runs and then theirs");
    RemoveAll();
    Check(fn(4) == 5, "taking ours out leaves theirs running");
}

// Issue #256: a fault line carries the registers and what they point at.
static void FaultRegisters()
{
    CONTEXT c{};
    c.Rax = 1; c.Rdi = 0x29; c.R15 = 0xFFFFFFFFFFFFFFFFull;
    uint8_t mem[32] = {}; mem[0] = 0xAB; mem[31] = 0xCD;
    c.Rbx = reinterpret_cast<uint64_t>(mem);
    c.R8 = 0x20000000000ull;   // plausible and not mapped
    char out[1700];
    fault::FormatRegisters(c, out, sizeof out);
    Check(!strncmp(out, "rax 1 rbx ", 10) && strstr(out, " rdi 29 ") && strstr(out, " r15 FFFFFFFFFFFFFFFF"), out);
    fault::FormatPointed(c, out, sizeof out);
    Check(!strcmp(out, "rbx AB00000000000000 0000000000000000 0000000000000000 00000000000000CD"), out);
    c.Rax = c.Rcx = c.Rdx = c.Rsi = c.Rdi = c.Rbp = c.Rsp = c.Rbx;
    c.R8 = c.R9 = c.R10 = c.R11 = c.R12 = c.R13 = c.R14 = c.R15 = c.Rbx;
    fault::FormatPointed(c, out, sizeof out);
    Check(strstr(out, " | r15 AB") && strlen(out) < sizeof out - 1, "all sixteen fit on the line");
    char small[40];
    fault::FormatRegisters(c, small, sizeof small);
    fault::FormatPointed(c, small, sizeof small);
    Check(small[0] == 0, "a short buffer is not overrun");
}

int main()
{
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring appdata = std::wstring(tmp) + L"ml_tests_appdata";
    CreateDirectoryW(appdata.c_str(), nullptr);
    SetEnvironmentVariableW(L"LOCALAPPDATA", appdata.c_str());
    Paths::Init(GetModuleHandleW(nullptr));

    BreakTiming();
    ScanRetry();
    DiscardLayout();
    ItemLogGrouping();
    PuzzleSafes();
    RelayStack();
    FaultRegisters();
    Respawns();
    SeaMounts();
    ProtectedTags();
    FoodHealthFloor();
    QuestStepItems();
    CarriedGearKinds();
    AlwaysOverSwitch();
    PlacedHousing();
    LiveRows();
    NotVeins();
    ClassMultipliers();

    printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
