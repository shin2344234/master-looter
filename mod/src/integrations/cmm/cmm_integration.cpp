// CMM (Crimson Mod Menu) integration for Master Looter — implementation.
//
// Runtime detection of CrimsonModMenu.asi via GetModuleHandleW determines
// whether the integration activates. When the host module is absent,
// Initialize() logs and returns; the built-in ImGui menu remains the only UI.
//
// When present, the mod registers with CMM using the API table obtained from
// CrimsonModMenu_GetApi. Settings are read live from ml::Settings::Get()
// and written back through it.
//
// Persistence: on_save_config calls Settings::MarkDirty() so the existing
// debounced save writes MasterLooter.ini. CMM host persistence is not used.
//
// CMM SDK headers (MIT License, Copyright (c) 2026 dofo7777, Daebak, Ahplla,
// Ratrider — see licenses/CrimsonModMenu-LICENSE.txt and THIRD_PARTY_NOTICES.md)
// are included from ../../../include/ via the CMakeLists.txt include path.

#include "cmm_integration.h"

#include <Windows.h>
#include <cstring>
#include <string>
#include <vector>

// CMM SDK headers, included via the path set in CMakeLists.txt.
#include <crimson_mod_menu_api.h>
#include <crimson_mod_menu.hpp>

#include "../../core/settings.h"
#include "../../core/text.h"
#include "../../core/log.h"
#include "../../core/itemdb.h"
#include "../../version.h"

namespace ml::CmmIntegration
{

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    static crimson::v1::ModHostSession g_session;
    static bool                  g_attempted  = false;

    static constexpr const char* kModId   = "MasterLooter";
    static constexpr const char* kModName = "Master Looter";
    static constexpr const char* kAuthor  = "Seth";

    bool IsConnected()
    {
        return g_session.IsRegistered();
    }

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    struct TabBuild {
        std::vector<CrimsonModSettingItem> items;
        std::vector<CrimsonModSection>     sections;
        std::vector<std::string>           strings;
    };

    static TabBuild& Build()
    {
        static thread_local TabBuild b;
        b.items.clear();
        b.sections.clear();
        b.strings.clear();
        return b;
    }

    static const char* Keep(const char* s)
    {
        auto& b = Build();
        b.strings.emplace_back(s ? s : "");
        return b.strings.back().c_str();
    }

    static void AddToggle(std::vector<CrimsonModSettingItem>& items,
                          const char* key, const char* title_en,
                          bool current, bool defVal, const char* desc_en = nullptr,
                          bool requiresRestart = false)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_TOGGLE;
        it.default_value = crimson::Value(defVal);
        it.current_value = crimson::Value(current);
        if (requiresRestart) it.requires_restart = 1;
        items.push_back(it);
    }

    static void AddIntSlider(std::vector<CrimsonModSettingItem>& items,
                             const char* key, const char* title_en,
                             int current, int defVal, int minV, int maxV, int step = 1,
                             const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_SLIDER;
        it.default_value = crimson::Value(defVal);
        it.current_value = crimson::Value(current);
        it.constraints.min_value  = static_cast<float>(minV);
        it.constraints.max_value  = static_cast<float>(maxV);
        it.constraints.step       = static_cast<float>(step);
        it.constraints.is_integer = 1;
        it.constraints.value_format = "%d";
        items.push_back(it);
    }

    static void AddFloatSlider(std::vector<CrimsonModSettingItem>& items,
                               const char* key, const char* title_en,
                               float current, float defVal, float minV, float maxV, float step = 0.5f,
                               const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_SLIDER;
        it.default_value = crimson::Value(defVal);
        it.current_value = crimson::Value(current);
        it.constraints.min_value  = minV;
        it.constraints.max_value  = maxV;
        it.constraints.step       = step;
        it.constraints.is_integer = 0;
        it.constraints.value_format = "%.2f";
        items.push_back(it);
    }

    static void AddNumberInt(std::vector<CrimsonModSettingItem>& items,
                             const char* key, const char* title_en,
                             int current, int defVal, int minV, int maxV,
                             const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_NUMBER;
        it.default_value = crimson::Value(defVal);
        it.current_value = crimson::Value(current);
        it.constraints.min_value  = static_cast<float>(minV);
        it.constraints.max_value  = static_cast<float>(maxV);
        it.constraints.step       = 1.0f;
        it.constraints.is_integer = 1;
        it.constraints.value_format = "%d";
        items.push_back(it);
    }

    static void AddNumberUInt(std::vector<CrimsonModSettingItem>& items,
                              const char* key, const char* title_en,
                              unsigned current, unsigned defVal, unsigned minV, unsigned maxV,
                              const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_NUMBER;
        it.default_value = crimson::Value(static_cast<int>(defVal));
        it.current_value = crimson::Value(static_cast<int>(current));
        it.constraints.min_value  = static_cast<float>(minV);
        it.constraints.max_value  = static_cast<float>(maxV);
        it.constraints.step       = 1.0f;
        it.constraints.is_integer = 1;
        it.constraints.value_format = "%d";
        items.push_back(it);
    }

    static void AddKeyBind(std::vector<CrimsonModSettingItem>& items,
                           const char* key, const char* title_en,
                           int current, int defVal, const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_NUMBER;
        it.default_value = crimson::Value(defVal);
        it.current_value = crimson::Value(current);
        it.constraints.min_value  = 0.0f;
        it.constraints.max_value  = 255.0f;  // VK codes are 0-255
        it.constraints.step       = 1.0f;
        it.constraints.is_integer = 1;
        it.constraints.value_format = "0x%02X";
        items.push_back(it);
    }

    static void AddSection(std::vector<CrimsonModSection>& sections,
                           const char* key, const char* title_en,
                           const CrimsonModSettingItem* items, uint32_t count,
                           bool collapsible = true, bool collapsed = false)
    {
        CrimsonModSection sec{};
        sec.key       = key;
        sec.title     = Keep(TR(title_en));
        sec.items     = items;
        sec.item_count = count;
        sec.collapsible = collapsible ? 1 : 0;
        sec.default_collapsed = collapsed ? 1 : 0;
        sections.push_back(sec);
    }

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    // Built from Text::BuiltIn() at first use. Maps dropdown index <-> language code.
    struct LangEntry {
        std::string code;   // "" for English, "zh-cn", etc.
        std::string name;   // Display name
    };

    static std::vector<LangEntry>& LangEntries()
    {
        static std::vector<LangEntry> entries;
        if (entries.empty())
        {
            // English is always first (empty code)
            entries.push_back({"", "English"});
            int count = 0;
            const Text::Lang* langs = Text::BuiltIn(count);
            for (int i = 0; i < count; ++i)
            {
                if (langs[i].code && langs[i].code[0])
                    entries.push_back({langs[i].code, langs[i].name ? langs[i].name : langs[i].code});
            }
        }
        return entries;
    }

    static int LangCodeToIndex(const std::string& code)
    {
        auto& entries = LangEntries();
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].code == code) return static_cast<int>(i);
        return 0;  // English fallback
    }

    static const char* LangIndexToCode(int index)
    {
        auto& entries = LangEntries();
        if (index >= 0 && static_cast<size_t>(index) < entries.size())
            return entries[static_cast<size_t>(index)].code.c_str();
        return "";
    }

    static void AddLanguageDropdown(std::vector<CrimsonModSettingItem>& items,
                                    const std::string& current)
    {
        auto& entries = LangEntries();
        auto& b = Build();

        // Build options array (must stay alive through the callback)
        static std::vector<const char*> options;
        options.clear();
        for (auto& e : entries)
            options.push_back(e.name.c_str());

        CrimsonModSettingItem it{};
        it.key          = "Language";
        it.title        = Keep(TR("Menu language"));
        it.description  = Keep(TR("Language of the in-game menu.\n游戏内菜单的语言。"));
        it.control_type = CRIMSON_CONTROL_DROPDOWN;
        int idx = LangCodeToIndex(current);
        it.default_value = crimson::Value(0);  // English
        it.current_value = crimson::Value(idx);
        it.constraints.options = options.data();
        it.constraints.option_count = static_cast<uint32_t>(options.size());
        items.push_back(it);
    }

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    // Known item classes from the item database.
    static const char* kClassNames[] = {
        "weapon", "armor", "accessory", "helm", "boots", "gloves",
        "cloak", "mask", "ring", "necklace", "earring", "eyewear",
        "shield", "bag", "currency", "material", "stackable", "quest",
        "important", "unsellable"
    };
    static constexpr int kClassCount = 20;

    // Class groups for nested section organization.
    static const char* kClassGroupWeapons[] = {
        "weapon", "armor", "accessory", "helm", "boots", "gloves"
    };
    static constexpr int kClassGroupWeaponsCount = 6;

    static const char* kClassGroupAppearance[] = {
        "cloak", "mask", "ring", "necklace", "earring", "eyewear"
    };
    static constexpr int kClassGroupAppearanceCount = 6;

    static const char* kClassGroupOther[] = {
        "shield", "bag", "currency", "material", "stackable", "quest",
        "important", "unsellable"
    };
    static constexpr int kClassGroupOtherCount = 8;

    // Common tags with known semantics.
    static const char* kCommonTags[] = {
        "quest", "important", "protected", "always", "never"
    };
    static constexpr int kCommonTagCount = 5;

    // Three-state dropdown options for class/tag loot rules.
    // Index 0 = "Always loot" (map value 1)
    // Index 1 = "Never loot"  (map value 0 for class, -1 for tag)
    // Index 2 = "Default"     (erase from map)
    static const char* kTriStateOptions[] = {
        "Always loot",
        "Never loot",
        "Default"
    };
    static constexpr uint32_t kTriStateOptionCount = 3;

    // ---- Three-state dropdown for class/tag loot rules ----
    static void AddTriStateDropdown(std::vector<CrimsonModSettingItem>& items,
                                    const char* key, const char* title_en,
                                    int currentIndex, const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_DROPDOWN;
        it.default_value  = crimson::Value(2);  // Default
        it.current_value  = crimson::Value(currentIndex);
        it.constraints.options = kTriStateOptions;
        it.constraints.option_count = kTriStateOptionCount;
        items.push_back(it);
    }

    // ---- Multiline text editor for custom rules ----
    static void AddMultilineText(std::vector<CrimsonModSettingItem>& items,
                                 const char* key, const char* title_en,
                                 const std::string& currentText, const char* desc_en = nullptr)
    {
        CrimsonModSettingItem it{};
        it.key          = key;
        it.title        = Keep(TR(title_en));
        it.description  = desc_en ? Keep(TR(desc_en)) : nullptr;
        it.control_type = CRIMSON_CONTROL_MULTILINE_TEXT;
        it.default_value  = crimson::Value("");
        it.current_value  = crimson::Value(Keep(currentText.c_str()));
        it.constraints.max_length = 65536;
        items.push_back(it);
    }


    // Convert map<string,int> to "key=value\n" lines.
    static std::string SerializeStringIntMap(const std::map<std::string, int>& m)
    {
        std::string result;
        for (const auto& pair : m)
        {
            result += pair.first;
            result += '=';
            result += std::to_string(pair.second);
            result += '\n';
        }
        return result;
    }

    // Convert map<uint32_t,int> to "key=value\n" lines.
    static std::string SerializeUintIntMap(const std::map<uint32_t, int>& m)
    {
        std::string result;
        for (const auto& pair : m)
        {
            result += std::to_string(pair.first);
            result += '=';
            result += std::to_string(pair.second);
            result += '\n';
        }
        return result;
    }

    // Parse "key=value\n" lines into map<string,int>.
    static void ParseStringIntMap(const char* text, std::map<std::string, int>& out)
    {
        out.clear();
        if (!text) return;
        std::string s(text);
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t nl = s.find('\n', pos);
            if (nl == std::string::npos) nl = s.size();
            std::string line = s.substr(pos, nl - pos);
            // Trim trailing \r for CRLF files
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t eq = line.find('=');
            if (eq != std::string::npos && eq > 0)
            {
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                // Trim whitespace from key and value
                size_t ks = k.find_first_not_of(" \t");
                size_t ke = k.find_last_not_of(" \t");
                size_t vs = v.find_first_not_of(" \t");
                size_t ve = v.find_last_not_of(" \t");
                if (ks != std::string::npos && vs != std::string::npos)
                {
                    k = k.substr(ks, ke - ks + 1);
                    v = v.substr(vs, ve - vs + 1);
                    try {
                        out[k] = std::stoi(v);
                    } catch (...) {}
                }
            }
            pos = nl + 1;
        }
    }

    // Parse "key=value\n" lines into map<uint32_t,int>.
    static void ParseUintIntMap(const char* text, std::map<uint32_t, int>& out)
    {
        out.clear();
        if (!text) return;
        std::string s(text);
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t nl = s.find('\n', pos);
            if (nl == std::string::npos) nl = s.size();
            std::string line = s.substr(pos, nl - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t eq = line.find('=');
            if (eq != std::string::npos && eq > 0)
            {
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                size_t ks = k.find_first_not_of(" \t");
                size_t ke = k.find_last_not_of(" \t");
                size_t vs = v.find_first_not_of(" \t");
                size_t ve = v.find_last_not_of(" \t");
                if (ks != std::string::npos && vs != std::string::npos)
                {
                    k = k.substr(ks, ke - ks + 1);
                    v = v.substr(vs, ve - vs + 1);
                    try {
                        uint32_t key = static_cast<uint32_t>(std::stoul(k));
                        out[key] = std::stoi(v);
                    } catch (...) {}
                }
            }
            pos = nl + 1;
        }
    }


    // Get dropdown index for a classRule entry.
    // Map value 1 -> index 0 (Always), 0 -> index 1 (Never), absent -> index 2 (Default)
    static int ClassRuleToIndex(const Config& cfg, const char* className)
    {
        auto it = cfg.classRule.find(className);
        if (it == cfg.classRule.end()) return 2;           // Default
        return it->second == 1 ? 0 : 1;                     // Always : Never
    }

    // Get dropdown index for a tagRule entry.
    // Map value 1 -> index 0 (Always), -1 -> index 1 (Never), absent -> index 2 (Default)
    static int TagRuleToIndex(const Config& cfg, const char* tagName)
    {
        auto it = cfg.tagRule.find(tagName);
        if (it == cfg.tagRule.end()) return 2;             // Default
        return it->second == 1 ? 0 : 1;                     // Always : Never
    }

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    static constexpr const char* kTabGeneral   = "general";
    static constexpr const char* kTabKeys      = "keys";
    static constexpr const char* kTabLoot      = "loot";
    static constexpr const char* kTabGathering = "gathering";
    static constexpr const char* kTabFilters   = "filters";
    static constexpr const char* kTabPets      = "pets";
    static constexpr const char* kTabClasses   = "classes";
    static constexpr const char* kTabTagsItems = "tags_items";
    static constexpr const char* kTabAdvanced  = "advanced";

    static constexpr int kTabCount = 9;

    // ------------------------------------------------------------------
    // ------------------------------------------------------------------

    static int GetModInfo(const char* lang_code, CrimsonModInfo* out_info, void* user_data)
    {
        if (!out_info) return 0;
        out_info->mod_name        = kModName;
        out_info->mod_description = TR("Automatic looting, gathering and hunting for Crimson Desert.");
        return 1;
    }

    static int GetTabs(const char* lang_code, CrimsonModTabList* out_tabs, void* user_data)
    {
        if (!out_tabs) return 0;
        static CrimsonModTabDescriptor tabs[kTabCount];
        tabs[0] = { kTabGeneral,   TR("General") };
        tabs[1] = { kTabKeys,      TR("Keys") };
        tabs[2] = { kTabLoot,      TR("Loot") };
        tabs[3] = { kTabGathering, TR("Gathering") };
        tabs[4] = { kTabFilters,   TR("Filters") };
        tabs[5] = { kTabPets,      TR("Pets") };
        tabs[6] = { kTabClasses,   TR("Classes") };
        tabs[7] = { kTabTagsItems, TR("Tags & Items") };
        tabs[8] = { kTabAdvanced,  TR("Advanced") };
        out_tabs->tabs      = tabs;
        out_tabs->tab_count = kTabCount;
        return 1;
    }

    static int GetTabContent(const char* tab_key, const char* lang_code,
                             CrimsonModTabContent* out_content, void* user_data)
    {
        if (!out_content || !tab_key) return 0;

        const Config cfg = Settings::Snapshot();
        auto& b = Build();

        if (std::strcmp(tab_key, kTabGeneral) == 0)
        {
            const size_t masterBase = b.items.size();
            AddToggle(b.items, "Enabled",       "Enable Master Looter",    cfg.enabled,       true);
            AddToggle(b.items, "ShowHud",       "Show HUD notices",        cfg.showHud,       true);
            AddToggle(b.items, "NotifyBagFull", "Notify when bag is full", cfg.notifyBagFull, true);
            AddToggle(b.items, "NotifyAutoStore","Notify on auto-store",   cfg.notifyAutoStore, true);
            AddSection(b.sections, "master", "General", b.items.data() + masterBase,
                       static_cast<uint32_t>(b.items.size() - masterBase), false);

            const size_t logBase = b.items.size();
            AddToggle(b.items, "HideItemLog",  "Hide pickup lines",  cfg.hideItemLog,  false);
            AddToggle(b.items, "GroupItemLog", "Group pickup lines", cfg.groupItemLog, false);
            AddSection(b.sections, "itemlog", "Item Log", b.items.data() + logBase,
                       static_cast<uint32_t>(b.items.size() - logBase), true, true);

            const size_t langBase = b.items.size();
            AddLanguageDropdown(b.items, cfg.language);
            AddSection(b.sections, "language", "Language", b.items.data() + langBase,
                       static_cast<uint32_t>(b.items.size() - langBase), true, true);

            const size_t paceBase = b.items.size();
            AddIntSlider(b.items, "ScansPerSec",  "Scans per second",       cfg.scansPerSec,  5,    1, 30, 1);
            AddIntSlider(b.items, "PerScan",      "Objects per scan (0=all)", cfg.perScan,     0,    0, 64, 1);
            AddIntSlider(b.items, "BurstPerKey",  "Objects per burst (0=all)", cfg.burstPerKey, 0,   0, 64, 1);
            AddIntSlider(b.items, "RetryAfterMs", "Retry delay (ms)",       cfg.retryAfterMs, 6000, 500, 60000, 500);
            AddSection(b.sections, "pace", "Pace", b.items.data() + paceBase,
                       static_cast<uint32_t>(b.items.size() - paceBase), true);
        }
        else if (std::strcmp(tab_key, kTabKeys) == 0)
        {
            const size_t kbBase = b.items.size();
            AddKeyBind(b.items, "MenuKey",   "Menu key (VK)",        cfg.menuKey,   0x2D,
                       "Virtual-key code. Default 0x2D (Insert).\n虚拟键码。默认 0x2D（Insert）。");
            AddKeyBind(b.items, "KeyToggle", "Toggle auto-loot (VK)", cfg.keyToggle, 0x79,
                       "Default 0x79 (F10). 0 = unbound.\n默认 0x79（F10）。0 = 未绑定。");
            AddKeyBind(b.items, "KeyBurst",  "Burst loot (VK)",       cfg.keyBurst,  0x7A,
                       "Default 0x7A (F11). 0 = unbound.\n默认 0x7A（F11）。0 = 未绑定。");
            AddKeyBind(b.items, "KeyWatch",  "Watch mode (VK)",       cfg.keyWatch,  0x24,
                       "Default 0x24 (Home). 0 = unbound.\n默认 0x24（Home）。0 = 未绑定。");
            AddKeyBind(b.items, "KeyOwned",  "Take-owned toggle (VK)", cfg.keyOwned, 0,
                       "Default 0 (unbound).\n默认 0（未绑定）。");
            AddSection(b.sections, "keyboard", "Keyboard", b.items.data() + kbBase,
                       static_cast<uint32_t>(b.items.size() - kbBase), false);

            const size_t padBase = b.items.size();
            AddToggle(b.items, "HookXInput", "Hook controller", cfg.hookXInput, true,
                      "Enables pad shortcuts and menu pad control. Requires restart.\n启用手柄快捷键和菜单手柄控制。需要重启。",
                      true);
            AddNumberUInt(b.items, "PadMenu",   "Pad: Menu (mask)",   cfg.padMenu,   0, 0, 65535,
                          "XInput button mask. 0 = unbound.\nXInput 按钮掩码。0 = 未绑定。");
            AddNumberUInt(b.items, "PadToggle", "Pad: Toggle (mask)", cfg.padToggle, 0, 0, 65535,
                          "XInput button mask. 0 = unbound.\nXInput 按钮掩码。0 = 未绑定。");
            AddNumberUInt(b.items, "PadBurst",  "Pad: Burst (mask)",  cfg.padBurst,  0, 0, 65535,
                          "XInput button mask. 0 = unbound.\nXInput 按钮掩码。0 = 未绑定。");
            AddNumberUInt(b.items, "PadWatch",  "Pad: Watch (mask)",  cfg.padWatch,  0, 0, 65535,
                          "XInput button mask. 0 = unbound.\nXInput 按钮掩码。0 = 未绑定。");
            AddNumberUInt(b.items, "PadOwned",  "Pad: Owned (mask)",  cfg.padOwned,  0, 0, 65535,
                          "XInput button mask. 0 = unbound.\nXInput 按钮掩码。0 = 未绑定。");
            AddSection(b.sections, "controller", "Controller", b.items.data() + padBase,
                       static_cast<uint32_t>(b.items.size() - padBase), true);
        }
        else if (std::strcmp(tab_key, kTabLoot) == 0)
        {
            const size_t bodiesBase = b.items.size();
            AddToggle(b.items, "PickUpItems",    "Pick up items",     cfg.pickUpItems,    true);
            AddToggle(b.items, "LootCorpses",    "Loot corpses",      cfg.lootCorpses,    true);
            AddToggle(b.items, "SearchBodies",   "Search bodies",     cfg.searchBodies,   true);
            AddToggle(b.items, "LootContainers", "Loot containers",   cfg.lootContainers, false);
            AddToggle(b.items, "LootSafePrizes", "Loot safe prizes",  cfg.lootSafePrizes, false);
            AddToggle(b.items, "LootFurniture",  "Loot furniture",    cfg.lootFurniture,  false);
            AddToggle(b.items, "LootDyes",       "Loot dyes",         cfg.lootDyes,       false);
            AddSection(b.sections, "bodies", "Bodies & Items", b.items.data() + bodiesBase,
                       static_cast<uint32_t>(b.items.size() - bodiesBase), true);

            const size_t gatherBase = b.items.size();
            AddToggle(b.items, "GatherPlants",   "Gather plants",      cfg.gatherPlants,   true);
            AddToggle(b.items, "GatherCrops",    "Gather crops",       cfg.gatherCrops,    true);
            AddToggle(b.items, "GatherCampFarm", "Gather camp farm",   cfg.gatherCampFarm, true);
            AddToggle(b.items, "GatherOre",      "Gather ore",         cfg.gatherOre,      true);
            AddToggle(b.items, "GatherWood",     "Gather wood",        cfg.gatherWood,     true);
            AddToggle(b.items, "GatherUnknown",  "Gather unknown nodes", cfg.gatherUnknown, false);
            AddSection(b.sections, "gather", "Gathering", b.items.data() + gatherBase,
                       static_cast<uint32_t>(b.items.size() - gatherBase), true);

            const size_t catchBase = b.items.size();
            AddToggle(b.items, "CatchInsects", "Catch insects", cfg.catchInsects, true);
            AddToggle(b.items, "CatchFish",    "Catch fish",    cfg.catchFish,    true);
            AddToggle(b.items, "CatchAnimals", "Catch animals", cfg.catchAnimals, true);
            AddSection(b.sections, "catch", "Hunting & Fishing", b.items.data() + catchBase,
                       static_cast<uint32_t>(b.items.size() - catchBase), true);

            const size_t pauseBase = b.items.size();
            AddToggle(b.items, "PauseAtHome",  "Pause at home",   cfg.pauseAtHome,  false);
            AddToggle(b.items, "PauseMounted", "Pause while mounted", cfg.pauseMounted, false);
            AddSection(b.sections, "pause", "Pause Conditions", b.items.data() + pauseBase,
                       static_cast<uint32_t>(b.items.size() - pauseBase), true, true);
        }
        else if (std::strcmp(tab_key, kTabGathering) == 0)
        {
            const size_t armBase = b.items.size();
            AddToggle(b.items, "AutoArm",       "Auto-arm nodes",    cfg.autoArm,       true);
            AddFloatSlider(b.items, "ArmRange", "Arming range (m)",  cfg.armRange, 8.0f, 0.0f, 60.0f, 1.0f);
            AddToggle(b.items, "ArmContainers", "Arm containers",    cfg.armContainers, true);
            AddToggle(b.items, "GatherVeins",   "Gather ore veins",  cfg.gatherVeins,   true);
            AddToggle(b.items, "BreakOre",      "Break ore veins",   cfg.breakOre,      true);
            AddToggle(b.items, "DrawWells",     "Draw water from wells", cfg.drawWells, false);
            AddSection(b.sections, "arming", "Node Arming", b.items.data() + armBase,
                       static_cast<uint32_t>(b.items.size() - armBase), true);

            const size_t oreBase = b.items.size();
            AddIntSlider(b.items, "OreBonus", "Extra ore per vein (0-10)",
                         cfg.oreBonus, 0, 0, 10, 1,
                         "Set to what your tool pays by hand, minus one.\n设置为你的工具手动采矿的产量减一。");
            AddSection(b.sections, "ore", "Ore Bonus", b.items.data() + oreBase,
                       static_cast<uint32_t>(b.items.size() - oreBase), true, true);

            const size_t rangeBase = b.items.size();
            AddFloatSlider(b.items, "ScanRange",   "Scan range (m)",   cfg.scanRange,   40.0f,  5.0f, 200.0f, 1.0f);
            AddFloatSlider(b.items, "LootRange",   "Loot range (m)",   cfg.lootRange,   15.0f,  0.0f, 200.0f, 1.0f);
            AddFloatSlider(b.items, "GatherRange", "Gather range (m)", cfg.gatherRange,  6.0f,  0.0f, 200.0f, 1.0f);
            AddFloatSlider(b.items, "CatchRange",  "Catch range (m)",  cfg.catchRange,   8.0f,  0.0f, 200.0f, 1.0f);
            AddFloatSlider(b.items, "CorpseRange", "Corpse range (m)", cfg.corpseRange, 12.0f,  0.0f, 200.0f, 1.0f);
            AddFloatSlider(b.items, "MinRange",    "Dead zone (m)",    cfg.minRange,     0.35f, 0.0f, 5.0f, 0.05f);
            AddSection(b.sections, "ranges", "Ranges", b.items.data() + rangeBase,
                       static_cast<uint32_t>(b.items.size() - rangeBase), true);
        }
        else if (std::strcmp(tab_key, kTabFilters) == 0)
        {
            const size_t safetyBase = b.items.size();
            AddToggle(b.items, "LootOwned",      "Take owned items",       cfg.lootOwned,      false);
            AddToggle(b.items, "SkipQuestItems", "Skip quest items",       cfg.skipQuestItems, true);
            AddToggle(b.items, "SkipNoSell",     "Skip unsellable items",  cfg.skipNoSell,     false);
            AddToggle(b.items, "SkipQuestGear",  "Skip quest gear",        cfg.skipQuestGear,  true);
            AddToggle(b.items, "SpareLiving",    "Spare living creatures", cfg.spareLiving,    true);
            AddToggle(b.items, "SkipCarriedGear","Skip gear already carried", cfg.skipCarriedGear, false);
            AddToggle(b.items, "TakeUnknownItems","Take unnamed items",    cfg.takeUnknownItems, true);
            AddSection(b.sections, "safety", "Safety", b.items.data() + safetyBase,
                       static_cast<uint32_t>(b.items.size() - safetyBase), true);

            const size_t floorBase = b.items.size();
            AddNumberInt(b.items, "MinValueCopper", "Minimum value (copper)", cfg.minValueCopper, 0, 0, 999999,
                         "0 = no value floor.\n0 = 无价值下限。");
            AddNumberInt(b.items, "MinFoodHealth",  "Minimum food health",    cfg.minFoodHealth,  0, 0, 9999,
                         "0 = off.\n0 = 关闭。");
            AddSection(b.sections, "floors", "Value Floors", b.items.data() + floorBase,
                       static_cast<uint32_t>(b.items.size() - floorBase), true, true);

            const size_t dropBase = b.items.size();
            AddToggle(b.items, "DropRefused",      "Drop refused from bodies",  cfg.dropRefused,      false);
            AddToggle(b.items, "DropRefusedChests","Drop refused from chests",  cfg.dropRefusedChests, false);
            AddSection(b.sections, "drop", "Drop Refused", b.items.data() + dropBase,
                       static_cast<uint32_t>(b.items.size() - dropBase), true, true);
        }
        else if (std::strcmp(tab_key, kTabPets) == 0)
        {
            const size_t petBase = b.items.size();
            AddToggle(b.items, "PetFilter",      "Pets follow filters",       cfg.petFilter,      false);
            AddToggle(b.items, "StopPetLooting", "Stop pets picking up items", cfg.stopPetLooting, false);
            AddToggle(b.items, "StopPetBodies",  "Stop pets looting bodies",   cfg.stopPetBodies,  false);
            AddToggle(b.items, "PetLootToStorage","Store pet loot to storage", cfg.petLootToStorage, false);
            AddSection(b.sections, "pets", "Pet & Companion", b.items.data() + petBase,
                       static_cast<uint32_t>(b.items.size() - petBase), false);
        }
        else if (std::strcmp(tab_key, kTabClasses) == 0)
        {
            const size_t weaponsBase = b.items.size();
            for (int i = 0; i < kClassGroupWeaponsCount; ++i)
            {
                const char* cls = kClassGroupWeapons[i];
                std::string key = std::string("ClassRule_") + cls;
                int idx = ClassRuleToIndex(cfg, cls);
                AddTriStateDropdown(b.items, Keep(key.c_str()), cls, idx);
            }
            AddSection(b.sections, "class_loot_weapons", "Loot Rules: Weapons & Armor",
                       b.items.data() + weaponsBase,
                       static_cast<uint32_t>(b.items.size() - weaponsBase), true, false);

            const size_t appearBase = b.items.size();
            for (int i = 0; i < kClassGroupAppearanceCount; ++i)
            {
                const char* cls = kClassGroupAppearance[i];
                std::string key = std::string("ClassRule_") + cls;
                int idx = ClassRuleToIndex(cfg, cls);
                AddTriStateDropdown(b.items, Keep(key.c_str()), cls, idx);
            }
            AddSection(b.sections, "class_loot_appearance", "Loot Rules: Appearance & Jewelry",
                       b.items.data() + appearBase,
                       static_cast<uint32_t>(b.items.size() - appearBase), true, true);

            const size_t otherBase = b.items.size();
            for (int i = 0; i < kClassGroupOtherCount; ++i)
            {
                const char* cls = kClassGroupOther[i];
                std::string key = std::string("ClassRule_") + cls;
                int idx = ClassRuleToIndex(cfg, cls);
                AddTriStateDropdown(b.items, Keep(key.c_str()), cls, idx);
            }
            AddSection(b.sections, "class_loot_other", "Loot Rules: Other",
                       b.items.data() + otherBase,
                       static_cast<uint32_t>(b.items.size() - otherBase), true, true);

            const size_t floorsBase = b.items.size();
            for (int i = 0; i < kClassCount; ++i)
            {
                const char* cls = kClassNames[i];
                std::string key = std::string("ClassFloor_") + cls;
                int floor = 0;
                auto it = cfg.classFloor.find(cls);
                if (it != cfg.classFloor.end()) floor = it->second;
                AddNumberInt(b.items, Keep(key.c_str()), cls, floor, 0, 0, 999999);
            }
            AddSection(b.sections, "class_floors", "Value Floors",
                       b.items.data() + floorsBase,
                       static_cast<uint32_t>(b.items.size() - floorsBase), true, true);

            const size_t multBase = b.items.size();
            for (int i = 0; i < kClassCount; ++i)
            {
                const char* cls = kClassNames[i];
                std::string key = std::string("ClassMult_") + cls;
                int mult = 0;
                auto it = cfg.classMult.find(cls);
                if (it != cfg.classMult.end()) mult = it->second;
                AddIntSlider(b.items, Keep(key.c_str()), cls, mult, 0, 0, 10, 1,
                             "0 = game default. 2-10 = multiplier.\n0 = 游戏默认。2-10 = 倍率。");
            }
            AddSection(b.sections, "class_mult", "Multipliers",
                       b.items.data() + multBase,
                       static_cast<uint32_t>(b.items.size() - multBase), true, true);
        }
        else if (std::strcmp(tab_key, kTabTagsItems) == 0)
        {
            const size_t tagsBase = b.items.size();
            for (int i = 0; i < kCommonTagCount; ++i)
            {
                const char* tag = kCommonTags[i];
                std::string key = std::string("TagRule_") + tag;
                int idx = TagRuleToIndex(cfg, tag);
                AddTriStateDropdown(b.items, Keep(key.c_str()), tag, idx);
            }
            AddSection(b.sections, "tag_common", "Common Tags",
                       b.items.data() + tagsBase,
                       static_cast<uint32_t>(b.items.size() - tagsBase), true, false);

            const size_t customBase = b.items.size();
            {
                // Serialize current tagRule entries that are NOT in the common list
                std::map<std::string, int> customTags;
                for (const auto& pair : cfg.tagRule)
                {
                    bool isCommon = false;
                    for (int i = 0; i < kCommonTagCount; ++i)
                        if (pair.first == kCommonTags[i]) { isCommon = true; break; }
                    if (!isCommon) customTags[pair.first] = pair.second;
                }
                std::string text = SerializeStringIntMap(customTags);
                AddMultilineText(b.items, "CustomTags", "Custom tag rules",
                                 text,
                                 "One rule per line: tag=1 (always) or tag=-1 (never).\n每行一条规则：tag=1（总是）或 tag=-1（从不）。");
            }
            AddSection(b.sections, "tag_custom", "Custom Tags",
                       b.items.data() + customBase,
                       static_cast<uint32_t>(b.items.size() - customBase), true, true);

            const size_t itemsBase = b.items.size();
            {
                std::string text = SerializeUintIntMap(cfg.itemRule);
                AddMultilineText(b.items, "ItemRules", "Item rules",
                                 text,
                                 "One rule per line: item_id=1 (always) or item_id=-1 (never).\n每行一条规则：item_id=1（总是）或 item_id=-1（从不）。");
            }
            AddSection(b.sections, "item_rules", "Item Rules",
                       b.items.data() + itemsBase,
                       static_cast<uint32_t>(b.items.size() - itemsBase), true, true);
        }
        else if (std::strcmp(tab_key, kTabAdvanced) == 0)
        {
            const size_t overlayBase = b.items.size();
            AddToggle(b.items, "WrapSwapChain", "Wrap swapchain",  cfg.wrapSwapChain, true,
                      "Draw overlay under DLSS frame generation. Requires restart.\n在 DLSS 帧生成下绘制覆盖层。需要重启。",
                      true);
            AddToggle(b.items, "HookDX12",      "Install DX12 hooks", cfg.hookDX12,   true,
                      "Off means no menu/overlay. Requires restart.\n关闭则无菜单/覆盖层。需要重启。",
                      true);
            AddToggle(b.items, "EnableDred",    "D3D12 DRED",      cfg.enableDred,   false,
                      "Diagnostic: page-fault reporting on device removal. Requires restart.\n诊断：设备移除时的页错误报告。需要重启。",
                      true);
            AddSection(b.sections, "overlay", "Overlay", b.items.data() + overlayBase,
                       static_cast<uint32_t>(b.items.size() - overlayBase), true, true);

            const size_t diagBase = b.items.size();
            AddToggle(b.items, "DebugLog",       "Verbose debug log",   cfg.debugLog,       false);
            AddToggle(b.items, "LogFolder",      "Logs in bin64\\logs",  cfg.logFolder,      false,
                      "Requires restart.\n需要重启。", true);
            AddToggle(b.items, "EquipStrict",    "Strict worn-gear check", cfg.equipStrict,   false);
            AddToggle(b.items, "DupeProbe",      "Duplication probe",    cfg.dupeProbe,      false);
            AddToggle(b.items, "DescriptorDump", "Dump event descriptors", cfg.descriptorDump, false);
            AddSection(b.sections, "diagnostics", "Diagnostics", b.items.data() + diagBase,
                       static_cast<uint32_t>(b.items.size() - diagBase), true, true);
        }
        else
        {
            return 0;
        }

        out_content->sections      = b.sections.data();
        out_content->section_count = static_cast<uint32_t>(b.sections.size());
        return 1;
    }

    // ---- Write a single setting change back to the live Config ----
    static void ApplyChange(const char* item_key, const CrimsonSettingValue* value)
    {
        if (!item_key || !value) return;

        std::lock_guard<std::recursive_mutex> lock(Settings::Mutex());
        Config& cfg = Settings::Get();

        const char* k = item_key;

#define ML_BOOL(field) \
        if (std::strcmp(k, #field) == 0 && value->type == CRIMSON_VALUE_BOOL) { cfg.field = value->bool_val != 0; Settings::MarkDirty(); return; }
#define ML_INT(field) \
        if (std::strcmp(k, #field) == 0 && value->type == CRIMSON_VALUE_INT)  { cfg.field = value->int_val;          Settings::MarkDirty(); return; }
#define ML_UINT(field) \
        if (std::strcmp(k, #field) == 0 && value->type == CRIMSON_VALUE_INT)  { cfg.field = static_cast<unsigned>(value->int_val); Settings::MarkDirty(); return; }
#define ML_FLOAT(field) \
        if (std::strcmp(k, #field) == 0 && value->type == CRIMSON_VALUE_FLOAT) { cfg.field = value->float_val;        Settings::MarkDirty(); return; }

        // General tab
        ML_BOOL(enabled)
        ML_BOOL(showHud)
        ML_BOOL(notifyBagFull)
        ML_BOOL(notifyAutoStore)
        ML_BOOL(hideItemLog)
        ML_BOOL(groupItemLog)
        ML_INT(scansPerSec)
        ML_INT(perScan)
        ML_INT(burstPerKey)
        ML_INT(retryAfterMs)

        // Language dropdown (INT index -> string code)
        if (std::strcmp(k, "Language") == 0 && value->type == CRIMSON_VALUE_INT)
        {
            cfg.language = LangIndexToCode(value->int_val);
            Settings::MarkDirty();
            return;
        }

        // Keys tab
        ML_INT(menuKey)
        ML_INT(keyToggle)
        ML_INT(keyBurst)
        ML_INT(keyWatch)
        ML_INT(keyOwned)
        ML_BOOL(hookXInput)
        ML_UINT(padMenu)
        ML_UINT(padToggle)
        ML_UINT(padOwned)
        ML_UINT(padBurst)
        ML_UINT(padWatch)

        // Loot tab
        ML_BOOL(pickUpItems)
        ML_BOOL(lootCorpses)
        ML_BOOL(searchBodies)
        ML_BOOL(lootContainers)
        ML_BOOL(lootSafePrizes)
        ML_BOOL(lootFurniture)
        ML_BOOL(lootDyes)
        ML_BOOL(gatherPlants)
        ML_BOOL(gatherCrops)
        ML_BOOL(gatherCampFarm)
        ML_BOOL(gatherOre)
        ML_BOOL(gatherWood)
        ML_BOOL(gatherUnknown)
        ML_BOOL(catchInsects)
        ML_BOOL(catchFish)
        ML_BOOL(catchAnimals)
        ML_BOOL(pauseAtHome)
        ML_BOOL(pauseMounted)

        // Gathering tab
        ML_BOOL(autoArm)
        ML_FLOAT(armRange)
        ML_BOOL(armContainers)
        ML_BOOL(gatherVeins)
        ML_BOOL(breakOre)
        ML_BOOL(drawWells)
        ML_INT(oreBonus)
        ML_FLOAT(scanRange)
        ML_FLOAT(lootRange)
        ML_FLOAT(gatherRange)
        ML_FLOAT(catchRange)
        ML_FLOAT(corpseRange)
        ML_FLOAT(minRange)

        // Filters tab
        ML_BOOL(lootOwned)
        ML_BOOL(skipQuestItems)
        ML_BOOL(skipNoSell)
        ML_BOOL(skipQuestGear)
        ML_BOOL(spareLiving)
        ML_BOOL(skipCarriedGear)
        ML_BOOL(takeUnknownItems)
        ML_INT(minValueCopper)
        ML_INT(minFoodHealth)
        ML_BOOL(dropRefused)
        ML_BOOL(dropRefusedChests)

        // Pets tab
        ML_BOOL(petFilter)
        ML_BOOL(stopPetLooting)
        ML_BOOL(stopPetBodies)
        ML_BOOL(petLootToStorage)

        // Advanced tab
        ML_BOOL(wrapSwapChain)
        ML_BOOL(hookDX12)
        ML_BOOL(enableDred)
        ML_BOOL(debugLog)
        ML_BOOL(logFolder)
        ML_BOOL(equipStrict)
        ML_BOOL(dupeProbe)
        ML_BOOL(descriptorDump)


        // ClassRule_<classname>: three-state dropdown (INT index)
        // Index 0 = Always loot (map value 1), 1 = Never loot (map value 0), 2 = Default (erase)
        if (strncmp(k, "ClassRule_", 10) == 0 && value->type == CRIMSON_VALUE_INT)
        {
            const char* className = k + 10;
            int idx = value->int_val;
            if (idx == 0)      cfg.classRule[className] = 1;   // Always loot
            else if (idx == 1) cfg.classRule[className] = 0;   // Never loot
            else               cfg.classRule.erase(className);  // Default (absent)
            Settings::MarkDirty();
            return;
        }

        // ClassFloor_<classname>: number input (INT), 0 = no floor (erase)
        if (strncmp(k, "ClassFloor_", 11) == 0 && value->type == CRIMSON_VALUE_INT)
        {
            const char* className = k + 11;
            int floor = value->int_val;
            if (floor > 0) cfg.classFloor[className] = floor;
            else           cfg.classFloor.erase(className);
            Settings::MarkDirty();
            return;
        }

        // ClassMult_<classname>: slider (INT), 0-1 = default (erase), 2-10 = multiplier
        if (strncmp(k, "ClassMult_", 10) == 0 && value->type == CRIMSON_VALUE_INT)
        {
            const char* className = k + 10;
            int mult = value->int_val;
            if (mult >= 2 && mult <= 10) cfg.classMult[className] = mult;
            else                          cfg.classMult.erase(className);
            Settings::MarkDirty();
            return;
        }


        // TagRule_<tagname>: three-state dropdown (INT index)
        // Index 0 = Always loot (map value 1), 1 = Never loot (map value -1), 2 = Default (erase)
        if (strncmp(k, "TagRule_", 8) == 0 && value->type == CRIMSON_VALUE_INT)
        {
            const char* tagName = k + 8;
            int idx = value->int_val;
            if (idx == 0)      cfg.tagRule[tagName] = 1;    // Always loot
            else if (idx == 1) cfg.tagRule[tagName] = -1;   // Never loot
            else               cfg.tagRule.erase(tagName);   // Default (absent)
            Settings::MarkDirty();
            return;
        }

        // CustomTags: multiline text (STRING), "tag=value\n" format
        // Only updates non-common tags; common tags are managed via TagRule_ dropdowns
        if (std::strcmp(k, "CustomTags") == 0 && value->type == CRIMSON_VALUE_STRING)
        {
            std::map<std::string, int> customTags;
            ParseStringIntMap(value->str_val, customTags);
            // Remove old custom (non-common) tags, then add new ones
            for (auto it = cfg.tagRule.begin(); it != cfg.tagRule.end(); )
            {
                bool isCommon = false;
                for (int i = 0; i < kCommonTagCount; ++i)
                    if (it->first == kCommonTags[i]) { isCommon = true; break; }
                if (!isCommon) it = cfg.tagRule.erase(it);
                else ++it;
            }
            for (const auto& pair : customTags)
                cfg.tagRule[pair.first] = pair.second;
            Settings::MarkDirty();
            return;
        }

        // ItemRules: multiline text (STRING), "item_id=value\n" format
        if (std::strcmp(k, "ItemRules") == 0 && value->type == CRIMSON_VALUE_STRING)
        {
            ParseUintIntMap(value->str_val, cfg.itemRule);
            Settings::MarkDirty();
            return;
        }

#undef ML_BOOL
#undef ML_INT
#undef ML_UINT
#undef ML_FLOAT
    }

    static void OnSettingChanged(const char* tab_key, const char* item_key,
                                 const CrimsonSettingValue* new_value, void* user_data)
    {
        ApplyChange(item_key, new_value);
    }

    static void OnResetDefaults(const char* tab_key, void* user_data)
    {
        if (!tab_key) return;

        std::lock_guard<std::recursive_mutex> lock(Settings::Mutex());
        Config& cfg = Settings::Get();
        const Config defaults{};

        if (std::strcmp(tab_key, kTabGeneral) == 0)
        {
            cfg.enabled         = defaults.enabled;
            cfg.showHud         = defaults.showHud;
            cfg.notifyBagFull   = defaults.notifyBagFull;
            cfg.notifyAutoStore = defaults.notifyAutoStore;
            cfg.hideItemLog     = defaults.hideItemLog;
            cfg.groupItemLog    = defaults.groupItemLog;
            cfg.language        = defaults.language;
            cfg.scansPerSec     = defaults.scansPerSec;
            cfg.perScan         = defaults.perScan;
            cfg.burstPerKey     = defaults.burstPerKey;
            cfg.retryAfterMs    = defaults.retryAfterMs;
        }
        else if (std::strcmp(tab_key, kTabKeys) == 0)
        {
            cfg.menuKey    = defaults.menuKey;
            cfg.keyToggle  = defaults.keyToggle;
            cfg.keyBurst   = defaults.keyBurst;
            cfg.keyWatch   = defaults.keyWatch;
            cfg.keyOwned   = defaults.keyOwned;
            cfg.hookXInput = defaults.hookXInput;
            cfg.padMenu    = defaults.padMenu;
            cfg.padToggle  = defaults.padToggle;
            cfg.padOwned   = defaults.padOwned;
            cfg.padBurst   = defaults.padBurst;
            cfg.padWatch   = defaults.padWatch;
        }
        else if (std::strcmp(tab_key, kTabLoot) == 0)
        {
            cfg.pickUpItems    = defaults.pickUpItems;
            cfg.lootCorpses    = defaults.lootCorpses;
            cfg.searchBodies   = defaults.searchBodies;
            cfg.lootContainers = defaults.lootContainers;
            cfg.lootSafePrizes = defaults.lootSafePrizes;
            cfg.lootFurniture  = defaults.lootFurniture;
            cfg.lootDyes       = defaults.lootDyes;
            cfg.gatherPlants   = defaults.gatherPlants;
            cfg.gatherCrops    = defaults.gatherCrops;
            cfg.gatherCampFarm = defaults.gatherCampFarm;
            cfg.gatherOre      = defaults.gatherOre;
            cfg.gatherWood     = defaults.gatherWood;
            cfg.gatherUnknown  = defaults.gatherUnknown;
            cfg.catchInsects   = defaults.catchInsects;
            cfg.catchFish      = defaults.catchFish;
            cfg.catchAnimals   = defaults.catchAnimals;
            cfg.pauseAtHome    = defaults.pauseAtHome;
            cfg.pauseMounted   = defaults.pauseMounted;
        }
        else if (std::strcmp(tab_key, kTabGathering) == 0)
        {
            cfg.autoArm       = defaults.autoArm;
            cfg.armRange      = defaults.armRange;
            cfg.armContainers = defaults.armContainers;
            cfg.gatherVeins   = defaults.gatherVeins;
            cfg.breakOre      = defaults.breakOre;
            cfg.drawWells     = defaults.drawWells;
            cfg.oreBonus      = defaults.oreBonus;
            cfg.scanRange     = defaults.scanRange;
            cfg.lootRange     = defaults.lootRange;
            cfg.gatherRange   = defaults.gatherRange;
            cfg.catchRange    = defaults.catchRange;
            cfg.corpseRange   = defaults.corpseRange;
            cfg.minRange      = defaults.minRange;
        }
        else if (std::strcmp(tab_key, kTabFilters) == 0)
        {
            cfg.lootOwned         = defaults.lootOwned;
            cfg.skipQuestItems    = defaults.skipQuestItems;
            cfg.skipNoSell        = defaults.skipNoSell;
            cfg.skipQuestGear     = defaults.skipQuestGear;
            cfg.spareLiving       = defaults.spareLiving;
            cfg.skipCarriedGear   = defaults.skipCarriedGear;
            cfg.takeUnknownItems  = defaults.takeUnknownItems;
            cfg.minValueCopper    = defaults.minValueCopper;
            cfg.minFoodHealth     = defaults.minFoodHealth;
            cfg.dropRefused       = defaults.dropRefused;
            cfg.dropRefusedChests = defaults.dropRefusedChests;
        }
        else if (std::strcmp(tab_key, kTabPets) == 0)
        {
            cfg.petFilter       = defaults.petFilter;
            cfg.stopPetLooting  = defaults.stopPetLooting;
            cfg.stopPetBodies   = defaults.stopPetBodies;
            cfg.petLootToStorage = defaults.petLootToStorage;
        }
        else if (std::strcmp(tab_key, kTabClasses) == 0)
        {
            cfg.classRule.clear();
            cfg.classFloor.clear();
            cfg.classMult.clear();
        }
        else if (std::strcmp(tab_key, kTabTagsItems) == 0)
        {
            cfg.tagRule.clear();
            cfg.itemRule.clear();
        }
        else if (std::strcmp(tab_key, kTabAdvanced) == 0)
        {
            cfg.wrapSwapChain   = defaults.wrapSwapChain;
            cfg.hookDX12        = defaults.hookDX12;
            cfg.enableDred      = defaults.enableDred;
            cfg.debugLog        = defaults.debugLog;
            cfg.logFolder       = defaults.logFolder;
            cfg.equipStrict     = defaults.equipStrict;
            cfg.dupeProbe       = defaults.dupeProbe;
            cfg.descriptorDump  = defaults.descriptorDump;
        }
        Settings::MarkDirty();
    }

    // ---- Save: mark dirty so the existing debounced save
    // ---- writes MasterLooter.ini. CMM host persistence is not used.
    static void OnSaveConfig(const CrimsonModConfigEntry* entries, uint32_t entry_count, void* user_data)
    {
        if (entries)
        {
            for (uint32_t i = 0; i < entry_count; ++i)
                ApplyChange(entries[i].item_key, &entries[i].value);
        }
        Settings::MarkDirty();
    }

    // ------------------------------------------------------------------
    // Initialize
    // ------------------------------------------------------------------

    void Initialize()
    {
        if (g_attempted) return;
        g_attempted = true;

        if (!GetModuleHandleW(L"CrimsonModMenu.asi"))
        {
            LOG("[cmm] CrimsonModMenu.asi not loaded; running in standalone mode with the built-in ImGui menu.");
            return;
        }

        CrimsonModRegistration reg{};
        reg.abi_version     = CRIMSON_MOD_SETTINGS_ABI_VERSION;
        reg.struct_size     = sizeof(reg);
        reg.mod_id          = kModId;
        reg.fallback_name   = kModName;
        reg.mod_version     = ML_VERSION_FULL;
        reg.mod_author      = kAuthor;
        reg.user_data       = nullptr;
        reg.get_mod_info    = &GetModInfo;
        reg.get_tabs        = &GetTabs;
        reg.get_tab_content = &GetTabContent;
        reg.on_setting_changed = &OnSettingChanged;
        reg.reset_defaults  = &OnResetDefaults;
        reg.on_save_config  = &OnSaveConfig;

        if (g_session.Register(reg))
        {
            LOG_OK("[cmm] Registered with Crimson Mod Menu as \"%s\" v%s by %s. "
                   "Settings are shared with the built-in menu via MasterLooter.ini.",
                   kModName, ML_VERSION_FULL, kAuthor);
        }
        else
        {
            LOG_ERR("[cmm] Crimson Mod Menu registration failed; running in standalone mode.");
        }
    }

    void Shutdown(bool processExiting)
    {
        if (g_session.IsRegistered())
        {
            g_session.Unregister(processExiting);
            LOG("[cmm] Unregistered from Crimson Mod Menu.");
        }
    }

} // namespace ml::CmmIntegration
