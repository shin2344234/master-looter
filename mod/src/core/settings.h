#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <mutex>
#include <string>

namespace ml
{
    struct Config
    {
        // [MasterLooter]
        bool  enabled        = true;   // auto-loot on
        int   menuKey        = 0x2D;   // VK_INSERT
        bool  showHud        = true;   // brief on-screen notice when auto-loot is toggled
        bool  notifyBagFull  = true;   // say so on screen when things stop reaching the bag
        bool  notifyAutoStore = true;  // say on screen what Private Storage Master put away
        // Offer to storage what a pet or a companion loots from a body, as
        // well as what this mod picks up itself. Only what the item rules
        // allow, and only while loot storing is on in Private Storage Master.
        bool  petLootToStorage = false;
        // Wrap the swapchain so the overlay draws under DLSS frame generation.
        // Off falls back to the plain present hook, which costs the overlay only
        // when frame generation is on, and takes this mod off a path other
        // overlay mods also patch. Read once at startup.
        bool  wrapSwapChain  = true;
        // Install the DirectX hooks at all. Off means no menu, no overlay and
        // no ExecuteCommandLists detour, with looting untouched, so a load-order
        // collision can be split into "the render layer" and "everything else"
        // in one run. Added to bisect issue 34: with the wrapper off the game
        // still hung alongside Crimson Route and RenoDX, and loaded with this
        // plugin absent, so the difference had to be in what was left.
        bool  hookDX12       = true;
        // Arm D3D12 DRED (breadcrumbs and page-fault reporting on device
        // removal). Off by default since 1.6.5: it is diagnostic only, it runs
        // before the game has made a device, and nothing in looting needs it.
        bool  enableDred     = false;
        // Menu language: empty or "en" is English, otherwise the suffix of a
        // MasterLooter.<lang>.txt file next to the plugin.
        std::string language;
        int   keyToggle      = 0x79;   // VK_F10: auto-loot on/off
        int   keyBurst       = 0x7A;   // VK_F11: loot everything in range once
        int   keyWatch       = 0x24;   // VK_HOME: watch mode, menu stays up while you play
        // Take-owned is the one switch worth a key. Leaving it on earns a
        // bounty, so it wants turning on for a moment and off again, and the
        // menu is the wrong shape for that. Unbound by default: every spare key
        // already does something in this game and picking one for you is worse
        // than making you choose. Issue #37.
        int   keyOwned       = 0;
        // Pad shortcuts: an XINPUT button mask each, two buttons or more, 0 when
        // unbound. Two at once because every single button is already the game's.
        // Hook XInput so the menu can take the pad while it is open, and so a
        // two-button shortcut can be spotted. Turning this off gives up both
        // and leaves the controller entirely alone.
        //
        // Here because it is the only part of this mod that touches the pad,
        // and when a controller misbehaves the first question is whether this
        // is why. Answering that should not need a custom build.
        bool  hookXInput     = true;
        unsigned padMenu     = 0;
        unsigned padToggle   = 0;
        unsigned padOwned    = 0;
        unsigned padBurst    = 0;
        unsigned padWatch    = 0;
        // pace
        int   scansPerSec    = 5;      // how often the scene is read (1..30)
        int   perScan        = 0;      // objects taken per scan, 0 = no limit
        int   burstPerKey    = 0;      // objects per burst press, 0 = all
        int   retryAfterMs   = 6000;   // before the same object may be tried again
        // what to collect
        bool  lootCorpses    = true;   // skinning the animals you kill
        bool  searchBodies   = true;   // searching the people you kill; the game uses one action for both
        bool  pickUpItems    = true;
        bool  gatherPlants   = true;   // herbs, flowers, mushrooms and seeds
        // Vegetables, fruit and grain, on the plant or lying loose. Their own
        // switch since 1.4.0: they used to answer to pickUpItems, which meant
        // turning Plants off still left 44 of the game's 72 collection sockets
        // being harvested, sweet potatoes and barley among them.
        bool  gatherCrops    = true;
        // A camp farm's growing crops, which are plants the player planted.
        // Set from the ini rather than the menu. It started off, and version 6
        // turned it on for everyone; the migration in settings.cpp says why.
        //
        // 24 camp-farm prefabs carry no gimmick tag and no name the generator
        // knows, so until they were named they were unidentified nodes and
        // nobody with that switch off could reach them; LuxDragon walked past a
        // ginseng that way on 14 September 2026. Naming them makes them
        // reachable, and reachable by default would mean harvesting somebody's
        // farm as they walked through it, which nobody asked for.
        //
        // Not in the menu because a menu string has to be translated into 28
        // languages before the gate goes green again, and this was not worth
        // holding a release for. Promote it when the next batch of strings goes
        // through.
        bool  gatherCampFarm = true;
        // Take nothing while the player stands in their own camp or house.
        // Ahplla on Discord, 5 November 2026. The game hands the mod no area
        // name, so home is told by what stands round the player: camp farm
        // plots, planted seeds and furniture only a player can place. Off by
        // default, and ini only for now for the same reason as the line above.
        bool  pauseAtHome    = false;
        // Take nothing while the played character rides a mount. zkam on the
        // Nexus posts tab, 17 November 2026, issue #230: collecting everything
        // from the saddle felt too strong. A rider's transform names the
        // mount as its parent, so that is the test. Off by default, ini only
        // like the line above.
        bool  pauseMounted   = false;
        bool  gatherOre      = true;
        bool  gatherWood     = true;
        bool  gatherUnknown  = false;  // nodes whose yield has not been seen yet (learned from what you gather by hand)
        bool  catchInsects   = true;
        bool  catchFish      = true;
        bool  catchAnimals   = true;   // chickens, coots, frogs and other small animals
        bool  lootContainers = false;
        // The prize in a puzzle safe, which can be a quest item the mod cannot
        // name. Off leaves it to the player. Needs lootContainers too. Issue #259.
        bool  lootSafePrizes = false;
        bool  lootFurniture  = false;
        bool  lootDyes       = false;  // the 60 dyes, which the game also tags furniture
        // ranges in metres
        float scanRange      = 40.0f;
        float lootRange      = 15.0f;
        float gatherRange    = 6.0f;   // the game ignores gathers from far away
        float catchRange     = 8.0f;
        float corpseRange    = 12.0f;
        float minRange       = 0.35f;
        // node arming
        bool  autoArm        = true;
        float armRange       = 8.0f;
        bool  armContainers  = true;
        // Mine an ore vein where it stands instead of waiting for it to be
        // broken. Off leaves veins alone and picks up only the chunks.
        bool  gatherVeins    = true;
        // Draw water by driving the well's own winch. Off by default: it is a
        // replay of a captured transition sequence, not an event the game
        // offers, and a well it gets wrong is a well left visibly broken.
        bool  drawWells      = false;
        // Break an ore vein rather than gathering it. Breaking makes the game
        // spill the contents through its own drop path and retire the node, so
        // the vein disappears the way it does by hand. That is the reason to
        // keep it on.
        //
        // It does NOT pay an equipped tool's Mining Yield Up. This comment used
        // to claim it did, which was never verified and is wrong: lsimo measured
        // ten ore by hand with a refined Knuckledrill against five auto-mined at
        // the same multiplier. The tool's share travels a path the game runs
        // from a real weapon swing, and the mod swings nothing. Issue #31.
        bool  breakOre       = true;
        // Extra ore from a vein the mod breaks, 0 to 10, off by default.
        //
        // A vein pays more when a good mining tool swings at it, and the mod
        // does not swing: it drives the node's own break sequence, and that
        // makes the game walk one drop row where a real swing walks two.
        // Measured on a refined drill: three ore by hand, one from the mod,
        // every time, with both inputs to the game's own count byte-identical.
        //
        // Rather than forge a swing, this tells the game the vein is worth more
        // and lets its own drop path spawn the difference. Nothing here copies
        // an item or writes to a save. It only ever applies to a vein this mod
        // broke, so mining by hand is untouched and the two cannot stack.
        //
        // Set it to what your tool pays by hand, minus one. The hook is
        // installed either way and reads this on every call, so the slider
        // takes effect without a restart.
        int   oreBonus       = 0;
        // safety and filters
        bool  lootOwned      = false;  // take goods the game would call stealing
        bool  skipQuestItems = true;
        bool  skipNoSell     = false;
        // Quest tools and gear: an item the game marks important that no shop
        // will buy. Two tags read together, because either alone is wrong. The
        // 654 important items are mostly weapons and armour people want, and
        // the 1,052 unsellable ones are wider still; the 221 carrying both are
        // almost entirely quest equipment worth a single copper.
        bool  skipQuestGear  = true;
        int   minValueCopper = 0;      // 0 = no value floor
        // A floor on food by the health it gives back, 0 = off.
        // Sov on Discord, 1 October 2026, issue #95. A dish with a heal value
        // is judged by this in place of the copper floor while it is set.
        // Off by default and ini only, like PauseWhenMounted.
        int   minFoodHealth  = 0;
        // Leave a piece of gear on the ground when the carried bag already
        // holds one of that same item. Weapons, armour and accessories that do
        // not stack, damaged gear included. sherlucky1 on the Nexus posts tab,
        // 26 September 2026, issue #129. Off by default and ini only, like
        // PauseWhenMounted.
        bool  skipCarriedGear = false;
        bool  takeUnknownItems = true; // items our database cannot name
        // What a body or a carcass this mod searched pays that the rules
        // refuse is put back on the ground through the game's own drop.
        bool  dropRefused    = false;
        // The same for what a container this mod opens pays. Issue #89, Sov.
        // Off by default and ini only, like PauseWhenMounted.
        bool  dropRefusedChests = false;
        // Keep the game's own pickup lines off the right of the screen.
        // fraidnot and xICEMANx117, issue #124. Money lines still show.
        // Off by default and ini only, like PauseWhenMounted.
        bool  hideItemLog = false;
        // Fold a pickup line into one of the same stackable item still
        // waiting in the game's item log, so fifty stones show as one line of
        // fifty. ColMoutarde, issue #253. HideItemLog wins when both are on.
        // Off by default and ini only, like HideItemLog.
        bool  groupItemLog = false;
        // Leave alone anything attached to a creature that is still alive, and
        // any living creature that carries a node of its own. Sov1737, 16
        // September 2026: the mod killed a group of stone crabs by extracting
        // their Abyss cells, so they did not count for the stone crab
        // challenge and lost their ore drops. On by default, which spares the
        // crabs. A dead creature is not covered; Carcasses still skins it.
        bool  spareLiving    = true;
        // A pet or a companion loots whatever the game lets it, and nothing in
        // the game looks at the item. On, whatever one of them picks up that
        // the item rules would have refused is deleted as it lands. Issue #32.
        bool  petFilter      = false;
        // Answer the game's own pet-looting condition with no, so a pet
        // never picks a loose item up. Until version 7 this one switch
        // covered bodies as well; the ini key is kept so an old file still
        // means what it said.
        bool  stopPetLooting = false;
        // The other half of the same rule: a pet never loots a body.
        bool  stopPetBodies  = false;
        bool  debugLog       = false;
        // With the verbose log on, delete two of this item once per session
        // through the same path the pet filter uses, and log the inventory
        // layout on the way. This is how the delete was proved on 2760 and
        // how it is checked again after a game patch. Not in the menu.
        std::string deleteTestName;
        // Research, 11 October 2026. Sacks and spider webs never fill, and the
        // pair the mod drives at a vein is absent from every one of their
        // charts, so whether either can be broken from here is a question for
        // a live test. 1 drives the swing and the break at the burlap sacks
        // and the cobwebs within reach, 2 the break alone, and each drive is
        // followed in the log for six seconds. 0 in every shipped build, and
        // not in the menu.
        int breakTest = 0;
        // Issue #73. Let a piece of gear from the worn-gear folder through when
        // the game has not marked it worn. Off in every shipped build, where
        // that folder is refused entire.
        //
        // The category decides, not the distance. Across 1,944 sightings in
        // three sessions every one of the 1,885 at cat2 0x11 has a wearer and
        // not one of the 59 at 0x00, 0x0F or 0x19 ever does; 301 of those
        // entities were followed from first sighting to last and none changed.
        // Sov1737 reads them the same way from the other side: a shield on an
        // armour stand, swords stuck in the ground. Since 1.6.24 the folder
        // refuses 0x11 and 0x01 and takes 0x19, a weapon left behind after a
        // kill or a disarm (issue #69); this key brings the whole folder back.
        //
        // Duplicates corrupt saves, so this is off unless somebody types it in,
        // and it is not in the menu.
        // Issue #73. Refuses every prefab in the worn-gear folder the way
        // 1.6.12 to 1.6.20 did, instead of refusing the two categories the
        // game actually marks as worn. Here for anyone whose game does
        // duplicate, so they need no build from me to stop it.
        bool  equipStrict = false;
        // Issue #73. Watches the bag either side of every loot and says
        // whether the world object survived it. Off; it walks every
        // inventory bucket three seconds after each pick-up.
        bool  dupeProbe = false;
        // Issue #32's mask sweep and the descriptor browse list, which used to
        // ride on the verbose log and cost 720 lines at every launch. Verbose is
        // the mode every log anybody sends is taken in, and that dump filled a
        // paste site's whole budget before the reporter had taken a step, so it
        // has its own key now and is off. What the verbose log still says
        // without it: how many descriptors this build has, any that moved, the
        // three the mod sends, and any it could not find.
        bool  descriptorDump = false;
        // Write MasterLooter.log and its five rotations into bin64\logs
        // instead of bin64 itself. Pio on Discord, 16 November 2026, issue
        // #225, asked for one logs folder that every mod writes to. Off by
        // default so nobody's log moves without asking. The log opens before
        // Load runs, so Initialize reads this one key early with
        // PeekLogFolder; a change takes effect at the next launch.
        bool  logFolder = false;
        int   configVersion  = 9;     // bumps when a default changes in a way old files should follow; Migrate() stamps a fresh file with the same number

        // [Classes] class -> 1 loot / 0 skip. Absent means loot.
        std::map<std::string, int> classRule;
        // [ClassFloors] class -> copper. An item of that class worth less is
        // refused, and the number takes the place of minValueCopper for that
        // class. Absent means the class follows minValueCopper. lsimo asked on
        // 18 September 2026 and noyxo on the 28th: one floor for everything
        // either lets cheap weapons flood in or turns food away, because half
        // the weapons in the game are worth more than 512 copper and meat is
        // worth 15 to 25.
        std::map<std::string, int> classFloor;
        // [ClassMultipliers] class -> 2..10. What a gather node or an ore vein
        // the mod works drops of that class is multiplied by the number,
        // through the game's own drop count, the call the ore slider already
        // uses. Absent means the game's own count. lsimo asked on 8 September
        // 2026, issue #28. Nothing on the ground, in a body or in a carcass is
        // ever multiplied, so no take is repeated and no item is copied.
        std::map<std::string, int> classMult;
        // [Tags] tag -> 1 always loot / -1 never loot. Absent means no opinion.
        std::map<std::string, int> tagRule;
        // [Items] item key -> 1 always / -1 never.
        std::map<uint32_t, int> itemRule;
        // Prefabs the game refused to break: an ore node whose chart has no
        // transition for the break pair, which is what a dropped chunk is.
        // Learned from the game's own silence, once per prefab, and kept here
        // so the next launch does not pay the same wasted breaks to find out
        // again. The engine adds to it; nothing in the menu edits it.
        std::set<std::string> notVeins;
        // What a gather node turned out to hold: prefab path -> item string key,
        // learned from the spill of a break the mod drove. The node table names
        // a yield for only 131 of its 966 prefabs, and without one no item rule
        // can reach the node, so a player who had refused the class stone still
        // watched the mod break a rock for it. This fills the gap in as the
        // nodes are met, once per prefab ever. The engine adds to it; nothing in
        // the menu edits it.
        std::map<std::string, std::string> nodeYields;
    };

    namespace Settings
    {
        Config& Get();
        void Load();                 // read MasterLooter.ini (defaults when missing)
        void Save();                 // write it; a no-op before Claim()
        void Claim();                // this process owns the file; writes defaults if missing
        // The launch found no MasterLooter.ini in bin64 and read the copy kept
        // in %LOCALAPPDATA%\MasterLooter instead; Claim writes it back.
        bool RestoredFromCopy();
        // LogFolder from the ini on disk, or from the AppData copy when bin64
        // has none, without loading anything or writing a log line. For
        // Initialize, which has to open the log before Load runs.
        bool PeekLogFolder();
        void MarkDirty();           // save soon (debounced)
        void Poll();                 // once per frame: debounced save, reload after an external edit

        // Presets: the whole config, rules included, kept as a named file in
        // %LOCALAPPDATA%\MasterLooter\presets. Loading one replaces
        // everything and rewrites the live file, so a swap survives a restart.
        int  ListPresets(std::string* out, int max);   // names, sorted; returns how many
        bool SavePreset(const char* name);
        bool LoadPreset(const char* name);
        bool DeletePreset(const char* name);
        std::string CleanPresetName(const char* raw);  // what the name will become as a file

        bool PresetExists(const char* name);

        // Backups: one dated file each in %LOCALAPPDATA%\MasterLooter\backups. One is written every time the game starts, before anything
        // can change the settings, and a migration leaves one of its own. The
        // oldest are dropped once there are more than a dozen.
        int  ListBackups(std::string* out, int max);   // stamps, newest first
        std::string BackupLabel(const char* stamp);    // "20260906-0850" -> "2026-09-06 08:50"
        std::string NextBackupStamp();                 // what BackupNow would write
        bool BackupExists(const char* stamp);
        bool BackupNow();
        bool RestoreBackup(const char* stamp);
        bool DeleteBackup(const char* stamp);
        // How many class, floor, tag and item rules a backup holds, so a list of
        // them can tell a reset file from a real one; -1 when it cannot be read.
        int  BackupRuleCount(const char* stamp);
        const std::wstring& Path();
        int  Generation();           // bumps on every load
        const char* KeyName(int vk); // human name for a virtual-key code

        // The live Config is edited on the render thread (menu, hot reload) and
        // read on the loot worker. The render thread holds this while it draws;
        // the worker copies under it once per pass instead of reading live maps.
        std::recursive_mutex& Mutex();
        Config Snapshot();
    }
}
