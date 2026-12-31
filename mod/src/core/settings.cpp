#include "settings.h"

#include <Windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "log.h"
#include "paths.h"

namespace ml::Settings
{
    static Config       g_cfg;
    static std::wstring g_path;
    static bool         g_claimed   = false;
    static bool         g_dirty     = false;
    static ULONGLONG    g_dirtyAt   = 0;
    static ULONGLONG    g_lastCheck = 0;
    static ULONGLONG    g_knownTime = 0;
    // Set while reading a file that still carries the retired GatherStone
    // key with stone switched off. Read once by the version 4 migration.
    static bool g_sawGatherStoneOff = false;
    // Set while reading a file that already names LootDyes, so the version 8
    // migration leaves a value somebody wrote before first launch alone.
    static bool g_sawLootDyes = false;
    static int          g_generation = 0;
    static std::recursive_mutex g_mutex;

    Config& Get() { return g_cfg; }
    std::recursive_mutex& Mutex() { return g_mutex; }
    Config Snapshot() { std::lock_guard<std::recursive_mutex> lk(g_mutex); return g_cfg; }
    const std::wstring& Path() { if (g_path.empty()) g_path = Paths::File(L"MasterLooter.ini"); return g_path; }
    int Generation() { return g_generation; }

    static ULONGLONG FileTime()
    {
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        if (!GetFileAttributesExW(Path().c_str(), GetFileExInfoStandard, &fad)) return 0;
        ULARGE_INTEGER u; u.LowPart = fad.ftLastWriteTime.dwLowDateTime; u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        return u.QuadPart;
    }

    static std::string Trim(const std::string& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
        return s.substr(a, b - a);
    }

    static bool ReadFile(std::string& out)
    {
        FILE* f = _wfopen(Path().c_str(), L"rb");
        if (!f) return false;
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        fclose(f);
        return true;
    }

    // A key code, or the default when the value is not one. With unbindable
    // set, a written 0 means the key is switched off instead: Ahplla on
    // Discord, 25 September 2026, plays on a controller, needed F10, F11 and
    // Home for other things, and every 0 typed into the ini came back as the
    // default. A written zero unbinds, and so does a key left empty: Tebren
    // on Discord, 1 October 2026, emptied every key to get Home back for
    // ReShade and the watch key came back as Home. A key missing from the
    // file never reaches here and keeps its default. A typo still falls
    // back. The menu key never unbinds, since the menu is how you rebind.
    //
    // Tebren said on 6 October 2026 that Home still opened the menu on
    // 1.6.47. The empty value above did unbind it, but anything else a person
    // types for "no key" (none, off, -1) and any key written by name (End, F12)
    // came back as the default with nothing in the log, so the ini and the
    // menu disagreed and the only sign was the key still working. Names are
    // read now, the usual words for no key unbind, and a value that is still
    // not a key says so at load, naming the key it fell back to.
    static int  Key(const char* name, const std::string& raw, int def, bool unbindable = false)
    {
        const std::string v = Trim(raw);
        // Issue #215: MenuKey=0 or an empty MenuKey used to read as Insert
        // without a word, so an ini tool that cleared the key showed None
        // while Insert still opened the menu. The keys list in the inimeta
        // keeps INI Master from writing it now; this says so if anything does.
        auto none = [&] {
            if (unbindable) return 0;
            char was[64];
            snprintf(was, sizeof was, "%s", KeyName(def));
            LOG("MasterLooter.ini: %s=%s asks for no key, and %s cannot be left unbound, so it stays %s.",
                name, v.c_str(), name, was);
            return def;
        };
        if (v.empty()) return none();
        if (v[0] >= '0' && v[0] <= '9')
        {
            // A number, decimal or 0x hex, with anything after it ignored the
            // way atoi always ignored it, so "36 ; Home" still reads as 36.
            const bool hex = v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X');
            const long i = strtol(v.c_str(), nullptr, hex ? 16 : 10);
            if (i == 0) return none();
            if (i > 0 && i < 256) return static_cast<int>(i);
        }
        else
        {
            static const char* kNone[] = { "none", "off", "no", "false", "unbound", "disabled", "not set", "-1" };
            // The menu key has no "no key": the menu is how you rebind.
            bool noKey = false;
            for (const char* w : kNone)
                if (_stricmp(v.c_str(), w) == 0) noKey = true;
            if (noKey) return none();
            // KeyName hands back one shared buffer, so each name is compared
            // before the next call writes over it.
            if (!noKey)
                for (int vk = 1; vk < 256; ++vk)
                    if (_stricmp(v.c_str(), KeyName(vk)) == 0) return vk;
        }
        char was[64];
        snprintf(was, sizeof was, "%s", KeyName(def));
        LOG("MasterLooter.ini: %s=%s is not a key this mod can read, so it stays %s. Write a key name such as End or F12, "
            "or a number%s.", name, v.c_str(), was, unbindable ? ", or leave it empty for no key" : "; this key cannot be left unbound");
        return def;
    }
    static float Range(const std::string& v, float lo, float hi, float def) { const float f = static_cast<float>(atof(v.c_str())); return (f >= lo && f <= hi) ? f : def; }
    static int  Clamp(const std::string& v, int lo, int hi) { return std::clamp(atoi(v.c_str()), lo, hi); }
    static bool Flag(const std::string& v) { return atoi(v.c_str()) != 0; }

    static void ApplyGeneral(Config& c, const std::string& k, const std::string& v)
    {
        if      (k == "Enabled")          c.enabled = Flag(v);
        else if (k == "MenuKey")          c.menuKey = Key("MenuKey", v, 0x2D);
        else if (k == "ShowHud")          c.showHud = Flag(v);
        else if (k == "NotifyBagFull")    c.notifyBagFull = Flag(v);
        else if (k == "NotifyAutoStore")  c.notifyAutoStore = Flag(v);
        else if (k == "PetLootToStorage") c.petLootToStorage = Flag(v);
        else if (k == "WrapSwapChain")    c.wrapSwapChain = Flag(v);
        else if (k == "HookDX12")         c.hookDX12 = Flag(v);
        else if (k == "EnableDred")       c.enableDred = Flag(v);
        else if (k == "HookXInput")       c.hookXInput = Flag(v);
        else if (k == "OreBonus")         c.oreBonus = Clamp(v, 0, 10);
        else if (k == "Language")         c.language = v;
        else if (k == "PadMenu")          c.padMenu   = static_cast<unsigned>(strtoul(v.c_str(), nullptr, 0));
        else if (k == "PadToggle")        c.padToggle = static_cast<unsigned>(strtoul(v.c_str(), nullptr, 0));
        else if (k == "PadBurst")         c.padBurst  = static_cast<unsigned>(strtoul(v.c_str(), nullptr, 0));
        else if (k == "PadWatch")         c.padWatch  = static_cast<unsigned>(strtoul(v.c_str(), nullptr, 0));
        else if (k == "KeyToggle")        c.keyToggle = Key("KeyToggle", v, 0x79, true);
        else if (k == "KeyBurst")         c.keyBurst = Key("KeyBurst", v, 0x7A, true);
        else if (k == "KeyWatch")         c.keyWatch = Key("KeyWatch", v, 0x24, true);
        else if (k == "KeyOwned")         c.keyOwned = Key("KeyOwned", v, 0, true);
        else if (k == "PadOwned")         c.padOwned  = static_cast<unsigned>(strtoul(v.c_str(), nullptr, 0));
        else if (k == "ScansPerSec")      c.scansPerSec = Clamp(v, 1, 30);
        else if (k == "PerScan")          c.perScan = Clamp(v, 0, 64);
        else if (k == "BurstPerKey")      c.burstPerKey = Clamp(v, 0, 64);
        else if (k == "RetryAfterMs")     c.retryAfterMs = Clamp(v, 500, 60000);
        else if (k == "LootCorpses")      c.lootCorpses = Flag(v);
        else if (k == "SearchBodies")     c.searchBodies = Flag(v);
        else if (k == "PickUpItems")      c.pickUpItems = Flag(v);
        else if (k == "GatherPlants")     c.gatherPlants = Flag(v);
        else if (k == "GatherCrops")      c.gatherCrops = Flag(v);
        else if (k == "GatherCampFarm")   c.gatherCampFarm = Flag(v);
        else if (k == "PauseAtHome")      c.pauseAtHome = Flag(v);
        else if (k == "PauseWhenMounted") c.pauseMounted = Flag(v);
        else if (k == "GatherOre")        c.gatherOre = Flag(v);
        // Retired. Stone answers to Ore now, and a player who had this off
        // meant it, so the migration below turns that into the class rule
        // that says the same thing. Kept as a local so nothing else can
        // read it by accident.
        else if (k == "GatherStone")      g_sawGatherStoneOff = !Flag(v);
        else if (k == "GatherWood")       c.gatherWood = Flag(v);
        else if (k == "GatherUnknown")    c.gatherUnknown = Flag(v);
        else if (k == "CatchCreatures")   { c.catchInsects = Flag(v); c.catchAnimals = Flag(v); } // pre-0.3.4 key
        else if (k == "CatchInsects")     c.catchInsects = Flag(v);
        else if (k == "CatchFish")        c.catchFish = Flag(v);
        else if (k == "CatchAnimals")     c.catchAnimals = Flag(v);
        else if (k == "LootContainers")   c.lootContainers = Flag(v);
        else if (k == "LootSafePrizes")   c.lootSafePrizes = Flag(v);
        else if (k == "LootFurniture")    c.lootFurniture = Flag(v);
        else if (k == "LootDyes")         { c.lootDyes = Flag(v); g_sawLootDyes = true; }
        else if (k == "ScanRange")        c.scanRange = Range(v, 5, 200, 40);
        else if (k == "LootRange")        c.lootRange = Range(v, 0, 200, 15);
        else if (k == "GatherRange")      c.gatherRange = Range(v, 0, 200, 6);
        else if (k == "CatchRange")       c.catchRange = Range(v, 0, 200, 8);
        else if (k == "CorpseRange")      c.corpseRange = Range(v, 0, 200, 12);
        else if (k == "MinRange")         c.minRange = Range(v, 0, 5, 0.35f);
        else if (k == "AutoArm")          c.autoArm = Flag(v);
        else if (k == "GatherVeins")      c.gatherVeins = Flag(v);
        else if (k == "BreakOre")         c.breakOre = Flag(v);
        else if (k == "DrawWells")        c.drawWells = Flag(v);
        else if (k == "ArmRange")         c.armRange = Range(v, 0, 60, 8);
        else if (k == "ArmContainers")    c.armContainers = Flag(v);
        else if (k == "LootOwned")        c.lootOwned = Flag(v);
        else if (k == "SkipQuestItems")   c.skipQuestItems = Flag(v);
        else if (k == "SkipNoSell")       c.skipNoSell = Flag(v);
        else if (k == "SkipQuestGear")    c.skipQuestGear = Flag(v);
        else if (k == "PetFilter")        c.petFilter = Flag(v);
        else if (k == "StopPetLooting")   c.stopPetLooting = Flag(v);
        else if (k == "StopPetBodies")    c.stopPetBodies = Flag(v);
        else if (k == "MinValueCopper")   c.minValueCopper = std::max(0, atoi(v.c_str()));
        else if (k == "MinFoodHealth")    c.minFoodHealth = std::max(0, atoi(v.c_str()));
        else if (k == "SkipCarriedGear")  c.skipCarriedGear = Flag(v);
        else if (k == "TakeUnknownItems") c.takeUnknownItems = Flag(v);
        else if (k == "DropRefused")      c.dropRefused = Flag(v);
        else if (k == "DropRefusedChests") c.dropRefusedChests = Flag(v);
        else if (k == "HideItemLog")      c.hideItemLog = Flag(v);
        else if (k == "GroupItemLog")     c.groupItemLog = Flag(v);
        else if (k == "SpareLivingCreatures") c.spareLiving = Flag(v);
        else if (k == "DebugLog")         c.debugLog = Flag(v);
        else if (k == "DeleteTestName")   c.deleteTestName = v;
        else if (k == "BreakTest")        c.breakTest = Clamp(v, 0, 2);
        else if (k == "EquipStrict")      c.equipStrict = Flag(v);
        else if (k == "DupeProbe")        c.dupeProbe = Flag(v);
        else if (k == "DescriptorDump")   c.descriptorDump = Flag(v);
        else if (k == "LogFolder")        c.logFolder = Flag(v);
        else if (k == "ConfigVersion")    c.configVersion = atoi(v.c_str());
    }

    static bool WriteText(const std::wstring& path, const std::string& text);
    static std::string Serialize(const Config& c);
    static bool ReadWhole(const std::wstring& path, std::string& out);

    // Backups live as one dated file each in a backups folder. One is
    // written when the game starts with an ini that differs from the newest
    // backup, before this process can change anything, and the oldest are
    // dropped so the folder cannot grow forever.
    //
    // The folder, the presets and a copy of the ini moved out of bin64 into
    // %LOCALAPPDATA%\MasterLooter on 1 October 2026. Ahplla lost his ini, every
    // backup and every older log at once when DMM put 1.6.44 back over 1.6.45.
    // DMM's own changelog says it treats files sharing a plugin's name,
    // MasterLooter.ini for MasterLooter.asi, as part of that plugin, so all of
    // MasterLooter.* went with the swap and the next launch wrote defaults. The
    // backups were meant to be the way back from exactly that, and they sat in
    // the same blast radius. Where Windows names no such folder, they stay in
    // bin64 as before.
    static constexpr int kKeepBackups = 12;
    static std::wstring InData(const wchar_t* name, const wchar_t* fallback)
    {
        const std::wstring& d = Paths::DataDir();
        return d.empty() ? Paths::File(fallback) : d + name;
    }
    static std::wstring BackupDir() { return InData(L"backups", L"MasterLooter.backups"); }
    static std::wstring CopyPath() { const std::wstring& d = Paths::DataDir(); return d.empty() ? std::wstring() : d + L"MasterLooter.ini"; }
    static bool g_fromCopy = false;
    bool RestoredFromCopy() { return g_fromCopy; }

    // One key out of [MasterLooter], read the way ParseInto reads it but
    // without ApplyGeneral, whose complaints about a bad key would otherwise
    // be logged twice at every launch. An empty or missing ini falls back to
    // the AppData copy exactly as Load does.
    bool PeekLogFolder()
    {
        std::string text;
        bool present = ReadFile(text) && text.find_first_not_of(" \t\r\n") != std::string::npos;
        if (!present)
        {
            const std::wstring copy = CopyPath();
            text.clear();
            if (copy.empty() || !ReadWhole(copy, text)) return false;
        }
        std::string section;
        bool on = false;
        size_t pos = 0;
        while (pos < text.size())
        {
            size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            const std::string line = Trim(text.substr(pos, nl - pos));
            pos = nl + 1;
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            if (line.front() == '[' && line.back() == ']') { section = line.substr(1, line.size() - 2); continue; }
            if (section != "MasterLooter") continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos || Trim(line.substr(0, eq)) != "LogFolder") continue;
            on = Flag(Trim(line.substr(eq + 1)));   // the last one wins, as in Load
        }
        return on;
    }
    // Bring the AppData copy in line with the ini in bin64, when there is one
    // and the two differ. Only the copy of the plugin that owns the settings
    // writes anything.
    static void RefreshCopy()
    {
        const std::wstring copy = CopyPath();
        if (!g_claimed || copy.empty()) return;
        std::string now, was;
        if (!ReadFile(now) || now.find_first_not_of(" \t\r\n") == std::string::npos) return;
        if (ReadWhole(copy, was) && was == now) return;
        WriteText(copy, now);
    }

    // "20260906-0850" on disk, "2026-09-06 08:50" on screen.
    static std::string StampNow(const char* suffix)
    {
        SYSTEMTIME lt{};
        GetLocalTime(&lt);
        char b[48];
        snprintf(b, sizeof b, "%04d%02d%02d-%02d%02d%s", lt.wYear, lt.wMonth, lt.wDay, lt.wHour, lt.wMinute, suffix ? suffix : "");
        return b;
    }

    std::string BackupLabel(const char* stamp)
    {
        const std::string s(stamp ? stamp : "");
        if (s.size() < 13 || s[8] != '-') return s;
        return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " +
               s.substr(9, 2) + ":" + s.substr(11, 2) + s.substr(13);
    }

    static std::wstring BackupPath(const std::string& stamp)
    {
        std::wstring w(stamp.begin(), stamp.end());
        return BackupDir() + L"\\" + w + L".ini";
    }

    static bool BackupText(const std::string& stamp, const std::string& text)
    {
        if (text.empty()) return false;
        CreateDirectoryW(BackupDir().c_str(), nullptr);
        return WriteText(BackupPath(stamp), text);
    }

    // Newest first, so the list reads the way a person looks for one.
    int ListBackups(std::string* out, int max)
    {
        WIN32_FIND_DATAW fd;
        const std::wstring pat = BackupDir() + L"\\*.ini";
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        std::vector<std::string> all;
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring w = fd.cFileName;
            if (w.size() > 4) w.resize(w.size() - 4);
            std::string name;
            for (wchar_t c : w) name += (c < 128) ? static_cast<char>(c) : '?';
            all.push_back(name);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::sort(all.begin(), all.end(), std::greater<std::string>());
        const int n = static_cast<int>(all.size()) < max ? static_cast<int>(all.size()) : max;
        for (int i = 0; i < n; ++i) out[i] = all[i];
        return n;
    }

    // The newest backup's name and text; false when there is none.
    static bool NewestBackup(std::string& name, std::string& text)
    {
        std::string names[1];
        if (ListBackups(names, 1) != 1) return false;
        name = names[0];
        return ReadWhole(BackupPath(name), text);
    }

    static void PruneBackups()
    {
        std::string names[256];
        const int n = ListBackups(names, 256);
        for (int i = kKeepBackups; i < n; ++i) DeleteFileW(BackupPath(names[i]).c_str());
    }

    bool BackupExists(const char* stamp)
    {
        return GetFileAttributesW(BackupPath(stamp ? stamp : "").c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    std::string NextBackupStamp() { return StampNow(""); }

    bool BackupNow()
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (!BackupText(StampNow(""), Serialize(g_cfg))) return false;
        PruneBackups();
        LOG("Settings backed up as %s.", BackupLabel(StampNow("").c_str()).c_str());
        return true;
    }

    static void ParseInto(const std::string& text, Config& c);
    int BackupRuleCount(const char* stamp)
    {
        std::string text;
        if (!stamp || !*stamp || !ReadWhole(BackupPath(stamp), text)) return -1;
        Config c;
        ParseInto(text, c);
        return static_cast<int>(c.classRule.size() + c.classFloor.size() + c.classMult.size() + c.tagRule.size() + c.itemRule.size());
    }

    bool DeleteBackup(const char* stamp)
    {
        if (!stamp || !*stamp) return false;
        if (!DeleteFileW(BackupPath(stamp).c_str())) return false;
        LOG("Backup %s deleted.", BackupLabel(stamp).c_str());
        return true;
    }

    // Reads an ini's text into `c`. Used for the live file, for a preset and
    // for a backup, so all three understand exactly the same format.
    // The highest value an item in the table has is 100,000 copper, so a floor
    // above that refuses the whole class and a larger number means nothing more.
    static constexpr int kMaxFloor = 100000;
    static constexpr int kMaxClassMult = 10;

    static void ParseInto(const std::string& text, Config& c)
    {
        std::string section;
        size_t pos = 0;
        while (pos < text.size())
        {
            size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            std::string line = Trim(text.substr(pos, nl - pos));
            pos = nl + 1;
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            if (line.front() == '[' && line.back() == ']') { section = line.substr(1, line.size() - 2); continue; }
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = Trim(line.substr(0, eq));
            const std::string v = Trim(line.substr(eq + 1));
            if (k.empty()) continue;
            if (section == "MasterLooter") ApplyGeneral(c, k, v);
            else if (section == "Classes") c.classRule[k] = atoi(v.c_str()) != 0 ? 1 : 0;
            else if (section == "ClassFloors") { const int f = atoi(v.c_str()); if (f > 0) c.classFloor[k] = std::min(f, kMaxFloor); }
            else if (section == "ClassMultipliers") { const int m = atoi(v.c_str()); if (m >= 2) c.classMult[k] = std::min(m, kMaxClassMult); }
            // Only =2 and up. Builds before 1.6.55 wrote =1 and started the
            // silence clock when the break was queued, so a slow game tick
            // could put a real vein here: LuxDragon's copper, 28 October 2026.
            // Each of those gets one more break and is learned again if it is
            // really silent.
            else if (section == "NotVeins") { if (atoi(v.c_str()) >= 2) c.notVeins.insert(k); }
            else if (section == "NodeYields") { if (!v.empty()) c.nodeYields[k] = v; }
            else if (section == "Tags") { const int r = atoi(v.c_str()); if (r == 1 || r == -1) c.tagRule[k] = r; }
            else if (section == "Items") { const int r = atoi(v.c_str()); const unsigned long key = strtoul(k.c_str(), nullptr, 10); if (key && (r == 1 || r == -1)) c.itemRule[static_cast<uint32_t>(key)] = r; }
        }
    }

    // Ranges beyond the scan range can never trigger, so they are pulled in
    // wherever a config arrives from.
    static void Clamp(Config& c)
    {
        c.lootRange = std::min(c.lootRange, c.scanRange); c.gatherRange = std::min(c.gatherRange, c.scanRange);
        c.catchRange = std::min(c.catchRange, c.scanRange); c.corpseRange = std::min(c.corpseRange, c.scanRange);

        // micha31303, 31 October 2026: MenuKey set to Home, which KeyWatch
        // already was by default. Each press opened the menu and the watch key
        // put it straight into watch mode, the next press undid both, so the
        // menu never closed and never took a click, and reinstalling kept the
        // ini. A key that also opens the menu loses its other job here, so a
        // file already in that state comes back usable.
        struct { const char* name; int* vk; } other[] = {
            { "KeyToggle", &c.keyToggle }, { "KeyBurst", &c.keyBurst },
            { "KeyWatch", &c.keyWatch },   { "KeyOwned", &c.keyOwned },
        };
        for (auto& o : other)
            if (*o.vk && *o.vk == c.menuKey)
            {
                LOG("[settings] %s was the menu key too (%s), so it is unbound; bind it again under General, Keys",
                    o.name, KeyName(c.menuKey));
                *o.vk = 0;
            }
    }

    // Every correction a saved file needs, in version order.
    //
    // This lives in its own function because a preset is read by a second path
    // that used to skip the lot. A preset written before a migration carries
    // the settings that migration exists to correct, and loading one put them
    // straight back into the live config and wrote the old version number to
    // the ini with them. All three presets on this machine still say version 2,
    // which predates the recipe split, the stone switch going away and the five
    // class rules that were never classes. Whatever reads a file runs this.
    //
    // `text` is the file as it was read, kept for the version 2 backup.
    // `fromFile` is false only for a fresh config with nothing to correct.
    static bool Migrate(Config& c, const std::string& text, bool fromFile)
    {
        bool migrated = false;
        // Files written before version 2 carried a 20 m gather range the game
        // ignores and gathered unidentified nodes by default; bring both in line.
        if (fromFile && c.configVersion < 2)
        {
            BackupText(StampNow("-v1"), text);
            c.gatherRange = std::min(c.gatherRange, 6.0f);
            c.gatherUnknown = false;
            c.configVersion = 2;
            migrated = true;
            LOG("Settings migrated to version 2: gather range %.0f m, unidentified nodes off. The file as it was is kept as a backup.", c.gatherRange);
        }
        // Version 3 split the recipe class into one class per kind (cooking,
        // alchemy, furniture, Abyss gear, gear blueprints, skill books). A rule
        // written against "recipe" carries over to every kind, and one against
        // "recipe-book" to the skill books it used to cover, so nothing a
        // player switched off comes back on.
        if (fromFile && c.configVersion < 3)
        {
            static const char* kKinds[] = { "recipe-food", "recipe-potion", "recipe-furniture", "recipe-abyss-gear", "recipe-armor", "recipe-book", "skill-book",
                                            // 1.6.53 split this one off too. Version 9 moves a recipe rule to it, but
                                            // this step has already erased that rule by then.
                                            "recipe-vehicle" };
            const auto old = c.classRule.find("recipe");
            if (old != c.classRule.end())
            {
                const int v = old->second;
                for (const char* k : kKinds) if (!c.classRule.count(k)) c.classRule[k] = v;
                c.classRule.erase("recipe");
                LOG("Settings migrated to version 3: the recipe rule (%s) now covers each recipe kind.", v ? "loot" : "skip");
            }
            const auto book = c.classRule.find("recipe-book");
            if (book != c.classRule.end() && !c.classRule.count("skill-book")) c.classRule["skill-book"] = book->second;
            c.configVersion = 3;
            migrated = true;
        }
        // Stone lost its own switch: the game files most quarry stone under
        // mining, so Ore was already collecting it and the split only confused
        // people. Every rock answers to Ore now and which stones to keep is an
        // item rule. Someone who had turned Stone off wanted the stone left
        // behind, and turning Ore off instead would cost them the ore as well,
        // so the intent is carried across as a refusal of the class.
        if (fromFile && c.configVersion < 4)
        {
            if (g_sawGatherStoneOff && !c.classRule.count("stone"))
            {
                c.classRule["stone"] = 0;
                LOG("Settings migrated to version 4: stone has no switch of its own now, so the class stone is set to "
                    "skip, which is what turning that switch off used to mean.");
            }
            c.configVersion = 4;
            migrated = true;
        }
        // Five names in the class groups were not classes: metal is nothing,
        // and catalyst, goods, recipe and gimmick are tags. A rule saved under
        // one of them filtered nothing and the Loot all button could not clear
        // it, so the group it belonged to drew as a half-checked square for
        // good. Drop them and the squares go with them.
        if (fromFile && c.configVersion < 5)
        {
            int dropped = 0;
            for (const char* k : { "metal", "catalyst", "goods", "recipe", "gimmick" })
                dropped += static_cast<int>(c.classRule.erase(k));
            if (dropped)
                LOG("Settings migrated to version 5: dropped %d class rule(s) whose name is a tag or nothing at all; "
                    "they filtered nothing and left a group checkbox stuck half on.", dropped);
            c.configVersion = 5;
            migrated = true;
        }
        // 1.6.20 named a camp farm's 24 unlabelled crops and left them off,
        // on the grounds that a mod should not start harvesting somebody's farm
        // because a table row changed. LuxDragon pointed out on the posts tab
        // that this was only half a position: the other 17 camp-farm prefabs
        // carried tags of their own and were being collected the whole time, so
        // a fruit tree was harvested at one growth phase and skipped at the
        // next. Every phase of everything planted in a camp is one kind now and
        // the switch is on, which is the consistent half of what he asked for.
        //
        // The default alone reaches nobody: Save() writes GatherCampFarm on
        // every save, so a 1.6.20 file already says 0 whether its owner chose
        // that or not. Setting it here rather than clearing it means anyone who
        // had turned it on by hand stays on.
        if (fromFile && c.configVersion < 6)
        {
            if (!c.gatherCampFarm)
            {
                c.gatherCampFarm = true;
                LOG("Settings migrated to version 6: camp farm crops are collected, and every growth phase of one "
                    "now answers to that one switch instead of some of them answering to Plants and Wood. Turn "
                    "Camp farms off in the ini if you would rather harvest your own.");
            }
            c.configVersion = 6;
            migrated = true;
        }
        // Stop pets looting was one switch for loose items and bodies both.
        // It is two now, so someone who can live with a pet stripping corpses
        // can still keep it off loose junk, and the other way round. Whoever
        // had the one switch on had both halves on, so both stay on.
        if (fromFile && c.configVersion < 7)
        {
            if (c.stopPetLooting && !c.stopPetBodies)
            {
                c.stopPetBodies = true;
                LOG("Settings migrated to version 7: Stop pets looting is two switches now, loose items and bodies, "
                    "and both are on because the one switch was.");
            }
            c.configVersion = 7;
            migrated = true;
        }
        // Dyes left Furniture for a switch of their own. Until now a dye came
        // in exactly when Furniture was on, so the new switch starts where
        // Furniture stands and nobody's looting changes on the update. A file
        // that already names LootDyes keeps it: INI Master reads the key list
        // out of the new plugin, so it can be set before the first launch.
        if (fromFile && c.configVersion < 8)
        {
            if (!g_sawLootDyes)
            {
                c.lootDyes = c.lootFurniture;
                LOG("Settings migrated to version 8: dyes have their own switch now and it starts %s, as Furniture is.",
                    c.lootDyes ? "on" : "off");
            }
            c.configVersion = 8;
            migrated = true;
        }
        // 1.6.53 moved items out of three classes no group reached. Ship and
        // wagon parts left "equipment" for "vehicle-part", and the recipes
        // left "recipe" for "recipe-vehicle", "recipe-furniture" and
        // "recipe-armor". A rule on the old class carries to the new one
        // wherever that one has no rule of its own, so nothing a player
        // switched off by class comes back on.
        if (fromFile && c.configVersion < 9)
        {
            struct Move { const char* from; const char* to; };
            static const Move kMoves[] = {
                { "equipment", "vehicle-part" }, { "recipe", "recipe-vehicle" },
                { "recipe", "recipe-furniture" }, { "recipe", "recipe-armor" },
            };
            for (const Move& m : kMoves)
            {
                const auto old = c.classRule.find(m.from);
                if (old == c.classRule.end() || c.classRule.count(m.to)) continue;
                c.classRule[m.to] = old->second;
                LOG("Settings migrated to version 9: the %s rule (%s) now covers %s, where those items moved.",
                    m.from, old->second ? "loot" : "skip", m.to);
            }
            c.classRule.erase("equipment");
            c.classRule.erase("recipe");
            c.configVersion = 9;
            migrated = true;
        }
        if (!fromFile) c.configVersion = 9;
        return migrated;
    }

    // Every change to the settings, one line each, measured against the last
    // text reported. Only the auto-loot switch used to write anything when it
    // changed, so a log could say what was set at launch and nothing after.
    // Fyreon87's ini of 24 September 2026 had 68 class rules where the log's
    // launch had 55 and Plants off where launch had it on, and when each
    // changed could only be pieced together from the first refusal it caused.
    // Diffing the serialized text catches the menu, the keys, a preset and a
    // backup alike, since all of them end in a save. The two sections the mod
    // fills in itself are left out; learning a yield or a non-vein already
    // logs its own line.
    static std::string g_reported;

    static std::vector<std::pair<std::string, std::string>> DiffLines(const std::string& text)
    {
        std::vector<std::pair<std::string, std::string>> out;
        std::string section;
        size_t at = 0;
        while (at < text.size())
        {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == ';') continue;
            if (line[0] == '[') { section = line.substr(1, line.find(']') - 1); continue; }
            if (section == "NotVeins" || section == "NodeYields") continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const char* label = section == "Classes" ? "class " : section == "ClassFloors" ? "floor " : section == "ClassMultipliers" ? "multiplier " : section == "Tags" ? "tag " : section == "Items" ? "item " : "";
            out.emplace_back(label + line.substr(0, eq), line.substr(eq + 1));
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    static void ReportChanges(const std::string& now, const char* how)
    {
        if (g_reported.empty() || now == g_reported) { g_reported = now; return; }
        const auto was = DiffLines(g_reported), is = DiffLines(now);
        g_reported = now;
        int n = 0, said = 0;
        size_t i = 0, j = 0;
        while (i < was.size() || j < is.size())
        {
            const char* key; const char* from; const char* to;
            if (j == is.size() || (i < was.size() && was[i].first < is[j].first))
            { key = was[i].first.c_str(); from = was[i].second.c_str(); to = "unset"; ++i; }
            else if (i == was.size() || is[j].first < was[i].first)
            { key = is[j].first.c_str(); from = "unset"; to = is[j].second.c_str(); ++j; }
            else
            {
                key = is[j].first.c_str(); from = was[i].second.c_str(); to = is[j].second.c_str(); ++i; ++j;
                if (!strcmp(from, to)) continue;
            }
            ++n;
            // A preset or a restored backup can change a hundred rules at once.
            if (said < 40) { ++said; LOG("[settings] %s %s -> %s%s", key, from, to, how); }
        }
        if (n > said) LOG("[settings] and %d more changes%s", n - said, how);
    }

    void Load()
    {
        Config c;
        c.configVersion = 1; // a file that predates the version key
        g_sawGatherStoneOff = false;   // this file speaks for itself, not the last one
        g_sawLootDyes = false;
        bool migrated = false;
        std::string text;
        bool present = ReadFile(text);
        // A blank ini is one a writer has truncated and not refilled yet. Poll
        // already waits for it, but the Reload button and a launch both come
        // straight here, and loading it ran every migration as version 1 and
        // saved the defaults over the player's rules. A later load keeps what
        // it has and leaves the file time unknown, so the poll looks again; the
        // first load reads the AppData copy, as for a missing file.
        if (present && text.find_first_not_of(" \t\r\n") == std::string::npos)
        {
            if (g_generation > 0)
            {
                LOG("[settings] MasterLooter.ini is empty on disk, so the reload is skipped and the current settings stay.");
                return;
            }
            present = false;
        }
        // No ini in bin64: read the copy every save leaves in AppData, so a mod
        // manager that cleared the plugin's files costs nobody their settings.
        // Nothing is written here. Claim puts the file back, and only the copy
        // of the plugin that owns the settings ever calls Claim.
        g_fromCopy = false;
        if (!present)
        {
            const std::wstring copy = CopyPath();
            text.clear();
            if (!copy.empty() && ReadWhole(copy, text) && !text.empty()) { present = true; g_fromCopy = true; }
            else text.clear();
        }
        if (present) ParseInto(text, c);
        migrated = Migrate(c, text, present);
        Clamp(c);
        g_cfg = c;
        g_knownTime = FileTime();
        // The migration used to set the dirty flag here and this line cleared it
        // three lines later, so version 2 was never written back. A v1 file was
        // migrated again on every launch: a hand-edited GatherUnknown=1 was
        // reverted every time rather than once, and each launch left another
        // "-v1" backup, so twelve slots of real backups were evicted in six
        // crash-and-relaunch cycles.
        g_dirty = migrated;
        if (migrated) g_dirtyAt = GetTickCount64();
        ++g_generation;
        // The first load sets the baseline; a later one is an edit on disk.
        ReportChanges(Serialize(c), " (the ini was edited on disk)");
        // An edit picked up while the game runs reaches the copy too. At the
        // launch's own load nothing is claimed yet, and Claim does it instead.
        if (!g_fromCopy) RefreshCopy();
        LOG("Settings %s: %d class rules, %d class floors, %d class multipliers, %d tag rules, %d item rules.",
            g_fromCopy ? "restored from the copy in AppData, because MasterLooter.ini was missing" : present ? "loaded" : "defaulted (no ini yet)",
            static_cast<int>(c.classRule.size()), static_cast<int>(c.classFloor.size()), static_cast<int>(c.classMult.size()), static_cast<int>(c.tagRule.size()), static_cast<int>(c.itemRule.size()));
        // Every range and switch that decides whether a thing is reached, written
        // down once. A report that something was taken "from further than I set"
        // could not be checked against a log before this: the log knew what the
        // mod did and never what it had been told to do.
        LOG("Settings ranges: scan %.1f loot %.1f gather %.1f catch %.1f corpse %.1f arm %.1f min %.2f.",
            c.scanRange, c.lootRange, c.gatherRange, c.catchRange, c.corpseRange, c.armRange, c.minRange);
        LOG("Settings switches: auto %d ground %d plants %d crops %d ore %d wood %d furniture %d dyes %d containers %d unknown %d "
            "corpses %d bodies %d veins %d arm %d owned %d quest %d nosell %d questgear %d pet %d stoppet %d stoppetbodies %d "
            "petstore %d minvalue %d minhealth %d carriedgear %d spareliving %d safeprizes %d.",
            c.enabled, c.pickUpItems, c.gatherPlants, c.gatherCrops, c.gatherOre, c.gatherWood, c.lootFurniture,
            c.lootDyes, c.lootContainers, c.gatherUnknown, c.lootCorpses, c.searchBodies, c.gatherVeins, c.autoArm,
            c.lootOwned, c.skipQuestItems, c.skipNoSell, c.skipQuestGear, c.petFilter, c.stopPetLooting, c.stopPetBodies,
            c.petLootToStorage, c.minValueCopper, c.minFoodHealth, c.skipCarriedGear, c.spareLiving, c.lootSafePrizes);
        // RevOGUwU, issue #82, 20 September 2026: two logs of a menu that
        // would not take a click, and neither could be read, because the
        // startup said which ranges and switches were set and never which key
        // opens the menu. A rebound MenuKey and a key the mod never sees look
        // identical without this. KeyName hands back one shared static buffer
        // for anything outside its switch, so each name is copied before the
        // next call overwrites it.
        char km[64], kw[64], kt[64], kb[64], ko[64];
        snprintf(km, sizeof km, "%s", KeyName(c.menuKey));
        snprintf(kw, sizeof kw, "%s", KeyName(c.keyWatch));
        snprintf(kt, sizeof kt, "%s", KeyName(c.keyToggle));
        snprintf(kb, sizeof kb, "%s", KeyName(c.keyBurst));
        snprintf(ko, sizeof ko, "%s", KeyName(c.keyOwned));
        LOG("Settings keys: menu %s, watch %s, on and off %s, loot once %s, take owned %s.%s",
            km, kw, kt, kb, ko, c.padMenu ? " A pad chord opens the menu as well." : "");
    }

    // The whole config as ini text: the live file, a preset and a backup are
    // all this same thing.
    static std::string Serialize(const Config& c)
    {
        std::string s;
        char b[512];
        s += "; Master Looter settings. Edited live from the in-game menu (Insert by default);\n";
        s += "; hand edits are picked up within a second while the game runs.\n";
        s += "[MasterLooter]\n";
        snprintf(b, sizeof b, "Enabled=%d\nMenuKey=%d\nShowHud=%d\nNotifyBagFull=%d\nKeyToggle=%d\nKeyBurst=%d\nKeyWatch=%d\n",
                 c.enabled, c.menuKey, c.showHud, c.notifyBagFull, c.keyToggle, c.keyBurst, c.keyWatch); s += b;
        snprintf(b, sizeof b, "NotifyAutoStore=%d\nPetLootToStorage=%d\n", c.notifyAutoStore, c.petLootToStorage); s += b;
        snprintf(b, sizeof b, "WrapSwapChain=%d\n", c.wrapSwapChain); s += b;
        snprintf(b, sizeof b, "HookDX12=%d\n", c.hookDX12); s += b;
        snprintf(b, sizeof b, "EnableDred=%d\n", c.enableDred); s += b;
        snprintf(b, sizeof b, "HookXInput=%d\n", c.hookXInput); s += b;
        snprintf(b, sizeof b, "OreBonus=%d\n", c.oreBonus); s += b;
        snprintf(b, sizeof b, "Language=%s\n", c.language.c_str()); s += b;
        snprintf(b, sizeof b, "KeyOwned=%d\nPadOwned=%u\n", c.keyOwned, c.padOwned); s += b;
        snprintf(b, sizeof b, "PadMenu=%u\nPadToggle=%u\nPadBurst=%u\nPadWatch=%u\n",
                 c.padMenu, c.padToggle, c.padBurst, c.padWatch); s += b;
        snprintf(b, sizeof b, "ScansPerSec=%d\nPerScan=%d\nBurstPerKey=%d\nRetryAfterMs=%d\n",
                 c.scansPerSec, c.perScan, c.burstPerKey, c.retryAfterMs); s += b;
        snprintf(b, sizeof b, "LootCorpses=%d\nSearchBodies=%d\nPickUpItems=%d\nGatherPlants=%d\nGatherCrops=%d\nGatherOre=%d\nGatherWood=%d\nGatherUnknown=%d\n",
                 c.lootCorpses, c.searchBodies, c.pickUpItems, c.gatherPlants, c.gatherCrops, c.gatherOre, c.gatherWood, c.gatherUnknown); s += b;
        snprintf(b, sizeof b, "GatherCampFarm=%d\n", c.gatherCampFarm); s += b;
        snprintf(b, sizeof b, "PauseAtHome=%d\n", c.pauseAtHome); s += b;
        snprintf(b, sizeof b, "PauseWhenMounted=%d\n", c.pauseMounted); s += b;
        snprintf(b, sizeof b, "CatchInsects=%d\nCatchFish=%d\nCatchAnimals=%d\nLootContainers=%d\nLootFurniture=%d\nLootDyes=%d\n",
                 c.catchInsects, c.catchFish, c.catchAnimals, c.lootContainers, c.lootFurniture, c.lootDyes); s += b;
        snprintf(b, sizeof b, "ScanRange=%.1f\nLootRange=%.1f\nGatherRange=%.1f\nCatchRange=%.1f\nCorpseRange=%.1f\nMinRange=%.2f\n",
                 c.scanRange, c.lootRange, c.gatherRange, c.catchRange, c.corpseRange, c.minRange); s += b;
        snprintf(b, sizeof b, "LootSafePrizes=%d\n", c.lootSafePrizes); s += b;
        snprintf(b, sizeof b, "AutoArm=%d\nArmRange=%.1f\nArmContainers=%d\nGatherVeins=%d\n", c.autoArm, c.armRange, c.armContainers, c.gatherVeins); s += b;
        snprintf(b, sizeof b, "BreakOre=%d\nDrawWells=%d\n", c.breakOre, c.drawWells); s += b;
        snprintf(b, sizeof b, "LootOwned=%d\nSkipQuestItems=%d\nSkipNoSell=%d\nSkipQuestGear=%d\nMinValueCopper=%d\nTakeUnknownItems=%d\nPetFilter=%d\nStopPetLooting=%d\nStopPetBodies=%d\nDebugLog=%d\nConfigVersion=%d\n",
                 c.lootOwned, c.skipQuestItems, c.skipNoSell, c.skipQuestGear, c.minValueCopper, c.takeUnknownItems, c.petFilter, c.stopPetLooting, c.stopPetBodies, c.debugLog, c.configVersion); s += b;
        snprintf(b, sizeof b, "DropRefused=%d\nSpareLivingCreatures=%d\n", c.dropRefused, c.spareLiving); s += b;
        snprintf(b, sizeof b, "DropRefusedChests=%d\n", c.dropRefusedChests); s += b;
        snprintf(b, sizeof b, "HideItemLog=%d\n", c.hideItemLog); s += b;
        snprintf(b, sizeof b, "GroupItemLog=%d\n", c.groupItemLog); s += b;
        snprintf(b, sizeof b, "MinFoodHealth=%d\n", c.minFoodHealth); s += b;
        snprintf(b, sizeof b, "SkipCarriedGear=%d\n", c.skipCarriedGear); s += b;
        if (!c.deleteTestName.empty()) { snprintf(b, sizeof b, "DeleteTestName=%s\n", c.deleteTestName.c_str()); s += b; }
        if (c.breakTest) { snprintf(b, sizeof b, "BreakTest=%d\n", c.breakTest); s += b; }
        if (c.equipStrict) { snprintf(b, sizeof b, "EquipStrict=1\n"); s += b; }
        if (c.dupeProbe)  { snprintf(b, sizeof b, "DupeProbe=1\n"); s += b; }
        if (c.descriptorDump) { snprintf(b, sizeof b, "DescriptorDump=1\n"); s += b; }
        snprintf(b, sizeof b, "LogFolder=%d\n", c.logFolder); s += b;
        s += "\n; class -> 1 loot, 0 skip (classes not listed are looted)\n[Classes]\n";
        for (const auto& kv : c.classRule) { s += kv.first; s += kv.second ? "=1\n" : "=0\n"; }
        s += "\n; class -> copper: items of that class worth less are skipped. Takes the place\n"
             "; of MinValueCopper for that class; a class not listed follows MinValueCopper.\n[ClassFloors]\n";
        for (const auto& kv : c.classFloor) if (kv.second > 0) { s += kv.first; s += '='; s += std::to_string(kv.second); s += '\n'; }
        s += "\n; class -> 2 to 10: what a gather node or ore vein this mod works drops of that\n"
             "; class comes out that many times over, through the game's own drop count. Items\n"
             "; on the ground, bodies and carcasses are never multiplied. A class not listed\n"
             "; drops what the game gives. Read at launch: setting the first one needs a restart.\n[ClassMultipliers]\n";
        for (const auto& kv : c.classMult) if (kv.second >= 2) { s += kv.first; s += '='; s += std::to_string(kv.second); s += '\n'; }
        s += "\n; tag -> 1 always loot, -1 never loot (wins over the class rule)\n[Tags]\n";
        for (const auto& kv : c.tagRule) { s += kv.first; s += kv.second > 0 ? "=1\n" : "=-1\n"; }
        s += "\n; item key -> 1 always loot, -1 never loot (wins over everything)\n[Items]\n";
        for (const auto& kv : c.itemRule) { snprintf(b, sizeof b, "%u=%d\n", kv.first, kv.second); s += b; }
        if (!c.notVeins.empty())
        {
            s += "\n; ore nodes that answered a break with nothing, so the mod gathers them\n"
                 "; instead. Worked out in play and written here so it is not worked out\n"
                 "; again every launch. Delete a line to let the mod try breaking it once more.\n"
                 "; Lines ending in =1 came from a build before 1.6.55, which could judge a real\n"
                 "; vein silent when the game was slow, and are tried once more.\n[NotVeins]\n";
            for (const std::string& n : c.notVeins) { s += n; s += "=2\n"; }
        }
        if (!c.nodeYields.empty())
        {
            s += "\n; what a gather node turned out to hold, learned from what fell out of it.\n"
                 "; The node table names a yield for 131 of its prefabs and the item rules can\n"
                 "; only reach a node that has one, so the rest are filled in here as they are\n"
                 "; met. Delete a line to have the mod work that one out again.\n[NodeYields]\n";
            for (const auto& kv : c.nodeYields) { s += kv.first; s += "="; s += kv.second; s += "\n"; }
        }
        return s;
    }

    static bool WriteText(const std::wstring& path, const std::string& text)
    {
        FILE* f = _wfopen(path.c_str(), L"wb");
        if (!f) { LOG_ERR("Could not write %ls", path.c_str()); return false; }
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
        return true;
    }

    void Save()
    {
        g_dirty = false;
        const std::string text = Serialize(g_cfg);
        ReportChanges(text, "");
        if (!g_claimed) return;
        if (WriteText(Path(), text)) g_knownTime = FileTime();
        const std::wstring copy = CopyPath();
        if (!copy.empty()) WriteText(copy, text);
    }

    // --------------------------------------------------------- presets ----
    // A preset is the whole config written to MasterLooter.presets\<name>.ini,
    // so swapping between "everything" and "ore run" is two clicks, and so a
    // set of rules survives anything that happens to the live file.

    static std::wstring PresetDir() { return InData(L"presets", L"MasterLooter.presets"); }

    // Preset names become file names, so only what is safe in one is kept.
    std::string CleanPresetName(const char* raw)
    {
        std::string out;
        for (const char* p = raw ? raw : ""; *p && out.size() < 40; ++p)
        {
            const unsigned char ch = static_cast<unsigned char>(*p);
            if (isalnum(ch) || ch == ' ' || ch == '-' || ch == '_') out += static_cast<char>(ch);
        }
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }

    static std::wstring PresetPath(const std::string& name)
    {
        std::wstring w(name.begin(), name.end());
        return PresetDir() + L"\\" + w + L".ini";
    }

    int ListPresets(std::string* out, int max)
    {
        WIN32_FIND_DATAW fd;
        const std::wstring pat = PresetDir() + L"\\*.ini";
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        int n = 0;
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring w = fd.cFileName;
            if (w.size() > 4) w.resize(w.size() - 4);   // drop .ini
            std::string name;
            for (wchar_t c : w) name += (c < 128) ? static_cast<char>(c) : '?';
            if (n < max) out[n++] = name;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::sort(out, out + n);
        return n;
    }

    bool PresetExists(const char* rawName)
    {
        const std::string name = CleanPresetName(rawName);
        if (name.empty()) return false;
        return GetFileAttributesW(PresetPath(name).c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    bool SavePreset(const char* rawName)
    {
        const std::string name = CleanPresetName(rawName);
        if (name.empty()) { LOG_ERR("A preset needs a name of letters, digits, spaces, dashes or underscores."); return false; }
        CreateDirectoryW(PresetDir().c_str(), nullptr);
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (!WriteText(PresetPath(name), Serialize(g_cfg))) return false;
        LOG("Preset \"%s\" saved.", name.c_str());
        return true;
    }

    // Everything a preset holds replaces what is loaded, rules included, and
    // the live file is rewritten from it so the swap survives a restart.
    bool LoadPreset(const char* rawName)
    {
        const std::string name = CleanPresetName(rawName);
        if (name.empty()) return false;
        std::string text;
        if (!ReadWhole(PresetPath(name), text)) { LOG_ERR("Preset \"%s\" could not be read.", name.c_str()); return false; }
        Config c;
        c.configVersion = 1;
        g_sawGatherStoneOff = false;
        g_sawLootDyes = false;
        ParseInto(text, c);
        // A preset and a backup are saved files like any other and get the
        // same corrections. Without this, loading one written before a
        // migration put back exactly what that migration had taken out, and
        // wrote its old version number to the ini along with it.
        Migrate(c, text, true);
        Clamp(c);
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            // What the mod worked out about the world survives a preset swap.
            // A preset is a set of preferences; which ore nodes refuse to break
            // is a fact about the game, and a preset saved before any of it was
            // learned would otherwise throw it away and make the player pay the
            // wasted breaks again.
            for (const std::string& n : g_cfg.notVeins) c.notVeins.insert(n);
            for (const auto& kv : g_cfg.nodeYields) c.nodeYields.insert(kv);
            g_cfg = c;
            ++g_generation;
        }
        MarkDirty();
        LOG("Preset \"%s\" loaded: %d class rules, %d class floors, %d class multipliers, %d tag rules, %d item rules.", name.c_str(),
            static_cast<int>(c.classRule.size()), static_cast<int>(c.classFloor.size()), static_cast<int>(c.classMult.size()), static_cast<int>(c.tagRule.size()), static_cast<int>(c.itemRule.size()));
        return true;
    }

    bool DeletePreset(const char* rawName)
    {
        const std::string name = CleanPresetName(rawName);
        if (name.empty()) return false;
        if (!DeleteFileW(PresetPath(name).c_str())) return false;
        LOG("Preset \"%s\" deleted.", name.c_str());
        return true;
    }

    // ---------------------------------------------------------- backup ----
    static bool ReadWhole(const std::wstring& path, std::string& out)
    {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) return false;
        char buf[4096]; size_t got;
        while ((got = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, got);
        fclose(f);
        return !out.empty();
    }

    bool RestoreBackup(const char* stamp)
    {
        if (!stamp || !*stamp) return false;
        std::string text;
        if (!ReadWhole(BackupPath(stamp), text)) { LOG_ERR("Backup %s could not be read.", BackupLabel(stamp).c_str()); return false; }
        Config c;
        c.configVersion = 1;
        g_sawGatherStoneOff = false;
        g_sawLootDyes = false;
        ParseInto(text, c);
        // A preset and a backup are saved files like any other and get the
        // same corrections. Without this, loading one written before a
        // migration put back exactly what that migration had taken out, and
        // wrote its old version number to the ini along with it.
        Migrate(c, text, true);
        Clamp(c);
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            // Learned facts about the world survive a restore, as they do a
            // preset load: a backup older than them would make the player pay
            // the wasted breaks and blind gathers again.
            for (const std::string& n : g_cfg.notVeins) c.notVeins.insert(n);
            for (const auto& kv : g_cfg.nodeYields) c.nodeYields.insert(kv);
            g_cfg = c;
            ++g_generation;
        }
        MarkDirty();
        LOG("Settings restored from the backup of %s.", BackupLabel(stamp).c_str());
        return true;
    }

    // Every .ini in the old bin64 folder, copied across the first time the new
    // folder is needed and never again. The old folder is left where it is: it
    // holds the player's own files, and deleting them is not this plugin's call.
    // Once only, because a preset deleted in the menu or a backup pruned past
    // the twelfth would otherwise be copied back from it at every launch.
    static void CopyOldFolder(const wchar_t* oldName, const std::wstring& to, const char* what)
    {
        const std::wstring from = Paths::File(oldName);
        if (to == from) return;
        if (GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES) return;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((from + L"\\*.ini").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        CreateDirectoryW(to.c_str(), nullptr);
        int n = 0;
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (CopyFileW((from + L"\\" + fd.cFileName).c_str(), (to + L"\\" + fd.cFileName).c_str(), TRUE)) ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (n) LOG("Copied %d %s from %ls to %ls. The old folder is no longer used and can be deleted.", n, what, from.c_str(), to.c_str());
    }

    void Claim()
    {
        g_claimed = true;
        CopyOldFolder(L"MasterLooter.backups", BackupDir(), "backups");
        CopyOldFolder(L"MasterLooter.presets", PresetDir(), "presets");
        // A blank ini was read as missing, so it is written back the same way.
        // Left blank, the copy refresh below wrote it over the AppData copy.
        if (FileTime() == 0 || g_fromCopy)
        {
            Save();
            if (g_fromCopy)
                LOG("MasterLooter.ini was missing from bin64, so it was written back from %ls. A mod manager that removes or "
                    "reinstalls the plugin can take every file named after it. To start from defaults instead, delete that "
                    "copy as well as MasterLooter.ini.", CopyPath().c_str());
            else
                LOG("Wrote default settings to %ls", Path().c_str());
            return;
        }
        // The copy follows the ini as it is now, not only as the game last saved
        // it: an edit made with the game closed, by hand or in INI Master, is
        // what a restore should bring back.
        RefreshCopy();
        // Before this session can write anything, keep the file as it was. A
        // version that changes a default, or an afternoon of fiddling, is then
        // one button away from being undone.
        std::string text;
        if (!ReadFile(text)) return;
        // Only when something changed since the newest backup. Every launch
        // used to write one and only twelve are kept, so once an ini had been
        // reset, by a mod manager reinstalling or an old build being put back,
        // twelve launches later every backup was a copy of the defaults and the
        // settings from before were gone. On 18 September 2026 all twelve on
        // this machine were the same file, written that morning.
        std::string newest, last;
        if (NewestBackup(newest, last) && last == text)
        {
            LOG("Settings unchanged since the backup of %s, so no new one was written.", BackupLabel(newest.c_str()).c_str());
            return;
        }
        if (BackupText(StampNow(""), text))
        {
            PruneBackups();
            LOG("Settings backed up as %s before this session touched them.", BackupLabel(StampNow("").c_str()).c_str());
        }
    }

    void MarkDirty() { g_dirty = true; g_dirtyAt = GetTickCount64(); }

    void Poll()
    {
        const ULONGLONG now = GetTickCount64();
        if (g_dirty && now - g_dirtyAt > 600) { std::lock_guard<std::recursive_mutex> lk(g_mutex); Save(); }
        if (now - g_lastCheck > 1000)
        {
            g_lastCheck = now;
            const ULONGLONG t = FileTime();
            if (t != 0 && t != g_knownTime && !g_dirty)
            {
                // A tool that rewrites the ini truncates it first, and a poll
                // that lands in that moment reads an empty file. Loading it
                // made every setting the default, ran every migration as if
                // the file were from the first version, and the save that
                // followed wrote those defaults over the player's rules. Wait
                // for the writer instead: the time is left unknown, so the
                // next poll looks again.
                std::string text;
                if (!ReadFile(text) || text.find_first_not_of(" \t\r\n") == std::string::npos) return;
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                Load();
                LOG("MasterLooter.ini changed on disk; reloaded.");
            }
        }
    }

    const char* KeyName(int vk)
    {
        static char name[64];
        switch (vk)
        {
        case 0:         return "not set";   // the same words the pad rows use
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_HOME:   return "Home";
        case VK_END:    return "End";
        case VK_PRIOR:  return "Page Up";
        case VK_NEXT:   return "Page Down";
        case VK_PAUSE:  return "Pause";
        case VK_SCROLL: return "Scroll Lock";
        case VK_MBUTTON: return "Mouse 3";
        case VK_XBUTTON1: return "Mouse 4";
        case VK_XBUTTON2: return "Mouse 5";
        default: break;
        }
        if (vk >= VK_F1 && vk <= VK_F24) { snprintf(name, sizeof name, "F%d", vk - VK_F1 + 1); return name; }
        UINT sc = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
        if (sc && GetKeyNameTextA(static_cast<LONG>(sc << 16), name, sizeof name) > 0) return name;
        snprintf(name, sizeof name, "key 0x%02X", vk);
        return name;
    }
}
