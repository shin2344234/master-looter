#pragma once

// CMM (Crimson Mod Menu) integration for Master Looter.
//
// Runtime detection of CrimsonModMenu.asi via GetModuleHandleW determines
// whether the integration activates.
//
//   - If CrimsonModMenu.asi is not loaded, Initialize() logs and returns.
//     The mod works with its own ImGui menu.
//   - If CrimsonModMenu.asi IS loaded, the mod registers itself with CMM
//     so its settings appear in the CMM menu. The existing ImGui menu
//     remains fully functional.
//
// Persistence: MasterLooter.ini remains the single source of truth.
// CMM reads current values from the live Config and writes changes back
// through it. on_save_config calls Settings::MarkDirty() so the existing
// debounced save writes MasterLooter.ini.
//
// CMM labels use the mod's own TR() translation system, falling back to
// English when no translation is loaded.

namespace ml::CmmIntegration
{
    // Called once from Mod::Initialize() after Settings::Load().
    // Detects CrimsonModMenu.asi via GetModuleHandleW(L"CrimsonModMenu.asi").
    // If found, negotiates the CMM API and registers the mod.
    // If not found, logs and returns — standalone mode is unaffected.
    void Initialize();

    // Called from Mod::Shutdown(). Unregisters from CMM if registered.
    // Safe to call even if Initialize() never connected.
    void Shutdown(bool processExiting = false);

    // Returns true when CMM is connected and the mod is registered.
    bool IsConnected();
}
