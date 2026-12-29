#include "core/config.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace tps::config {

namespace {
ModConfig g_config;
constexpr int kHotkeySchemaVersion = 2;

std::wstring IniPath(const std::wstring& dir) {
    if (dir.empty()) return L"";
    return dir + L"settings.ini";
}

void WriteInt(const wchar_t* sec, const wchar_t* key, int val, const std::wstring& path) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, path.c_str());
}

void WriteFloat(const wchar_t* sec, const wchar_t* key, float val, const std::wstring& path) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%.3f", static_cast<double>(val));
    WritePrivateProfileStringW(sec, key, buf, path.c_str());
}

float ReadFloat(const wchar_t* sec, const wchar_t* key, float def, const std::wstring& path) {
    wchar_t defBuf[32], outBuf[64];
    swprintf(defBuf, 32, L"%.3f", static_cast<double>(def));
    GetPrivateProfileStringW(sec, key, defBuf, outBuf, 64, path.c_str());
    wchar_t* end = nullptr;
    float v = wcstof(outBuf, &end);
    return (end && end != outBuf) ? v : def;
}
} // namespace

ModConfig& Get() {
    return g_config;
}

void ResetDefaults() {
    g_config = ModConfig{};
}

bool Load(const std::wstring& configDir) {
    std::wstring path = IniPath(configDir);
    if (path.empty()) return false;

    int lang = GetPrivateProfileIntW(L"General", L"Language", static_cast<int>(Language::Auto), path.c_str());
    g_config.language = static_cast<Language>(std::clamp(lang, 0, 2));

    g_config.enablePlanStaging = GetPrivateProfileIntW(L"Features", L"PlanStaging", 1, path.c_str()) != 0;
    g_config.enableMultiAction = GetPrivateProfileIntW(L"Features", L"MultiAction", 1, path.c_str()) != 0;
    g_config.enableSquadFormation = GetPrivateProfileIntW(L"Features", L"SquadFormation", 1, path.c_str()) != 0;
    g_config.enableSyncPoints = GetPrivateProfileIntW(L"Features", L"SyncPoints", 1, path.c_str()) != 0;
    g_config.enableSpeedControl = GetPrivateProfileIntW(L"Features", L"SpeedControl", 1, path.c_str()) != 0;
    g_config.enablePathHover = GetPrivateProfileIntW(L"Features", L"PathHover", 1, path.c_str()) != 0;
    g_config.enableExtendedZoom = GetPrivateProfileIntW(L"Features", L"ExtendedZoom", 1, path.c_str()) != 0;

    int perm = GetPrivateProfileIntW(L"Coop", L"SpeedPermission", static_cast<int>(CoopSpeedPermission::HostWithVote), path.c_str());
    g_config.coopSpeedPerm = static_cast<CoopSpeedPermission>(std::clamp(perm, 0, 2));

    g_config.defaultFormationSpacing = std::clamp(ReadFloat(L"Tuning", L"FormationSpacing", 1.25f, path), 0.6f, 3.0f);
    g_config.hoverHitRadiusPx = std::clamp(ReadFloat(L"Tuning", L"HoverHitRadiusPx", 18.0f, path), 6.0f, 48.0f);
    g_config.defaultCustomSpeed = std::clamp(ReadFloat(L"Tuning", L"DefaultCustomSpeed", 2.0f, path), 0.25f, 4.0f);
    g_config.savedSpeedMultiplier = std::clamp(ReadFloat(L"Tuning", L"SavedSpeedMultiplier", 1.0f, path), 0.25f, 4.0f);
    g_config.maxZoomInFactor = std::clamp(ReadFloat(L"Tuning", L"MaxZoomInFactor", 3.0f, path), 1.0f, 5.0f);
    g_config.panelBgAlpha = std::clamp(ReadFloat(L"UI", L"PanelBgAlpha", 0.88f, path), 0.25f, 1.0f);
    g_config.panelWidth = std::clamp(ReadFloat(L"UI", L"PanelWidth", 900.0f, path), 460.0f, 2400.0f);
    g_config.panelHeight = std::clamp(ReadFloat(L"UI", L"PanelHeight", 740.0f, path), 400.0f, 1600.0f);
    g_config.showHudSpeedBar = GetPrivateProfileIntW(L"UI", L"ShowHudSpeedBar", 1, path.c_str()) != 0;
    g_config.showOverlayBadges = GetPrivateProfileIntW(L"UI", L"ShowOverlayBadges", 1, path.c_str()) != 0;

    const int hotkeySchema = GetPrivateProfileIntW(L"Hotkeys", L"SchemaVersion", 1, path.c_str());
    g_config.vkTogglePanel = GetPrivateProfileIntW(L"Hotkeys", L"TogglePanel", g_config.vkTogglePanel, path.c_str());
    g_config.vkSpeedUp = GetPrivateProfileIntW(L"Hotkeys", L"SpeedUp", g_config.vkSpeedUp, path.c_str());
    g_config.vkSpeedDown = GetPrivateProfileIntW(L"Hotkeys", L"SpeedDown", g_config.vkSpeedDown, path.c_str());
    g_config.vkSpeedToggle = GetPrivateProfileIntW(L"Hotkeys", L"SpeedToggle", g_config.vkSpeedToggle, path.c_str());
    g_config.vkQuickSavePlan = GetPrivateProfileIntW(L"Hotkeys", L"QuickSavePlan", g_config.vkQuickSavePlan, path.c_str());
    g_config.vkQuickLoadPlan = GetPrivateProfileIntW(L"Hotkeys", L"QuickLoadPlan", g_config.vkQuickLoadPlan, path.c_str());
    g_config.vkSquadSplitMerge = GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMerge", g_config.vkSquadSplitMerge, path.c_str());
    const int rawSplitMods = GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMergeModifiers", static_cast<int>(g_config.splitMergeModifiers), path.c_str());
    if (rawSplitMods < 0) {
        g_config.splitMergeModifiers = ModConfig::kModCtrl;
    } else {
        g_config.splitMergeModifiers = static_cast<uint32_t>(rawSplitMods) & 0x7u;
    }
    // Pre-v1.2.5 files without SchemaVersion: migrate only the old Ctrl+Shift+M default once.
    if (hotkeySchema < kHotkeySchemaVersion && g_config.vkSquadSplitMerge == 0x4D) {
        g_config.vkSquadSplitMerge = 0x47;
        g_config.splitMergeModifiers = ModConfig::kModCtrl;
        WriteInt(L"Hotkeys", L"SquadSplitMerge", g_config.vkSquadSplitMerge, path);
        WriteInt(L"Hotkeys", L"SquadSplitMergeModifiers", static_cast<int>(g_config.splitMergeModifiers), path);
        WriteInt(L"Hotkeys", L"SchemaVersion", kHotkeySchemaVersion, path);
    }
    g_config.vkSquadModifier = GetPrivateProfileIntW(L"Hotkeys", L"SquadModifier", g_config.vkSquadModifier, path.c_str());
    g_config.vkUndo = GetPrivateProfileIntW(L"Hotkeys", L"Undo", g_config.vkUndo, path.c_str());
    g_config.vkRedo = GetPrivateProfileIntW(L"Hotkeys", L"Redo", g_config.vkRedo, path.c_str());
    return true;
}

bool Save(const std::wstring& configDir) {
    std::wstring path = IniPath(configDir);
    if (path.empty()) return false;

    WriteInt(L"General", L"Language", static_cast<int>(g_config.language), path);
    WriteInt(L"Features", L"PlanStaging", g_config.enablePlanStaging ? 1 : 0, path);
    WriteInt(L"Features", L"MultiAction", g_config.enableMultiAction ? 1 : 0, path);
    WriteInt(L"Features", L"SquadFormation", g_config.enableSquadFormation ? 1 : 0, path);
    WriteInt(L"Features", L"SyncPoints", g_config.enableSyncPoints ? 1 : 0, path);
    WriteInt(L"Features", L"SpeedControl", g_config.enableSpeedControl ? 1 : 0, path);
    WriteInt(L"Features", L"PathHover", g_config.enablePathHover ? 1 : 0, path);
    WriteInt(L"Features", L"ExtendedZoom", g_config.enableExtendedZoom ? 1 : 0, path);
    WriteInt(L"Coop", L"SpeedPermission", static_cast<int>(g_config.coopSpeedPerm), path);
    WriteFloat(L"Tuning", L"FormationSpacing", g_config.defaultFormationSpacing, path);
    WriteFloat(L"Tuning", L"HoverHitRadiusPx", g_config.hoverHitRadiusPx, path);
    WriteFloat(L"Tuning", L"DefaultCustomSpeed", g_config.defaultCustomSpeed, path);
    WriteFloat(L"Tuning", L"SavedSpeedMultiplier", g_config.savedSpeedMultiplier, path);
    WriteFloat(L"Tuning", L"MaxZoomInFactor", g_config.maxZoomInFactor, path);
    WriteFloat(L"UI", L"PanelBgAlpha", g_config.panelBgAlpha, path);
    WriteFloat(L"UI", L"PanelWidth", g_config.panelWidth, path);
    WriteFloat(L"UI", L"PanelHeight", g_config.panelHeight, path);
    WriteInt(L"UI", L"ShowHudSpeedBar", g_config.showHudSpeedBar ? 1 : 0, path);
    WriteInt(L"UI", L"ShowOverlayBadges", g_config.showOverlayBadges ? 1 : 0, path);

    WriteInt(L"Hotkeys", L"SchemaVersion", kHotkeySchemaVersion, path);
    WriteInt(L"Hotkeys", L"TogglePanel", g_config.vkTogglePanel, path);
    WriteInt(L"Hotkeys", L"SpeedUp", g_config.vkSpeedUp, path);
    WriteInt(L"Hotkeys", L"SpeedDown", g_config.vkSpeedDown, path);
    WriteInt(L"Hotkeys", L"SpeedToggle", g_config.vkSpeedToggle, path);
    WriteInt(L"Hotkeys", L"QuickSavePlan", g_config.vkQuickSavePlan, path);
    WriteInt(L"Hotkeys", L"QuickLoadPlan", g_config.vkQuickLoadPlan, path);
    WriteInt(L"Hotkeys", L"SquadSplitMerge", g_config.vkSquadSplitMerge, path);
    WriteInt(L"Hotkeys", L"SquadSplitMergeModifiers", static_cast<int>(g_config.splitMergeModifiers & 0x7u), path);
    WriteInt(L"Hotkeys", L"SquadModifier", g_config.vkSquadModifier, path);
    WriteInt(L"Hotkeys", L"Undo", g_config.vkUndo, path);
    WriteInt(L"Hotkeys", L"Redo", g_config.vkRedo, path);
    return true;
}

} // namespace tps::config
