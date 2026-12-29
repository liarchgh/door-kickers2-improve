#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "dk2ml.hpp"
#include "core/config.h"
#include "core/game_bridge.h"
#include "core/i18n.h"
#include "core/symbols.h"
#include "core/types.h"
#include "features/multi_action.h"
#include "features/path_hover.h"
#include "features/plan_history.h"
#include "features/plan_staging.h"
#include "features/speed_control.h"
#include "features/squad_formation.h"
#include "features/sync_points.h"
#include "net/net_bus.h"
#include "ui/overlay_ui.h"

DK2ML_PLUGIN_MANIFEST(DK2ML_API_VERSION,
                      "Tactical Planning Suite",
                      "1.2.6",
                      "TacticalOps",
                      "https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066",
                      116);

namespace {

const DK2ML_API* g_api = nullptr;
std::wstring g_configDir;
bool g_capturingInput = false;
bool g_prevMenuOpen = false;
bool g_speedOverridden = false;
bool g_modMountingAction = false;
bool g_pendingRestoreSync = false;
int g_planMutateDepth = 0;
using SteadyClock = std::chrono::steady_clock;
SteadyClock::time_point g_planningSettleUntil{};

struct PendingNativeActionReq {
    uint32_t trooperId = 0;
    int32_t afterWpIndex = -1;
    int32_t actionType = 0;
    int32_t invItem = 0;
    uint32_t targetId = 0;
    bool showToast = true;
    int32_t goCode = 0;
};
std::vector<PendingNativeActionReq> g_pendingNativeActions;

void BeginPlanningSettleWindow(int ms = 350) {
    g_planningSettleUntil = SteadyClock::now() + std::chrono::milliseconds(ms);
}

bool IsInPlanningSettleWindow() {
    return SteadyClock::now() < g_planningSettleUntil;
}

int32_t FindClosestWaypointIndexXZ(const std::vector<tps::Vec3>& pts, const tps::Vec3& target) {
    if (pts.empty()) return 0;
    size_t bestIdx = 0;
    float bestDistSq = 1e30f;
    for (size_t i = 0; i < pts.size(); ++i) {
        const float dx = pts[i].x - target.x;
        const float dz = pts[i].z - target.z;
        const float d2 = dx * dx + dz * dz;
        if (d2 < bestDistSq) {
            bestDistSq = d2;
            bestIdx = i;
        }
    }
    return static_cast<int32_t>(bestIdx);
}

constexpr int kMaxServerHumanWalk = 2048;

struct ScopedBoolGuard {
    bool& flag;
    bool prev;
    explicit ScopedBoolGuard(bool& f) : flag(f), prev(f) { flag = true; }
    ~ScopedBoolGuard() { flag = prev; }
};

// Hotkey edge trackers (strict R27 compliance: always update wasDown even when allowFire is false)
struct KeyEdge {
    bool wasDown = false;
    bool CheckPlain(const DK2ML_API* api, int vk, bool allowFire) {
        if (vk <= 0) {
            wasDown = false;
            return false;
        }
        bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool modCtrl = (vk != VK_CONTROL) && ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        bool modAlt = (vk != VK_MENU) && ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
        bool modShift = (vk != VK_SHIFT) && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        bool fired = allowFire && down && !wasDown && !modCtrl && !modAlt && !modShift;
        wasDown = down;
        return fired;
    }
    bool CheckCtrl(const DK2ML_API* api, int vk, bool allowFire) {
        if (vk <= 0) {
            wasDown = false;
            return false;
        }
        bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool fired = allowFire && down && !wasDown && ctrl && !alt && !shift;
        wasDown = down;
        return fired;
    }
    bool CheckChord(const DK2ML_API* api, int vk, uint32_t requiredMods, bool allowFire) {
        if (vk <= 0) {
            wasDown = false;
            return false;
        }
        const uint32_t mods = requiredMods & 0x7u;
        const bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool ctrl = (vk != VK_CONTROL && vk != VK_LCONTROL && vk != VK_RCONTROL) &&
                          ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        const bool shift = (vk != VK_SHIFT && vk != VK_LSHIFT && vk != VK_RSHIFT) &&
                           ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        const bool alt = (vk != VK_MENU && vk != VK_LMENU && vk != VK_RMENU) &&
                         ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
        const bool modsMatch = (ctrl == ((mods & tps::ModConfig::kModCtrl) != 0)) &&
                               (shift == ((mods & tps::ModConfig::kModShift) != 0)) &&
                               (alt == ((mods & tps::ModConfig::kModAlt) != 0));
        const bool fired = allowFire && down && !wasDown && modsMatch;
        wasDown = down;
        return fired;
    }
};

KeyEdge g_keyPanel;
KeyEdge g_keyEscape;
KeyEdge g_keySpeedUp;
KeyEdge g_keySpeedDown;
KeyEdge g_keySpeedToggle;
KeyEdge g_keyQuickSave;
KeyEdge g_keyQuickLoad;
KeyEdge g_keySplitMerge;
KeyEdge g_keyUndo;
KeyEdge g_keyRedo;
bool g_squadClickWasDown = false;
bool g_prevCapturingHotkey = false;
int g_lastSplitMergeVk = 0;

// Backing ints for Modloader options; kept in sync with ModConfig
int g_optLang = 0;
int g_optCoopSpeed = 1;
int g_optSquadMod = 0; // 0=Alt, 1=Ctrl, 2=Shift
int g_optSplitMergeMod = 1;
static const char* const kLangChoices[] = {"自动 / Auto", "简体中文", "English"};
static const char* const kCoopSpeedChoices[] = {
    "仅房主 / Host Only",
    "房主主导 / Host + Vote",
    "任意玩家 / Any Player"
};
static const char* const kSquadModChoices[] = {"Alt", "Ctrl", "Shift"};
static const char* const kSplitMergeModChoices[] = {
    "无 / None", "Ctrl", "Shift", "Ctrl+Shift", "Alt", "Ctrl+Alt", "Shift+Alt", "Ctrl+Shift+Alt"
};

int SquadModVkToChoice(int vk) {
    if (vk == VK_CONTROL) return 1;
    if (vk == VK_SHIFT) return 2;
    return 0; // VK_MENU (Alt)
}

int SquadModChoiceToVk(int choice) {
    if (choice == 1) return VK_CONTROL;
    if (choice == 2) return VK_SHIFT;
    return VK_MENU;
}

void SyncOptionsFromConfig() {
    const auto& cfg = tps::config::Get();
    g_optLang = static_cast<int>(cfg.language);
    g_optCoopSpeed = static_cast<int>(cfg.coopSpeedPerm);
    g_optSquadMod = SquadModVkToChoice(cfg.vkSquadModifier);
    g_optSplitMergeMod = static_cast<int>(cfg.splitMergeModifiers & 0x7u);
}

void OnOptionChanged(const DK2ML_Option*, void*) {
    auto& cfg = tps::config::Get();
    cfg.language = static_cast<tps::Language>(g_optLang);
    cfg.coopSpeedPerm = static_cast<tps::CoopSpeedPermission>(g_optCoopSpeed);
    cfg.vkSquadModifier = SquadModChoiceToVk(g_optSquadMod);
    cfg.splitMergeModifiers = static_cast<uint32_t>(std::clamp(g_optSplitMergeMod, 0, 7));
    cfg.panelBgAlpha = std::clamp(cfg.panelBgAlpha, 0.25f, 1.0f);
    cfg.maxZoomInFactor = std::clamp(cfg.maxZoomInFactor, 1.0f, 5.0f);
    tps::i18n::SetLanguagePreference(cfg.language);
    tps::config::Save(g_configDir);
}

void OnResetOptionsClicked(const DK2ML_Option*, void*) {
    tps::config::ResetDefaults();
    tps::speed_control::Reset();
    SyncOptionsFromConfig();
    tps::i18n::SetLanguagePreference(tps::config::Get().language);
    tps::config::Save(g_configDir);
}

// Track last synced leader path state per squad for real-time auto-regeneration
// (both during Planning Mode live drag and mid-mission route edits).
struct SquadLiveTrack {
    uint64_t lastLeaderPathHash = 0;
    bool lastLeaderHadPath = false;
    bool pendingFinalSync = false;
    SteadyClock::time_point lastSyncAt{};
};
std::unordered_map<uint32_t, SquadLiveTrack> g_squadLiveTrack;

bool IsQueueableRealActionType(int32_t actionType) {
    // Exclude Ignore(0), LookAtDir/Locked/Point(4,5,6), CancelCurrentAction(19), Invalid(50,51)
    return actionType > 0 && actionType != 4 && actionType != 5 &&
           actionType != 6 && actionType != 19 && actionType != 50 && actionType != 51;
}

uint64_t HashPathPoints(const std::vector<tps::Vec3>& pts) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(pts.size()));
    for (const auto& p : pts) {
        mix(static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.x * 1000.0f))));
        mix(static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.y * 1000.0f))));
        mix(static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.z * 1000.0f))));
    }
    return h;
}

std::vector<tps::Vec3> BuildActiveLeaderRoute(const tps::TrooperSnapshot& leader,
                                              const std::vector<tps::Vec3>& livePoints,
                                              int32_t gameTimeMs) {
    if (livePoints.empty()) return {};
    if (gameTimeMs <= 0 || leader.currentWpIndex <= 0) {
        return livePoints;
    }
    size_t startIdx = static_cast<size_t>(leader.currentWpIndex);
    if (startIdx >= livePoints.size()) return {};
    std::vector<tps::Vec3> rem;
    rem.reserve(livePoints.size() - startIdx + 1);
    const float dx = leader.origin.x - livePoints[startIdx].x;
    const float dz = leader.origin.z - livePoints[startIdx].z;
    if ((dx * dx + dz * dz) > (0.15f * 0.15f)) {
        rem.push_back(leader.origin);
    }
    rem.insert(rem.end(), livePoints.begin() + static_cast<std::ptrdiff_t>(startIdx), livePoints.end());
    return rem;
}

void RefreshAllSquadLeaderHashes(const std::vector<tps::TrooperSnapshot>& troopers) {
    g_squadLiveTrack.clear();
    const auto now = SteadyClock::now();
    const auto squads = tps::squad_formation::GetAllSquads();
    for (const auto& sq : squads) {
        if (sq.memberIds.empty()) continue;
        uint32_t leaderId = sq.memberIds[0];
        for (const auto& t : troopers) {
            if (t.entityId == leaderId) {
                std::vector<tps::Vec3> livePts;
                if (!tps::bridge::GetLiveEditedPath(leaderId, livePts)) livePts = t.pathPoints;
                g_squadLiveTrack[sq.squadId] = {HashPathPoints(livePts), !livePts.empty(), false, now};
                break;
            }
        }
    }
}

tps::plan_history::PlanningSnapshot CaptureCurrentPlanningSnapshot(
    const std::vector<tps::TrooperSnapshot>& troopers, const std::string& label) {
    return tps::plan_history::CaptureSnapshot(
        troopers,
        tps::multi_action::GetAllQueues(),
        tps::sync_points::GetAllRules(),
        tps::squad_formation::GetAllSquads(),
        label);
}

void EnsureCurrentBaseline(const std::vector<tps::TrooperSnapshot>& troopers, const std::string& reason) {
    if (tps::bridge::GetGameTimeMs() != 0 || troopers.empty()) return;
    g_pendingRestoreSync = false;
    tps::plan_history::EnsureBaseline(CaptureCurrentPlanningSnapshot(troopers, reason));
}

void CommitCurrentState(const std::string& reason) {
    if (tps::bridge::GetGameTimeMs() != 0) return;
    g_pendingRestoreSync = false;
    auto live = tps::bridge::CollectClientTroopers();
    if (live.empty()) return;
    tps::plan_history::CommitState(CaptureCurrentPlanningSnapshot(live, reason));
}

bool ApplyPlanningSnapshot(const tps::plan_history::PlanningSnapshot& snap) {
    if (tps::bridge::GetGameTimeMs() != 0) return false;
    auto liveTroopers = tps::bridge::CollectClientTroopers();
    std::unordered_map<uint32_t, const tps::StagedTrooperPlan*> snapById;
    for (const auto& tp : snap.troopers) {
        snapById[tp.trooperId] = &tp;
    }

    {
        ScopedBoolGuard guard(g_modMountingAction);
        for (const auto& lt : liveTroopers) {
            if (!lt.localControlled) continue;
            auto it = snapById.find(lt.entityId);
            if (it != snapById.end() && !it->second->waypoints.empty()) {
                tps::bridge::SubmitTrooperPlanWithActions(
                    lt.entityId, it->second->waypoints, it->second->nativeActions);
            } else if (!lt.pathPoints.empty() || !lt.actions.empty()) {
                tps::bridge::ClearTrooperPath(lt.entityId);
            }
        }
    }

    tps::multi_action::ReplaceAllQueues(snap.multiActions);
    tps::sync_points::ReplaceAllRules(snap.syncRules);
    tps::squad_formation::ReplaceAllSquads(snap.squads);

    // Refresh leader path hashes and pause auto-commit/promotion until server replicates actions back
    auto refreshed = tps::bridge::CollectClientTroopers();
    RefreshAllSquadLeaderHashes(refreshed);
    g_pendingRestoreSync = true;
    BeginPlanningSettleWindow(350);

    tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
    tps::net::Broadcast(tps::net::MsgType::SyncRuleSync, tps::sync_points::EncodeAllRules());
    tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
    return true;
}

bool PerformUndo() {
    if (tps::bridge::GetGameTimeMs() != 0) return false;
    tps::plan_history::PlanningSnapshot restore;
    if (!tps::plan_history::Undo(restore)) return false;
    return ApplyPlanningSnapshot(restore);
}

bool PerformRedo() {
    if (tps::bridge::GetGameTimeMs() != 0) return false;
    tps::plan_history::PlanningSnapshot restore;
    if (!tps::plan_history::Redo(restore)) return false;
    return ApplyPlanningSnapshot(restore);
}

bool RegenerateSquadPaths(uint32_t squadId,
                          const std::vector<tps::TrooperSnapshot>& troopers,
                          bool manageUndo,
                          const char* reason) {
    const tps::SquadGroup* sq = tps::squad_formation::FindSquad(squadId);
    if (!sq || sq->memberIds.size() < 2) return false;

    const tps::TrooperSnapshot* leader = nullptr;
    std::unordered_map<uint32_t, std::vector<tps::Vec3>> existingPaths;
    std::unordered_map<uint32_t, tps::Vec3> memberOrigins;
    std::unordered_map<uint32_t, bool> localControlMap;

    for (const auto& t : troopers) {
        if (t.entityId == sq->memberIds[0]) leader = &t;
        existingPaths[t.entityId] = t.pathPoints;
        memberOrigins[t.entityId] = t.origin;
        localControlMap[t.entityId] = t.localControlled;
    }
    if (!leader) return false;
    std::vector<tps::Vec3> liveLeaderPts;
    if (!tps::bridge::GetLiveEditedPath(leader->entityId, liveLeaderPts)) {
        liveLeaderPts = leader->pathPoints;
    }
    const int32_t gameTimeMs = tps::bridge::GetGameTimeMs();
    const std::vector<tps::Vec3> activeRoute = BuildActiveLeaderRoute(*leader, liveLeaderPts, gameTimeMs);
    if (activeRoute.empty()) {
        auto& track = g_squadLiveTrack[squadId];
        track.lastLeaderPathHash = HashPathPoints(liveLeaderPts);
        track.lastLeaderHadPath = false;
        track.pendingFinalSync = false;
        track.lastSyncAt = SteadyClock::now();
        return false;
    }

    if (manageUndo && g_planMutateDepth == 0) {
        EnsureCurrentBaseline(troopers, reason ? reason : "squad_regen");
    }

    auto isClear = [](const tps::Vec2& p) -> bool { return tps::bridge::IsPointClear(p); };
    auto closestClear = [](const tps::Vec2& p, tps::Vec2& out) -> bool {
        return tps::bridge::FindClosestClearPoint(p, out);
    };
    auto lineHits = [](const tps::Vec2& a, const tps::Vec2& b) -> bool {
        return tps::bridge::LineHitsObstacle(a, b);
    };

    // Mid-mission sliced routes use current positions without planning-phase split indices
    tps::SquadGroup evalSquad = *sq;
    if (gameTimeMs > 0 && leader->currentWpIndex > 0) {
        evalSquad.splits.clear();
    }

    auto generated = tps::squad_formation::GenerateFormationPaths(
        evalSquad, activeRoute, isClear, closestClear, &existingPaths, &memberOrigins, lineHits);

    int submitted = 0;
    {
        ScopedBoolGuard guard(g_modMountingAction);
        for (const auto& mp : generated) {
            if (mp.trooperId == leader->entityId) continue;
            auto lcIt = localControlMap.find(mp.trooperId);
            if (lcIt == localControlMap.end() || !lcIt->second) continue;
            if (mp.points.empty()) continue;
            if (tps::bridge::SubmitTrooperPath(mp.trooperId, mp.points, nullptr)) {
                ++submitted;
            }
        }
    }

    auto& track = g_squadLiveTrack[squadId];
    track.lastLeaderPathHash = HashPathPoints(liveLeaderPts);
    track.lastLeaderHadPath = !liveLeaderPts.empty();
    track.lastSyncAt = SteadyClock::now();

    if (manageUndo && g_planMutateDepth == 0 && submitted > 0) {
        CommitCurrentState(reason ? reason : "squad_regen");
    }
    return submitted > 0;
}

// Safely extract null-terminated C string view from a BitPacker without mutating its cursor
bool PeekBitPackerString(const void* packer, int skipBytes, std::string& outStr) {
    if (!packer) return false;
    uint8_t* pData = tps::sym::BitPacker_m_pData(packer);
    int32_t dataSize = tps::sym::BitPacker_m_dataSize(packer);
    int32_t cursor = tps::sym::BitPacker_m_cursor(packer);
    // Match BitPacker::ReadString byte-alignment when bitCursor != 0
    if (tps::sym::BitPacker_m_bitCursor.Resolved() && tps::sym::BitPacker_m_bitCursor(packer) != 0) {
        ++cursor;
    }
    if (!pData || dataSize <= 0 || cursor < 0 || cursor + skipBytes >= dataSize) {
        return false;
    }
    const char* start = reinterpret_cast<const char*>(pData + cursor + skipBytes);
    int32_t maxLen = dataSize - (cursor + skipBytes);
    if (maxLen > 1024) maxLen = 1024;
    int32_t len = 0;
    while (len < maxLen && start[len] != '\0') ++len;
    if (len <= 0) return false;
    outStr.assign(start, static_cast<size_t>(len));
    return true;
}

uint32_t ResolveTrooperIdForRecall(const tps::StagedTrooperPlan& tp,
                                   const std::vector<tps::TrooperSnapshot>& liveTroopers) {
    for (const auto& lt : liveTroopers) {
        if (lt.localControlled && lt.entityId == tp.trooperId) return lt.entityId;
    }
    if (!tp.trooperName.empty()) {
        for (const auto& lt : liveTroopers) {
            if (lt.localControlled && lt.name == tp.trooperName) return lt.entityId;
        }
    }
    return 0;
}

void PruneStaleSquadMembersInPlanning(const std::vector<tps::TrooperSnapshot>& troopers) {
    if (troopers.empty() || tps::bridge::GetGameTimeMs() != 0) return;
    auto squads = tps::squad_formation::GetAllSquads();
    if (squads.empty()) return;
    bool changed = false;
    for (auto& sq : squads) {
        std::vector<uint32_t> alive;
        alive.reserve(sq.memberIds.size());
        for (uint32_t mid : sq.memberIds) {
            bool found = false;
            for (const auto& t : troopers) {
                if (t.entityId == mid) { found = true; break; }
            }
            if (found) alive.push_back(mid);
            else changed = true;
        }
        sq.memberIds = std::move(alive);
    }
    if (changed) {
        tps::squad_formation::ReplaceAllSquads(squads);
    }
}

void ProcessPendingNativeActions(const std::vector<tps::TrooperSnapshot>& troopers) {
    if (g_pendingNativeActions.empty()) return;
    auto batch = std::move(g_pendingNativeActions);
    g_pendingNativeActions.clear();

    EnsureCurrentBaseline(troopers, "native_seq_action");
    bool createdAny = false;
    int32_t lastCreatedType = 0;
    bool showToast = false;
    {
        ScopedBoolGuard guard(g_modMountingAction);
        for (const auto& req : batch) {
            int32_t assignedWp = -1;
            if (tps::bridge::CreateNativeSequentialAction(
                    req.trooperId, req.afterWpIndex, req.actionType, req.invItem, req.targetId, &assignedWp, req.goCode)) {
                createdAny = true;
                lastCreatedType = req.actionType;
                if (req.showToast) showToast = true;
            }
        }
    }
    if (createdAny) {
        BeginPlanningSettleWindow(250);
        if (showToast) {
            std::string toast = std::string(tps::i18n::Tr("toast_action_queued")) + " (" +
                                tps::i18n::ActionTypeLabel(lastCreatedType) + ")";
            tps::ui::SetStatusToast(toast);
        }
    }
}

bool IsSquadModifierPressedExclusive(int vkMod) {
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    if (vkMod == VK_CONTROL) return ctrl && !alt && !shift;
    if (vkMod == VK_SHIFT) return shift && !ctrl && !alt;
    return alt && !ctrl && !shift; // default VK_MENU (Alt)
}

// ============================================================================
// SafeHook callbacks (R1, R5, R6, R10)
// ============================================================================

// v1.2.0: Clicking an existing real ActionWP and choosing a new action from the radial menu
// defers creation of a 100% native sequential ActionWP on the next micro-offset waypoint,
// preserving native Action #1, native throwable blast radius rings, Restart persistence & Co-op sync.
int Pre_ActionWPClientOnChangeAction(DK2ML_Regs* regs, void*) {
    if (tps::bridge::IsReplaying()) return DK2ML_CALL_ORIGINAL;
    if (g_modMountingAction || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;
    void* awpClient = dk2ml::Arg<void*>(regs, 0);
    int32_t newType = dk2ml::Arg<int32_t>(regs, 1);
    int32_t invItem = dk2ml::Arg<int32_t>(regs, 2);
    uint32_t targetId = dk2ml::Arg<uint32_t>(regs, 3);
    if (!awpClient || !IsQueueableRealActionType(newType)) return DK2ML_CALL_ORIGINAL;

    if (!tps::sym::ActionWP_Client_s_potential.Resolved() ||
        *tps::sym::ActionWP_Client_s_potential == awpClient) {
        return DK2ML_CALL_ORIGINAL;
    }

    const auto& existing = tps::sym::ActionWP_Client_m_action(awpClient);
    if (existing.ownerId == 0 || !IsQueueableRealActionType(existing.type)) {
        return DK2ML_CALL_ORIGINAL;
    }

    // Hold Shift while picking a new action in the native radial menu to modify in-place
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
        return DK2ML_CALL_ORIGINAL;
    }

    g_pendingNativeActions.push_back(PendingNativeActionReq{
        existing.ownerId, existing.wpIndex, newType, invItem, targetId, true, 0
    });
    return DK2ML_SKIP_ORIGINAL;
}

// v1.2.0: If s_potential tries to place a new real ActionWP on the exact same wpIndex as an
// existing real ActionWP, seamlessly shift it onto the next free micro-offset waypoint.
int Pre_ActionWPClientRequestCreation(DK2ML_Regs* regs, void*) {
    if (tps::bridge::IsReplaying()) return DK2ML_CALL_ORIGINAL;
    if (g_modMountingAction || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;
    void* awpClient = dk2ml::Arg<void*>(regs, 0);
    if (!awpClient || !tps::sym::ActionWP_Client_s_potential.Resolved() ||
        *tps::sym::ActionWP_Client_s_potential != awpClient) {
        return DK2ML_CALL_ORIGINAL;
    }

    auto& incoming = tps::sym::ActionWP_Client_m_action(awpClient);
    if (incoming.ownerId == 0 || !IsQueueableRealActionType(incoming.type)) {
        return DK2ML_CALL_ORIGINAL;
    }

    bool foundExisting = false;
    int32_t existingWpIdx = -1;
    if (tps::sym::ActionWP_Client_typeList.Resolved()) {
        auto* head = &(*tps::sym::ActionWP_Client_typeList);
        auto* node = head->next;
        int guard = 0;
        while (node && node != head && ++guard < kMaxServerHumanWalk) {
            if (node->owner && node->owner != awpClient) {
                const auto& other = tps::sym::ActionWP_Client_m_action(node->owner);
                if (other.ownerId == incoming.ownerId && (other.flags & 0x1u) == 0 &&
                    IsQueueableRealActionType(other.type)) {
                    bool sameNode = false;
                    if (incoming.wpIndex >= 0 && other.wpIndex >= 0) {
                        sameNode = (other.wpIndex == incoming.wpIndex);
                    } else {
                        float dx = other.origin.x - incoming.origin.x;
                        float dz = other.origin.z - incoming.origin.z;
                        sameNode = (dx * dx + dz * dz) <= (0.20f * 0.20f);
                    }
                    if (sameNode) {
                        foundExisting = true;
                        existingWpIdx = other.wpIndex;
                        break;
                    }
                }
            }
            node = node->next;
        }
    }
    if (!foundExisting) return DK2ML_CALL_ORIGINAL;

    int32_t nextWpIdx = -1;
    tps::Vec3 nextPos{};
    if (tps::bridge::FindNextFreeSequentialWaypoint(incoming.ownerId, existingWpIdx, nextWpIdx, nextPos)) {
        incoming.wpIndex = nextWpIdx;
        incoming.origin = nextPos;
        tps::sym::Entity_Common_m_origin(awpClient) = nextPos;
        return DK2ML_CALL_ORIGINAL;
    }

    // Defer to OnFrame so CreateNativeSequentialAction can subdivide sparse segments at zoom-scaled
    // minSpacing or append a tight micro-step at the path end cleanly!
    g_pendingNativeActions.push_back(PendingNativeActionReq{
        incoming.ownerId, existingWpIdx, incoming.type, incoming.inventoryItem, incoming.targetId, true, incoming.gocode
    });
    return DK2ML_SKIP_ORIGINAL;
}

int Pre_GameServerUpdate(DK2ML_Regs* regs, void*) {
    void* server = dk2ml::Arg<void*>(regs, 0);
    if (!server) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    bool paused = tps::bridge::IsGamePaused();
    bool replaying = tps::bridge::IsReplaying();
    bool isRunning = tps::bridge::IsServerGameRunning(server);

    // 1. Speed multiplier with clean restoration when disabled/replaying
    uint32_t flags = tps::sym::GameCommon_m_gameFlags(server);
    bool vanillaSlowMo = (flags & static_cast<uint32_t>(tps::sym::FlagSlowMo.Get())) != 0;
    if (vanillaSlowMo) {
        // Engine owns m_gameSpeed (0.3f during Shift slow-mo, 1.0f on exit); release override cleanly.
        g_speedOverridden = false;
    } else if (cfg.enableSpeedControl && !replaying && !paused && isRunning) {
        float eff = tps::speed_control::GetEffectiveMultiplier(false, false, false);
        if (eff > 0.05f && (eff < 0.999f || eff > 1.001f || g_speedOverridden)) {
            tps::sym::GameServer_m_gameSpeed(server) = eff;
            g_speedOverridden = (eff < 0.999f || eff > 1.001f);
        }
    } else if (g_speedOverridden && (!cfg.enableSpeedControl || replaying || !isRunning)) {
        tps::sym::GameServer_m_gameSpeed(server) = 1.0f;
        g_speedOverridden = false;
    }

    // 2. Authoritative custom SyncPoint evaluation on host
    if (cfg.enableSyncPoints && !paused && !replaying && isRunning) {
        int32_t gameTime = tps::sym::GameCommon_m_gameTime(server);
        std::unordered_map<uint32_t, tps::sync_points::TrooperProgress> progress;
        if (tps::sym::Human_Server_typeList.Resolved()) {
            auto* head = &(*tps::sym::Human_Server_typeList);
            auto* node = head->next;
            int guard = 0;
            while (node && node != head && ++guard < kMaxServerHumanWalk) {
                if (node->owner) {
                    uint32_t id = tps::sym::Entity_Common_m_id(node->owner);
                    int wpOff = tps::sym::Human_Server_m_waypoints.Offset();
                    int32_t curIdx = dk2ml::At<int32_t>(node->owner, wpOff + tps::sym::Waypoints_m_iCurrentIndex.Offset());
                    tps::Vec3 origin = tps::sym::Entity_Common_m_origin(node->owner);
                    progress[id] = {curIdx, origin};
                }
                node = node->next;
            }
        }
        auto releasedIds = tps::sync_points::EvaluateTick(gameTime, progress);
        for (uint32_t sid : releasedIds) {
            tps::net::Broadcast(tps::net::MsgType::SyncRuleRelease, std::to_string(sid));
        }
    }

    return DK2ML_CALL_ORIGINAL;
}

int Pre_HumanServerUpdateWaypointsMove(DK2ML_Regs* regs, void*) {
    void* hs = dk2ml::Arg<void*>(regs, 0);
    if (!hs || tps::bridge::IsReplaying()) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    if (!cfg.enableSyncPoints) return DK2ML_CALL_ORIGINAL;

    uint32_t id = tps::sym::Entity_Common_m_id(hs);
    int wpOff = tps::sym::Human_Server_m_waypoints.Offset();
    int32_t curIdx = dk2ml::At<int32_t>(hs, wpOff + tps::sym::Waypoints_m_iCurrentIndex.Offset());
    tps::Vec3 origin = tps::sym::Entity_Common_m_origin(hs);

    if (tps::sync_points::ShouldTrooperWaitAt(id, curIdx, origin)) {
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

int Pre_GameServerNetOnClientCommand(DK2ML_Regs* regs, void*) {
    void* server = dk2ml::Arg<void*>(regs, 0);
    void* clientStruct = dk2ml::Arg<void*>(regs, 1);
    int cmd = dk2ml::Arg<int>(regs, 2);
    if (cmd != static_cast<int>(tps::sym::CmdChatMsg.Get())) return DK2ML_CALL_ORIGINAL;

    const void* packer = dk2ml::Arg<const void*>(regs, 4);
    std::string frame;
    if (!PeekBitPackerString(packer, 0, frame) || !tps::net::IsModFrame(frame.c_str())) {
        return DK2ML_CALL_ORIGINAL;
    }

    uint32_t senderIdx = clientStruct ? tps::sym::sClient_index(clientStruct) : 0u;
    tps::net::HandleIncomingServerChat(frame.c_str(), static_cast<int32_t>(senderIdx));

    tps::net::Envelope env;
    bool decoded = tps::net::DecodeFrame(frame.c_str(), env);
    if (decoded && env.type == tps::net::MsgType::SpeedSync &&
        tps::config::Get().coopSpeedPerm == tps::CoopSpeedPermission::HostOnly && senderIdx != 0u) {
        return DK2ML_SKIP_ORIGINAL;
    }

    // Never relay control frames (including Hello) with allMask: unmodded peers would see raw frames in chat!
    // HandleIncomingServerChat already registered senderIdx in GetModdedPeerMask(); relay strictly to known modded peers.
    uint32_t senderBit = (senderIdx < 4u) ? (1u << senderIdx) : 0u;
    uint32_t targetMask = tps::net::GetModdedPeerMask() & ~senderBit;

    if (targetMask != 0) {
        tps::bridge::RelayServerModFrame(server, senderIdx, targetMask, frame);
    }
    return DK2ML_SKIP_ORIGINAL;
}

int Pre_GameClientNetProcessCommand(DK2ML_Regs* regs, void*) {
    int cmd = dk2ml::Arg<int>(regs, 1);
    if (cmd != static_cast<int>(tps::sym::ScmdChatMsg.Get())) return DK2ML_CALL_ORIGINAL;

    const void* packer = dk2ml::Arg<const void*>(regs, 3);
    std::string frame;
    if (!PeekBitPackerString(packer, 1, frame) || !tps::net::IsModFrame(frame.c_str())) {
        return DK2ML_CALL_ORIGINAL;
    }

    tps::net::HandleIncomingClientChat(frame.c_str());
    return DK2ML_SKIP_ORIGINAL;
}

int Pre_GameRendererGetPathUIScale(DK2ML_Regs* regs, void*) {
    regs->scratch[0] = DK2ML_Arg(regs, 0);
    return DK2ML_CALL_ORIGINAL;
}

int Pre_GameInputCheckKeyboardEvents(DK2ML_Regs*, void*) {
    return tps::ui::ShouldSwallowGameKeyboard() ? DK2ML_SKIP_ORIGINAL : DK2ML_CALL_ORIGINAL;
}

// v1.2.3: Exact-frame proportional scaling for engine Path/ActionWP visual icons AND RayVsEntities
// clickable sweep radii when zoomed closer than untouched vanilla Camera::m_minHeight.
// Reading directly from GameRenderer::m_camera eliminates 1-frame lag during fast wheel scrolling,
// keeping (R_world / camY) strictly equal to (baseSize / vanillaMinY) all the way from 1x to 5x.
void Post_GameRendererGetPathUIScale(DK2ML_Regs* regs, void*) {
    float zoomScale = 1.0f;
    const auto* renderer = reinterpret_cast<const uint8_t*>(regs->scratch[0]);
    if (renderer && tps::sym::GameRenderer_m_camera.Resolved() &&
        tps::sym::Camera_m_actualPos.Resolved() && tps::sym::Camera_m_minHeight.Resolved()) {
        const uint8_t* rcam = renderer + tps::sym::GameRenderer_m_camera.Offset();
        const float camY = tps::sym::Camera_m_actualPos(rcam).y;
        const float vanillaMinY = tps::sym::Camera_m_minHeight(rcam);
        if (vanillaMinY > 5.0f && camY > 0.5f && camY < vanillaMinY) {
            zoomScale = std::clamp(camY / vanillaMinY, 0.10f, 1.0f);
        }
    } else if (tps::config::Get().enableExtendedZoom) {
        zoomScale = tps::bridge::GetCurrentActionNodeZoomScale();
    }
    if (zoomScale < 0.999f) {
        const float cur = DK2ML_ResultFloat(regs);
        if (std::isfinite(cur) && cur > 0.0f) {
            DK2ML_SetResultFloat(regs, std::max(0.004f, cur * zoomScale));
        }
    }
}

int Pre_GameClientAdvanceSnapshot(DK2ML_Regs* regs, void*) {
    regs->scratch[0] = DK2ML_Arg(regs, 0);
    return DK2ML_CALL_ORIGINAL;
}

void Post_GameClientAdvanceSnapshot(DK2ML_Regs* regs, void*) {
    if (!tps::bridge::IsReplaying()) return;
    void* client = reinterpret_cast<void*>(regs->scratch[0]);
    tps::bridge::ReplaySnapshotTiming timing{};
    if (!tps::bridge::ReadReplaySnapshotTiming(client, timing)) return;
    const int32_t normDt = tps::speed_control::ComputeReplayInterpDurationMs(
        timing.dtServerMs, timing.dtGameMs,
        timing.isGameRunning, timing.isGameEnded,
        timing.isSlowMo, timing.isPausedOrDeploy);
    if (normDt != timing.dtServerMs && normDt > 0) {
        tps::bridge::SetReplayInterpTimeTarget(
            client, timing.interpTimeSource + static_cast<uint32_t>(normDt));
    }
}

// ============================================================================
// NetBus handlers & loader events
// ============================================================================

void RegisterNetHandlers() {
    tps::net::RegisterHandler(tps::net::MsgType::SpeedSync, [](const tps::net::Envelope& env) {
        if (tps::bridge::IsCoopGame() && tps::bridge::IsLocalHost()) {
            const auto perm = tps::config::Get().coopSpeedPerm;
            if (perm == tps::CoopSpeedPermission::HostOnly && env.senderClientIndex != 0) {
                return;
            }
        }
        float m = 1.0f;
        if (tps::speed_control::DecodeSpeedSync(env.payload, m)) {
            tps::speed_control::SetTargetMultiplier(m);
        }
    });
    tps::net::RegisterHandler(tps::net::MsgType::MultiActionSync, [](const tps::net::Envelope& env) {
        // Ignore our own singleplayer/co-op loopback broadcast so live mounted ActionWP pointers
        // and triggered flags on other troopers are never clobbered mid-execution!
        if (!tps::bridge::IsCoopGame() ||
            env.senderClientIndex == tps::net::GetLocalClientIndex()) {
            return;
        }
        std::vector<tps::WaypointActionQueue> queues;
        if (tps::multi_action::DecodeAllQueues(env.payload, queues)) {
            tps::multi_action::ReplaceAllQueues(queues);
        }
    });
    tps::net::RegisterHandler(tps::net::MsgType::SyncRuleSync, [](const tps::net::Envelope& env) {
        if (!tps::bridge::IsCoopGame() ||
            env.senderClientIndex == tps::net::GetLocalClientIndex()) {
            return;
        }
        std::vector<tps::SyncPointRule> rules;
        if (tps::sync_points::DecodeAllRules(env.payload, rules)) {
            tps::sync_points::ReplaceAllRules(rules);
        }
    });
    tps::net::RegisterHandler(tps::net::MsgType::SyncRuleRelease, [](const tps::net::Envelope& env) {
        if (!tps::bridge::IsCoopGame() ||
            env.senderClientIndex == tps::net::GetLocalClientIndex()) {
            return;
        }
        uint32_t sid = static_cast<uint32_t>(std::strtoul(env.payload.c_str(), nullptr, 10));
        if (sid != 0) tps::sync_points::MarkRuleReleased(sid);
    });
    tps::net::RegisterHandler(tps::net::MsgType::SquadSync, [](const tps::net::Envelope& env) {
        if (!tps::bridge::IsCoopGame() ||
            env.senderClientIndex == tps::net::GetLocalClientIndex()) {
            return;
        }
        std::vector<tps::SquadGroup> squads;
        if (tps::squad_formation::DecodeAllSquads(env.payload, squads)) {
            tps::squad_formation::ReplaceAllSquads(squads);
        }
    });
}

void OnMapLoaded(const DK2ML_Event*, void*) {
    tps::multi_action::Reset();
    g_pendingNativeActions.clear();
    g_squadLiveTrack.clear();
    g_pendingRestoreSync = false;
    g_planMutateDepth = 0;
    g_prevCapturingHotkey = false;
    tps::sync_points::Reset();
    tps::squad_formation::Reset();
    // Preserve the player's chosen speed multiplier across mission restarts and map switches!
    tps::plan_history::Reset(50);
    tps::bridge::ResetIconCache();
    tps::bridge::ApplyExtendedCameraZoom(false, 1.0f, /*resetBaseline=*/true);
    tps::ui::OnMapLoaded();
    g_speedOverridden = false;

    std::string mapKey = tps::bridge::GetCurrentMapKey();
    tps::plan_staging::OnMapLoaded(mapKey);

    bool isCoop = tps::bridge::IsCoopGame();
    bool isHost = tps::bridge::IsLocalHost();
    tps::net::Reset();
    tps::net::SetLocalClientIndex(tps::bridge::GetLocalClientIndex());
    tps::net::SetCoopMode(isCoop, isHost);
    if (isCoop) {
        tps::net::SendHelloHandshake();
    }
}

void HandleHotkeysAndSquadClick(const std::vector<tps::TrooperSnapshot>& troopers, bool isCoop, bool isHost, bool isReplaying) {
    if (!g_api) return;
    const auto& cfg = tps::config::Get();
    bool menuOpen = g_api->IsGameMenuOpen() != 0;
    bool typingInImGui = tps::sym::WantImGuiKeyboardCapture();
    const bool capturingHotkey = tps::ui::IsCapturingHotkey();
    bool allowPlain = !menuOpen && !typingInImGui && !capturingHotkey;
    bool allowGameplayHotkeys = allowPlain && !isReplaying;
    bool inPlanning = tps::bridge::GetGameTimeMs() == 0;

    // RenderFrame enters/leaves capture after this function runs, so pre-arm every edge on the
    // capture->idle transition; also pre-arm Split/Merge whenever its bound key changes.
    if (g_prevCapturingHotkey && !capturingHotkey) {
        g_keyPanel.wasDown = true;
        g_keyEscape.wasDown = true;
        g_keySpeedUp.wasDown = true;
        g_keySpeedDown.wasDown = true;
        g_keySpeedToggle.wasDown = true;
        g_keyQuickSave.wasDown = true;
        g_keyQuickLoad.wasDown = true;
        g_keySplitMerge.wasDown = true;
        g_keyUndo.wasDown = true;
        g_keyRedo.wasDown = true;
        g_squadClickWasDown = true;
    }
    if (cfg.vkSquadSplitMerge != g_lastSplitMergeVk) {
        if (g_lastSplitMergeVk != 0) {
            g_keySplitMerge.wasDown = true;
        }
        g_lastSplitMergeVk = cfg.vkSquadSplitMerge;
    }
    g_prevCapturingHotkey = capturingHotkey;

    // Always poll edge trackers unconditionally so no stale edge fires after closing menus/inputs
    if (g_keyPanel.CheckPlain(g_api, cfg.vkTogglePanel, !menuOpen && !capturingHotkey)) {
        tps::ui::ToggleMainPanel();
    }
    if (g_keyEscape.CheckPlain(g_api, VK_ESCAPE, !menuOpen && !capturingHotkey && (tps::ui::IsMainPanelOpen() || tps::ui::IsClusterPopupOpen()))) {
        if (tps::ui::IsClusterPopupOpen()) {
            tps::ui::CloseClusterPopup();
        } else {
            tps::ui::SetMainPanelOpen(false);
        }
    }

    // Undo / Redo (Ctrl+Z / Ctrl+Y in Planning Mode)
    if (g_keyUndo.CheckCtrl(g_api, cfg.vkUndo, inPlanning && allowGameplayHotkeys)) {
        bool ok = PerformUndo();
        tps::ui::SetStatusToast(tps::i18n::Tr(ok ? "toast_undo_done" : "toast_undo_unavailable"));
    }
    if (g_keyRedo.CheckCtrl(g_api, cfg.vkRedo, inPlanning && allowGameplayHotkeys)) {
        bool ok = PerformRedo();
        tps::ui::SetStatusToast(tps::i18n::Tr(ok ? "toast_redo_done" : "toast_redo_unavailable"));
    }

    bool canSpeed = cfg.enableSpeedControl && allowGameplayHotkeys &&
                    tps::speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm));
    auto persistAndSyncSpeed = [&]() {
        float cur = tps::speed_control::GetTargetMultiplier();
        tps::config::Get().savedSpeedMultiplier = cur;
        if (!g_configDir.empty()) tps::config::Save(g_configDir);
        tps::net::Broadcast(tps::net::MsgType::SpeedSync, tps::speed_control::EncodeSpeedSync(cur));
    };
    if (g_keySpeedUp.CheckPlain(g_api, cfg.vkSpeedUp, canSpeed)) {
        tps::speed_control::StepUp();
        persistAndSyncSpeed();
    }
    if (g_keySpeedDown.CheckPlain(g_api, cfg.vkSpeedDown, canSpeed)) {
        tps::speed_control::StepDown();
        persistAndSyncSpeed();
    }
    if (g_keySpeedToggle.CheckPlain(g_api, cfg.vkSpeedToggle, canSpeed)) {
        tps::speed_control::ToggleNormalAndCustom(cfg.defaultCustomSpeed);
        persistAndSyncSpeed();
    }

    int slot = tps::plan_staging::GetActiveQuickSlot();
    std::string slotId = "quick_" + std::to_string(slot + 1);
    if (g_keyQuickSave.CheckPlain(g_api, cfg.vkQuickSavePlan, cfg.enablePlanStaging && allowGameplayHotkeys)) {
        char slotDisp[64];
        const char* slotFmt = tps::i18n::Tr("plan_slot_display_fmt");
        std::snprintf(slotDisp, sizeof(slotDisp), (slotFmt && slotFmt[0]) ? slotFmt : "Slot %d", slot + 1);
        if (tps::plan_staging::CaptureAndSaveCurrentPlan(
                slotId, slotDisp, troopers,
                tps::multi_action::GetAllQueues(),
                tps::sync_points::GetAllRules(),
                tps::squad_formation::GetAllSquads())) {
            tps::ui::SetStatusToast(tps::i18n::Tr("toast_plan_saved"));
        }
    }
    if (g_keyQuickLoad.CheckPlain(g_api, cfg.vkQuickLoadPlan, cfg.enablePlanStaging && allowGameplayHotkeys)) {
        tps::StagedPlan loaded;
        if (tps::plan_staging::LoadAndPreparePlan(slotId, 0, loaded)) {
            EnsureCurrentBaseline(troopers, "quick_load");
            std::unordered_map<uint32_t, uint32_t> idRemap;
            {
                ScopedBoolGuard guard(g_modMountingAction);
                for (const auto& tp : loaded.troopers) {
                    uint32_t resolvedId = ResolveTrooperIdForRecall(tp, troopers);
                    if (resolvedId != 0) {
                        tps::bridge::SubmitTrooperPlanWithActions(resolvedId, tp.waypoints, tp.nativeActions);
                        if (tp.trooperId != 0 && resolvedId != tp.trooperId) {
                            idRemap[tp.trooperId] = resolvedId;
                        }
                    }
                }
            }
            if (!idRemap.empty()) {
                auto mapId = [&](uint32_t id) -> uint32_t {
                    auto it = idRemap.find(id);
                    return (it != idRemap.end()) ? it->second : id;
                };
                for (auto& q : loaded.multiActions) q.trooperId = mapId(q.trooperId);
                for (auto& r : loaded.syncRules) {
                    for (auto& p : r.participants) p.trooperId = mapId(p.trooperId);
                }
                for (auto& sq : loaded.squads) {
                    for (auto& mid : sq.memberIds) mid = mapId(mid);
                    for (auto& so : sq.singleOps) so.assignedTrooperId = mapId(so.assignedTrooperId);
                }
            }
            // Migrate legacy v1.0/v1.1 multiActions into native sequential actions
            for (const auto& q : loaded.multiActions) {
                for (const auto& item : q.items) {
                    if (!IsQueueableRealActionType(item.actionType)) continue;
                    int32_t invSlot = item.inventoryItem != 0
                        ? item.inventoryItem
                        : tps::bridge::FindTrooperInventorySlotForAction(q.trooperId, item.actionType);
                    g_pendingNativeActions.push_back(PendingNativeActionReq{
                        q.trooperId, q.wpIndex, item.actionType, invSlot, item.targetEntityId, false
                    });
                }
            }
            tps::multi_action::Reset();
            tps::sync_points::ReplaceAllRules(loaded.syncRules);
            tps::squad_formation::ReplaceAllSquads(loaded.squads);
            auto refreshed = tps::bridge::CollectClientTroopers();
            RefreshAllSquadLeaderHashes(refreshed);
            CommitCurrentState("quick_load");
            g_pendingRestoreSync = true;
            BeginPlanningSettleWindow(350);
            tps::net::Broadcast(tps::net::MsgType::SyncRuleSync, tps::sync_points::EncodeAllRules());
            tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
            tps::ui::SetStatusToast(tps::i18n::Tr("toast_plan_loaded"));
        }
    }

    // Configurable modifier chord (default Ctrl+G) toggles Split/Merge at active squad leader's last waypoint
    if (g_keySplitMerge.CheckChord(g_api, cfg.vkSquadSplitMerge, cfg.splitMergeModifiers, cfg.enableSquadFormation && allowGameplayHotkeys)) {
        uint32_t sid = tps::squad_formation::GetActiveSquadId();
        if (const auto* sq = tps::squad_formation::FindSquad(sid); sq && !sq->memberIds.empty()) {
            EnsureCurrentBaseline(troopers, "hotkey_split_merge");
            uint32_t leaderId = sq->memberIds[0];
            int32_t wpIdx = 0;
            for (const auto& t : troopers) {
                if (t.entityId == leaderId && !t.pathPoints.empty()) {
                    wpIdx = static_cast<int32_t>(t.pathPoints.size()) - 1;
                    break;
                }
            }
            bool hasOpenSplit = !sq->splits.empty() && sq->splits.back().mergeWpIndex < 0;
            if (hasOpenSplit) {
                tps::Vec3 targetMergeWorld{};
                for (const auto& t : troopers) {
                    if (t.entityId == leaderId) {
                        if (wpIdx >= 0 && static_cast<size_t>(wpIdx) < t.pathPoints.size()) {
                            targetMergeWorld = t.pathPoints[static_cast<size_t>(wpIdx)];
                        } else {
                            targetMergeWorld = t.origin;
                        }
                        break;
                    }
                }
                std::vector<tps::SyncParticipant> participants;
                for (uint32_t mid : sq->memberIds) {
                    tps::SyncParticipant sp{};
                    sp.trooperId = mid;
                    sp.wpIndex = wpIdx;
                    for (const auto& t : troopers) {
                        if (t.entityId == mid) {
                            if (!t.pathPoints.empty()) {
                                int32_t resolvedWp = (mid == leaderId && wpIdx >= 0 &&
                                                      static_cast<size_t>(wpIdx) < t.pathPoints.size())
                                                         ? wpIdx
                                                         : FindClosestWaypointIndexXZ(t.pathPoints, targetMergeWorld);
                                sp.wpIndex = resolvedWp;
                                sp.anchorPos = t.pathPoints[static_cast<size_t>(resolvedWp)];
                            } else {
                                sp.wpIndex = 0;
                                sp.anchorPos = t.origin;
                            }
                            break;
                        }
                    }
                    participants.push_back(sp);
                }
                uint32_t mergeSyncId = 0;
                if (!participants.empty()) {
                    char mergeLbl[128];
                    const char* mFmt = tps::i18n::Tr("sync_merge_barrier_label_fmt");
                    std::snprintf(mergeLbl, sizeof(mergeLbl), (mFmt && mFmt[0]) ? mFmt : "%s Merge", sq->name.c_str());
                    mergeSyncId = tps::sync_points::CreateAllReachBarrierRule(
                        mergeLbl, participants, 0);
                }
                if (!tps::squad_formation::MarkMergePoint(sid, wpIdx, true, mergeSyncId)) {
                    if (mergeSyncId != 0) tps::sync_points::DeleteRule(mergeSyncId);
                    tps::ui::SetStatusToast(tps::i18n::Tr("toast_merge_failed"));
                } else {
                    if (mergeSyncId != 0) {
                        tps::net::Broadcast(tps::net::MsgType::SyncRuleSync, tps::sync_points::EncodeAllRules());
                    }
                    tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
                    RegenerateSquadPaths(sid, troopers, false, "hotkey_split_merge");
                    CommitCurrentState("hotkey_split_merge");
                    tps::ui::SetStatusToast(tps::i18n::Tr(mergeSyncId != 0 ? "toast_merge_barrier_created" : "toast_merge_marked"));
                }
            } else {
                if (tps::squad_formation::MarkSplitPoint(sid, wpIdx)) {
                    tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
                    RegenerateSquadPaths(sid, troopers, false, "hotkey_split_merge");
                    CommitCurrentState("hotkey_split_merge");
                    tps::ui::SetStatusToast(tps::i18n::Tr("toast_split_marked"));
                } else {
                    tps::ui::SetStatusToast(tps::i18n::Tr("toast_split_failed"));
                }
            }
        }
    }

    // Configurable modifier (default Alt) + Left Click on a trooper toggles squad membership
    // and immediately generates follower paths.
    bool lmb = g_api->IsGameFocused() && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    bool modHeld = IsSquadModifierPressedExclusive(cfg.vkSquadModifier);
    bool edge = cfg.enableSquadFormation && !menuOpen && !g_capturingInput && !isReplaying &&
                !capturingHotkey && modHeld && lmb && !g_squadClickWasDown;
    g_squadClickWasDown = lmb;

    if (edge) {
        tps::ImVec2 mousePos{}, disp{};
        if (tps::sym::GetImGuiMousePos(mousePos, disp)) {
            uint32_t bestId = 0;
            float bestDistSq = 42.0f * 42.0f;
            for (const auto& t : troopers) {
                if (!t.localControlled) continue;
                tps::ImVec2 sp{};
                if (tps::bridge::WorldToScreen(t.origin, sp)) {
                    float dx = sp.x - mousePos.x;
                    float dy = sp.y - mousePos.y;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < bestDistSq) {
                        bestDistSq = d2;
                        bestId = t.entityId;
                    }
                }
            }
            if (bestId != 0) {
                EnsureCurrentBaseline(troopers, "squad_hotkey_toggle");
                if (tps::squad_formation::ToggleMemberInActiveSquad(bestId)) {
                    tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
                    uint32_t activeSid = tps::squad_formation::GetActiveSquadId();
                    bool generated = RegenerateSquadPaths(activeSid, troopers, false, "squad_hotkey_join");
                    if (!generated && activeSid != 0) {
                        if (const auto* sq = tps::squad_formation::FindSquad(activeSid);
                            sq && !sq->memberIds.empty()) {
                            std::vector<tps::Vec3> livePts;
                            if (!tps::bridge::GetLiveEditedPath(sq->memberIds[0], livePts)) {
                                for (const auto& t : troopers) {
                                    if (t.entityId == sq->memberIds[0]) {
                                        livePts = t.pathPoints;
                                        break;
                                    }
                                }
                            }
                            g_squadLiveTrack[activeSid] = {
                                HashPathPoints(livePts), !livePts.empty(), false, SteadyClock::now()};
                        }
                    }
                    CommitCurrentState("squad_hotkey_toggle");
                    tps::ui::SetStatusToast(tps::i18n::Tr(
                        generated ? "toast_formation_generated" : "toast_squad_member_updated"));
                }
            }
        }
    }
}

bool TickLiveSquadFollowerSync(std::vector<tps::TrooperSnapshot>& troopers) {
    if (!g_api || troopers.empty() || IsInPlanningSettleWindow() ||
        g_api->IsGameMenuOpen() != 0 || tps::bridge::IsReplaying()) {
        return false;
    }
    const auto& cfg = tps::config::Get();
    if (!cfg.enableSquadFormation || g_capturingInput) return false;

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const bool rmbDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    const bool mouseHeld = lmbDown || rmbDown;
    const auto now = SteadyClock::now();
    constexpr int64_t kLiveDragThrottleMs = 75;

    bool regeneratedAny = false;
    const auto squads = tps::squad_formation::GetAllSquads();
    for (const auto& sq : squads) {
        if (!sq.active || sq.memberIds.size() < 2) continue;
        const uint32_t leaderId = sq.memberIds[0];
        const tps::TrooperSnapshot* leader = nullptr;
        for (const auto& t : troopers) {
            if (t.entityId == leaderId) {
                leader = &t;
                break;
            }
        }
        if (!leader || !leader->localControlled) continue;

        std::vector<tps::Vec3> liveLeaderPts;
        if (!tps::bridge::GetLiveEditedPath(leaderId, liveLeaderPts)) {
            liveLeaderPts = leader->pathPoints;
        }
        const uint64_t h = HashPathPoints(liveLeaderPts);
        const bool hasPath = !liveLeaderPts.empty();

        auto it = g_squadLiveTrack.find(sq.squadId);
        if (it == g_squadLiveTrack.end()) {
            bool anyLocalFollowerEmpty = false;
            if (hasPath) {
                for (size_t i = 1; i < sq.memberIds.size(); ++i) {
                    for (const auto& t : troopers) {
                        if (t.entityId == sq.memberIds[i] && t.localControlled && t.pathPoints.size() < 2) {
                            anyLocalFollowerEmpty = true;
                            break;
                        }
                    }
                    if (anyLocalFollowerEmpty) break;
                }
            }
            if (!anyLocalFollowerEmpty) {
                g_squadLiveTrack[sq.squadId] = {h, hasPath, false, now};
                continue;
            }
            // Leader already has a path while followers are still empty (e.g. brand-new drag on an unseeded squad):
            // seed an empty baseline and fall straight through so this very first drag syncs immediately!
            it = g_squadLiveTrack.emplace(
                sq.squadId,
                SquadLiveTrack{0, false, true, now - std::chrono::milliseconds(kLiveDragThrottleMs)}).first;
        }

        auto& track = it->second;
        const bool hashChanged = (track.lastLeaderPathHash != h);

        if (hashChanged && !hasPath) {
            // Leader path was cleared -> clear local followers' paths to stay in sync
            if (track.lastLeaderHadPath) {
                ScopedBoolGuard guard(g_modMountingAction);
                for (size_t i = 1; i < sq.memberIds.size(); ++i) {
                    uint32_t mid = sq.memberIds[i];
                    if (tps::bridge::IsTrooperLocalControlled(mid)) {
                        tps::bridge::ClearTrooperPath(mid);
                        regeneratedAny = true;
                    }
                }
            }
            track.lastLeaderPathHash = h;
            track.lastLeaderHadPath = false;
            track.pendingFinalSync = false;
            track.lastSyncAt = now;
        } else if (hashChanged && mouseHeld) {
            // Live drag in progress -> bypass throttle on the very first transition from empty->non-empty
            // so followers respond immediately on drag #1, then smooth-throttle at ~13 Hz.
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - track.lastSyncAt).count();
            if (!track.lastLeaderHadPath || elapsedMs >= kLiveDragThrottleMs) {
                if (RegenerateSquadPaths(sq.squadId, troopers, false, "leader_drag_live")) {
                    regeneratedAny = true;
                }
                track.lastLeaderPathHash = h;
                track.lastLeaderHadPath = true;
                track.lastSyncAt = now;
                track.pendingFinalSync = true;
            } else {
                track.pendingFinalSync = true;
            }
        } else if (!mouseHeld && (hashChanged || track.pendingFinalSync)) {
            // Drag released or instant non-drag route edit -> exact final sync
            if (hasPath) {
                if (RegenerateSquadPaths(sq.squadId, troopers, false, "leader_path_changed")) {
                    regeneratedAny = true;
                }
            }
            track.lastLeaderPathHash = h;
            track.lastLeaderHadPath = hasPath;
            track.pendingFinalSync = false;
            track.lastSyncAt = now;
        }
    }

    if (regeneratedAny) {
        troopers = tps::bridge::CollectClientTroopers();
    }
    return regeneratedAny;
}

void TickPlanningHistory(const std::vector<tps::TrooperSnapshot>& troopers, bool regeneratedAny) {
    if (!g_api || tps::bridge::GetGameTimeMs() != 0 || troopers.empty()) return;

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const bool rmbDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if ((lmbDown || rmbDown) && !g_capturingInput && g_api->IsGameMenuOpen() == 0) {
        // User began a real manual edit on the map -> cancel post-restore settle absorption
        // so the completed edit commits normally and clears all redo records.
        g_pendingRestoreSync = false;
    }
    if (IsInPlanningSettleWindow() || lmbDown || rmbDown || g_api->IsGameMenuOpen() != 0) return;

    // 1. Seed initial baseline snapshot once troopers exist in Planning Mode
    if (tps::plan_history::CurrentFingerprint() == 0) {
        g_pendingRestoreSync = false;
        EnsureCurrentBaseline(troopers, "initial");
        RefreshAllSquadLeaderHashes(troopers);
        return;
    }

    // 2. After an Undo/Redo restore finishes replicating from server, re-align the current top
    //    fingerprint WITHOUT pushing a new entry and WITHOUT clearing the redo stack!
    if (g_pendingRestoreSync) {
        auto settled = CaptureCurrentPlanningSnapshot(troopers, "restore_settled");
        tps::plan_history::SyncCurrentAfterRestore(settled);
        RefreshAllSquadLeaderHashes(troopers);
        g_pendingRestoreSync = false;
        return;
    }

    // 3. Auto-commit completed manual planning edits + synced squad follower paths as one atomic step
    //    (CommitState automatically clears all redo records on any real manual change).
    auto snap = CaptureCurrentPlanningSnapshot(troopers, regeneratedAny ? "squad_leader_sync" : "manual_edit");
    if (snap.fingerprint != tps::plan_history::CurrentFingerprint()) {
        tps::plan_history::CommitState(snap);
    }
}

void OnFrame(const DK2ML_Event*, void*) {
    if (!g_api) return;
    SyncOptionsFromConfig();
    bool inMission = tps::bridge::IsInMission();
    bool menuOpen = g_api->IsGameMenuOpen() != 0;
    const bool replaying = tps::bridge::IsReplaying();
    if (menuOpen && !g_prevMenuOpen) {
        // Opening Esc pause menu cleanly closes the F9 tactical panel and any inline cluster popup
        tps::ui::SetMainPanelOpen(false);
        tps::ui::CloseClusterPopup();
    }
    g_prevMenuOpen = menuOpen;

    // R28: capture game input when ImGui wants mouse/keyboard over ANY visible interactive window
    // OR while hovering/editing the interactive in-world Sequential Action Cluster Strip.
    bool anyInteractive = tps::ui::IsMainPanelOpen() ||
                          (!replaying && tps::ui::IsClusterPopupOpen()) ||
                          (!menuOpen && !replaying && tps::config::Get().showHudSpeedBar);
    bool wantCapture = inMission &&
                       (tps::sym::ShouldCaptureImGuiInput(anyInteractive, false) ||
                        (!menuOpen && !replaying && tps::ui::IsInteractingWithWorldOverlay()) ||
                        tps::ui::IsCapturingHotkey());
    if (wantCapture != g_capturingInput && dk2ml::CaptureInput(g_api, wantCapture)) {
        g_capturingInput = wantCapture;
    }

    if (!inMission) return;

    const auto& cfg = tps::config::Get();
    tps::bridge::ApplyExtendedCameraZoom(cfg.enableExtendedZoom, cfg.maxZoomInFactor, false);

    bool isCoop = tps::bridge::IsCoopGame();
    bool isHost = tps::bridge::IsLocalHost();
    std::vector<tps::TrooperSnapshot> troopers;
    if (!replaying) {
        troopers = tps::bridge::CollectClientTroopers();
        PruneStaleSquadMembersInPlanning(troopers);
        if (!menuOpen && !g_pendingNativeActions.empty()) {
            ProcessPendingNativeActions(troopers);
            troopers = tps::bridge::CollectClientTroopers();
        }
        const bool syncedFollowers = TickLiveSquadFollowerSync(troopers);
        TickPlanningHistory(troopers, syncedFollowers);
    }

    HandleHotkeysAndSquadClick(troopers, isCoop, isHost, replaying);

    tps::HoverPathInfo hoverInfo;
    if (!replaying && tps::config::Get().enablePathHover && !g_capturingInput && !menuOpen) {
        tps::ImVec2 mousePos{}, disp{};
        if (tps::sym::GetImGuiMousePos(mousePos, disp)) {
            hoverInfo = tps::path_hover::EvaluateHover(
                mousePos,
                tps::config::Get().hoverHitRadiusPx,
                troopers,
                tps::multi_action::GetAllQueues(),
                tps::sync_points::GetAllRules(),
                tps::squad_formation::GetAllSquads(),
                tps::bridge::WorldToScreen);
            // v1.2.1: If hovering near a native multi-action cluster (>= 2 nearby real native actions),
            // expose the cluster's sequential action types in the hover tooltip.
            if (hoverInfo.valid && hoverInfo.queuedActionTypes.empty()) {
                for (const auto& t : troopers) {
                    if (t.entityId != hoverInfo.trooperId) continue;
                    std::vector<const tps::RawActionWP*> reals;
                    for (const auto& a : t.actions) {
                        if (IsQueueableRealActionType(a.type) && (a.flags & 0x1u) == 0) {
                            reals.push_back(&a);
                        }
                    }
                    std::sort(reals.begin(), reals.end(),
                              [](const tps::RawActionWP* a, const tps::RawActionWP* b) { return a->wpIndex < b->wpIndex; });
                    size_t i = 0;
                    while (i < reals.size()) {
                        size_t j = i + 1;
                        while (j < reals.size()) {
                            float dx = reals[j]->origin.x - reals[j - 1]->origin.x;
                            float dz = reals[j]->origin.z - reals[j - 1]->origin.z;
                            const int32_t wpDiff = reals[j]->wpIndex - reals[j - 1]->wpIndex;
                            bool closePos = (dx * dx + dz * dz) <= (0.65f * 0.65f) && wpDiff <= 20;
                            bool closeWp = wpDiff <= 6;
                            if (closePos || closeWp) ++j;
                            else break;
                        }
                        if (j - i >= 2) {
                            bool hitCluster = false;
                            for (size_t k = i; k < j; ++k) {
                                float dx = reals[k]->origin.x - hoverInfo.worldPos.x;
                                float dz = reals[k]->origin.z - hoverInfo.worldPos.z;
                                if (std::abs(reals[k]->wpIndex - hoverInfo.nearestWpIndex) <= 5 ||
                                    (dx * dx + dz * dz) <= (0.65f * 0.65f)) {
                                    hitCluster = true;
                                    break;
                                }
                            }
                            if (hitCluster) {
                                for (size_t k = i; k < j; ++k) {
                                    hoverInfo.queuedActionTypes.push_back(reals[k]->type);
                                }
                                break;
                            }
                        }
                        i = j;
                    }
                    break;
                }
            }
        }
    }

    float curSpeed = tps::speed_control::GetTargetMultiplier();
    tps::ui::RenderFrame(troopers, hoverInfo, curSpeed, isCoop, isHost, menuOpen, replaying);
}

} // namespace

DK2ML_EXPORT int DK2ML_PluginInit(const DK2ML_API* api, const DK2ML_PluginInfo*) {
    if (!api) return 1;
    g_api = api;
    tps::bridge::Init(api);

    if (!dk2ml::ResolveAll(api)) {
        api->Log("Tactical Planning Suite: failed to resolve required symbols.");
        return 1;
    }

    const wchar_t* cfgDir = api->GetConfigDir();
    if (cfgDir && cfgDir[0] != L'\0') {
        g_configDir = cfgDir;
        tps::config::Load(g_configDir);
        tps::plan_staging::Init(g_configDir + L"plans\\");
    }

    auto& cfg = tps::config::Get();
    tps::speed_control::SetTargetMultiplier(cfg.savedSpeedMultiplier);
    tps::i18n::SetGameChineseDetected(tps::bridge::DetectChineseGameLocale());
    tps::i18n::SetLanguagePreference(cfg.language);
    SyncOptionsFromConfig();

    // NetBus setup using reliable GameClient::Net_AddNetworkCommand (bypasses 63-byte chat truncation)
    tps::net::Reset();
    tps::net::SetTransportSendFn([](const std::string& frame) {
        tps::bridge::SendClientModFrame(frame);
    });
    RegisterNetHandlers();
    tps::ui::Init();

    tps::ui::UiCallbacks cbs{};
    cbs.onBeforePlanMutate = [](const std::string& reason) {
        ++g_planMutateDepth;
        if (g_planMutateDepth == 1) {
            auto live = tps::bridge::CollectClientTroopers();
            EnsureCurrentBaseline(live, reason);
        }
    };
    cbs.onAfterPlanMutate = [](const std::string& reason) {
        if (g_planMutateDepth > 0) --g_planMutateDepth;
        if (g_planMutateDepth == 0) {
            auto live = tps::bridge::CollectClientTroopers();
            RefreshAllSquadLeaderHashes(live);
            CommitCurrentState(reason);
            if (reason.rfind("ui_plan_load", 0) == 0) {
                g_pendingRestoreSync = true;
                BeginPlanningSettleWindow(350);
            }
        }
    };
    cbs.onRegenerateSquadPaths = [](uint32_t squadId, const std::vector<tps::TrooperSnapshot>& troopers, bool manageUndo) -> bool {
        return RegenerateSquadPaths(squadId, troopers, manageUndo, "ui_squad_regen");
    };
    cbs.onRequestUndo = []() -> bool { return PerformUndo(); };
    cbs.onRequestRedo = []() -> bool { return PerformRedo(); };
    cbs.onSaveConfig = []() {
        SyncOptionsFromConfig();
        if (!g_configDir.empty()) tps::config::Save(g_configDir);
    };
    cbs.onAddNativeSequentialAction = [](uint32_t trooperId, int32_t afterWpIndex, int32_t actionType, int32_t invItem, uint32_t targetId) -> bool {
        if (trooperId == 0 || !IsQueueableRealActionType(actionType)) return false;
        g_pendingNativeActions.push_back(PendingNativeActionReq{
            trooperId, afterWpIndex, actionType, invItem, targetId, true, 0
        });
        return true;
    };
    cbs.onModifyNativeAction = [](uint32_t trooperId, int32_t wpIndex, int32_t oldType, int32_t newType, int32_t invItem, uint32_t targetId) -> bool {
        if (trooperId == 0 || !IsQueueableRealActionType(newType)) return false;
        auto live = tps::bridge::CollectClientTroopers();
        EnsureCurrentBaseline(live, "ui_modify_native_action");
        ScopedBoolGuard guard(g_modMountingAction);
        if (tps::bridge::ModifyNativeActionInPlace(trooperId, wpIndex, oldType, newType, invItem, targetId)) {
            BeginPlanningSettleWindow(250);
            return true;
        }
        return false;
    };
    cbs.onSwapNativeActionOrder = [](uint32_t trooperId, int32_t wpA, int32_t typeA, int32_t wpB, int32_t typeB) -> bool {
        if (trooperId == 0 || wpA == wpB) return false;
        auto live = tps::bridge::CollectClientTroopers();
        EnsureCurrentBaseline(live, "ui_swap_native_action");
        ScopedBoolGuard guard(g_modMountingAction);
        if (tps::bridge::SwapNativeActionOrder(trooperId, wpA, typeA, wpB, typeB)) {
            BeginPlanningSettleWindow(300);
            return true;
        }
        return false;
    };
    cbs.onDeleteNativeAction = [](uint32_t trooperId, int32_t wpIndex, int32_t actionType) -> bool {
        auto live = tps::bridge::CollectClientTroopers();
        EnsureCurrentBaseline(live, "ui_delete_native_action");
        ScopedBoolGuard guard(g_modMountingAction);
        if (tps::bridge::DeleteNativeAction(trooperId, wpIndex, actionType)) {
            BeginPlanningSettleWindow(250);
            return true;
        }
        return false;
    };
    tps::ui::SetCallbacks(std::move(cbs));

    auto addOpt = [&](DK2ML_Option& opt) {
        opt.structSize = sizeof(DK2ML_Option);
        return api->AddOption(&opt) == DK2ML_OK;
    };

    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_HEADER;
        o.label = "常规 / General";
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "语言 / Language";
        o.value = &g_optLang;
        o.choices = kLangChoices;
        o.choiceCount = 3;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "联机倍速权限 / Co-op Speed Control";
        o.value = &g_optCoopSpeed;
        o.choices = kCoopSpeedChoices;
        o.choiceCount = 3;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "组队修饰键 / Squad Modifier";
        o.value = &g_optSquadMod;
        o.choices = kSquadModChoices;
        o.choiceCount = 3;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_FLOAT;
        o.label = "队形间距 / Formation Spacing";
        o.value = &cfg.defaultFormationSpacing;
        o.min = 0.6f;
        o.max = 3.0f;
        o.format = "%.2f m";
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_FLOAT;
        o.label = "面板透明度 / Panel Opacity";
        o.value = &cfg.panelBgAlpha;
        o.min = 0.25f;
        o.max = 1.0f;
        o.format = "%.2f";
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BOOL;
        o.label = "扩展放大上限 / Extended Zoom-In";
        o.value = &cfg.enableExtendedZoom;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_FLOAT;
        o.label = "最大放大倍数 / Max Zoom-In";
        o.value = &cfg.maxZoomInFactor;
        o.min = 1.0f;
        o.max = 5.0f;
        o.format = "%.1fx";
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BOOL;
        o.label = "显示倍速条 / HUD Speed Bar";
        o.value = &cfg.showHudSpeedBar;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BOOL;
        o.label = "路线悬停状态 / Path Hover Tooltip";
        o.value = &cfg.enablePathHover;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_KEY;
        o.label = "开关战术面板 / Toggle Tactical Panel";
        o.value = &cfg.vkTogglePanel;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "分兵/汇合修饰键 / Split/Merge Modifier";
        o.value = &g_optSplitMergeMod;
        o.choices = kSplitMergeModChoices;
        o.choiceCount = 8;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_KEY;
        o.label = "分兵/汇合主键 / Split/Merge Key";
        o.value = &cfg.vkSquadSplitMerge;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BUTTON;
        o.label = "恢复默认设置 / Reset Defaults";
        o.onChange = OnResetOptionsClicked;
        addOpt(o);
    }

    if (api->apiVersion >= 2 && api->AddMenuButton) {
        DK2ML_MenuButton btn{};
        btn.structSize = sizeof(DK2ML_MenuButton);
        btn.label = "TPS";
        btn.tooltip = "战术规划增强套件 / Tactical Planning Suite";
        btn.onClick = [](void*, float, float, void*) { tps::ui::ToggleMainPanel(); };
        dk2ml::gui::AddMenuButton(api, btn);
    }

    if (!dk2ml::Hook(api, tps::sym::GameServer_Update, Pre_GameServerUpdate, nullptr)) {
        api->Log("Failed to hook GameServer::Update");
        return 2;
    }
    if (!dk2ml::Hook(api, tps::sym::Human_Server_UpdateWaypointsMove, Pre_HumanServerUpdateWaypointsMove, nullptr)) {
        api->Log("Failed to hook Human_Server::UpdateWaypointsMove");
        return 3;
    }
    if (tps::sym::ActionWP_Client_RequestActionWaypointCreation.Resolved()) {
        dk2ml::Hook(api, tps::sym::ActionWP_Client_RequestActionWaypointCreation,
                    Pre_ActionWPClientRequestCreation, nullptr);
    }
    if (tps::sym::ActionWP_Client_OnChangeAction.Resolved()) {
        dk2ml::Hook(api, tps::sym::ActionWP_Client_OnChangeAction,
                    Pre_ActionWPClientOnChangeAction, nullptr);
    }
    if (tps::sym::GameRenderer_GetPathUIScale.Resolved()) {
        dk2ml::Hook(api, tps::sym::GameRenderer_GetPathUIScale,
                    Pre_GameRendererGetPathUIScale, Post_GameRendererGetPathUIScale);
    }
    if (tps::sym::GameClient_AdvanceSnapshot.Resolved()) {
        dk2ml::Hook(api, tps::sym::GameClient_AdvanceSnapshot,
                    Pre_GameClientAdvanceSnapshot, Post_GameClientAdvanceSnapshot);
    }
    if (tps::sym::GameInput_CheckKeyboardEvents.Resolved()) {
        dk2ml::Hook(api, tps::sym::GameInput_CheckKeyboardEvents,
                    Pre_GameInputCheckKeyboardEvents, nullptr);
    }
    dk2ml::Hook(api, tps::sym::GameServer_Net_OnClientCommand, Pre_GameServerNetOnClientCommand, nullptr);
    dk2ml::Hook(api, tps::sym::GameClient_Net_ProcessCommand, Pre_GameClientNetProcessCommand, nullptr);

    if (!dk2ml::On(api, DK2ML_EVENT_FRAME, OnFrame) ||
        !dk2ml::On(api, DK2ML_EVENT_MAP_LOADED, OnMapLoaded)) {
        api->Log("Failed to subscribe to loader events");
        return 4;
    }

    {
        char symBuf[448];
        std::snprintf(symBuf, sizeof(symBuf),
                      "Tactical Planning Suite v1.2.6 initialized (OnDelete=%d SetProj=%d PathUIScale=%d SetTransform=%d GRCam=%d CamPos=%d ActPos=%d Scale=%d RO2D=%d/%d/%d CamFields=%d/%d/%d/%d/%d/%d AdvSnap=%d KeyEv=%d Replay=%d/%d/%d/%d/%d/%d ReplayEnums=%d/%d/%d/%d).",
                      tps::sym::ActionWP_Client_OnDelete.Resolved() ? 1 : 0,
                      tps::sym::Camera_SetProjectionPerspective.Resolved() ? 1 : 0,
                      tps::sym::GameRenderer_GetPathUIScale.Resolved() ? 1 : 0,
                      tps::sym::Entity_Common_SetTransform.Resolved() ? 1 : 0,
                      tps::sym::GameRenderer_m_camera.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_pos.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_actualPos.Resolved() ? 1 : 0,
                      tps::sym::Entity_Common_m_scale.Resolved() ? 1 : 0,
                      tps::sym::Entity_Client_m_pRenderObject2D.Resolved() ? 1 : 0,
                      tps::sym::RenderObject2D_scale.Resolved() ? 1 : 0,
                      tps::sym::RenderObject2D_bNeedsUpdate.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_minHeight.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_bounds.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_nearPlane.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_farPlane.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_fov.Resolved() ? 1 : 0,
                      tps::sym::Camera_m_aspectRatio.Resolved() ? 1 : 0,
                      tps::sym::GameClient_AdvanceSnapshot.Resolved() ? 1 : 0,
                      tps::sym::GameInput_CheckKeyboardEvents.Resolved() ? 1 : 0,
                      tps::sym::GameClient_m_flags.Resolved() ? 1 : 0,
                      tps::sym::GameClient_m_interpTimeSource.Resolved() ? 1 : 0,
                      tps::sym::GameClient_m_interpTimeTarget.Resolved() ? 1 : 0,
                      tps::sym::GameClient_m_interpGameTimeSource.Resolved() ? 1 : 0,
                      tps::sym::GameClient_m_interpGameTimeTarget.Resolved() ? 1 : 0,
                      tps::sym::GameCommon_m_gameState.Resolved() ? 1 : 0,
                      tps::sym::CGameFlagReplaying.Resolved() ? 1 : 0,
                      tps::sym::GameStateRunning.Resolved() ? 1 : 0,
                      tps::sym::GameStateEnded.Resolved() ? 1 : 0,
                      tps::sym::FlagDeploy.Resolved() ? 1 : 0);
        api->Log(symBuf);
    }
    return 0;
}
