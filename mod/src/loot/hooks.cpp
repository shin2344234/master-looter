#include "hooks.h"

#include <Windows.h>
#include <cstring>

#include "discardlayout.h"
#include "engine.h"
#include "farhook.h"
#include "events.h"
#include "game.h"
#include "itemlog_merge.h"
#include "mem.h"
#include "signatures.h"
#include "../core/itemdb.h"
#include "../core/log.h"
#include "../core/mod.h"
#include "../core/settings.h"
#include "../core/state.h"

namespace ml::loot::hooks
{
    // Unknown-arity targets are declared with eight integer arguments so any
    // stack arguments the game passes are copied through to the original.
    typedef uint64_t (*Fn8)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    typedef void     (*FnEnqueue)(void* q, void* ev, void* desc, uint64_t z);
    typedef uint64_t (*FnOwn)(void* ctx, void* me, void* target, void* tag, uint64_t a5, uint64_t a6);

    static Fn8       oMove = nullptr,  oArea = nullptr, oArm = nullptr;
    static FnEnqueue oEnq  = nullptr;
    static FnOwn     oOwn  = nullptr;

    static const char* g_pump = "none";
    static volatile LONG g_pumpTicks = 0, g_lastPumpAt = 0;
    static volatile LONG g_ownCalls = 0, g_armCalls = 0, g_armMode = -1;
    // Set while the mod is inside the game's arming routine, so the detour can
    // tell our call from the game's. Thread local because arming runs on the
    // game thread while the scan runs on the worker.
    static thread_local int t_selfArm = 0;
    // The mod's own image, so a pointer that lives in it is never mistaken for
    // one of the game's objects.
    static uintptr_t g_selfLo = 0, g_selfHi = 0;
    static bool InSelf(uintptr_t a)
    {
        if (!g_selfLo)
        {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<void*>(&g_selfLo), &mbi, sizeof mbi))
            {
                const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
                const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
                g_selfLo = base;
                g_selfHi = base + nt->OptionalHeader.SizeOfImage;
            }
        }
        return g_selfLo && a >= g_selfLo && a < g_selfHi;
    }
    // A pointer worth remembering from one of the game's calls.
    static bool Foreign(uint64_t a)
    {
        const uintptr_t p = static_cast<uintptr_t>(a);
        return mem::Plausible(p) && !InSelf(p);
    }

    void SelfArmBegin() { ++t_selfArm; }
    void SelfArmEnd()   { if (t_selfArm) --t_selfArm; }

    static thread_local int t_selfSend = 0;
    void SelfSendBegin() { ++t_selfSend; }
    void SelfSendEnd()   { if (t_selfSend) --t_selfSend; }
    bool SelfSending()   { return t_selfSend != 0; }
    static volatile LONG64 g_armCtx = 0, g_armA3 = 0;
    static ArmSeen g_armSeen[64]; static volatile LONG g_armSeenN = 0;
    static volatile LONG g_ownCaptured = 0;
    static void* g_ownCtx = nullptr;
    static void* g_ownTag = nullptr;
    static bool  g_enqueuePump = false;

    static void Pump()
    {
        InterlockedIncrement(&g_pumpTicks);
        InterlockedExchange(&g_lastPumpAt, static_cast<LONG>(GetTickCount()));
        events::OnGameThreadTick();
        loot::OnGameTick();
    }

    static uint64_t hkMove(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8)
    {
        const uint64_t r = oMove(a1, a2, a3, a4, a5, a6, a7, a8);
        Pump();
        return r;
    }

    // Issue #32 probe. The game's inventory delete routine, logged in and out
    // so a delete this mod sends says where it was refused. rcx is the
    // inventory, rdx the out result, r8 the actor context, r9 a {keys, count}
    // pair of 0x28-byte item keys; the stack carries a tick, a reason byte, a
    // count and a flag. Debug only, capped.
    typedef uint64_t (*FnInvDelete)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    static FnInvDelete oInvDelete = nullptr;
    static void HexAt(uintptr_t at, unsigned n, char* out, size_t cap)
    {
        int w = 0; out[0] = 0;
        for (unsigned i = 0; i < n && w < static_cast<int>(cap) - 4; ++i)
        {
            uint8_t b = 0;
            if (!mem::Read8(at + i, &b)) { w += snprintf(out + w, cap - w, " ??"); continue; }
            w += snprintf(out + w, cap - w, i ? " %02X" : "%02X", b);
        }
    }
    static uint64_t hkInvDelete(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9, uint64_t a10, uint64_t a11, uint64_t a12)
    {
        static volatile LONG s_calls = 0;
        const LONG n = InterlockedIncrement(&s_calls);
        char keys[3 * 0x30 + 8] = "", key0[4 * (3 * 0x28 + 6) + 8] = "";
        uintptr_t keyArr = 0; uint32_t keyN = 0;
        if (n <= 120)
        {
            mem::ReadPtr(a4, &keyArr); mem::Read32(a4 + 8, &keyN);
            HexAt(a4, 0x10, keys, sizeof keys);
            size_t kw = 0;
            for (uint32_t j = 0; keyArr && j < keyN && j < 4; ++j)
            {
                char one[3 * 0x28 + 8];
                HexAt(keyArr + 0x28ull * j, 0x28, one, sizeof one);
                kw += snprintf(key0 + kw, sizeof key0 - kw, j ? " || %s" : "%s", one);
            }
            LOG("[invdelete] call %ld in: inv %llX out %llX ctx %llX keyref %llX -> {%s} n=%u key0 %s | stack %llX %llX %llX %llX %llX %llX %llX %llX",
                n, static_cast<unsigned long long>(a1), static_cast<unsigned long long>(a2), static_cast<unsigned long long>(a3), static_cast<unsigned long long>(a4),
                keys, keyN, key0,
                static_cast<unsigned long long>(a5), static_cast<unsigned long long>(a6), static_cast<unsigned long long>(a7), static_cast<unsigned long long>(a8),
                static_cast<unsigned long long>(a9), static_cast<unsigned long long>(a10), static_cast<unsigned long long>(a11), static_cast<unsigned long long>(a12));
        }
        const uint64_t r = oInvDelete(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
        if (n <= 120)
        {
            uint32_t outv = 0; mem::Read32(a2, &outv);
            const char* name = outv == 0 ? "ok" : outv == 0x73353994 ? "eErrNoInvalidInventory" : "unnamed; hash it against the exe's strings";
            LOG("[invdelete] call %ld out: returned %llX, result 0x%08X (%s)", n, static_cast<unsigned long long>(r), outv, name);
        }
        return r;
    }
    static uint64_t hkArea(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8)
    {
        // Runs thousands of times a second; pump at most once every 8 ms.
        static volatile LONG s_last = 0;
        const LONG now = static_cast<LONG>(GetTickCount());
        if (now - InterlockedCompareExchange(&s_last, 0, 0) >= 8) { InterlockedExchange(&s_last, now); Pump(); }
        return oArea(a1, a2, a3, a4, a5, a6, a7, a8);
    }

    static void hkEnqueue(void* q, void* ev, void* desc, uint64_t z)
    {
        // Ours is not news. Only what the game raises is worth recording.
        if (!t_selfSend) events::SpyEnqueue(reinterpret_cast<uintptr_t>(ev));
        oEnq(q, ev, desc, z);
        // Fallback pump: when no tick hook is installed, or the tick has gone
        // quiet (menus, mounts), drain from the game's own event traffic. Only
        // a thread that carries player events is treated as the game thread.
        const LONG now = static_cast<LONG>(GetTickCount());
        const bool quiet = now - InterlockedCompareExchange(&g_lastPumpAt, 0, 0) > 1500;
        if (!g_enqueuePump && !quiet) return;
        uint32_t who = 0;
        if (!mem::Read32(reinterpret_cast<uintptr_t>(ev) + 0x50, &who) || (who >> 24) != game::kTagPlayer) return;
        if (events::OnGameThread() || !events::SelfTested() || g_enqueuePump) Pump();
    }

    static DWORD g_startedAt = GetTickCount();

    static volatile LONG g_gamePlayerEid = 0;
    uint32_t PlayerEidFromGame() { return static_cast<uint32_t>(InterlockedCompareExchange(&g_gamePlayerEid, 0, 0)); }

    static uint64_t hkOwn(void* ctx, void* me, void* target, void* tag, uint64_t a5, uint64_t a6)
    {
        const LONG n = InterlockedIncrement(&g_ownCalls);
        const uint64_t r = oOwn(ctx, me, target, tag, a5, a6);
        uint32_t eid = 0, teid = 0;
        const bool playerArg = mem::Read32(reinterpret_cast<uintptr_t>(me) + 0x60, &eid) && (eid >> 24) == game::kTagPlayer;
        // The game asks this question on behalf of the character it considers
        // the player, so this argument settles who that is. The engine picks
        // the first player-tagged actor it enumerates, which is a guess, and
        // with a party behind you it is often the wrong one.
        if (playerArg) InterlockedExchange(&g_gamePlayerEid, static_cast<LONG>(eid));
        mem::Read32(reinterpret_cast<uintptr_t>(target) + 0x60, &teid);
        // Why capture waits is worth knowing: a call with a null context or
        // tag does not count, and neither does one that is not about the
        // player until thirty have gone by.
        static int s_early = 0;
        if (!InterlockedCompareExchange(&g_ownCaptured, 0, 0) && s_early < 12)
        {
            ++s_early;
            LOG("[owner] call %ld before capture: ctx %s, tag %s, subject is %s", n,
                ctx ? "set" : "null", tag ? "set" : "null", playerArg ? "the player" : "someone else");
        }

        // Does the context the game passed match what the chain from the actor
        // gives? If it does, a later build can work the context out at load and
        // stop making everyone wait. Observation only: nothing here uses it.
        if (ctx && me)
        {
            constexpr unsigned kCtxHolder = 0x68, kCtxField = 0x120;
            const uintptr_t holder = mem::Deref(reinterpret_cast<uintptr_t>(me), kCtxHolder);
            const uintptr_t derived = holder ? mem::Deref(holder, kCtxField) : 0;
            static int s_cmp = 0;
            if (s_cmp < 6)
            {
                ++s_cmp;
                LOG("[owner] context chain check: game passed %p, actor+0x68+0x120 gives %p, %s",
                    ctx, reinterpret_cast<void*>(derived),
                    derived == reinterpret_cast<uintptr_t>(ctx) ? "MATCH" : "different");
            }
        }

        if (ctx && tag && (playerArg || n > 30))
        {
            // Follow the game's latest context: it is what the game itself is
            // using right now, so it cannot go stale on us.
            const bool changed = ctx != g_ownCtx || tag != g_ownTag;
            g_ownCtx = ctx; g_ownTag = tag;
            if (!InterlockedCompareExchange(&g_ownCaptured, 0, 0))
            {
                InterlockedExchange(&g_ownCaptured, 1);
                LOG_OK("[owner] ownership check armed after %ld call(s) and %lu ms (%s). Until now nothing could be looted.",
                       n, static_cast<unsigned long>(GetTickCount() - g_startedAt),
                       playerArg ? "player argument confirmed" : "after 30 calls, unconfirmed");
            }
            else if (changed) { static int s_chg = 0; if (s_chg < 10) { ++s_chg; LOG("[owner] oracle context changed (call %ld)", n); } }
        }
        // The game's own verdicts, for comparison with ours in the log.
        static int s_logged = 0;
        if (s_logged < 40) { ++s_logged; LOG("[owner] game asked: target %08X a5 %llu -> %s (%llu)", teid, static_cast<unsigned long long>(a5), (r & 0xFF) ? "STEAL" : "take", static_cast<unsigned long long>(r)); }
        return r;
    }

    // One line per distinct node-and-name pairing the game uses. The point is
    // to learn which trigger name an ore vein listens on, since the one the
    // mod reuses is only ever the last one it happened to overhear.
    static void NoteGameArm(uint64_t comp, uint64_t nameId, unsigned mode)
    {
        if (!Settings::Get().debugLog) return;
        static char s_seen[160][96];
        static int  s_n = 0;
        if (s_n >= 160) return;

        char path[192] = {};
        if (!game::NodePrefab(static_cast<uintptr_t>(comp), path, sizeof path)) return;
        // The basename is the part that identifies the node; the folder is
        // the same for everything in a family.
        const char* base = path;
        for (const char* p = path; *p; ++p) if (*p == '/' || *p == '\\') base = p + 1;

        char key[96];
        _snprintf_s(key, sizeof key, _TRUNCATE, "%.60s|%llX|%u", base,
                    static_cast<unsigned long long>(nameId), mode);
        for (int i = 0; i < s_n; ++i) if (strcmp(s_seen[i], key) == 0) return;
        _snprintf_s(s_seen[s_n++], sizeof s_seen[0], _TRUNCATE, "%s", key);
        LOG("[armname] the game armed %-46s with name %llX mode %u", base,
            static_cast<unsigned long long>(nameId), mode);
    }

    static uint64_t hkArm(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8)
    {
        // Our own call, coming back through the detour. Pass it straight
        // through: copying our arguments out and arming with them next time
        // is exactly the bug this guard exists for.
        if (t_selfArm) return oArm(a1, a2, a3, a4, a5, a6, a7, a8);

        const LONG n = InterlockedIncrement(&g_armCalls);
        InterlockedExchange(&g_armMode, static_cast<LONG>(a2 & 0xFF));
        // a4 is not an argument: the routine never reads it. It is kept only
        // because the register still holds whatever the caller last had there,
        // which has been useful for identifying who called. a3 is the one that
        // matters, a pointer to the name id being armed.
        if (Foreign(a4)) InterlockedExchange64(&g_armCtx, static_cast<LONG64>(a4));
        if (Foreign(a3)) InterlockedExchange64(&g_armA3, static_cast<LONG64>(a3));
        NoteGameArm(a1, a3, static_cast<unsigned>(a2 & 0xFF));
        if (n <= 8)
        {
            const char* cls = mem::RttiShort(static_cast<uintptr_t>(a1));
            const char* c3  = mem::Plausible(static_cast<uintptr_t>(a3)) ? mem::RttiShort(static_cast<uintptr_t>(a3)) : nullptr;
            const char* c4  = mem::Plausible(static_cast<uintptr_t>(a4)) ? mem::RttiShort(static_cast<uintptr_t>(a4)) : nullptr;
            uintptr_t owner = 0; mem::ReadPtr(static_cast<uintptr_t>(a1) + 0x08, &owner);
            LOG("[arm] game armed %s mode %u a3 %llX (%s) a4 %llX (%s) owner %llX%s (call %ld)", cls ? cls : "?", static_cast<unsigned>(a2 & 0xFF),
                static_cast<unsigned long long>(a3), c3 ? c3 : "no class", static_cast<unsigned long long>(a4), c4 ? c4 : "not an object",
                static_cast<unsigned long long>(owner), owner == static_cast<uintptr_t>(a4) ? " = a4" : "", n);
        }
        {
            const LONG k = InterlockedCompareExchange(&g_armSeenN, 0, 0);
            if (k < 64) { g_armSeen[k] = { static_cast<uintptr_t>(a4), static_cast<uintptr_t>(a3), static_cast<int>(a2 & 0xFF), GetTickCount() }; InterlockedExchange(&g_armSeenN, k + 1); }
        }
        return oArm(a1, a2, a3, a4, a5, a6, a7, a8);
    }

    // Breaking a vein means driving the game's own state machine: the swing
    // landing, then the break. The transition is what spawns the ore, so the
    // node empties itself through the game's own path and then disappears, the
    // way it does under a pickaxe.
    //
    // Most of an event record is opaque, so rather than build one the mod copies
    // one. The game fires both events at a vein the instant a pickaxe lands, and
    // the driver hook below keeps those records whole; the drive path then
    // replays one with only the node's own identity patched in. A vein mined by
    // hand teaches the mod, and until one is, a mostly empty record still drives
    // the transition correctly.
    static constexpr unsigned kRecSize = 0xE8;
    struct LearnedEvent { uint32_t id; unsigned char rec[kRecSize]; };
    static LearnedEvent g_learned[2] = {};
    static int g_learnedN = 0;

    // Only the two events the mod ever replays. Keeping everything filled the
    // table with unrelated events long before the player reached a vein.
    static bool WorthLearning(uint32_t id)
    {
        static uint32_t want[2] = {};
        if (!want[0])
        {
            want[0] = game::NameId("onattackimpulsecomplete");
            want[1] = game::NameId("onbreak");
        }
        return id == want[0] || id == want[1];
    }

    static void LearnEvent(uint32_t id, uintptr_t ev)
    {
        if (!id || !ev || !WorthLearning(id)) return;
        for (int i = 0; i < g_learnedN; ++i) if (g_learned[i].id == id) return;
        if (g_learnedN >= 2 || !mem::Readable(ev, kRecSize)) return;
        LearnedEvent& e = g_learned[g_learnedN];
        if (!mem::ReadBytes(ev, e.rec, kRecSize)) return;
        e.id = id;
        ++g_learnedN;
    }

    static const LearnedEvent* Learned(uint32_t id)
    {
        for (int i = 0; i < g_learnedN; ++i) if (g_learned[i].id == id) return &g_learned[i];
        return nullptr;
    }

    // The gimmick transition driver. Hooked to keep a trampoline the mod can
    // call, and to catch the two records worth copying on the way past.
    typedef uint64_t (__fastcall *FnStateDriver)(uintptr_t comp, uintptr_t ev,
                                                 uintptr_t instigator, uintptr_t outChanged);
    static FnStateDriver oStateDriver = nullptr;
    // Set when a drive faults. The detour stays installed and keeps calling
    // the trampoline for every other state change in the world, so the
    // trampoline is never cleared: a null there was a call through address 0
    // on the next gimmick anywhere.
    static volatile LONG g_driveOff = 0;
    bool DriveReady() { return oStateDriver && !InterlockedCompareExchange(&g_driveOff, 0, 0); }

    // Every gimmick state change in the world comes through here, and until now
    // it recorded two ids and said nothing. That is the one place a well's
    // bucket coming up full could show, because drawing water raises no event
    // through the queue at all: a manual draw six metres away produced not one
    // line, player-tagged or world-tagged.
    //
    // The ids are Jenkins hashes of lowercase names, so they cannot be read
    // back. They can be guessed at: hash a list of plausible words once and
    // report a match when one turns up. Three sightings per id, sixty-four
    // distinct ids for the session, debug log only.
    static const char* GuessStateName(uint32_t id)
    {
        // Not guesses. These are the state names the game declares, read out of
        // the .binarygimmick definitions with docs/investigations/
        // gimmick_states.py. All twelve well definitions declare Wait, Deactive,
        // Lock and Clear; eleven add GimmickOn; the winch part adds MinAngle and
        // the bucket arm adds PreGimmickOn and PreWait.
        //
        // Worth noticing what is absent. A vein has break and onbreak, and
        // breaking is how a vein ends. A well has Clear instead, and Clear is a
        // state with a way back to Wait, which is why drawing by hand leaves the
        // bucket where it is and the gather event does not.
        static const char* kWords[] = {
            // a well
            "wait", "deactive", "lock", "clear", "gimmickon",
            "minangle", "pregimmickon", "prewait",
            // a vein, for comparison in the same log
            "break", "onbreak", "gimmickoff",
        };
        static uint32_t s_hash[sizeof kWords / sizeof kWords[0]];
        static bool s_ready = false;
        if (!s_ready) { for (size_t i = 0; i < sizeof kWords / sizeof kWords[0]; ++i) s_hash[i] = game::NameId(kWords[i]); s_ready = true; }
        for (size_t i = 0; i < sizeof kWords / sizeof kWords[0]; ++i) if (s_hash[i] == id) return kWords[i];
        return nullptr;
    }

    static uint64_t __fastcall hkStateDriver(uintptr_t comp, uintptr_t ev,
                                             uintptr_t instigator, uintptr_t outChanged)
    {
        uint32_t evId = 0;
        if (ev && mem::Read32(ev, &evId)) LearnEvent(evId, ev);
        if (evId && Settings::Get().debugLog)
        {
            struct Slot { volatile LONG id; volatile LONG seen; };
            static Slot slots[64] = {};
            for (int i = 0; i < 64; ++i)
            {
                const LONG had = InterlockedCompareExchange(&slots[i].id, static_cast<LONG>(evId), 0);
                if (had != 0 && had != static_cast<LONG>(evId)) continue;
                const LONG n = InterlockedIncrement(&slots[i].seen);
                if (n <= 3)
                {
                    uint32_t target = 0; mem::Read32(ev + 0x20, &target);
                    const char* name = GuessStateName(evId);
                    LOG("[gstate] event %08X%s%s%s target %08X comp %llX sample %ld",
                        evId, name ? " (" : "", name ? name : "", name ? ")" : "",
                        target, static_cast<unsigned long long>(comp), n);
                }
                break;
            }
        }
        return oStateDriver(comp, ev, instigator, outChanged);
    }

    bool DriveGimmickEvent(uintptr_t comp, uint32_t eventId, uint32_t instigatorEid,
                           uintptr_t instigatorActor, uint32_t targetEid, const float* pos3)
    {
        if (!DriveReady() || !comp || !eventId) return false;
        if (!mem::Readable(comp, 0x400)) return false;

        // 0xE8 is the size the game's own allocator copies for one of these.
        __declspec(align(16)) unsigned char rec[kRecSize] = {};
        if (const LearnedEvent* l = Learned(eventId)) memcpy(rec, l->rec, kRecSize);

        *reinterpret_cast<uint32_t*>(rec + 0x00) = eventId;
        *reinterpret_cast<uint32_t*>(rec + 0x10) = instigatorEid;
        *reinterpret_cast<uint32_t*>(rec + 0x14) = instigatorEid;
        *reinterpret_cast<uint32_t*>(rec + 0x20) = targetEid;
        if (pos3)
        {
            *reinterpret_cast<float*>(rec + 0x30) = pos3[0];
            *reinterpret_cast<float*>(rec + 0x34) = pos3[1];
            *reinterpret_cast<float*>(rec + 0x38) = pos3[2];
        }

        // +0x08 is a 64-bit pointer to whatever the game was holding when the
        // record was captured, and that object may since have been freed. Null
        // is a case the game already handles, since its own spawn events send
        // one; a dangling pointer is a crash.
        uintptr_t ctx = 0;
        memcpy(&ctx, rec + 0x08, sizeof ctx);
        if (ctx && !mem::Readable(ctx, 0x08)) memset(rec + 0x08, 0, sizeof ctx);

        // The driver's third argument is the instigator actor, which the chart's
        // SetTargetActor uses to record who is working the node. Passing null
        // leaves it with nobody to set.
        const uintptr_t subject =
            (instigatorActor && mem::Readable(instigatorActor, 0x80)) ? instigatorActor : 0;

        // A picture of the component before we touch it, so a fault can say
        // whether the object was already dead rather than leaving it to be
        // argued about backwards from a log a day later. Issue #35.
        //
        // Taken here on purpose. Everything read is the caller's own argument
        // and memory the game owns, so there is no cross-thread read of any of
        // the engine's own bookkeeping: g_seen and the rest belong to the scan
        // worker and this runs on the game thread.
        //
        // RTTI is the strong signal. A live gimmick component names itself
        // through its vtable. A freed one has had that memory reused, so the
        // name comes back null or as something absurd, and that single line
        // separates "the pointer went stale" from "the game faulted on its own
        // business" without any further guessing.
        char shape[160] = "";
        {
            const char* rtti = mem::RttiShort(comp);
            unsigned char head[16] = {};
            const bool readable = mem::Readable(comp, 0x400);
            const bool got = mem::ReadBytes(comp, head, sizeof head);
            int w = snprintf(shape, sizeof shape, "comp %p rtti %s readable %d",
                             reinterpret_cast<void*>(comp), rtti ? rtti : "(none)", readable ? 1 : 0);
            if (got)
            {
                w += snprintf(shape + w, sizeof shape - w, " head");
                for (int i = 0; i < 8 && w < static_cast<int>(sizeof shape) - 4; ++i)
                    w += snprintf(shape + w, sizeof shape - w, " %02X", head[i]);
            }
        }

        // And the picture decides whether the call happens at all. Every good
        // drive in every log on hand, 25 of them, names
        // ClientGimmickActorComponent; riquea's two faults on 30 September 2026
        // named nothing and MovementExpansion. Catching the fault inside the
        // game's driver does not save the process, because the driver dies
        // holding its own state and the thread faults again executing address
        // 0, so a component that is not a gimmick is refused here, before
        // anything is called, and driving stays on for everything else.
        {
            if (!game::IsGimmickComp(comp))
            {
                static volatile LONG s_refused = 0;
                if (InterlockedIncrement(&s_refused) <= 10)
                    LOG("[drive] refused event %08X at target %08X: the object is no longer a gimmick "
                        "component (%s), so it was freed after the drive was queued", eventId, targetEid, shape);
                return false;
            }
        }

        bool changed = false;
        // Straight to the trampoline: going back through the detour would only
        // watch the mod talk to itself.
        __try
        {
            oStateDriver(comp, reinterpret_cast<uintptr_t>(rec), subject,
                         reinterpret_cast<uintptr_t>(&changed));
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            // One fault is enough: never drive again this session. The cost of
            // being wrong the other way is the game's own state machine walking
            // off a freed object, which is how issue #35 killed a process.
            //
            // Say so where the player can see it, though. Silently switching
            // off ore breaking and well drawing for the rest of a session, with
            // one line in a log nobody has open, reads as the mod quietly
            // getting worse rather than as something that went wrong once.
            LOG_ERR("[drive] exception 0x%08X driving event %08X at target %08X. Breaking ore "
                    "veins and drawing wells are off for the rest of this session; restart the "
                    "game to get them back. Everything else keeps working.",
                    GetExceptionCode(), eventId, targetEid);
            LOG_ERR("[drive] the object as it was just before the call: %s", shape);
            LOG_ERR("[drive] if the rtti above is not a gimmick component, the pointer was stale "
                    "and issue #35 is a lifetime problem. If it names one, the fault is inside "
                    "the game's own driver on a live object and #35 is something else.");
            State::Get().Notify("Master Looter: ore breaking is off for this session, restart to restore it", 6000);
            InterlockedExchange(&g_driveOff, 1);
            return false;
        }
        // A few good ones for comparison, so the faulting line has something to
        // be read against instead of standing alone.
        if (Settings::Get().debugLog)
        {
            static volatile LONG s_shown = 0;
            if (InterlockedIncrement(&s_shown) <= 5)
                LOG("[drive] ok, event %08X at target %08X: %s", eventId, targetEid, shape);
        }
        return changed;
    }

    static bool Hook(const char* what, uintptr_t target, void* detour, void** original);

    // Paying the mining tool bonus the mod cannot earn.
    //
    // A vein pays more when a good tool swings at it. The mod does not swing:
    // it drives the node's own break sequence, and measurement showed that
    // makes the game walk one drop row where a real swing walks two. On a
    // refined drill, three ore by hand and one from the mod, every time. Both
    // inputs to the count were byte-identical in each case, so nothing about
    // the player or the vein was different. Only the number of rows.
    //
    //   count(rcx = instigator object, rdx = vein component, r8d = collect key)
    //     rcx null      -> 1
    //     player term    [rcx+0x68] -> +0x20 -> table at +0x3E8, keyed by key
    //     vein term      [rdx+0x68] -> +0x30 -> +0x1A0, gated on [[rdx+0x88]+1] == 7
    //     scaled by a million, rolled, returns rbx + setl + 1
    //
    // Rather than forge a swing, tell the game the vein is worth more and let
    // its own drop path spawn the difference. The mod never copies an item and
    // never writes to a save; the game spawns ore the way it always does, and
    // the mod picks it off the ground the way it always does.
    //
    // Only ever applied to a vein this mod broke, inside a short window after
    // the break, so mining by hand is untouched and a bonus cannot stack on top
    // of one the game already paid.
    //
    // Found by its own bytes, like everything else the mod hooks. It used to
    // be a fixed RVA, on the reasoning that the exe has relocations stripped
    // and no ASLR, so an RVA is an address. True within one build and useless
    // across two: the 1.0.0.2850 patch of 11 September 2026 moved the function
    // from +0xE0AD9F0 to +0xE070B60, and the bonus turned itself off with a
    // line about the game probably having been updated. kSig_DropCount had
    // been written for this function and never wired up; it still matches, in
    // exactly one place, on both builds. The pattern covers the prologue and
    // the null-instigator early-out, so matching it is the prologue check.

    using CountFn = uint32_t(__fastcall*)(uintptr_t, uintptr_t, uint32_t);
    static CountFn oCount = nullptr;

    // When the mod last drove a break. The drop resolves after the drive
    // returns, so a flag held only for the call never covers it; a timestamp
    // does. Two seconds is far longer than the gap measured between a break
    // and its count, and far shorter than a player could hand-mine in.
    static volatile LONG g_lastDriveAt = 0;
    void MarkOurBreak(bool on)
    {
        if (on) InterlockedExchange(&g_lastDriveAt, static_cast<LONG>(GetTickCount()));
    }
    static bool DrivenRecently()
    {
        const LONG at = InterlockedCompareExchange(&g_lastDriveAt, 0, 0);
        return at != 0 && (static_cast<LONG>(GetTickCount()) - at) < 2000;
    }

    static uint32_t __fastcall hkCount(uintptr_t instigator, uintptr_t vein, uint32_t key)
    {
        // No _ReturnAddress here and no <intrin.h> at the top of this file.
        // Reading the return address in this detour broke controller press and
        // hold in the game, and this file holds every hook the mod installs,
        // including the movement tick the engine is pumped from.
        uint32_t n = oCount ? oCount(instigator, vein, key) : 0;

        // Nothing atomic and nothing read on the common path: this is called
        // tens of thousands of times a second, and an atomic here alone was
        // enough to cost frames.
        const int bonus = Settings::Get().oreBonus;
        if (bonus > 0 && key != 0 && DrivenRecently())
        {
            n += static_cast<uint32_t>(bonus);
            static volatile LONG s_said = 0;
            if (InterlockedIncrement(&s_said) <= 5)
                LOG("[ore] vein the mod broke paid %u, plus %d for the tool bonus you set.",
                    n - static_cast<uint32_t>(bonus), bonus);
        }

#ifdef ML_YIELD_PROBE
        if (key != 0 || n != 1 || DrivenRecently())
        {
            static volatile LONG s_probe = 0;
            if (InterlockedIncrement(&s_probe) <= 200)
            {
                uintptr_t pA = 0, pB = 0, vA = 0, vB = 0, gateObj = 0;
                uint64_t  pTerm = 0, pCount = 0, vTerm = 0;
                uint8_t   gate = 0xFF;
                if (instigator && mem::ReadPtr(instigator + 0x68, &pA) && pA)
                {
                    mem::ReadPtr(pA + 0x20, &pB);
                    if (pB) { mem::Read64(pB + 0x3E8, &pTerm); mem::Read64(pB + 0x3F0, &pCount); }
                }
                if (vein && mem::ReadPtr(vein + 0x68, &vA) && vA)
                {
                    mem::ReadPtr(vA + 0x30, &vB);
                    if (vB) mem::Read64(vB + 0x1A0, &vTerm);
                }
                if (vein && mem::ReadPtr(vein + 0x88, &gateObj) && gateObj)
                    mem::Read8(gateObj + 1, &gate);
                LOG("[yield] %s paid %u | key %u | vein %p | player[+0x3E8]=%llu [+0x3F0]=%llu | "
                    "vein[+0x1A0]=%llu gate=%02X",
                    DrivenRecently() ? "MOD  " : "HAND ", n, key,
                    reinterpret_cast<void*>(vein),
                    static_cast<unsigned long long>(pTerm),
                    static_cast<unsigned long long>(pCount),
                    static_cast<unsigned long long>(vTerm), gate);
            }
        }
#endif
        return n;
    }

    // Class multipliers, issue #28. The count above is called once per drop
    // row that survives the game's filters, and its answer is how many times
    // the spawn loop runs for that row, so multiplying it makes the game spawn
    // more of that row's item through its own path. No take is sent twice and
    // nothing already in the world is copied.
    //
    // The count is told only the collect key, never the item, so the row has
    // to come from the caller. Read on exe 1.0.0.3663: the drop row walk
    // (+0x19B24CA) loads the row out of [r14] and the second walk (+0x233CA20)
    // out of [rdi], both callee-saved, so both still hold it when the count is
    // entered. The row's u8 at +0x60 is its kind, 0 for an item, and its u16
    // at +0x38 is then the iteminfo row: the spawn at +0x1CB0290 passes that
    // u16 to +0x3DAF10, which indexes the iteminfo global the mod already
    // reads at +0x7246370. The third caller, the probabilistic bonus list at
    // +0x25233D8, keeps its row elsewhere, and its rows carry key 0 on every
    // vein measured, so it is left alone.
    //
    // C++ cannot read a register, so the detour is a stub of three
    // instructions in front of hkCountRow: rdi into a TLS slot, r14 into r9 as
    // a fourth argument (the count takes three, and r9 is volatile), then a
    // jump. A row is believed only when its own collect key is the one the
    // count was asked about and its kind byte says item.

    static volatile LONG g_lastGatherAt = 0;
    void MarkOurGather()
    {
        InterlockedExchange(&g_lastGatherAt, static_cast<LONG>(GetTickCount()));
    }
    static bool GatheredRecently()
    {
        const LONG at = g_lastGatherAt;
        return at != 0 && (static_cast<LONG>(GetTickCount()) - at) < 2000;
    }

    static SRWLOCK g_multLock = SRWLOCK_INIT;
    static std::map<std::string, int> g_mult;
    static bool  g_multHooked = false;
    static DWORD g_rdiSlot = TLS_OUT_OF_INDEXES;
    bool ClassMultipliersHooked() { return g_multHooked; }

    static std::string DescribeMult(const std::map<std::string, int>& m)
    {
        std::string s;
        for (const auto& kv : m)
        {
            if (!s.empty()) s += ", ";
            s += kv.first; s += " x"; s += std::to_string(kv.second);
        }
        return s.empty() ? std::string("none") : s;
    }

    void PublishClassMultipliers(const std::map<std::string, int>& mult)
    {
        AcquireSRWLockShared(&g_multLock);
        const bool same = g_mult == mult;
        ReleaseSRWLockShared(&g_multLock);
        if (same) return;
        AcquireSRWLockExclusive(&g_multLock);
        g_mult = mult;
        ReleaseSRWLockExclusive(&g_multLock);
        LOG("[mult] class multipliers now %s%s", DescribeMult(mult).c_str(),
            g_multHooked ? "" : ". The drop count went in without them this launch, so they start at the next one.");
    }

    // -1 when the holder does not lead to a row for this key, -2 when it does
    // and the row is not an item, else the iteminfo row.
    static int DropRowItem(uintptr_t holder, uint32_t key, uint8_t* kindOut)
    {
        uintptr_t rd = 0;
        uint32_t k = 0;
        uint8_t kind = 0xFF;
        uint16_t row = 0xFFFF;
        if (!holder || !mem::ReadPtr(holder, &rd)) return -1;
        if (!mem::Read32(rd + 0xC, &k) || k != key) return -1;
        if (!mem::Read8(rd + 0x60, &kind)) return -1;
        *kindOut = kind;
        if (kind != 0) return -2;
        if (!mem::Read16(rd + 0x38, &row) || row == 0xFFFF) return -1;
        return row;
    }

    static uint32_t __fastcall hkCountRow(uintptr_t instigator, uintptr_t vein, uint32_t key, uintptr_t r14)
    {
        const uint32_t n = hkCount(instigator, vein, key);
        // Key 0 is the bonus list and every gimmick nobody gathers, tens of
        // thousands of calls a second, so it never reaches anything below.
        if (key == 0 || n == 0) return n;
        if (!DrivenRecently() && !GatheredRecently()) return n;

        uintptr_t rdi = 0;
        if (g_rdiSlot < 64)
            rdi = reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(NtCurrentTeb()) + 0x1480)[g_rdiSlot];
        uint8_t kind = 0xFF;
        const char* via = "row walk";
        int row = DropRowItem(r14, key, &kind);
        if (row == -1) { row = DropRowItem(rdi, key, &kind); via = "second walk"; }
        if (row == -1)
        {
            LOG("[mult] key %08X paid %u from a node the mod worked, and neither register led to its row "
                "(r14 %p, rdi %p), so it was left as it was", key, n,
                reinterpret_cast<void*>(r14), reinterpret_cast<void*>(rdi));
            return n;
        }
        if (row == -2)
        {
            LOG("[mult] key %08X paid %u from a node the mod worked, through the %s, on a row of kind %u, which "
                "is not an item, so it was left as it was", key, n, via, kind);
            return n;
        }
        const Item* it = ItemDb::ByRow(row);
        if (!it)
        {
            LOG("[mult] key %08X paid %u from a node the mod worked, iteminfo row %d, which the item table does "
                "not know, so it was left as it was", key, n, row);
            return n;
        }
        if (it->klass == "dev" || it->HasTag("quest") || it->HasTag("important"))
        {
            LOG("[mult] %s (%s) paid %u from a node the mod worked and is a quest, important or dev item, so it "
                "is never multiplied", it->Label(), it->klass.c_str(), n);
            return n;
        }
        int m = 1;
        AcquireSRWLockShared(&g_multLock);
        const auto f = g_mult.find(it->klass);
        if (f != g_mult.end()) m = f->second;
        ReleaseSRWLockShared(&g_multLock);
        if (m < 2)
        {
            LOG("[mult] %s (%s) paid %u from a node the mod worked, through the %s; that class has no multiplier",
                it->Label(), it->klass.c_str(), n, via);
            return n;
        }
        if (m > 10) m = 10;
        const uint32_t out = n * static_cast<uint32_t>(m);
        LOG("[mult] %s (%s) paid %u from a node the mod worked, x%d makes %u, through the %s",
            it->Label(), it->klass.c_str(), n, m, out, via);
        return out;
    }

    // mov gs:[TlsSlots + 8*slot], rdi ; mov r9, r14 ; jmp [rip] ; dq hkCountRow
    static void* BuildRowStub()
    {
        uint8_t* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!p) return nullptr;
        size_t i = 0;
        const DWORD slot = TlsAlloc();
        if (slot != TLS_OUT_OF_INDEXES && slot < 64)
        {
            const uint32_t off = 0x1480 + slot * 8;
            const uint8_t mov[] = { 0x65, 0x48, 0x89, 0x3C, 0x25 };
            memcpy(p + i, mov, sizeof mov); i += sizeof mov;
            memcpy(p + i, &off, sizeof off); i += sizeof off;
            g_rdiSlot = slot;
        }
        else
        {
            if (slot != TLS_OUT_OF_INDEXES) TlsFree(slot);
            LOG_ERR("[mult] no TLS slot below 64 was free, so only the drop row walk can name an item");
        }
        const uint8_t r9[]  = { 0x4D, 0x89, 0xF1 };
        const uint8_t jmp[] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
        memcpy(p + i, r9, sizeof r9); i += sizeof r9;
        memcpy(p + i, jmp, sizeof jmp); i += sizeof jmp;
        const uint64_t to = reinterpret_cast<uint64_t>(&hkCountRow);
        memcpy(p + i, &to, sizeof to);
        DWORD old = 0;
        if (!VirtualProtect(p, 64, PAGE_EXECUTE_READ, &old))
        {
            VirtualFree(p, 0, MEM_RELEASE);
            return nullptr;
        }
        FlushInstructionCache(GetCurrentProcess(), p, 64);
        return p;
    }

    static void InstallOreBonus()
    {
        const int bonus = Settings::Get().oreBonus;
        size_t hits = 0;
        const uintptr_t at = game::FindEntry(ml::sig::kSig_DropCount, &hits);
        if (!at)
        {
            LOG_ERR("[ore] the drop count function was not found (%d candidate patterns matched), so the "
                    "tool bonus is off this session. The game has probably been updated.",
                    static_cast<int>(hits));
            return;
        }
        // Installed whether or not there is a bonus set, because hkCount reads
        // the number on every call. That makes the slider take effect without a
        // restart, and it means the log always says what the setting was, which
        // is how the first round of this went missing: the number had been typed
        // into the wrong section of the ini, the hook quietly never installed,
        // and there was nothing in the log to say so either way.
        // The class multipliers ride on the same hook, through a stub that
        // reads the caller's registers. Only when the ini names one, so a
        // player who never sets a multiplier runs exactly the hook above.
        const std::map<std::string, int> mult = Settings::Snapshot().classMult;
        void* detour = reinterpret_cast<void*>(&hkCount);
        if (!mult.empty())
        {
            if (void* stub = BuildRowStub()) { detour = stub; g_multHooked = true; }
            else LOG_ERR("[mult] the register stub could not be built, so class multipliers are off this session");
        }
        if (Hook("ore count", at, detour, reinterpret_cast<void**>(&oCount)))
        {
            LOG("[ore] tool bonus hooked at +%llX, set to +%d. A vein this mod breaks pays that much "
                "more through the game's own drop path; mining by hand is untouched.",
                static_cast<unsigned long long>(at - mem::Game().base), bonus);
            if (g_multHooked)
            {
                AcquireSRWLockExclusive(&g_multLock);
                g_mult = mult;
                ReleaseSRWLockExclusive(&g_multLock);
                LOG("[mult] class multipliers hooked on the drop count, TLS slot %lu: %s. They apply to what a "
                    "node or vein the mod worked drops in the next two seconds; nothing on the ground, in a body "
                    "or in a carcass is multiplied.", static_cast<unsigned long>(g_rdiSlot), DescribeMult(mult).c_str());
            }
        }
        else
            g_multHooked = false;
        if (mult.empty())
            LOG("[mult] no class multiplier is set, so the drop count runs without them; one set in the menu "
                "starts at the next launch.");
    }

    // Said once a session, after the first loot hook goes in, so a log shows
    // the patch closed no handle while another thread was frozen (#241).
    static void NoteFreeze()
    {
        static bool said = false;
        if (said) return;
        said = true;
        LOG("[hook] patching froze %d other threads and closed %d handles only once every thread was running again",
            farhook::LastFrozen(), farhook::LastClosed());
    }

    static bool Hook(const char* what, uintptr_t target, void* detour, void** original)
    {
        if (!target) return false;
        // Another mod's jump already sits on the entry. The ordinary install
        // would refuse it as a relative branch, and its twelve-byte patch
        // would land on the spot that mod's own trampoline jumps back to.
        // MinHook is no way out: it needs a page within 1 GB of the target and
        // there is none near this image. So ours goes in behind the jump and
        // then calls theirs.
        uint8_t first = 0;
        if (mem::Read8(target, &first) && first == 0xE9 && !mem::InImage(mem::RipAt(target, 5)))
        {
            char why[96];
            // MinHook's jump goes to a relay holding the detour's address.
            // Swapping that address leaves the entry as the other mod wrote
            // it, which matters to a third mod that checks the function:
            // DesertLink True Flight follows the jump and refuses to fly when
            // it lands inside the game image, where the padding relay below
            // puts it (KnightBlade2's logs, issue #239).
            const uintptr_t relay = mem::RipAt(target, 5);
            if (const uintptr_t theirs = farhook::RelayTarget(relay); theirs && !mem::InImage(theirs))
            {
                if (farhook::InstallOverAbsJump(what, relay, detour, original, why, sizeof why))
                {
                    LOG("[hook] %s hooked at +0x%llX, inside the other mod's relay, so the jump on its entry is unchanged "
                        "(relay %p, theirs %p)", what, static_cast<unsigned long long>(mem::Rva(target)),
                        reinterpret_cast<void*>(relay), reinterpret_cast<void*>(theirs));
                    NoteFreeze();
                    return true;
                }
                LOG("[hook] %s: the other mod's relay could not be changed (%s), so the jump on the entry is redirected instead", what, why);
            }
            if (!farhook::InstallOverJump(what, target, detour, original, why, sizeof why))
            {
                LOG_ERR("[hook] %s: could not stack on the other mod's jump: %s", what, why);
                return false;
            }
            LOG("[hook] %s hooked at +0x%llX, stacked on another mod's jump through padding in the game image", what, static_cast<unsigned long long>(mem::Rva(target)));
            NoteFreeze();
            return true;
        }
        // Or an absolute jump, the shape CDAutoLoot's fifteen-byte patch takes
        // and this mod's own does. Install would copy it into a trampoline and
        // run it from there, which works until that mod takes its patch back
        // and leaves the trampoline jumping into memory it has freed. Swapping
        // the address alone keeps both mods in the chain the same way the
        // relative case above does.
        if (const uintptr_t theirs = farhook::AbsJumpTarget(target); theirs && !mem::InImage(theirs))
        {
            char why[96];
            if (!farhook::InstallOverAbsJump(what, target, detour, original, why, sizeof why))
            {
                LOG_ERR("[hook] %s: could not stack on the other mod's patch: %s", what, why);
                return false;
            }
            LOG("[hook] %s hooked at +0x%llX, stacked on another mod's absolute jump to %p", what,
                static_cast<unsigned long long>(mem::Rva(target)), reinterpret_cast<void*>(theirs));
            NoteFreeze();
            return true;
        }
        char why[96];
        if (!farhook::Install(what, target, detour, original, why, sizeof why))
        {
            LOG_ERR("[hook] %s: %s", what, why);
            return false;
        }
        LOG("[hook] %s hooked at +0x%llX", what, static_cast<unsigned long long>(mem::Rva(target)));
        NoteFreeze();
        return true;
    }

    // Whether a pet may loot at all.
    //
    // The game asks a condition object, one class per condition, and the answer
    // is a single vtable slot. Nothing here is an address or an index: the
    // class is found by its RTTI name and the slot by the label the game
    // itself puts beside it, which FindCondition below does for both halves of
    // the pet-looting rule. Saying no here is the whole feature: the pet never
    // picks anything up, so nothing has to be judged or deleted afterwards,
    // which is a cleaner answer than the filter for anyone who wants it. Found
    // on 11 September 2026, after the 2.02.00 patch moved the address recorded
    // for this on the previous build.
    typedef uint64_t (*FnCondition)(void*, void*, void*, void*);

    // What a condition hands back. Zero is yes, which is the opposite of what
    // it looks like and cost a test round: the first build of this hook
    // returned zero to mean no and the pet carried on looting. HasLootItem
    // settles it, ending "test bl, bl; sete al", so it answers 1 when the
    // thing it was asked about holds nothing. Two is what every one of them
    // uses when it could not work the answer out at all.
    static constexpr uint64_t kCondNo = 1, kCondUnknown = 2;

    // A condition that takes an argument keeps it at +0x18, whatever its width:
    // a byte for checkDead(), a 16-bit interaction row for HasInteraction().
    static constexpr unsigned kOff_CondArg = 0x18;

    // The interaction context the condition is handed carries two entities,
    // and +0x828 is the thing being reached for. Settled in play on 11
    // September 2026: eight decisions in one session, every one of them read
    // from +0x828, naming real items (Gilded Shield, Carrot, Tumbleweed).
    // Both are still asked, in that order, because the second costs nothing
    // when the first answers and it is the only warning available if a patch
    // moves the pair.
    static constexpr unsigned kOff_Ctx_Entity[2] = { 0x828, 0x830 };

    // Answer for the pet before it reaches: refuse exactly what the item rules
    // refuse and let everything else through to the game. Returns true when the
    // condition should be answered no.
    static bool PetFilterRefuses(void* ctx)
    {
        const uintptr_t c = reinterpret_cast<uintptr_t>(ctx);
        if (!c) return false;
        for (int i = 0; i < 2; ++i)
        {
            uintptr_t ent = 0;
            if (!mem::ReadPtr(c + kOff_Ctx_Entity[i], &ent)) continue;
            char name[64] = "";
            const int v = ml::loot::JudgeEntityForPet(ent, name, sizeof name);
            if (v < 0) continue;
            static volatile LONG s_said = 0;
            if (InterlockedIncrement(&s_said) <= 8)
                LOG("[pet] the pet asked about %s, read from the interaction's entity at +%X: %s",
                    name[0] ? name : "something with no name", kOff_Ctx_Entity[i],
                    v ? "your rules refuse it, so the pet is told no" : "your rules allow it");
            return v == 1;
        }
        return false;
    }

    // What the player drops by hand stays where it lands, and that includes
    // a pet's reach. Issue #130: meat dropped for a pet went straight back
    // into the bag, because the game lets a pet loot any loose item and hands
    // what it takes to the player's bag, and until this the hook only wrote
    // that down. The thing is known two ways: by entity once the scan has
    // claimed it, and by the instance id the discard registered, which holds
    // from the moment the drop is parsed, before the scan's next pass. Every
    // refusal is counted; a line is written at most once per 500 ms per
    // object, carrying how many refusals came in since the last one.
    static bool HandDropRefuses(void* ctx)
    {
        const uintptr_t c = reinterpret_cast<uintptr_t>(ctx);
        if (!c) return false;
        for (int i = 0; i < 2; ++i)
        {
            uintptr_t ent = 0;
            if (!mem::ReadPtr(c + kOff_Ctx_Entity[i], &ent) || !ent) continue;
            uint32_t eid = 0;
            char name[64] = "";
            const int how = ml::loot::HandDroppedForPet(ent, &eid, name, sizeof name);
            if (!how) continue;

            static SRWLOCK s_lock = SRWLOCK_INIT;
            static uint32_t s_lastEid = 0;
            static DWORD s_lastAt = 0;
            static long s_quiet = 0, s_total = 0;
            const DWORD now = GetTickCount();
            bool say = false;
            long quiet = 0, total = 0;
            AcquireSRWLockExclusive(&s_lock);
            ++s_total;
            if (eid != s_lastEid || now - s_lastAt >= 500)
            {
                say = true;
                quiet = s_quiet;
                s_quiet = 0;
                s_lastEid = eid;
                s_lastAt = now;
            }
            else
                ++s_quiet;
            total = s_total;
            ReleaseSRWLockExclusive(&s_lock);
            if (say)
                LOG("[pet] told a pet no: you dropped %08X %s by hand, known by its %s, so it stays where it lands "
                    "(%ld refusal(s) in between not written, %ld this session)",
                    eid, name[0] ? name : "something", how == 1 ? "entity" : "instance id", quiet, total);
            return true;
        }
        return false;
    }

    static FnCondition oPetLooting = nullptr, oHasInteraction = nullptr;
    static bool g_petLootingHooked = false;
    static uint64_t hkPetLooting(void* a1, void* a2, void* a3, void* a4)
    {
        const Config& cfg = Settings::Get();
        if (cfg.stopPetLooting)
        {
            static volatile LONG s_said = 0;
            if (InterlockedIncrement(&s_said) == 1)
                LOG("[pet] pet looting answered no; nothing loose on the ground is picked up while that switch is on.");
            return kCondNo;
        }
        // The filter, answered before the fact. Only for a loose item: a body
        // is asked about through HasInteraction and nothing can say what it
        // holds until it is open, so bodies stay with the old judge-what-lands
        // path. A hand drop comes first and needs no switch: it is the
        // player's own word.
        if (HandDropRefuses(a2)) return kCondNo;
        if (cfg.petFilter && PetFilterRefuses(a2)) return kCondNo;
        return oPetLooting ? oPetLooting(a1, a2, a3, a4) : kCondUnknown;
    }

    // The other half of the same table row: a pet looting a body asks whether
    // the body offers the pet's own looting interaction. The condition keeps
    // the interaction it is asking about as a 16-bit row at +0x18, so this
    // refuses that one row and hands every other question straight through.
    // Which interactions the game offers on a thing, written down once per
    // pair. Issue #57: Frostfang is taken off its rack by the mod, and the
    // quest needs the player's own interaction, the one that plays an
    // animation. Nothing in the mod can read an entity's interaction rows, but
    // the game asks this question about whatever the player is standing near
    // and hands the row in as its argument, so standing at the rack writes the
    // answer down. interactioninfo's own numbering, checked against two rows
    // this project already relies on: the pick-up family is 14 to 25, collect
    // is 28 to 34, and 456 and 457 are EquipItem_EquipWeapon and its battle
    // variant. Verbose only, and deduplicated rather than capped, so a minute
    // spent beside one object still yields one line per interaction it offers.
    static void NoteInteractionAsked(void* self, void* ctx)
    {
        if (!Settings::Get().debugLog) return;
        unsigned short row = 0;
        if (!mem::Read16(reinterpret_cast<uintptr_t>(self) + kOff_CondArg, &row)) return;

        uintptr_t ent = 0;
        for (int i = 0; i < 2 && !ent; ++i)
            mem::ReadPtr(reinterpret_cast<uintptr_t>(ctx) + kOff_Ctx_Entity[i], &ent);
        if (!ent) return;
        uint32_t eid = 0;
        if (!game::Eid(ent, &eid) || !eid) return;

        static CRITICAL_SECTION s_lock; static bool s_ready = false;
        static uint64_t s_seen[256]; static int s_seenN = 0;
        const uint64_t pair = (static_cast<uint64_t>(eid) << 16) | row;
        if (!s_ready) { InitializeCriticalSection(&s_lock); s_ready = true; }
        bool known = false;
        EnterCriticalSection(&s_lock);
        for (int i = 0; i < s_seenN; ++i) if (s_seen[i] == pair) { known = true; break; }
        if (!known && s_seenN < 256) s_seen[s_seenN++] = pair;
        LeaveCriticalSection(&s_lock);
        if (known || s_seenN >= 256) return;

        char what[240] = "";
        ml::loot::DescribeEntity(ent, what, sizeof what);
        LOG("[inter] the game asked whether %s offers interaction row %u", what, row);
    }

    // The row is a header position, and the header is reshuffled by patches,
    // so it is read by name from the game's own table rather than written down.
    // Until that has happened the hook compares against the constant.
    static volatile LONG g_deadLootPetRow = ml::sig::kInteraction_DeadLootPet;
    static volatile LONG g_interRowsDone = 0;

    // The written-down row for this build's table layout. Exe 1.0.0.3840 put
    // one row in front of Dead_Loot_Pet, so 3732's 34 names another interaction
    // there.
    static unsigned short DeadLootPetFallback()
    {
        if (game::Tables3840() && game::NoGameRtti()) return ml::sig::kInteraction_DeadLootPet3999;
        return game::Tables3840() ? ml::sig::kInteraction_DeadLootPet3840 : ml::sig::kInteraction_DeadLootPet;
    }

    void ResolveInteractionRows()
    {
        if (g_interRowsDone) return;
        static DWORD s_last = 0;
        const DWORD now = GetTickCount();
        if (s_last && now - s_last < 10000) return;
        s_last = now;
        const int row = game::RowByKey(ml::sig::kStr_InteractionTable, ml::sig::kRowKey_DeadLootPet);
        static int s_tries = 0;
        if (row < 0 && ++s_tries < 6) return;
        InterlockedExchange(&g_interRowsDone, 1);
        if (row >= 0 && row <= 0xFFFF)
        {
            InterlockedExchange(&g_deadLootPetRow, row);
            LOG("[pet] %s is interaction row %d on this build%s", ml::sig::kRowKey_DeadLootPet, row,
                row == DeadLootPetFallback() ? ", as written down" : ", not the row written down; using the table's");
        }
        else
            LOG_ERR("[pet] %s was not found in %s; the body half of the pet switch keeps row %u, its place in the base table of %s",
                    ml::sig::kRowKey_DeadLootPet, ml::sig::kStr_InteractionTable, DeadLootPetFallback(),
                    game::Tables3840() ? "1.0.0.3840" : "1.0.0.3392 to 1.0.0.3732");
    }

    static uint64_t hkHasInteraction(void* self, void* a2, void* a3, void* a4)
    {
        NoteInteractionAsked(self, a2);
        if (Settings::Get().stopPetBodies)
        {
            unsigned short key = 0;
            if (mem::Read16(reinterpret_cast<uintptr_t>(self) + kOff_CondArg, &key) &&
                key == static_cast<unsigned short>(g_deadLootPetRow))
            {
                static volatile LONG s_said = 0;
                if (InterlockedIncrement(&s_said) == 1)
                    LOG("[pet] a body was refused the pet's own looting interaction (row %u), so bodies are left alone too.", key);
                return kCondNo;
            }
        }
        return oHasInteraction ? oHasInteraction(self, a2, a3, a4) : kCondUnknown;
    }

    // Follow one jump thunk, which is what the slot points at on this build.
    static uintptr_t ThroughThunk(uintptr_t fn)
    {
        uint8_t b[5] = {};
        if (!fn || !mem::ReadBytes(fn, b, sizeof b) || b[0] != 0xE9) return fn;
        int32_t rel = 0; memcpy(&rel, b + 1, sizeof rel);
        return fn + 5 + static_cast<intptr_t>(rel);
    }

    // Read a condition's own label out of a two-instruction stub.
    //
    // Every ConditionData class ends its vtable with a pair that belongs to it
    // alone: a stub, lea rax then ret, handing back a wide string the game uses
    // to describe the condition, and then the condition itself. The string ends
    // in the signature, "IsPetLooting()", after a sentence of Korean, which is
    // dropped here because only the signature is being matched.
    static bool LabelAt(uintptr_t fn, char* out, size_t n)
    {
        out[0] = 0;
        uint8_t b[8] = {};
        if (!mem::ReadBytes(fn, b, sizeof b)) return false;
        if (b[0] != 0x48 || b[1] != 0x8D || b[2] != 0x05 || b[7] != 0xC3) return false;
        int32_t disp = 0; memcpy(&disp, b + 3, sizeof disp);
        const uintptr_t text = fn + 7 + static_cast<intptr_t>(disp);
        size_t k = 0;
        for (size_t i = 0; i < 200 && k + 1 < n; ++i)
        {
            uint16_t c = 0;
            if (!mem::Read16(text + i * 2, &c) || !c) break;
            out[k++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
        }
        out[k] = 0;
        return k > 0;
    }

    // A condition's answer is the last slot of its vtable, found through the
    // slot before it.
    //
    // Twenty of that vtable's twenty-two slots are shared. The pet condition
    // holds the same function in slot 14 as ten other conditions, CheckBattle
    // and IsEquipableItem among them, so "the one slot that differs from a
    // sibling" could never have named it: three slots differ from any sibling
    // and two of those are per-class boilerplate. What belongs to the class is
    // the last pair, and the first of the pair says so in the game's own words,
    // a stub handing back a wide string that ends in the condition's signature.
    // So find the stub whose label carries the signature and take the slot
    // after it. No index is written down, and the label goes in the log, so a
    // layout change after a game patch reports itself instead of quietly
    // hooking the wrong question.
    // Exe 1.0.0.3999 has no RTTI for the condition classes. The label stub
    // does not need it: it is `lea rax, [text]; ret` with the signature at the
    // end of the text, so any such stub whose text ends in the label is the
    // class's, the vtable holds a pointer to it, and the answer is the slot
    // after. Checked on 3850 and 3999: one stub per label on each.
    struct StubCtx { const char* label; char* out; size_t n; uintptr_t result; };
    static bool StubVisit(uintptr_t hit, void* c)
    {
        auto* s = static_cast<StubCtx*>(c);
        if (!LabelAt(hit, s->out, s->n) || !strstr(s->out, s->label)) return false;
        uintptr_t at[8];
        const int na = mem::FindDataPointers(hit, at, 8);
        for (int i = 0; i < na; ++i)
        {
            uintptr_t target = 0;
            if (!mem::ReadPtr(at[i] + 8, &target) || !mem::InImage(target)) continue;
            s->result = ThroughThunk(target);
            return true;
        }
        return false;
    }
    static uintptr_t FindConditionByLabel(const char* label, char* outLabel, size_t n)
    {
        StubCtx s{ label, outLabel, n, 0 };
        mem::FindIf("48 8D 05 ?? ?? ?? ?? C3", StubVisit, &s);
        return s.result;
    }

    static uintptr_t FindCondition(const char* rtti, const char* label, char* outLabel, size_t n)
    {
        uintptr_t vt[8] = {};
        const int nv = mem::FindVtablesByName(rtti, vt, 8);
        if (nv <= 0) return FindConditionByLabel(label, outLabel, n);
        for (int v = 0; v < nv; ++v)
            for (int i = 0; i < 64; ++i)
            {
                uintptr_t fn = 0;
                if (!mem::ReadPtr(vt[v] + i * 8, &fn) || !mem::InImage(fn)) break;
                if (!LabelAt(fn, outLabel, n) || !strstr(outLabel, label)) continue;
                uintptr_t target = 0;
                if (!mem::ReadPtr(vt[v] + (i + 1) * 8, &target) || !mem::InImage(target)) break;
                return ThroughThunk(target);
            }
        return 0;
    }

    // Both halves of the row that lets a pet loot: the loose item and the body.
    // See signatures.h for the row itself. Either hook missing leaves the
    // switch half working, which is worse to explain than not working at all,
    // so it takes both or it reports that it has none.
    static void InstallPetLooting()
    {
        // Signatures and the table layout are resolved before any hook goes
        // in, so the row the body hook compares against until interactioninfo
        // has been read is this build's.
        if (!g_interRowsDone)
        {
            InterlockedExchange(&g_deadLootPetRow, DeadLootPetFallback());
            LOG("[pet] until interactioninfo is read, the body half of the pet switch refuses interaction row %u, "
                "%s's place in the %s table", DeadLootPetFallback(), ml::sig::kRowKey_DeadLootPet,
                game::Tables3840() ? "1.0.0.3840" : "1.0.0.3392 to 1.0.0.3732");
        }
        char petLabel[160] = "", hasLabel[160] = "";
        const uintptr_t pet = FindCondition(ml::sig::kRtti_CondPetLooting, ml::sig::kLabel_PetLooting,
                                            petLabel, sizeof petLabel);
        const uintptr_t has = FindCondition(ml::sig::kRtti_CondHasInteraction, ml::sig::kLabel_HasInteraction,
                                            hasLabel, sizeof hasLabel);
        if (!pet || !has)
        {
            LOG_ERR("[pet] the conditions behind pet looting were not both found on this build (%s, %s), so nothing is "
                    "hooked and the switch that stops pets looting does nothing this session.",
                    pet ? "the loose-item one is there" : "the loose-item one is missing",
                    has ? "the body one is there" : "the body one is missing");
            return;
        }
        const bool a = Hook("pet looting condition", pet, reinterpret_cast<void*>(&hkPetLooting),
                            reinterpret_cast<void**>(&oPetLooting));
        const bool b = Hook("pet body interaction", has, reinterpret_cast<void*>(&hkHasInteraction),
                            reinterpret_cast<void**>(&oHasInteraction));
        g_petLootingHooked = a && b;
        if (g_petLootingHooked)
            LOG_OK("[pet] pet looting hooked: +%llX labelled \"%s\" for loose items, +%llX labelled \"%s\" for bodies. "
                   "Stop pets taking loose items is %s, stop pets looting bodies is %s.",
                   static_cast<unsigned long long>(pet - mem::Game().base), petLabel,
                   static_cast<unsigned long long>(has - mem::Game().base), hasLabel,
                   Settings::Get().stopPetLooting ? "on" : "off", Settings::Get().stopPetBodies ? "on" : "off");
        else
            LOG_ERR("[pet] only part of pet looting could be hooked (loose items %s, bodies %s), so the switch that "
                    "stops pets looting is reported as unavailable.", a ? "yes" : "no", b ? "yes" : "no");
    }

    // The game's item log, issue #124. fraidnot and xICEMANx117 asked for a
    // way to stop the pickup lines on the right of the screen. The push takes
    // the queue and a slot holding the line; on success it moves the pointer
    // out of the slot and answers 1. Answering 0 with the slot untouched is
    // what it does itself when the queue is full: the line stays in the
    // batch, and the game deletes the whole batch straight after the loop.
    // The setting is read per call, so Reload in the menu turns it on or off
    // without a restart.
    typedef uint64_t (*FnItemLogPush)(void* queue, void* slot);
    static FnItemLogPush oItemLogPush = nullptr;
    static volatile LONG g_itemLogHidden = 0, g_itemLogShown = 0;

    // GroupItemLog, issue #253, after ColMoutarde's patch against 1.6.68. A
    // pickup line of a stackable item adds its count to a line of the same
    // item still waiting in the queue, and is then left in its batch slot the
    // way HideItemLog leaves one, for the game's clear to delete. The ring
    // and the line are laid out in itemlog_merge.h. Grouping runs only when
    // the push at the call's target still reads the ring the way the walk
    // does (kSig_ItemLogQueuePush), and only on lines whose vtable is
    // ItemLogData's, so a game update that moves either leaves the push
    // running as before. The push and the panel's pop both run where the
    // game builds its UI, and the slot is read again just before the write,
    // so the line changed is the one the walk found.
    static bool g_itemLogGroupReady = false;
    static uintptr_t g_itemLogDataVt = 0;
    static volatile LONG g_itemLogGrouped = 0;

    static bool ReadItemLogLine(uintptr_t line, itemlog::Line& l)
    {
        uintptr_t vt = 0;
        l.address = line;
        return g_itemLogDataVt && mem::ReadPtr(line, &vt) && vt == g_itemLogDataVt
            && mem::Read8(line + 8, &l.kind)
            && mem::Read16(line + ml::sig::kOff_ItemLog_Row, &l.row)
            && mem::Read64(line + ml::sig::kOff_ItemLog_Count, reinterpret_cast<uint64_t*>(&l.count))
            && mem::Read64(line + ml::sig::kOff_ItemLog_CountCopy, reinterpret_cast<uint64_t*>(&l.countMirror))
            && mem::Read64(line + ml::sig::kOff_ItemLog_Annotation, &l.annotation)
            && mem::Read8(line + ml::sig::kOff_ItemLog_Category, &l.category)
            && mem::Read16(line + ml::sig::kOff_ItemLog_Qualifier, &l.qualifier)
            && mem::Read16(line + ml::sig::kOff_ItemLog_Related, &l.relatedRow);
    }

    // Both counts, only while both still hold what the walk read.
    static bool WriteItemLogCounts(uintptr_t line, int64_t was, int64_t total)
    {
        if (!mem::Readable(line + ml::sig::kOff_ItemLog_Count, ml::sig::kOff_ItemLog_CountCopy + 8 - ml::sig::kOff_ItemLog_Count))
            return false;
        __try
        {
            volatile int64_t* count = reinterpret_cast<volatile int64_t*>(line + ml::sig::kOff_ItemLog_Count);
            volatile int64_t* copy = reinterpret_cast<volatile int64_t*>(line + ml::sig::kOff_ItemLog_CountCopy);
            if (*count != was || *copy != was) return false;
            *copy = total;
            *count = total;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // True when the line was added to one already waiting, so the push must
    // not run. Every line it sees writes one [itemlog] line saying which.
    static bool GroupItemLogLine(void* queuePtr, void* slot)
    {
        const uintptr_t queue = reinterpret_cast<uintptr_t>(queuePtr);
        uintptr_t line = 0, vt = 0;
        if (!mem::ReadPtr(reinterpret_cast<uintptr_t>(slot), &line) || !mem::ReadPtr(line, &vt))
        {
            LOG("[itemlog] GroupItemLog kept a line as it was: its slot %p could not be read", slot);
            return false;
        }
        if (!g_itemLogDataVt)
        {
            const char* type = mem::RttiName(line);
            if (!type || strcmp(type, ".?AVItemLogData@uiCommonScript@pa@@") != 0)
            {
                // From 1.0.0.3999 no class has a name, so ItemLogData's vtable
                // cannot be told from any other and grouping stays off.
                static volatile LONG s_said = 0;
                if (InterlockedIncrement(&s_said) <= 3)
                    LOG("[itemlog] GroupItemLog kept a line as it was: it is a %s, not an ItemLogData",
                        type ? type : "type with no name (the exe has no RTTI for the game's classes from 1.0.0.3999)");
                return false;
            }
            g_itemLogDataVt = vt;
            LOG("[itemlog] ItemLogData's vtable is +0x%llX", static_cast<unsigned long long>(mem::Rva(vt)));
        }
        itemlog::Line in;
        if (vt != g_itemLogDataVt || !ReadItemLogLine(line, in))
        {
            LOG("[itemlog] GroupItemLog kept the line at %p as it was: it does not read as an ItemLogData",
                reinterpret_cast<void*>(line));
            return false;
        }
        const Item* it = in.row != 0xFFFF ? ItemDb::ByRow(in.row) : nullptr;
        const char* name = it ? it->Label() : "an item the table cannot name";
        const char* refuse = nullptr;
        if (!ItemDb::HasLiveRows()) refuse = "the game's item rows have not been read yet";
        else if (!it) refuse = "the item table has no such row";
        else if (!it->HasTag("stackable")) refuse = "the item does not stack";
        else if (it->HasTag("quest")) refuse = "it is a quest item";
        if (refuse)
        {
            LOG("[itemlog] kept %s x%lld as its own line (row %u): %s", name, static_cast<long long>(in.count),
                static_cast<unsigned>(in.row), refuse);
            return false;
        }

        itemlog::Queue q;
        uintptr_t array = 0;
        if (!mem::ReadBytes(queue, &q, sizeof q) || !mem::ReadPtr(queue + ml::sig::kOff_ItemLogQueue_Array, &array))
        {
            LOG("[itemlog] kept %s x%lld as its own line: the queue at %p could not be read", name,
                static_cast<long long>(in.count), queuePtr);
            return false;
        }
        uint32_t at = 0;
        int64_t total = 0;
        itemlog::Line was;
        const itemlog::Result r = itemlog::MergePending(q, in,
            [&](uint32_t s, itemlog::Line& p)
            {
                uintptr_t a = 0;
                return mem::ReadPtr(array + 8ull * s, &a) && ReadItemLogLine(a, p);
            },
            [&](uint32_t s, const itemlog::Line& p, int64_t sum)
            {
                uintptr_t a = 0;
                return mem::ReadPtr(array + 8ull * s, &a) && a == p.address && WriteItemLogCounts(a, p.count, sum);
            },
            &at, &total, &was);
        if (r != itemlog::Result::Merged)
        {
            LOG("[itemlog] kept %s x%lld as its own line (row %u, %u waiting): %s", name,
                static_cast<long long>(in.count), static_cast<unsigned>(in.row), q.count, itemlog::Why(r));
            return false;
        }
        const long n = InterlockedIncrement(&g_itemLogGrouped);
        LOG("[itemlog] grouped %s x%lld into the waiting line, which now reads x%lld (row %u, slot %u, %u waiting), "
            "%ld grouped this session", name, static_cast<long long>(in.count), static_cast<long long>(total),
            static_cast<unsigned>(in.row), at, q.count, n);
        return true;
    }

    static uint64_t hkItemLogPush(void* queue, void* slot)
    {
        if (!Settings::Get().hideItemLog)
        {
            // Counted so the first line shown after it is turned off says so.
            if (InterlockedIncrement(&g_itemLogShown) == 1 && g_itemLogHidden)
                LOG("[itemlog] HideItemLog is off now, so the game's pickup lines show again (%ld hidden before)",
                    static_cast<long>(g_itemLogHidden));
            // Answering 0 leaves the grouped line in its batch slot, which the
            // game deletes after the loop, the same as a hidden one.
            if (Settings::Get().groupItemLog && g_itemLogGroupReady && GroupItemLogLine(queue, slot))
                return 0;
            return oItemLogPush(queue, slot);
        }
        InterlockedExchange(&g_itemLogShown, 0);
        uintptr_t line = 0;
        uint16_t row = 0xFFFF;
        int64_t count = 0;
        if (mem::ReadPtr(reinterpret_cast<uintptr_t>(slot), &line))
        {
            mem::Read16(line + ml::sig::kOff_ItemLog_Row, &row);
            mem::Read64(line + ml::sig::kOff_ItemLog_Count, reinterpret_cast<uint64_t*>(&count));
        }
        const Item* it = row != 0xFFFF ? ItemDb::ByRow(row) : nullptr;
        const long n = InterlockedIncrement(&g_itemLogHidden);
        LOG("[itemlog] hid the game's pickup line for %s x%lld (row %u, line %p), %ld hidden this session",
            it && !it->name.empty() ? it->name.c_str() : "an item the table cannot name",
            static_cast<long long>(count), static_cast<unsigned>(row), reinterpret_cast<void*>(line), n);
        return 0;
    }

    static void InstallItemLog()
    {
        size_t hits = 0;
        const uintptr_t at = mem::FindUnique(ml::sig::kSig_ItemLogPush, &hits);
        if (!at)
        {
            LOG_ERR("[itemlog] the call that adds a line to the game's item log was not found (%d matches), so "
                    "HideItemLog does nothing this session. The game has probably been updated.",
                    static_cast<int>(hits));
            return;
        }
        const uintptr_t site = at + ml::sig::kOff_ItemLogPush_Call;
        const uintptr_t callee = mem::RipAt(site, 5);
        char why[96];
        if (!mem::InImage(callee)
            || !farhook::InstallCallSite("item log push", site, reinterpret_cast<void*>(&hkItemLogPush),
                                         reinterpret_cast<void**>(&oItemLogPush), why, sizeof why))
        {
            if (!mem::InImage(callee)) snprintf(why, sizeof why, "the call goes outside the game, to %p", reinterpret_cast<void*>(callee));
            LOG_ERR("[itemlog] the item log call at +0x%llX could not be redirected: %s. HideItemLog does nothing "
                    "this session.", static_cast<unsigned long long>(mem::Rva(site)), why);
            return;
        }
        LOG_OK("[itemlog] item log call at +0x%llX redirected, its push is +0x%llX. HideItemLog is %s; money lines "
               "are not touched.", static_cast<unsigned long long>(mem::Rva(site)),
               static_cast<unsigned long long>(mem::Rva(callee)), Settings::Get().hideItemLog ? "on" : "off");
        g_itemLogGroupReady = mem::MatchAt(callee, ml::sig::kSig_ItemLogQueuePush);
        if (g_itemLogGroupReady)
            LOG_OK("[itemlog] the item log queue reads as GroupItemLog expects, so waiting lines of one item can be "
                   "grouped. GroupItemLog is %s.", Settings::Get().groupItemLog ? "on" : "off");
        else
            LOG_ERR("[itemlog] the item log push at +0x%llX no longer reads its queue the way GroupItemLog expects, so "
                    "pickup lines are not grouped this session. The game has probably been updated.",
                    static_cast<unsigned long long>(mem::Rva(callee)));
    }

    bool Install()
    {
        const game::Fns& f = game::F();
        if (Hook("movement tick", f.moveUpdate, reinterpret_cast<void*>(&hkMove), reinterpret_cast<void**>(&oMove)))
            g_pump = "movement tick";
        else if (Hook("scene sweep", f.areaSweepHit, reinterpret_cast<void*>(&hkArea), reinterpret_cast<void**>(&oArea)))
            g_pump = "scene sweep";
        const bool enq = Hook("event queue", f.enqueue, reinterpret_cast<void*>(&hkEnqueue), reinterpret_cast<void**>(&oEnq));
        if (!oMove && !oArea)
        {
            if (!enq) { LOG_ERR("[hook] no game-thread pump available; looting disabled"); return false; }
            g_enqueuePump = true;
            g_pump = "event queue";
        }
        InstallOreBonus();
        InstallPetLooting();
        InstallItemLog();
        // Unhooked, the routine can still be called: the mod works the context
        // out from the player and the tag from the game's code, and only loses
        // the chance to watch the game ask first. Refusing everything instead,
        // which is what an unhooked oracle meant before, stopped all looting
        // but catches for anyone running a mod that patches it.
        if (!Hook("ownership oracle", f.ownCheck, reinterpret_cast<void*>(&hkOwn), reinterpret_cast<void**>(&oOwn)) && f.ownCheck)
        {
            oOwn = reinterpret_cast<FnOwn>(f.ownCheck);
            LOG("[owner] the ownership check is not hooked, so the mod will call it directly and work out what to ask from the player.");
        }
        Hook("node arming", f.armFn, reinterpret_cast<void*>(&hkArm), reinterpret_cast<void**>(&oArm));
        Hook("gimmick driver", f.stateDriver, reinterpret_cast<void*>(&hkStateDriver), reinterpret_cast<void**>(&oStateDriver));
        if (Settings::Get().debugLog && mem::MatchAt(mem::Game().base + ml::sig::kRva_InvDelete, ml::sig::kSig_InvDeletePrologue))
            Hook("inventory delete (probe, build 2760)", mem::Game().base + ml::sig::kRva_InvDelete, reinterpret_cast<void*>(&hkInvDelete), reinterpret_cast<void**>(&oInvDelete));
        return true;
    }

    void Remove()
    {
        farhook::RemoveAll();
        oMove = oArea = oArm = nullptr; oEnq = nullptr; oOwn = nullptr; oStateDriver = nullptr;
        oPetLooting = oHasInteraction = nullptr; g_petLootingHooked = false;
        g_pump = "none";
    }

    bool PetLootingHooked() { return g_petLootingHooked; }

    // --- refused body loot back on the ground (DROP.md) --------------------
    // A request's packet parser is slot 2 of its descriptor's vtable, called
    // as (descriptor, error out, packet), and the packet holds the sender at
    // +0 and the bytes at +0x18. Both parsers used here open by loading that
    // byte pointer, which is the check that slot 2 is what it should be.
    using FnParse = uint64_t (*)(void*, void*, void*, void*);
    static FnParse oSearchParse = nullptr;
    static uintptr_t g_dropFn = 0;

    // The slot as the exe file holds it. Glint Spotter swaps slot 2 of the
    // pick-up timer's vtable for its own handler and forwards to the game's,
    // so the live slot names a function in GlintSpotter.asi and nothing here
    // can be read off it. The vtable sits in a section the file carries
    // as is, so the game's pointer is the file's qword at the same RVA,
    // moved by however far the exe loaded from its preferred base.
    static uintptr_t SlotOnDisk(uintptr_t slot)
    {
        const mem::Module& g = mem::Game();
        const uintptr_t rva = slot - g.base;
        wchar_t path[MAX_PATH] = {};
        if (!GetModuleFileNameW(reinterpret_cast<HMODULE>(g.base), path, MAX_PATH)) return 0;
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return 0;
        auto readAt = [h](uint64_t off, void* out, DWORD n) {
            LARGE_INTEGER li; li.QuadPart = static_cast<LONGLONG>(off);
            DWORD got = 0;
            return SetFilePointerEx(h, li, nullptr, FILE_BEGIN) && ::ReadFile(h, out, n, &got, nullptr) && got == n;
        };
        uintptr_t result = 0;
        uint8_t hdr[0x1000] = {};
        if (readAt(0, hdr, sizeof hdr))
        {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hdr);
            const LONG pe = dos->e_lfanew;
            if (dos->e_magic == IMAGE_DOS_SIGNATURE && pe > 0 && pe + sizeof(IMAGE_NT_HEADERS64) <= sizeof hdr)
            {
                const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(hdr + pe);
                const auto* sec = IMAGE_FIRST_SECTION(nt);
                const unsigned n = nt->FileHeader.NumberOfSections;
                for (unsigned i = 0; i < n && reinterpret_cast<const uint8_t*>(sec + i + 1) <= hdr + sizeof hdr; ++i)
                {
                    const IMAGE_SECTION_HEADER& s = sec[i];
                    if (rva < s.VirtualAddress || rva + 8 > static_cast<uint64_t>(s.VirtualAddress) + s.SizeOfRawData) continue;
                    uint64_t q = 0;
                    if (readAt(static_cast<uint64_t>(s.PointerToRawData) + (rva - s.VirtualAddress), &q, 8) && q)
                        result = static_cast<uintptr_t>(q - nt->OptionalHeader.ImageBase + g.base);
                    break;
                }
            }
        }
        CloseHandle(h);
        return mem::InImage(result) ? result : 0;
    }

    // Since exe 1.0.0.3840 a slot can name a five-byte jmp to the body
    // rather than the body itself; the pick-up parser's does. The thunk is
    // followed while it stays inside the game, so the shape test and the
    // hook both land on the code that reads the packet.
    static uintptr_t FollowJumps(uintptr_t fn)
    {
        for (int hop = 0; hop < 4 && fn; ++hop)
        {
            uint8_t op = 0; uint32_t rel = 0;
            if (!mem::Read8(fn, &op) || op != 0xE9 || !mem::Read32(fn + 1, &rel)) break;
            const uintptr_t to = fn + 5 + static_cast<intptr_t>(static_cast<int32_t>(rel));
            if (!mem::InImage(to)) break;
            fn = to;
        }
        return fn;
    }

    static uintptr_t ParserOf(uintptr_t desc)
    {
        uintptr_t vt = 0, fn = 0;
        if (!desc || !mem::ReadPtr(desc, &vt) || !mem::ReadPtr(vt + 0x10, &fn) || !fn) return 0;
        if (!mem::InImage(fn))
        {
            char owner[MAX_PATH] = "an unknown module";
            HMODULE m = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(fn), &m) && m)
            {
                char full[MAX_PATH] = {};
                if (GetModuleFileNameA(m, full, MAX_PATH))
                {
                    const char* slash = strrchr(full, '\\');
                    strncpy_s(owner, slash ? slash + 1 : full, _TRUNCATE);
                }
            }
            const uintptr_t disk = SlotOnDisk(vt + 0x10);
            if (!disk)
            {
                LOG_ERR("[drop] slot 2 of %s's vtable points into %s, and the exe file does not say what it held",
                        mem::RttiShort(desc) ? mem::RttiShort(desc) : "a descriptor", owner);
                return 0;
            }
            LOG("[drop] slot 2 of %s's vtable points into %s, which swapped it; the game's own is +0x%llX, read from the exe file",
                mem::RttiShort(desc) ? mem::RttiShort(desc) : "a descriptor", owner,
                static_cast<unsigned long long>(mem::Rva(disk)));
            fn = disk;
        }
        fn = FollowJumps(fn);
        for (int i = 0; i < 0x40; ++i)
        {
            uint8_t b[4] = {};
            if (!mem::Read8(fn + i, &b[0]) || !mem::Read8(fn + i + 1, &b[1]) ||
                !mem::Read8(fn + i + 2, &b[2]) || !mem::Read8(fn + i + 3, &b[3])) return 0;
            if ((b[0] == 0x49 || b[0] == 0x4D) && b[1] == 0x8B && (b[2] & 0xC7) == 0x40 && b[3] == 0x18) return fn;
        }
        LOG_ERR("[drop] slot 2 at +0x%llX does not read a packet the way a parser does",
                static_cast<unsigned long long>(mem::Rva(fn)));
        return 0;
    }

    // The discard parser does no work of its own. It asks GetInventoryHolder
    // for the sender's bag and passes everything to one routine, +0x2B64C40
    // on 2.03.00, called at +0x2A05B3F straight after the holder call at
    // +0x2A05B01. So the routine is the first direct call after the one that
    // lands on the holder function the mod already resolves.
    static uintptr_t FindDropCall(uintptr_t parser)
    {
        const uintptr_t holderFn = game::F().invHolder;
        if (!parser || !holderFn) return 0;
        uintptr_t after = 0;
        for (unsigned i = 0; i + 5 <= 0x800; ++i)
        {
            uint8_t op = 0; uint32_t rel = 0;
            if (!mem::Read8(parser + i, &op)) return 0;
            if (op != 0xE8 || !mem::Read32(parser + i + 1, &rel)) continue;
            const uintptr_t to = parser + i + 5 + static_cast<intptr_t>(static_cast<int32_t>(rel));
            if (!mem::InImage(to)) continue;
            if (!after) { if (to == holderFn) after = parser + i + 5; continue; }
            if (parser + i - after > 0x60) break;
            return to;
        }
        return 0;
    }

    // Where the drop routine reads its context in the TLS block. +0x250 until
    // 1.0.0.3840 moved it to +0x260, which left every body search unjudged
    // (issue #252); InstallDrop reads it out of the routine's code now.
    static unsigned g_ctxOff = 0x250;

    // gs:[0x58] is the thread's TLS array, and its first entry the exe's block.
    uintptr_t ThreadContext()
    {
        const uintptr_t arr = static_cast<uintptr_t>(__readgsqword(0x58));
        uintptr_t block = 0, ctx = 0;
        if (!arr || !mem::ReadPtr(arr, &block) || !mem::ReadPtr(block + g_ctxOff, &ctx)) return 0;
        return ctx;
    }
    unsigned ThreadContextOffset() { return g_ctxOff; }

    // The routine is a little over 0x5E0 bytes on 3840 and loads the context
    // 0x3B9 in. A read that fails partway leaves the default in place.
    static void FindContextOffset(uintptr_t dropFn)
    {
        uint8_t code[0x800];
        size_t n = 0;
        while (n < sizeof code && mem::Read8(dropFn + n, &code[n])) ++n;
        const unsigned off = loot::ContextOffsetIn(code, n);
        if (off)
        {
            g_ctxOff = off;
            LOG("[drop] the drop routine reads its server context at +0x%X in the thread's TLS block", off);
        }
        else
            LOG_ERR("[drop] the drop routine's context load was not found in its first %u bytes; using +0x%X, "
                    "and a body search that says no thread context means that offset is wrong on this build",
                    static_cast<unsigned>(n), g_ctxOff);
    }

    bool CallDrop(uintptr_t holder, uint32_t* err, uintptr_t actor, uint16_t key,
                  uint16_t slot, int64_t amount, const float* transform)
    {
        using FnDrop = uint32_t* (*)(uintptr_t, uint32_t*, uintptr_t, uint16_t, uint16_t, int64_t, const float*);
        if (!g_dropFn) return false;
        __try { reinterpret_cast<FnDrop>(g_dropFn)(holder, err, actor, key, slot, amount, transform); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // The search's own payload is the id, FF, then the body's entity id.
    static uint64_t hkSearchParse(void* a, void* b, void* c, void* d)
    {
        uintptr_t sender = 0, buf = 0; uint32_t target = 0;
        const uintptr_t p = reinterpret_cast<uintptr_t>(c);
        if (p && mem::ReadPtr(p, &sender) && mem::ReadPtr(p + 0x18, &buf)) mem::Read32(buf + 3, &target);
        const bool watch = loot::SearchParse(sender, target, false);
        const uint64_t r = oSearchParse(a, b, c, d);
        if (watch) loot::SearchParse(sender, target, true);
        return r;
    }

    // A pick-up request. The payload the mod builds for a gather, events.cpp:
    // the id, FF, the mode at +3 and the target's entity id at +4. Gather is
    // mode 05, which is how the mod opens a container; ChestParse ignores any
    // target it did not mark, so the mode is not tested here. Issue #89.
    static FnParse oPickUpParse = nullptr;
    static uint64_t hkPickUpParse(void* a, void* b, void* c, void* d)
    {
        uintptr_t sender = 0, buf = 0; uint32_t target = 0;
        const uintptr_t p = reinterpret_cast<uintptr_t>(c);
        if (p && mem::ReadPtr(p, &sender) && mem::ReadPtr(p + 0x18, &buf)) mem::Read32(buf + 4, &target);
        const bool watch = target && loot::ChestParse(sender, target, false);
        const uint64_t r = oPickUpParse(a, b, c, d);
        if (watch) loot::ChestParse(sender, target, true);
        return r;
    }

    // A drop by hand. The payload, DROP.md: the id, 03, the body length at
    // +3, then the inventory key, the slot, the amount and the position the
    // game is asked to put the item at. The parser refuses a packet whose
    // length field disagrees with the packet's own, and so does this. Where
    // the position sits depends on the build, discardlayout.h; a length
    // nobody has read still gets its drop recorded, with no spot.
    static FnParse oDiscardParse = nullptr;
    static uint64_t hkDiscardParse(void* a, void* b, void* c, void* d)
    {
        const uintptr_t p = reinterpret_cast<uintptr_t>(c);
        uintptr_t sender = 0, buf = 0;
        uint16_t total = 0, len = 0, key = 0, slot = 0;
        uint64_t amount = 0;
        float at[3] = {};
        const bool head = p && mem::ReadPtr(p, &sender) && mem::ReadPtr(p + 0x18, &buf) &&
                          mem::Read16(p + 0x10, &total) && mem::Read16(buf + 3, &len);
        const bool read = head && total >= 5 && len == total - 5 && len >= 0x18 &&
                          mem::Read16(buf + 5, &key) && mem::Read16(buf + 7, &slot) &&
                          mem::Read64(buf + 9, &amount);
        const unsigned spotAt = read ? loot::DiscardSpotOffset(len) : 0;
        const bool spot = spotAt && spotAt + 12 <= 5u + len && mem::ReadF32x3(buf + spotAt, at);
        // Once per body length, so a log says which layout this build sends.
        static volatile LONG s_saidLen[4] = {};
        if (head && len)
            for (int i = 0; i < 4; ++i)
            {
                const LONG was = InterlockedCompareExchange(&s_saidLen[i], len, 0);
                if (was == len) break;
                if (was) continue;
                if (!read)
                    LOG_ERR("[drop] a discard request with a %u-byte body and a %u-byte packet could not be read; "
                            "what you drop by hand may be picked straight back up", len, total);
                else if (spot)
                    LOG("[drop] the discard request carries a %u-byte body; the drop spot is read at +0x%X (%.1f %.1f %.1f)",
                        len, spotAt, at[0], at[1], at[2]);
                else
                    LOG("[drop] the discard request carries a %u-byte body, a layout not read before; the drop is "
                        "still recorded, and the scan looks for it where you stand", len);
                break;
            }
        const long long n = static_cast<long long>(amount);
        const bool watch = read && loot::HandDropParse(sender, key, slot, n, spot ? at : nullptr, false);
        const uint64_t r = oDiscardParse(a, b, c, d);
        if (watch) loot::HandDropParse(sender, key, slot, n, spot ? at : nullptr, true);
        return r;
    }

    void InstallDrop(uintptr_t discardDesc, uintptr_t searchDesc, uintptr_t pickupDesc)
    {
        const uintptr_t parser = ParserOf(discardDesc);
        g_dropFn = FindDropCall(parser);
        // What the player drops by hand is watched whatever the switch says,
        // so the scan can leave it where it lands. Hooked only once the line
        // above has finished reading the parser's code.
        if (!parser || !Hook("hand drops, server side", parser, reinterpret_cast<void*>(&hkDiscardParse), reinterpret_cast<void**>(&oDiscardParse)))
            LOG_ERR("[drop] the discard parser could not be hooked; what you drop by hand may be picked straight back up on this build");
        if (!g_dropFn)
        {
            LOG_ERR("[drop] the drop routine was not found (discard parser +0x%llX); Drop refused loot from bodies does nothing on this build",
                    static_cast<unsigned long long>(mem::Rva(parser)));
            return;
        }
        FindContextOffset(g_dropFn);
        const uintptr_t search = ParserOf(searchDesc);
        if (!search || !Hook("body search, server side", search, reinterpret_cast<void*>(&hkSearchParse), reinterpret_cast<void**>(&oSearchParse)))
        {
            LOG_ERR("[drop] the server's search parser could not be hooked; Drop refused loot from bodies does nothing on this build");
            return;
        }
        LOG("[drop] drops go through +0x%llX, found in the discard parser at +0x%llX; searches are watched at +0x%llX",
            static_cast<unsigned long long>(mem::Rva(g_dropFn)), static_cast<unsigned long long>(mem::Rva(parser)),
            static_cast<unsigned long long>(mem::Rva(search)));
        // The containers the mod opens, DropRefusedChests. Hooked whatever the
        // switch says, since the engine reads the switch on every parse; a
        // failure here costs only the chests.
        const uintptr_t pickup = ParserOf(pickupDesc);
        if (!pickup || !Hook("pick-ups, server side", pickup, reinterpret_cast<void*>(&hkPickUpParse), reinterpret_cast<void**>(&oPickUpParse)))
            LOG_ERR("[drop] the server's pick-up parser could not be hooked; DropRefusedChests does nothing on this build");
        else
            LOG("[drop] chests the mod opens are watched at +0x%llX", static_cast<unsigned long long>(mem::Rva(pickup)));
    }

    bool DropReady() { return g_dropFn && oSearchParse; }

    const char* PumpName() { return g_pump; }
    long PumpTicks() { return g_pumpTicks; }
    bool OwnerCaptured() { return InterlockedCompareExchange(&g_ownCaptured, 0, 0) != 0; }
    long OwnerCalls() { return g_ownCalls; }
    int  ArmMode() { const LONG m = InterlockedCompareExchange(&g_armMode, 0, 0); return m < 0 ? 0 : static_cast<int>(m); }
    bool ArmObserved() { return InterlockedCompareExchange(&g_armMode, 0, 0) >= 0; }
    uintptr_t ArmContext() { return static_cast<uintptr_t>(InterlockedCompareExchange64(&g_armCtx, 0, 0)); }
    uintptr_t ArmArg3()    { return static_cast<uintptr_t>(InterlockedCompareExchange64(&g_armA3, 0, 0)); }
    int DrainArmSeen(ArmSeen* out, int max)
    {
        const LONG n = InterlockedExchange(&g_armSeenN, 0);
        const int k = n < max ? static_cast<int>(n) : max;
        for (int i = 0; i < k; ++i) out[i] = g_armSeen[i];
        return k;
    }
    long ArmCalls() { return g_armCalls; }

    // The fourth argument of the ownership call, read out of the game's own
    // code rather than waited for. Every call site that builds the context the
    // way we do passes the same pointer, so any one of them will do.
    // The fourth argument of the ownership call, read out of the game's own
    // code rather than waited for. Every call site that builds the context the
    // way we do passes the same pointer, so any one of them will do. The
    // instruction pair the pattern matches is common, so each match is checked
    // for actually calling the routine we mean.
    struct TagHunt { uintptr_t ownFn; void* tag; };

    static bool TagVisit(uintptr_t hit, void* ctxv)
    {
        auto* h = static_cast<TagHunt*>(ctxv);
        const uintptr_t call = hit + ml::sig::kOff_OwnCallSite_Call;
        if (mem::RipAt(call, 5) != h->ownFn) return false;
        for (uintptr_t p = call; p + ml::sig::kMax_OwnCallSite_Back > call && p > mem::Game().base; --p)
        {
            if (!mem::MatchAt(p, "4C 8D 0D")) continue;
            const uintptr_t tag = mem::RipAt(p, 7);
            if (!mem::InImage(tag)) continue;
            h->tag = reinterpret_cast<void*>(tag);
            LOG("[owner] ownership tag found at +0x%llX, from the call site at +0x%llX",
                static_cast<unsigned long long>(mem::Rva(tag)), static_cast<unsigned long long>(mem::Rva(call)));
            return true;
        }
        return false;
    }

    static void* FindOwnTag(uintptr_t ownFn)
    {
        if (!ownFn) return nullptr;
        TagHunt h{ ownFn, nullptr };
        mem::FindIf(ml::sig::kSig_OwnCallSite, TagVisit, &h);
        if (!h.tag) LOG_ERR("[owner] could not find the ownership tag in the game's code; the mod will wait for the game to ask instead.");
        return h.tag;
    }

    // The context is passed in rather than read from the global. It used to read
    // g_ownCtx here, which meant the pointer could be rewritten by another thread
    // between the caller deciding it was good and this call using it.
    static uint64_t CallOracle(uintptr_t ctx, uintptr_t me, uintptr_t target, bool* boom)
    {
        *boom = false;
        __try { return oOwn(reinterpret_cast<void*>(ctx), reinterpret_cast<void*>(me), reinterpret_cast<void*>(target), g_ownTag, 7, 0); }
        __except (EXCEPTION_EXECUTE_HANDLER) { *boom = true; return 0; }
    }

    // The game only runs its ownership check when the player goes near
    // something it can be asked about, which on a fresh load took 87 seconds
    // here. Waiting for that meant the mod took nothing at all until then, and
    // told the player their wild flowers belonged to someone. Both halves of
    // the call can be worked out instead: the context is the same chain off the
    // player that the game itself walks, confirmed against the game's own
    // argument, and the tag is a fixed pointer read out of its code.
    // Say a thing once. These run every scan until arming takes, and the
    // reason it has not taken is worth exactly one line, not thousands.
    static void OnceErr(bool& said, const char* msg)
    {
        if (said) return;
        said = true;
        LOG_ERR("%s", msg);
    }

    // The two dereferences off the player that reach its ownership context. The
    // chain is the one the game itself walks, confirmed against the argument the
    // game passes to its own check. Cheap enough to redo per call, which is the
    // point: what lives at the end of it is replaced when the world changes.
    static uintptr_t DeriveOwnerCtx(uintptr_t me)
    {
        if (!me) return 0;
        const uintptr_t holder = mem::Deref(me, ml::sig::kOff_Own_CtxHolder);
        return holder ? mem::Deref(holder, ml::sig::kOff_Own_CtxField) : 0;
    }

    static bool ArmFromPlayer(uintptr_t me)
    {
        if (g_ownCtx && g_ownTag) return true;
        static bool s_noFn = false, s_noTag = false, s_noCtx = false, s_noMe = false;
        if (!me) { OnceErr(s_noMe, "[owner] no player entity yet, so the ownership check cannot be armed from it."); return false; }

        // The tag lives in the image, so one search settles it, but only
        // once there is a resolved function to search around. Latching on a
        // call made before the signature scan finished would switch this off
        // for the whole session for no reason.
        static void* s_tag = nullptr;
        static bool  s_looked = false;
        const uintptr_t ownFn = game::F().ownCheck;
        if (!ownFn) { OnceErr(s_noFn, "[owner] the ownership routine is not resolved yet; arming from the player will retry."); return false; }
        if (!s_looked) { s_looked = true; s_tag = FindOwnTag(ownFn); }
        if (!s_tag) { OnceErr(s_noTag, "[owner] no ownership tag, so the mod has to wait for the game to ask."); return false; }

        const uintptr_t ctx = DeriveOwnerCtx(me);
        if (!ctx) { OnceErr(s_noCtx, "[owner] the player carries no ownership context yet; arming will retry as the world finishes loading."); return false; }

        g_ownCtx = reinterpret_cast<void*>(ctx);
        g_ownTag = s_tag;
        InterlockedExchange(&g_ownCaptured, 1);
        LOG_OK("[owner] ownership check armed from the player, without waiting for the game to ask.");
        return true;
    }

    // Called from the scan the moment a player exists. Arming used to happen
    // only inside WouldSteal, which is the last test in Decide() and is
    // therefore never reached in a session where nothing else passes. Both
    // logs of 2026-09-06 show it never ran once.
    bool EnsureOwnerArmed(uintptr_t playerEnt)
    {
        if (OwnerCaptured()) return true;
        return ArmFromPlayer(playerEnt);
    }

    int WouldSteal(uintptr_t me, uintptr_t target)
    {
        // Five paths return -1 from here, and the player is shown one sentence
        // for all of them: "waiting for the game to check ownership once". Until
        // 2026-09-13 only the arming path wrote anything down, so a log could not
        // tell a mod that is about to start working from one that never will.
        // drscott11's report on 1.6.16 is what these lines are for. The arming
        // path still says its piece through ArmFromPlayer's own OnceErr calls,
        // so all four are accounted for.
        static bool s_noHook = false, s_noArgs = false, s_noCtxNow = false;
        if (!oOwn)
        {
            if (const char* other = ml::Mod::OtherLootMod())
            {
                if (!s_noHook)
                {
                    s_noHook = true;
                    LOG_ERR("[owner] the ownership check could not be found, and %s is loaded, which is another loot mod that patches the same routine. "
                            "This mod leaves bodies, dropped items and nodes alone, and the other mod is doing the looting. "
                            "Run one loot mod at a time.", other);
                }
            }
            else
                OnceErr(s_noHook, "[owner] the ownership check could not be found, so the mod cannot ask whether anything belongs to someone. "
                                  "Bodies, dropped items and nodes all stay where they are. Switch on Take goods that belong to someone to loot without asking.");
            return -1;
        }
        if (!me || !target)
        {
            OnceErr(s_noArgs, "[owner] asked about ownership before there was a player to ask on behalf of, or about nothing at all.");
            return -1;
        }
        if (!OwnerCaptured() && !ArmFromPlayer(me)) return -1;
        // Work the context out here, on the thread about to make the call, and
        // prefer that to the pointer the game last published. The context hangs
        // off the actor and the world replaces it, so a captured one outlives
        // what it points at: after a teleport the mod could hand the game a
        // freed object, and the __try below turns that into a silent -1 for the
        // rest of the session, which is what a report of everything reading
        // "waiting for the game to check ownership once" looks like.
        //
        // Refreshing the global on a timer was tried first and was wrong twice
        // over: a derivation that comes back null is exactly when the old
        // pointer is most likely dead, so keeping it there preserved the fault,
        // and writing the global from the scan thread raced hkOwn on the game
        // thread. ArmContextNow in engine.cpp answers the same question the same
        // way for the arm context: remember what the pointer is, never keep the
        // pointer.
        //
        // The fallback is not belt and braces, it is the normal path for half
        // the roster. The chain only resolves off a player-tagged actor: every
        // "context chain check" line on record that reads "different" derived
        // null and had a non-player subject, and as Damiane or Oongka the scan
        // centre is the B0 played body rather than the A0 identity. Refusing on
        // a null derivation would have stopped those two looting anything but
        // catchables. So a null here falls through to what the game published,
        // which is exactly what every build before this one used.
        uintptr_t ctx = DeriveOwnerCtx(me);
        if (!ctx)
        {
            static bool s_usedPublished = false;
            ctx = reinterpret_cast<uintptr_t>(g_ownCtx);
            if (ctx) OnceErr(s_usedPublished, "[owner] this actor does not carry an ownership context, so the mod is asking with the one the game last used. Normal as Damiane or Oongka, where the body being played is not the player-tagged actor.");
        }
        if (!ctx)
        {
            OnceErr(s_noCtxNow, "[owner] there is no ownership context to ask with, from the actor or from the game, so nothing will be asked about ownership until one appears.");
            return -1;
        }
        bool boom = false;
        const uint64_t r = CallOracle(ctx, me, target, &boom);
        if (boom)
        {
            // Per target rather than per session, and WouldStealCached refuses to
            // remember a -1, so one target that faults is asked again on every
            // scan for as long as it stays in range. Name the first few and then
            // count the rest, or a single bad body fills the file.
            static int s_boom = 0;
            uint32_t beid = 0; mem::Read32(target + 0x60, &beid);
            if (++s_boom <= 10)
                LOG_ERR("[owner] the game's own ownership check faulted on target %08X, so the mod cannot say whether taking it would be theft (%d so far).", beid, s_boom);
            else if (s_boom == 11)
                LOG_ERR("[owner] the ownership check has faulted 11 times now; the rest will not be logged.");
            return -1;
        }
        static int s_logged = 0;
        if (s_logged < 40)
        {
            ++s_logged;
            uint32_t teid = 0; mem::Read32(target + 0x60, &teid);
            LOG("[owner] we asked:   target %08X -> %s (%llu)", teid, (r & 0xFF) ? "STEAL" : "take", static_cast<unsigned long long>(r));
        }
        return (r & 0xFF) ? 1 : 0;
    }
}
