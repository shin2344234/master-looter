#include "mod.h"

#include <MinHook.h>
#include <TlHelp32.h>
#include <cctype>
#include <cstring>
#include <string>

#include "creaturedb.h"
#include "text.h"
#include "nodedb.h"
#include "itemdb.h"
#include "log.h"
#include "faultregs.h"
#include "paths.h"
#include "settings.h"
#include "state.h"
#include "../hooks/dx12_hook.h"
#include "../loot/engine.h"
#include "../version.h"
#include "../integrations/cmm/cmm_integration.h"

namespace ml::Mod
{
    static bool g_initialized = false;

    // One copy per game. The ASI loader loads every .asi it finds, and a copy
    // installed by hand in bin64 beside one a mod manager deployed elsewhere
    // is two plugins, each with its own ini beside it. Both hook the game and
    // both loot, so switching auto-loot off in one menu leaves the other
    // looting, and only removing a file stops it. Two copies in one folder are
    // worse, since the second's log claim rotates away the first's session.
    // The first copy to start writes its path into a block named for this
    // process; a later one finds it, writes its own path beside it, and
    // does nothing else.
    struct Instances { wchar_t first[MAX_PATH]; wchar_t second[MAX_PATH]; };
    static HANDLE     g_instMap = nullptr;
    static Instances* g_inst    = nullptr;

    // True when this is the first copy, or when the check could not run.
    static bool ClaimInstance(HMODULE module)
    {
        wchar_t name[64];
        swprintf(name, 64, L"Local\\MasterLooter.Instances.%lu", GetCurrentProcessId());
        g_instMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Instances), name);
        if (!g_instMap) return true;
        const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
        g_inst = static_cast<Instances*>(MapViewOfFile(g_instMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Instances)));
        if (!g_inst) return true;
        wchar_t self[MAX_PATH] = L"";
        GetModuleFileNameW(module, self, MAX_PATH);
        if (!existed) { wcsncpy_s(g_inst->first, self, _TRUNCATE); return true; }
        if (!g_inst->second[0]) wcsncpy_s(g_inst->second, self, _TRUNCATE);
        return false;
    }

    static std::wstring FolderOf(const wchar_t* path)
    {
        const wchar_t* slash = wcsrchr(path, L'\\');
        return slash ? std::wstring(path, slash + 1) : std::wstring();
    }

    void ReportSecondCopy()
    {
        static bool said = false;
        if (said || !g_inst || !g_inst->second[0]) return;
        said = true;
        LOG_ERR("A second copy of Master Looter was loaded from %ls and has been kept idle. This copy, %ls, is the one "
                "running. Two copies both loot, and switching auto-loot off stops only one of them, so delete the "
                "one you do not use.", g_inst->second, g_inst->first);
        State::Get().Notify("Master Looter: a second copy of the plugin is installed and was not started. "
                            "The log names both files; delete one.", 10000, true);
    }

    static bool HostIsGame()
    {
        char exe[MAX_PATH] = "";
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const char* name = strrchr(exe, '\\');
        name = name ? name + 1 : exe;
        return _stricmp(name, "CrimsonDesert.exe") == 0;
    }

    // Where a fatal fault happened, on whatever thread it happened on.
    //
    // The scan already runs under its own handler, and every memory read the
    // mod does is guarded and counted. Neither caught the crash on Seth's
    // second machine: three runs died at the same point and wrote nothing,
    // which means the fault is not in the scan and is not a read the mod
    // expected to fail. That leaves a thread this plugin does not own, most
    // likely one of the game threads inside a hook while the world is being
    // torn down and rebuilt.
    //
    // An unhandled filter is the one place that sees all of those. It runs
    // only when nothing else has handled the exception, so the deliberate
    // faults inside mem:: never reach it. It changes nothing: whatever filter
    // the game installed still runs afterwards and the process still dies the
    // way it would have. It just writes down where first.
    static LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
    static HMODULE g_self = nullptr;

    // Another loot mod in the same game. CDAutoLoot, which loads as
    // CDLoot.asi, picks things up by its own rules and its own on and off key,
    // so a player who switches this one off and still sees the bag fill is
    // watching the other one. Nothing in the log named it until this did: a
    // report on 22 September 2026 read as auto-loot that would not turn off,
    // in a session where this mod had taken nothing. Any module with "loot"
    // in its name counts; another copy of this plugin is ReportSecondCopy's.
    static char g_otherLoot[MAX_PATH] = "";
    static volatile LONG g_otherLootLooked = 0;

    // Character Creator 9 draws an editor panel of its own, and on the plain
    // dxgi path this mod's factory hook then never sees the game's swapchain,
    // so the menu gets no frame and Insert does nothing. Four reports on 25
    // September 2026; oasisezy's log showed no frame at all, and switching
    // that panel off brought Insert back at once. Sov runs it through another
    // mod's dxgi.dll and the menu draws, so it is named as the likely cause,
    // not a certain one. private/notes/character-creator-9-conflict.md.
    const char* OverlayConflict()
    {
        return GetModuleHandleW(L"CharacterCreator.asi") ? "CharacterCreator.asi" : nullptr;
    }

    const char* OtherLootMod()
    {
        return InterlockedCompareExchange(&g_otherLootLooked, 0, 0) && g_otherLoot[0] ? g_otherLoot : nullptr;
    }

    void ReportOtherLootMod()
    {
        if (InterlockedCompareExchange(&g_otherLootLooked, 0, 0)) return;
        HANDLE snap = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 5 && snap == INVALID_HANDLE_VALUE; ++i)
        {
            snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
            if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) break;
        }
        wchar_t path[MAX_PATH] = L"";
        if (snap != INVALID_HANDLE_VALUE)
        {
            MODULEENTRY32W me; me.dwSize = sizeof me;
            for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
            {
                if (me.hModule == g_self) continue;
                wchar_t low[MAX_PATH];
                wcsncpy_s(low, me.szModule, _TRUNCATE);
                _wcslwr_s(low);
                if (!wcsstr(low, L"loot") || wcsstr(low, L"masterlooter")) continue;
                WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, g_otherLoot, sizeof g_otherLoot, nullptr, nullptr);
                wcsncpy_s(path, me.szExePath, _TRUNCATE);
                break;
            }
            CloseHandle(snap);
        }
        InterlockedExchange(&g_otherLootLooked, 1);
        if (!g_otherLoot[0]) return;
        LOG_ERR("[conflict] %s is loaded as well, from %ls, and by its name it is another loot mod. Each picks things up by "
                "its own rules, and this mod's on and off key and switches do not reach the other, so things keep going "
                "into the bag with this one off. Run one loot mod at a time.", g_otherLoot, path);
        char msg[240];
        snprintf(msg, sizeof msg, "Master Looter: another loot mod, %s, is installed. Switching this one off does not "
                 "stop it; remove one of the two.", g_otherLoot);
        State::Get().Notify(msg, 10000, true);
    }

    // Naming a module from an address, for both handlers below.
    static void WhereIs(void* at, char* mod, size_t modN, unsigned long long* off, bool* isSelf)
    {
        strncpy(mod, "unknown", modN - 1); mod[modN - 1] = 0;
        *off = 0; *isSelf = false;
        HMODULE h = nullptr;
        if (!at || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       static_cast<LPCSTR>(at), &h) || !h)
            return;
        char full[MAX_PATH] = "";
        if (GetModuleFileNameA(h, full, MAX_PATH))
        {
            const char* slash = strrchr(full, '\\');
            strncpy(mod, slash ? slash + 1 : full, modN - 1);
            mod[modN - 1] = 0;
        }
        *off = static_cast<unsigned long long>(
                   reinterpret_cast<uintptr_t>(at) - reinterpret_cast<uintptr_t>(h));
        *isSelf = (h == g_self);
    }

    // The exe's self-checking code, which faults on purpose.
    //
    // From exe 1.0.0.3392 on, the game raises a burst of first-chance faults
    // in the first ten seconds of every session: reads of FFFFFFFFFFFFFFFF and
    // an illegal instruction, each at the head of a two-instruction stub like
    // mov rdx, [rdx]; ret, and the game handles every one itself. All of them
    // sit in one section of the exe that is both writable and executable,
    // around 196 MB on 3446, whose name changes with every build (.xtls,
    // .code, .00cfg, .debug). No compiler emits a section like that, and 2976
    // already had one without faulting. Since 3392 they took all 24 lines the
    // handler below allows a session, so a real fault later in play had no
    // line left. Faults there are counted instead of written now, and the
    // count is written when the loot engine starts and at shutdown.
    //
    // Found once at load, before the handler is added, and never changed
    // after, so the handler reads it without a lock. Only sections of 16 MB
    // and up: a small writable code section is ordinary in some binaries.
    //
    // The section is not only the stubs. On 3460 it is .didata, 192 MB, and
    // it holds the exe's entry point and ordinary game code, DropCount and
    // the inventory delete among it. So a fault there is only counted when it
    // has the burst's shape, a read of FFFFFFFFFFFFFFFF, an execute fault at
    // address 0 or an illegal instruction, and only in the first two minutes
    // after load. Eleven logs from 3392 to 3446 hold 249 faults in the exe
    // and every one has that shape. Each log ran out of lines 10 to 19
    // seconds in, so the burst may go on longer; two minutes leaves room for
    // that. A fault there of any other shape, or of that shape later in play,
    // gets its line like a fault anywhere else.
    struct CodeRange { uintptr_t lo, hi; };
    static CodeRange g_selfCheck[4] = {};
    static int g_selfCheckN = 0;
    static volatile LONG g_selfCheckFaults = 0;
    static ULONGLONG g_selfCheckUntil = 0;

    static void FindSelfCheckSections()
    {
        const auto base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
        if (!base) return;
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return;
        const DWORD rwx = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_WRITE;
        const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections && g_selfCheckN < 4; ++i, ++s)
        {
            if ((s->Characteristics & rwx) != rwx || s->Misc.VirtualSize < (16u << 20)) continue;
            const uintptr_t lo = reinterpret_cast<uintptr_t>(base) + s->VirtualAddress;
            g_selfCheck[g_selfCheckN++] = { lo, lo + s->Misc.VirtualSize };
            g_selfCheckUntil = GetTickCount64() + 120000;
            char name[9] = {};
            memcpy(name, s->Name, 8);
            LOG("[fault] the exe has a code section it can write to, %s at +0x%lX, %lu MB. Since exe "
                "1.0.0.3392 the game's self-checking code faults there on purpose at startup and handles "
                "every fault itself, so for two minutes faults there of that kind are counted, not written. "
                "Any other fault there is written as usual.",
                name, static_cast<unsigned long>(s->VirtualAddress),
                static_cast<unsigned long>(s->Misc.VirtualSize >> 20));
        }
    }

    static bool InSelfCheck(const EXCEPTION_RECORD* er)
    {
        if (!g_selfCheckN || GetTickCount64() > g_selfCheckUntil) return false;
        const DWORD c = er->ExceptionCode;
        const bool shape = c == EXCEPTION_ILLEGAL_INSTRUCTION ||
            (c == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2 &&
             ((er->ExceptionInformation[0] == 0 && er->ExceptionInformation[1] == ~static_cast<ULONG_PTR>(0)) ||
              (er->ExceptionInformation[0] == 8 && er->ExceptionInformation[1] == 0)));
        if (!shape) return false;
        const uintptr_t a = reinterpret_cast<uintptr_t>(er->ExceptionAddress);
        for (int i = 0; i < g_selfCheckN; ++i)
            if (a >= g_selfCheck[i].lo && a < g_selfCheck[i].hi) return true;
        return false;
    }

    static void LogSelfCheckFaults(const char* when)
    {
        if (!g_selfCheckN) return;
        LOG("[fault] %ld first-chance fault(s) in the exe's self-checking section %s, all passed on to the "
            "game, which handles them.", static_cast<long>(g_selfCheckFaults), when);
    }

    // A dump of the process the moment a thread runs out of stack.
    //
    // A stack overflow leaves nothing behind otherwise: no event in the
    // Application log and no WER dump, because a thread with no stack left
    // never reaches the crash reporter, and attaching a debugger to catch one
    // can change the timing enough that it stops happening. So the dump is
    // written from inside, by a thread started at load that waits for this one
    // job. The overflowing thread only records where it is and waits;
    // everything that needs stack happens on the dump thread.
    //
    // The dump thread writes the file before it logs anything, and then logs
    // only if the log is free. The thread that ran out of stack may be the one
    // holding the log, and waiting on it would hold the game up for the whole
    // two-minute wait instead of letting it die.
    //
    // This is what named the startup crash of 16 and 17 September 2026: the
    // Steam overlay's factory wrapper calling itself 149,018 times under DLSS
    // frame generation, with no other mod on the stack.
    static HANDLE g_dumpAsk = nullptr;
    static HANDLE g_dumpDone = nullptr;
    static EXCEPTION_POINTERS* g_dumpXp = nullptr;
    static DWORD g_dumpThread = 0;

    // dbghelp.h declares this under pack(4), so the pointer sits at offset 4.
    // Laid out the default way it lands at 8 and every dump fails with 998.
#pragma pack(push, 4)
    struct DumpExceptionInfo { DWORD ThreadId; EXCEPTION_POINTERS* ExceptionPointers; BOOL ClientPointers; };
#pragma pack(pop)
    typedef BOOL (WINAPI* MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, int, DumpExceptionInfo*, void*, void*);

    // Keep the newest few dumps and delete the rest. Each one is a few hundred
    // megabytes and nothing ever read them back, so before this a player who
    // crashed often had gigabytes of them beside the log (LuxDragon, 15
    // November 2026, around thirty). Runs on the dump thread at load, so it
    // costs the game nothing. New dumps are named
    // MasterLooter-overflow-YYYYMMDD-HHMMSS.dmp; builds before this one wrote
    // the time alone, so age is read from the file, not the name.
    static constexpr int kKeepDumps = 3;

    static void PruneDumps()
    {
        struct Found { std::wstring name; FILETIME when; unsigned long long size; };
        Found all[256];
        int n = 0;
        WIN32_FIND_DATAW fd{};
        const HANDLE h = FindFirstFileW(Paths::File(L"MasterLooter-overflow-*.dmp").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (n < 256)
                all[n++] = { fd.cFileName, fd.ftLastWriteTime,
                             (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow };
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (n <= kKeepDumps) return;

        // Newest first by the time the file was written.
        for (int i = 1; i < n; ++i)
            for (int j = i; j > 0 && CompareFileTime(&all[j].when, &all[j - 1].when) > 0; --j)
                std::swap(all[j], all[j - 1]);

        int gone = 0, kept = 0;
        unsigned long long freed = 0;
        for (int i = kKeepDumps; i < n; ++i)
        {
            if (DeleteFileW(Paths::File(all[i].name.c_str()).c_str())) { ++gone; freed += all[i].size; }
            else ++kept;
        }
        LOG("[crash] deleted %d old stack overflow dump(s), %.1f MB, keeping the newest %d%s.", gone,
            static_cast<double>(freed) / (1024.0 * 1024.0), kKeepDumps,
            kept ? "; some could not be deleted" : "");
    }

    static DWORD WINAPI DumpWaiter(LPVOID)
    {
        PruneDumps();
        // Loaded here, now, rather than when the overflow comes: a thread out
        // of stack is no place to load a library.
        const HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
        const auto write = dbghelp ? reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump")) : nullptr;
        if (!write) { LOG_ERR("[crash] dbghelp.dll not loaded; no dump on a stack overflow this session"); return 0; }
        LOG("[crash] a stack overflow writes MasterLooter-overflow-*.dmp in %ls; the newest %d are kept.", Paths::Dir().c_str(), kKeepDumps);
        if (WaitForSingleObject(g_dumpAsk, INFINITE) != WAIT_OBJECT_0) return 0;

        SYSTEMTIME st{}; GetLocalTime(&st);
        wchar_t name[64];
        swprintf(name, 64, L"MasterLooter-overflow-%04d%02d%02d-%02d%02d%02d.dmp",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const std::wstring path = Paths::File(name);
        const HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        BOOL ok = FALSE;
        DWORD err = 0;
        int used = 0;
        DWORD errs[3] = {};
        int tried = 0;
        if (f != INVALID_HANDLE_VALUE)
        {
            DumpExceptionInfo mei{ g_dumpThread, g_dumpXp, FALSE };
            // Richest first. Some of these walk memory the overflow has left
            // unreadable and give up with error 998, so each failure falls back
            // to less, down to a plain minidump, which still holds every
            // thread's stack and the module list: all the walk needs.
            const int types[] = {
                0x00000001 /* WithDataSegs */ | 0x00000040 /* WithIndirectlyReferencedMemory */ |
                    0x00000020 /* WithUnloadedModules */ | 0x00000100 /* WithProcessThreadData */ |
                    0x00001000 /* WithThreadInfo */ | 0x00000004 /* WithHandleData */,
                0x00000020 /* WithUnloadedModules */ | 0x00001000 /* WithThreadInfo */,
                0x00000000 /* Normal */,
            };
            for (int type : types)
            {
                SetFilePointer(f, 0, nullptr, FILE_BEGIN);
                SetEndOfFile(f);
                ok = write(GetCurrentProcess(), GetCurrentProcessId(), f, type, &mei, nullptr, nullptr);
                if (ok) { used = type; break; }
                err = GetLastError();
                errs[tried++] = err;
            }
            CloseHandle(f);
            for (int i = 0; i < tried; ++i)
                Log::TryWrite("error", "[crash] dump type 0x%X failed, error 0x%08lX", types[i], static_cast<unsigned long>(errs[i]));
        }
        else err = GetLastError();
        if (ok) Log::TryWrite("error", "[crash] stack overflow on thread %lu: dump type 0x%X written to %ls", static_cast<unsigned long>(g_dumpThread), used, path.c_str());
        else Log::TryWrite("error", "[crash] stack overflow on thread %lu: no dump, error 0x%08lX", static_cast<unsigned long>(g_dumpThread), static_cast<unsigned long>(err));
        SetEvent(g_dumpDone);
        return 0;
    }

    // A stack overflow leaves too little stack for the buffers, and it gets a
    // dump of its own.
    static void LogRegisters(const char* tag, const EXCEPTION_POINTERS* xp)
    {
        if (!xp->ContextRecord || xp->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW) return;
        char text[1700];
        fault::FormatRegisters(*xp->ContextRecord, text, sizeof text);
        LOG_ERR("[%s] registers: %s", tag, text);
        fault::FormatPointed(*xp->ContextRecord, text, sizeof text);
        LOG_ERR("[%s] memory they point at: %s", tag, text[0] ? text : "none of it readable");
    }

    // A vectored handler, because the top-level filter did not fire.
    //
    // SetUnhandledExceptionFilter has one global slot. The game installs its
    // own crash reporting after this plugin loads, which replaces ours, so on
    // the machine where this crash reproduces our filter was never called. A
    // vectored handler sits on a chain instead and cannot be displaced.
    //
    // It sees every first-chance exception, including the ones mem:: raises on
    // purpose when it probes an address and expects to be refused. Those all
    // fault at an address inside this plugin, so faults inside this module are
    // skipped here; the scan's own handler and the filter below still cover
    // them. What is left is a fault in somebody else's code, which is exactly
    // what a swapchain being torn down under us would look like.
    static LONG CALLBACK FirstChance(EXCEPTION_POINTERS* xp)
    {
        static volatile LONG s_said = 0;
        if (!xp || !xp->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
        const EXCEPTION_RECORD* er = xp->ExceptionRecord;

        // Only the codes that kill a process. A game raises C++ exceptions and
        // other first-chance noise constantly and none of it is interesting.
        const DWORD c = er->ExceptionCode;

        // First, before anything that uses stack, and before the check that
        // skips this module's own faults: an overflow is worth a dump wherever
        // it lands.
        if (c == EXCEPTION_STACK_OVERFLOW && g_dumpAsk)
        {
            static volatile LONG s_dumped = 0;
            if (InterlockedIncrement(&s_dumped) == 1)
            {
                g_dumpXp = xp;
                g_dumpThread = GetCurrentThreadId();
                SetEvent(g_dumpAsk);
                WaitForSingleObject(g_dumpDone, 120000);
            }
        }
        if (c != EXCEPTION_ACCESS_VIOLATION &&
            c != EXCEPTION_ILLEGAL_INSTRUCTION &&
            c != EXCEPTION_PRIV_INSTRUCTION &&
            c != EXCEPTION_STACK_OVERFLOW &&
            c != EXCEPTION_INT_DIVIDE_BY_ZERO &&
            c != 0xC0000374 /* heap corruption */)
            return EXCEPTION_CONTINUE_SEARCH;

        char mod[MAX_PATH]; unsigned long long off = 0; bool self = false;
        WhereIs(er->ExceptionAddress, mod, sizeof mod, &off, &self);
        if (self) return EXCEPTION_CONTINUE_SEARCH;   // mem:: probing, as designed

        // The exe's self-checking code, above FindSelfCheckSections. The first
        // is written so the log shows this test firing; the rest are counted.
        if (InSelfCheck(er))
        {
            if (InterlockedIncrement(&g_selfCheckFaults) == 1)
                LOG("[fault] first chance 0x%08X at %p (%s+0x%llX) is the exe's self-checking code; "
                    "this one and every later one there is counted, not written.",
                    c, er->ExceptionAddress, mod, off);
            return EXCEPTION_CONTINUE_SEARCH;
        }

        // One line per faulting instruction, not one per fault.
        //
        // The game probes memory the same way this mod does, with a guarded
        // read that expects to be refused. A live 1.6.2 session produced eleven
        // lines from a single instruction inside a couple of milliseconds, all
        // handled, none of them a crash. Counting those against the budget
        // means a real crash later in the session may find no room left to
        // report itself, which defeats the whole point of the handler.
        {
            static CRITICAL_SECTION s_lock;
            static bool s_lockReady = false;
            static uintptr_t s_seen[64] = {};
            static int s_seenN = 0;
            if (!s_lockReady) { InitializeCriticalSection(&s_lock); s_lockReady = true; }
            const uintptr_t at = reinterpret_cast<uintptr_t>(er->ExceptionAddress);
            bool known = false;
            EnterCriticalSection(&s_lock);
            for (int i = 0; i < s_seenN; ++i) if (s_seen[i] == at) { known = true; break; }
            if (!known && s_seenN < 64) s_seen[s_seenN++] = at;
            LeaveCriticalSection(&s_lock);
            if (known) return EXCEPTION_CONTINUE_SEARCH;
        }

        // Another plugin's own guarded reads. On exe 1.0.0.3576 a 23 minute
        // session logged 14 of them from five of Seth's other mods and none
        // crashed. They are written as a note, one line each with the engine
        // state on it, and kept off the 24 lines below so a busy neighbour
        // cannot use up the room a real crash needs. Every line is flushed as
        // it is written, so a note that turns out to be the crash is still on
        // disk.
        {
            const size_t n = strlen(mod);
            const bool plugin = n > 4 && _stricmp(mod + n - 4, ".asi") == 0;
            if (plugin)
            {
                static volatile LONG s_otherSaid = 0;
                if (InterlockedIncrement(&s_otherSaid) <= 64)
                {
                    static volatile LONG s_otherExplained = 0;
                    if (InterlockedIncrement(&s_otherExplained) == 1)
                        LOG("[fault] note lines name a fault inside another mod's plugin. Plugins "
                            "read game memory with guarded reads that expect to be refused, the "
                            "same way this mod does, so a note is only worth reading when it is "
                            "the last line before the log stops.");
                    char access[128] = "";
                    if (c == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
                    {
                        const ULONG_PTR kind = er->ExceptionInformation[0];
                        snprintf(access, sizeof access, ", %s %p",
                                 kind == 0 ? "reading" : (kind == 1 ? "writing" : "executing"),
                                 reinterpret_cast<void*>(er->ExceptionInformation[1]));
                    }
                    char state[256] = "";
                    ml::loot::DescribeEngineState(state, sizeof state);
                    LOG("[fault] note: first chance 0x%08X at %p (%s+0x%llX) thread %lu%s; loot engine: %s",
                        c, er->ExceptionAddress, mod, off,
                        static_cast<unsigned long>(GetCurrentThreadId()), access, state);
                }
                return EXCEPTION_CONTINUE_SEARCH;
            }
        }

        if (InterlockedIncrement(&s_said) <= 24)
        {
            char access[128] = "";
            if (c == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
            {
                const ULONG_PTR kind = er->ExceptionInformation[0];
                snprintf(access, sizeof access, ", %s %p",
                         kind == 0 ? "reading" : (kind == 1 ? "writing" : "executing"),
                         reinterpret_cast<void*>(er->ExceptionInformation[1]));
            }
            // Said once, because these lines get pasted into reports as "the
            // crash" and most of them are nothing. The game probes memory with
            // guarded reads that expect to be refused, exactly as this mod
            // does, and every one of those arrives here first.
            static volatile LONG s_explained = 0;
            if (InterlockedIncrement(&s_explained) == 1)
                LOG("[fault] the lines below are first-chance reports, written as the fault "
                    "happens and before anyone has had a chance to handle it. Most are the "
                    "game probing memory on purpose and are harmless. The one worth reading "
                    "is the last one before the log stops.");
            LOG_ERR("[fault] first chance 0x%08X at %p (%s+0x%llX) thread %lu%s",
                    c, er->ExceptionAddress, mod, off,
                    static_cast<unsigned long>(GetCurrentThreadId()), access);
            LogRegisters("fault", xp);
            // Where it faulted without what we were doing has never been enough
            // to answer a crash report. Issue #59 turns entirely on whether a
            // teleport another mod drove was noticed here at all, and that is
            // one number: how long ago the world change was.
            {
                char state[256] = "";
                ml::loot::DescribeEngineState(state, sizeof state);
                LOG_ERR("[fault] the loot engine at that moment: %s", state);
            }
        }
        return EXCEPTION_CONTINUE_SEARCH;   // change nothing, only write it down
    }

    static LONG WINAPI LastChance(EXCEPTION_POINTERS* xp)
    {
        static volatile LONG s_once = 0;
        if (InterlockedIncrement(&s_once) == 1 && xp && xp->ExceptionRecord)
        {
            const EXCEPTION_RECORD* er = xp->ExceptionRecord;
            void* at = er->ExceptionAddress;

            char mod[MAX_PATH] = "unknown";
            unsigned long long off = 0;
            HMODULE h = nullptr;
            if (at && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                         static_cast<LPCSTR>(at), &h) && h)
            {
                char full[MAX_PATH] = "";
                if (GetModuleFileNameA(h, full, MAX_PATH))
                {
                    const char* slash = strrchr(full, '\\');
                    strncpy(mod, slash ? slash + 1 : full, sizeof mod - 1);
                    mod[sizeof mod - 1] = 0;
                }
                off = static_cast<unsigned long long>(
                          reinterpret_cast<uintptr_t>(at) - reinterpret_cast<uintptr_t>(h));
            }

            char access[128] = "";
            if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
            {
                const ULONG_PTR kind = er->ExceptionInformation[0];
                snprintf(access, sizeof access, ", %s %p",
                         kind == 0 ? "reading" : (kind == 1 ? "writing" : "executing"),
                         reinterpret_cast<void*>(er->ExceptionInformation[1]));
            }

            LOG_ERR("[crash] unhandled 0x%08X at %p (%s+0x%llX) on thread %lu%s",
                    er->ExceptionCode, at, mod, off,
                    static_cast<unsigned long>(GetCurrentThreadId()), access);
            LogRegisters("crash", xp);

            // Whose thread it is matters as much as where it faulted. Ours are
            // the scan worker and anything the overlay runs on; everything else
            // is the game calling into a hook.
            {
                char state[256] = "";
                ml::loot::DescribeEngineState(state, sizeof state);
                LOG_ERR("[crash] the loot engine at that moment: %s", state);
            }
            LOG_ERR("[crash] this is the last line before the process goes. If the "
                    "module above is CrimsonDesert.exe the fault is in game code the "
                    "mod called into, not in the mod itself.");
        }
        return g_prevFilter ? g_prevFilter(xp) : EXCEPTION_CONTINUE_SEARCH;
    }

    // Issue #225. LogFolder is read on its own here because the log opens
    // before Settings::Load, on purpose, and the folder has to be known by
    // then. What it did is said after the version line, which stays the
    // first line of every log.
    static int g_logMoved = -2;   // -2 LogFolder off, -1 folder not made, else files moved in
    static void ChooseLogFolder()
    {
        if (Settings::PeekLogFolder()) g_logMoved = Log::UseFolder(true);
    }
    static void SayLogFolder()
    {
        const int moved = g_logMoved;
        if (moved == -2) return;
        if (moved < 0)
            LOG_ERR("[log] LogFolder=1, but %lslogs could not be made, so the log stays in %ls.",
                    Paths::Dir().c_str(), Paths::Dir().c_str());
        else
            LOG("[log] LogFolder=1: this log and its rotations are written to %ls, and %d older log file(s) "
                "were moved there from %ls.", Log::Dir().c_str(), moved, Paths::Dir().c_str());
    }

    void Initialize(HMODULE module)
    {
        if (g_initialized)
            return;

        Paths::Init(module);
        if (HostIsGame() && !ClaimInstance(module))
        {
            // Only a copy in another folder has a log of its own to write to.
            // One sharing the first copy's folder must not touch its log.
            if (g_inst && _wcsicmp(FolderOf(g_inst->first).c_str(), Paths::Dir().c_str()) != 0)
            {
                ChooseLogFolder();
                Log::Claim();
                LOG_ERR("Master Looter is already running in this game from %ls, so this copy (%ls) has not started. "
                        "Delete one of the two.", g_inst->first, g_inst->second);
                SayLogFolder();
            }
            return;
        }
        // The log goes to disk now, not at the first rendered frame. A crash
        // before anything is presented is exactly when someone needs the file,
        // and waiting meant that case left nothing behind at all. Only in the
        // game itself: this plugin gets loaded by other processes too, and one
        // of those must not truncate a real session's log.
        if (HostIsGame()) { ChooseLogFolder(); Log::Claim(); }
        // The plugin's own file time, not __DATE__ and __TIME__. Those are
        // baked into this file's object and only move when this file recompiles,
        // so a build that changed only the loot engine reported the previous
        // build's time and read in the log as the wrong plugin entirely. They
        // were still printed beside the file time until 13 November 2026, when
        // the b678d62 build said "built 05:36:17" next to a file written at
        // 06:34:07, so they are gone from the line. The file
        // time is the thing to hold up against mod\dist, and the question "is the
        // game running what I just staged" is asked in this project constantly.
        char stamp[64] = "";
        {
            wchar_t self[MAX_PATH] = L"";
            FILETIME ft{}; SYSTEMTIME st{};
            if (GetModuleFileNameW(module, self, MAX_PATH))
            {
                const HANDLE h = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    if (GetFileTime(h, nullptr, nullptr, &ft) && FileTimeToLocalFileTime(&ft, &ft) &&
                        FileTimeToSystemTime(&ft, &st))
                        snprintf(stamp, sizeof stamp, ", file written %04d-%02d-%02d %02d:%02d:%02d",
                                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
                    CloseHandle(h);
                }
            }
        }
        LOG("Master Looter v%s for Crimson Desert %s starting%s%s%s.", ML_VERSION_FULL, ML_GAME_BUILD,
            stamp[0] ? " (" : "", stamp[0] ? stamp + 2 : "", stamp[0] ? ")" : "");
        SayLogFolder();
        g_self = module;
        if (HostIsGame()) FindSelfCheckSections();
        g_prevFilter = SetUnhandledExceptionFilter(&LastChance);
        AddVectoredExceptionHandler(1 /* first */, &FirstChance);
        LOG("[crash] handlers armed: vectored plus top-level filter.");
        if (HostIsGame())
        {
            g_dumpAsk = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_dumpDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const HANDLE t = (g_dumpAsk && g_dumpDone) ? CreateThread(nullptr, 0, &DumpWaiter, nullptr, 0, nullptr) : nullptr;
            if (t) CloseHandle(t);
            else { g_dumpAsk = nullptr; LOG_ERR("[crash] the dump thread did not start; no dump on a stack overflow"); }
        }

        // Say when this is Wine. Two Linux reports arrived without the word
        // in them, and under Proton the only log that records a driver abort
        // is Steam's own, which the reporter has to be told to turn on.
        if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
        {
            typedef const char* (CDECL* WineStr)();
            const auto ver   = reinterpret_cast<WineStr>(GetProcAddress(ntdll, "wine_get_version"));
            const auto build = reinterpret_cast<WineStr>(GetProcAddress(ntdll, "wine_get_build_id"));
            if (ver)
            {
                LOG("[env] running under Wine %s (%s). If the game dies with no [fault] line below, the reason is in Steam's "
                    "log: launch with PROTON_LOG=1 and read ~/steam-3321460.log.",
                    ver(), build ? build() : "build id unknown");
            }
        }
        LOG("Mod page %s | source %s", ML_MOD_PAGE, ML_SOURCE_URL);

        Settings::Load();
        Text::Load(Settings::Get().language.c_str());
        CmmIntegration::Initialize();   // Registers with CMM when CrimsonModMenu.asi is loaded

        if (MH_Initialize() != MH_OK)
        {
            LOG_ERR("MinHook initialization failed.");
            Log::Claim();   // in case this is not the game and nothing claimed it above
            return;
        }

        // Skipping the render layer on purpose is not the same as it failing.
        // A failure aborts the whole plugin; a deliberate skip leaves looting
        // running with no menu, which is the point of the switch. The
        // watchdog below starts the loot engine when no frame ever comes, so
        // nothing else has to know the overlay is absent.
        if (!Settings::Get().hookDX12)
        {
            LOG("HookDX12=0: the DirectX layer is not installed this session. No menu and no "
                "overlay; looting runs as normal. This exists to bisect load-order conflicts.");
        }
        else if (!hooks::InstallDX12Hooks())
        {
            LOG_ERR("DX12 hooks failed; no menu this session.");
            MH_Uninitialize();
            Log::Claim();
            return;
        }
        else
        {
            State::Get().hooksOk = true;
        }

        g_initialized = true;
        LOG_OK("Hooks installed. The menu key (default Insert) opens the menu once the game renders.");

        // The loot engine used to start only from the first rendered frame,
        // which is fine right up until there are no frames. The overlay
        // arrives either through the swapchain wrapper or through the native
        // Present hook, and on a machine where another mod detoured Present
        // first and wrapping is off, neither exists. The plugin then loaded,
        // installed its hooks, said so, and did nothing at all for the rest of
        // the session without a word about why. Looting has nothing to do with
        // drawing, so it no longer waits for a frame that may never come.
        // Only in the game. This plugin is loaded into the game's crash
        // reporter as well, which never renders anything, so an unconditional
        // watchdog fires there every time, runs the whole late init in a
        // process that has no business doing it, and claims the log out from
        // under the real session.
        if (HostIsGame())
        {
            CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                for (int i = 0; i < 100 && !State::Get().overlayReady; ++i)
                    Sleep(200);
                if (!State::Get().overlayReady)
                {
                    // Not always a failure: a 5060 Ti took twenty seconds to
                    // its first frame on 10 September 2026 and the overlay came
                    // up half a second after this fired, so say what is known
                    // and not what it used to guess. Whether anything can draw
                    // is in the [hook] lines above this one.
                    LOG_ERR("No frame has been rendered in twenty seconds. Starting the loot engine "
                            "without waiting for one. If the overlay never reports ready, nothing is "
                            "drawing it; the [hook] lines above say who owns Present.");
                    hooks::LogSwapChainCreationPath();
                    if (const char* who = OverlayConflict())
                        LOG_ERR("%s is loaded. Character Creator 9 draws its own editor panel, and with "
                                "it this mod's menu can go without a frame for the whole session, so Insert "
                                "does nothing while looting carries on. A text file called disable.txt "
                                "containing the word overlay in bin64\\CharacterCreator switches that panel off.",
                                who);
                    OnRenderProcess();
                }
                return 0;
            }, nullptr, 0, nullptr);
        }
    }

    // Who else is in the process, written once at the late start. joe24719's
    // log of 25 September 2026 had the same missing menu as oasisezy's and
    // could not say whether Character Creator was loaded, because nothing
    // named a module unless it had already caused a line of its own. Three
    // kinds are listed. Every .asi, wherever it lives. Any DLL in the game's
    // own folder that shares a name with one in System32, which is a proxy
    // (dxgi.dll, version.dll) or the ASI loader. And the overlays that are
    // injected from outside the game folder and hook the same calls. The
    // game ships dozens of its own DLLs in bin64, so the folder alone is no
    // test. Taken here and not at load, since the loader goes alphabetically
    // and later plugins are not in the process yet when this one starts.
    static void LogLoadedModules()
    {
        static const wchar_t* const kOverlays[] = {
            L"gameoverlayrenderer64.dll", L"rtsshooks64.dll", L"discordhook64.dll",
            L"nvspcap64.dll", L"overlay64.dll", L"reshade64.dll", L"gfxhook64.dll",
        };
        wchar_t gameDir[MAX_PATH] = L"", sysDir[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, gameDir, MAX_PATH);
        if (wchar_t* slash = wcsrchr(gameDir, L'\\')) slash[1] = 0;
        GetSystemDirectoryW(sysDir, MAX_PATH);
        HANDLE snap = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 5 && snap == INVALID_HANDLE_VALUE; ++i)
        {
            snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
            if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) break;
        }
        if (snap == INVALID_HANDLE_VALUE) { LOG("[modules] could not list the modules in this process."); return; }
        std::string asi, proxy, overlay;
        auto add = [](std::string& list, const wchar_t* name) {
            // A module name is up to 259 characters, which can take three
            // times that in UTF-8, so the buffer is sized by asking first.
            const int len = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
            if (len <= 1) return;
            std::string n(static_cast<size_t>(len), '\0');
            if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, n.data(), len, nullptr, nullptr)) return;
            n.resize(static_cast<size_t>(len - 1));
            if (!list.empty()) list += ", ";
            list += n;
        };
        MODULEENTRY32W me; me.dwSize = sizeof me;
        for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
        {
            if (me.hModule == g_self) continue;
            wchar_t low[MAX_PATH];
            wcsncpy_s(low, me.szModule, _TRUNCATE);
            _wcslwr_s(low);
            const size_t len = wcslen(low);
            if (len > 4 && wcscmp(low + len - 4, L".asi") == 0) { add(asi, me.szModule); continue; }
            bool known = false;
            for (const wchar_t* o : kOverlays) if (wcscmp(low, o) == 0) { known = true; break; }
            if (known) { add(overlay, me.szModule); continue; }
            if (gameDir[0] && _wcsnicmp(me.szExePath, gameDir, wcslen(gameDir)) == 0 && !wcschr(me.szExePath + wcslen(gameDir), L'\\'))
            {
                // Built as a string: swprintf_s into a fixed buffer ends the
                // process when a long name does not fit.
                const std::wstring sys = std::wstring(sysDir) + L"\\" + me.szModule;
                if (GetFileAttributesW(sys.c_str()) != INVALID_FILE_ATTRIBUTES) add(proxy, me.szModule);
            }
        }
        CloseHandle(snap);
        LOG("[modules] other plugins: %s", asi.empty() ? "none" : asi.c_str());
        LOG("[modules] system DLL names loaded from the game folder instead (proxies and the ASI loader): %s",
            proxy.empty() ? "none" : proxy.c_str());
        LOG("[modules] known overlays: %s", overlay.empty() ? "none" : overlay.c_str());
        // CDAL is a shared address library other mods load to find and hook
        // game functions. It hooks with SafetyHook, whose entry patches are an
        // E9 jump or an FF 25 absolute jump, and FindUnderPatch already reads
        // past both, so this mod finds its functions by pattern and stacks on
        // whatever CDAL put there. The line says it was present, so a log from
        // a player running both shows which arrangement it was.
        if (HMODULE cdal = GetModuleHandleW(L"cdal.dll"))
        {
            wchar_t path[MAX_PATH] = L"";
            GetModuleFileNameW(cdal, path, MAX_PATH);
            char p8[MAX_PATH * 3] = "";
            WideCharToMultiByte(CP_UTF8, 0, path, -1, p8, sizeof p8, nullptr, nullptr);
            LOG("[cdal] cdal.dll is loaded from %s. This mod does not use it and finds every function by its own patterns, "
                "stacking on any hook CDAL or a mod using it has placed.", p8);
        }
        else LOG("[cdal] cdal.dll is not loaded.");
        // Mod menus that open on Insert, as this one does. hayxo on the posts tab,
        // 18 October 2026, saw the menu flicker constantly with DesertLink Mod Menu
        // loaded. It is a fork of the Trinity menu, opens on Insert or F10 by
        // default, and F10 is this mod's auto-loot key. Whether two menus open at
        // once is the first thing to rule out, so the log says that both are here.
        {
            std::string low = asi;
            for (char& ch : low) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            for (const char* menu : { "desertlinkmodmenu.asi", "trinity.asi" })
                if (low.find(menu) != std::string::npos)
                    LOG("[modules] %s is another mod menu and opens on Insert (DesertLink also on F10, which toggles auto-loot here). "
                        "This mod's menu key is %s, so one press can open both menus at once, and two menus drawing over each other "
                        "can look like flicker. Set MenuKey in MasterLooter.ini to another key to tell.",
                        menu, Settings::KeyName(Settings::Get().menuKey));
        }
    }

    void OnRenderProcess()
    {
        static bool s_done = false;
        if (s_done)
            return;
        s_done = true;

        Log::Claim();
        Settings::Claim();
        if (Settings::RestoredFromCopy())
            State::Get().Notify("Master Looter: MasterLooter.ini was missing, so your settings were put back from the copy kept in AppData.", 8000, true);
        if (ItemDb::Load())
            LOG_OK("Item database loaded (%s): %d items, %d classes, %d tags, %d placed housing prefabs, %d dishes with a health value.", ItemDb::Source(), ItemDb::Count(),
                   static_cast<int>(ItemDb::Classes().size()), static_cast<int>(ItemDb::Tags().size()), ItemDb::PlacedCount(), ItemDb::HealCount());
        else
            LOG_ERR("Item database unavailable: neither compiled into the plugin nor next to it as MasterLooter.items.tsv; class and tag rules will be empty.");
        if (NodeDb::Load()) LOG_OK("Gather node table loaded (%s): %d node kinds, %d picked through their state.",
                                   NodeDb::Source(), NodeDb::Count(), NodeDb::StatePickCount());
        else LOG_ERR("Gather node table unavailable: neither compiled into the plugin nor next to it as MasterLooter.nodes.tsv; gather nodes fall back to learning what they yield.");
        if (CreatureDb::Load()) LOG_OK("Creature table loaded (%s): %d creatures.", CreatureDb::Source(), CreatureDb::Count());
        else LOG_ERR("Creature table unavailable: neither compiled into the plugin nor next to it as MasterLooter.creatures.tsv; creatures cannot be told apart by species.");
        State::Get().overlayReady = true;
        if (HostIsGame()) LogLoadedModules();
        LogSelfCheckFaults("before the loot engine started");

        // The loot engine touches game memory and game functions: only in the game itself.
        if (HostIsGame()) loot::Start();
        else LOG("Host is not CrimsonDesert.exe; loot engine not started.");
    }

    void Shutdown(bool terminating)
    {
        if (!g_initialized)
            return;
        g_initialized = false;
        CmmIntegration::Shutdown();   // Unregister from CMM if registered
        LogSelfCheckFaults("this session");
        if (terminating)
        {
            Settings::Save();
            Log::Shutdown();
            return;
        }
        loot::Stop();
        Settings::Save();
        hooks::RemoveDX12Hooks();
        MH_Uninitialize();
        Log::Shutdown();
    }
}
