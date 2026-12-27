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
                      "1.1.0",
                      "TacticalOps",
                      "https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066",
                      116);

namespace {

const DK2ML_API* g_api = nullptr;
std::wstring g_configDir;
bool g_capturingInput = false;
bool g_speedOverridden = false;
bool g_modMountingAction = false;
int g_planMutateDepth = 0;
using SteadyClock = std::chrono::steady_clock;
SteadyClock::time_point g_planningSettleUntil{};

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
    bool CheckCtrlShift(const DK2ML_API* api, int vk, bool allowFire) {
        if (vk <= 0) {
            wasDown = false;
            return false;
        }
        bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool fired = allowFire && down && !wasDown && ctrl && shift && !alt;
        wasDown = down;
        return fired;
    }
};

KeyEdge g_keyPanel;
KeyEdge g_keySpeedUp;
KeyEdge g_keySpeedDown;
KeyEdge g_keySpeedToggle;
KeyEdge g_keyQuickSave;
KeyEdge g_keyQuickLoad;
KeyEdge g_keySplitMerge;
KeyEdge g_keyUndo;
KeyEdge g_keyRedo;
bool g_squadClickWasDown = false;

// Backing ints for Modloader options; kept in sync with ModConfig
int g_optLang = 0;
int g_optCoopSpeed = 1;
int g_optSquadMod = 0; // 0=Alt, 1=Ctrl, 2=Shift
static const char* const kLangChoices[] = {"自动 / Auto", "简体中文", "English"};
static const char* const kCoopSpeedChoices[] = {
    "仅房主 / Host Only",
    "房主主导 / Host + Vote",
    "任意玩家 / Any Player"
};
static const char* const kSquadModChoices[] = {"Alt", "Ctrl", "Shift"};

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
}

void OnOptionChanged(const DK2ML_Option*, void*) {
    auto& cfg = tps::config::Get();
    cfg.language = static_cast<tps::Language>(g_optLang);
    cfg.coopSpeedPerm = static_cast<tps::CoopSpeedPermission>(g_optCoopSpeed);
    cfg.vkSquadModifier = SquadModChoiceToVk(g_optSquadMod);
    cfg.panelBgAlpha = std::clamp(cfg.panelBgAlpha, 0.25f, 1.0f);
    tps::i18n::SetLanguagePreference(cfg.language);
    tps::config::Save(g_configDir);
}

void OnResetOptionsClicked(const DK2ML_Option*, void*) {
    tps::config::ResetDefaults();
    SyncOptionsFromConfig();
    tps::i18n::SetLanguagePreference(tps::config::Get().language);
    tps::config::Save(g_configDir);
}

// Track active mounted ActionWP_Server* per (trooperId, wpIndex) to prevent deadlocks
// if an action finishes synchronously or is destroyed outside ActionWP_Server::Update.
std::unordered_map<uint64_t, void*> g_activeMultiActionPtrs;

// Track last synced leader path hash per squad for live auto-regeneration in Planning Mode.
std::unordered_map<uint32_t, uint64_t> g_lastSquadLeaderHash;

uint64_t MakeMultiActionKey(uint32_t trooperId, int32_t wpIndex) {
    return (static_cast<uint64_t>(trooperId) << 32) | static_cast<uint32_t>(wpIndex);
}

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

void RefreshAllSquadLeaderHashes(const std::vector<tps::TrooperSnapshot>& troopers) {
    g_lastSquadLeaderHash.clear();
    const auto squads = tps::squad_formation::GetAllSquads();
    for (const auto& sq : squads) {
        if (sq.memberIds.empty()) continue;
        uint32_t leaderId = sq.memberIds[0];
        for (const auto& t : troopers) {
            if (t.entityId == leaderId) {
                g_lastSquadLeaderHash[sq.squadId] = HashPathPoints(t.pathPoints);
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
    tps::plan_history::EnsureBaseline(CaptureCurrentPlanningSnapshot(troopers, reason));
}

void CommitCurrentState(const std::string& reason) {
    if (tps::bridge::GetGameTimeMs() != 0) return;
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
    g_activeMultiActionPtrs.clear();

    // Refresh leader path hashes and pause auto-commit/promotion until server replicates actions back
    auto refreshed = tps::bridge::CollectClientTroopers();
    RefreshAllSquadLeaderHashes(refreshed);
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
    if (!leader || leader->pathPoints.empty()) return false;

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

    auto generated = tps::squad_formation::GenerateFormationPaths(
        *sq, leader->pathPoints, isClear, closestClear, &existingPaths, &memberOrigins, lineHits);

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

    g_lastSquadLeaderHash[squadId] = HashPathPoints(leader->pathPoints);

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

void ExecuteMultiActionChain(uint32_t trooperId, int32_t wpIndex, tps::RawActionWP currentAction) {
    const uint64_t key = MakeMultiActionKey(trooperId, wpIndex);
    bool synced = false;
    ScopedBoolGuard guard(g_modMountingAction);
    for (int step = 0; step < 16; ++step) {
        bool completedImmediately = false;
        void* awp = tps::bridge::MountAndTriggerServerAction(trooperId, currentAction, completedImmediately);
        if (!awp || completedImmediately) {
            g_activeMultiActionPtrs.erase(key);
            synced = true;
            if (step + 1 >= 16) {
                // Leave next item unmounted for the following tick so we never consume without mounting
                break;
            }
            tps::RawActionWP nextAction{};
            if (!tps::multi_action::OnMountedActionCompleted(trooperId, wpIndex, nextAction)) {
                break;
            }
            currentAction = nextAction;
        } else {
            g_activeMultiActionPtrs[key] = awp;
            break;
        }
    }
    if (synced) {
        tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
    }
}

bool HasActiveOrPendingNativeServerAction(uint32_t trooperId, int32_t wpIndex, const tps::Vec3& anchor) {
    if (!tps::sym::ActionWP_Server_typeList.Resolved()) return false;
    auto* head = &(*tps::sym::ActionWP_Server_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxServerHumanWalk) {
        if (node->owner) {
            bool triggered = tps::sym::ActionWP_Server_m_alreadyTriggered(node->owner);
            bool started = tps::sym::ActionWP_Server_m_actionStarted(node->owner);
            const auto& raw = tps::sym::ActionWP_Server_m_action(node->owner);
            if ((!triggered || started) && raw.ownerId == trooperId && IsQueueableRealActionType(raw.type)) {
                bool sameIdx = (wpIndex >= 0 && raw.wpIndex == wpIndex);
                float dx = raw.origin.x - anchor.x;
                float dz = raw.origin.z - anchor.z;
                bool nearPos = (dx * dx + dz * dz) <= (0.45f * 0.45f);
                if (sameIdx || nearPos) return true;
            }
        }
        node = node->next;
    }
    return false;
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

void PromoteDeletedNativeFirstActionsInPlanning(const std::vector<tps::TrooperSnapshot>& troopers) {
    if (troopers.empty() || tps::bridge::GetGameTimeMs() != 0 || IsInPlanningSettleWindow()) return;
    auto queues = tps::multi_action::GetAllQueues();
    bool promotedAny = false;
    for (const auto& q : queues) {
        if (!q.hasNativeFirst) continue;
        const tps::TrooperSnapshot* owner = nullptr;
        for (const auto& t : troopers) {
            if (t.entityId == q.trooperId) { owner = &t; break; }
        }
        if (!owner) continue;
        bool hasNative = false;
        for (const auto& a : owner->actions) {
            if (!IsQueueableRealActionType(a.type)) continue;
            bool sameIdx = (q.wpIndex >= 0 && a.wpIndex == q.wpIndex);
            float dx = a.origin.x - q.anchorPos.x;
            float dz = a.origin.z - q.anchorPos.z;
            bool nearPos = (dx * dx + dz * dz) <= (0.45f * 0.45f);
            if (sameIdx || nearPos) {
                hasNative = true;
                break;
            }
        }
        if (!hasNative) {
            if (tps::multi_action::PromoteNativeFirstToQueue(q.trooperId, q.wpIndex)) {
                promotedAny = true;
            }
        }
    }
    if (promotedAny) {
        tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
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

int Pre_ActionWPClientOnChangeAction(DK2ML_Regs* regs, void*) {
    if (g_modMountingAction || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;
    void* awpClient = dk2ml::Arg<void*>(regs, 0);
    int32_t newType = dk2ml::Arg<int32_t>(regs, 1);
    int32_t invItem = dk2ml::Arg<int32_t>(regs, 2);
    uint32_t targetId = dk2ml::Arg<uint32_t>(regs, 3);
    if (!awpClient || !IsQueueableRealActionType(newType)) return DK2ML_CALL_ORIGINAL;

    // Never intercept if s_potential isn't resolved or this is a brand-new potential action
    if (!tps::sym::ActionWP_Client_s_potential.Resolved() ||
        *tps::sym::ActionWP_Client_s_potential == awpClient) {
        return DK2ML_CALL_ORIGINAL;
    }

    const auto& existing = tps::sym::ActionWP_Client_m_action(awpClient);
    if (existing.ownerId == 0 || !IsQueueableRealActionType(existing.type)) {
        return DK2ML_CALL_ORIGINAL;
    }

    auto troopers = tps::bridge::CollectClientTroopers();
    EnsureCurrentBaseline(troopers, "inworld_ma_change");

    tps::QueuedAction qa{};
    qa.actionType = newType;
    qa.inventoryItem = invItem;
    qa.targetEntityId = targetId;
    qa.direction = existing.direction;
    qa.targetPos = existing.v1;
    qa.extraVec = existing.v2;
    qa.goCode = (newType == 7) ? 1 : existing.gocode;
    qa.waitForClearTime = existing.waitForClearTime;

    uint32_t qid = tps::multi_action::AppendFollowUpAfterNative(
        existing.ownerId, existing.wpIndex, existing.origin, qa);
    if (qid != 0) {
        tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
        CommitCurrentState("inworld_ma_change");
        std::string toast = std::string(tps::i18n::Tr("toast_action_queued")) + " (" +
                            tps::i18n::ActionTypeLabel(newType) + ")";
        tps::ui::SetStatusToast(toast);
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

int Pre_HumanServerOnPlayerRequestedWaypointCreation(DK2ML_Regs* regs, void*) {
    if (g_modMountingAction || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;
    void* hs = dk2ml::Arg<void*>(regs, 0);
    const tps::RawActionWP* incoming = dk2ml::Arg<const tps::RawActionWP*>(regs, 2);
    if (!hs || !incoming || !IsQueueableRealActionType(incoming->type)) return DK2ML_CALL_ORIGINAL;

    uint32_t trooperId = tps::sym::Entity_Common_m_id(hs);
    if (tps::bridge::IsServerActionRebuildExempt(trooperId)) {
        return DK2ML_CALL_ORIGINAL;
    }
    int32_t existingWpIdx = -1;
    tps::Vec3 existingAnchor{};
    if (!tps::bridge::FindPendingServerActionAtWaypoint(
            trooperId, incoming->wpIndex, incoming->origin, existingWpIdx, existingAnchor)) {
        return DK2ML_CALL_ORIGINAL;
    }

    const bool isLocalTrooper = tps::bridge::IsTrooperLocalControlled(trooperId);
    if (isLocalTrooper) {
        auto troopers = tps::bridge::CollectClientTroopers();
        EnsureCurrentBaseline(troopers, "inworld_ma_create");
    }

    tps::QueuedAction qa{};
    qa.actionType = incoming->type;
    qa.targetEntityId = incoming->targetId;
    qa.inventoryItem = incoming->inventoryItem;
    qa.direction = incoming->direction;
    qa.targetPos = incoming->v1;
    qa.extraVec = incoming->v2;
    qa.goCode = incoming->gocode;
    qa.waitForClearTime = incoming->waitForClearTime;

    uint32_t qid = tps::multi_action::AppendFollowUpAfterNative(
        trooperId, existingWpIdx, existingAnchor, qa);
    if (qid != 0) {
        tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
        if (isLocalTrooper) {
            CommitCurrentState("inworld_ma_create");
            std::string toast = std::string(tps::i18n::Tr("toast_action_queued")) + " (" +
                                tps::i18n::ActionTypeLabel(incoming->type) + ")";
            tps::ui::SetStatusToast(toast);
        }
        regs->rax = 0;
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

int Pre_GameServerUpdate(DK2ML_Regs* regs, void*) {
    void* server = dk2ml::Arg<void*>(regs, 0);
    if (!server) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    bool paused = tps::bridge::IsGamePaused();
    bool replaying = dk2ml::IsReplaying(g_api);

    // 1. Speed multiplier with clean restoration when disabled/replaying
    uint32_t flags = tps::sym::GameCommon_m_gameFlags(server);
    bool vanillaSlowMo = (flags & static_cast<uint32_t>(tps::sym::FlagSlowMo.Get())) != 0;
    if (cfg.enableSpeedControl && !replaying && !paused && !vanillaSlowMo) {
        float eff = tps::speed_control::GetEffectiveMultiplier(false, false, false);
        if (eff > 0.05f && (eff < 0.999f || eff > 1.001f || g_speedOverridden)) {
            tps::sym::GameServer_m_gameSpeed(server) = eff;
            g_speedOverridden = (eff < 0.999f || eff > 1.001f);
        }
    } else if (g_speedOverridden && (!cfg.enableSpeedControl || replaying)) {
        tps::sym::GameServer_m_gameSpeed(server) = 1.0f;
        g_speedOverridden = false;
    }

    // 2. Authoritative custom SyncPoint evaluation & MultiAction initial mount on host
    if ((cfg.enableSyncPoints || cfg.enableMultiAction) && !paused && !replaying) {
        int32_t gameTime = tps::sym::GameCommon_m_gameTime(server);

        // First scan ALL active mounted multi-actions regardless of curIdx drift
        if (cfg.enableMultiAction && !g_activeMultiActionPtrs.empty()) {
            std::vector<uint64_t> completedKeys;
            for (const auto& kv : g_activeMultiActionPtrs) {
                void* awp = kv.second;
                bool done = !tps::bridge::IsServerActionAlive(awp);
                if (!done) {
                    bool started = tps::sym::ActionWP_Server_m_actionStarted(awp);
                    bool triggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
                    const auto& raw = tps::sym::ActionWP_Server_m_action(awp);
                    if (!started && (triggered || (raw.flags & 0x3u) != 0)) {
                        done = true;
                    }
                }
                if (done) completedKeys.push_back(kv.first);
            }
            for (uint64_t mkey : completedKeys) {
                g_activeMultiActionPtrs.erase(mkey);
                uint32_t tid = static_cast<uint32_t>(mkey >> 32);
                int32_t wpIdx = static_cast<int32_t>(static_cast<uint32_t>(mkey & 0xFFFFFFFFull));
                tps::RawActionWP nextAction{};
                if (tps::multi_action::OnMountedActionCompleted(tid, wpIdx, nextAction)) {
                    ExecuteMultiActionChain(tid, wpIdx, nextAction);
                } else {
                    tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
                }
            }
        }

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

                    // Mount & trigger first pending queued action once trooper arrives at anchorPos
                    if (cfg.enableMultiAction) {
                        bool hasAnyActiveForTrooper = false;
                        for (const auto& kv : g_activeMultiActionPtrs) {
                            if ((kv.first >> 32) == id) {
                                hasAnyActiveForTrooper = true;
                                break;
                            }
                        }
                        if (!hasAnyActiveForTrooper) {
                            // Defensive fallback: if native Action #1 finished synchronously without Update()
                            if (gameTime > 0) {
                                const auto* q = tps::multi_action::FindQueue(id, curIdx);
                                if (q && q->hasNativeFirst && !q->completed) {
                                    float dx = origin.x - q->anchorPos.x;
                                    float dz = origin.z - q->anchorPos.z;
                                    if ((dx * dx + dz * dz) <= (0.50f * 0.50f) &&
                                        !HasActiveOrPendingNativeServerAction(id, curIdx, q->anchorPos)) {
                                        tps::RawActionWP firstFollowUp{};
                                        if (tps::multi_action::OnNativeFirstActionCompleted(id, curIdx, firstFollowUp)) {
                                            ExecuteMultiActionChain(id, curIdx, firstFollowUp);
                                            tps::net::Broadcast(tps::net::MsgType::MultiActionSync,
                                                                tps::multi_action::EncodeAllQueues());
                                        }
                                    }
                                }
                            }
                            tps::RawActionWP firstAction{};
                            if (tps::multi_action::TryConsumePendingMount(id, curIdx, origin, firstAction)) {
                                ExecuteMultiActionChain(id, curIdx, firstAction);
                            }
                        }
                    }
                }
                node = node->next;
            }
        }
        if (cfg.enableSyncPoints) {
            auto releasedIds = tps::sync_points::EvaluateTick(gameTime, progress);
            for (uint32_t sid : releasedIds) {
                tps::net::Broadcast(tps::net::MsgType::SyncRuleRelease, std::to_string(sid));
            }
        }
    }

    return DK2ML_CALL_ORIGINAL;
}

int Pre_HumanServerUpdateWaypointsMove(DK2ML_Regs* regs, void*) {
    void* hs = dk2ml::Arg<void*>(regs, 0);
    if (!hs) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    if (!cfg.enableSyncPoints && !cfg.enableMultiAction) return DK2ML_CALL_ORIGINAL;

    uint32_t id = tps::sym::Entity_Common_m_id(hs);
    int wpOff = tps::sym::Human_Server_m_waypoints.Offset();
    int32_t curIdx = dk2ml::At<int32_t>(hs, wpOff + tps::sym::Waypoints_m_iCurrentIndex.Offset());
    tps::Vec3 origin = tps::sym::Entity_Common_m_origin(hs);

    if (cfg.enableSyncPoints && tps::sync_points::ShouldTrooperWaitAt(id, curIdx, origin)) {
        return DK2ML_SKIP_ORIGINAL;
    }
    if (cfg.enableMultiAction) {
        for (const auto& kv : g_activeMultiActionPtrs) {
            if ((kv.first >> 32) == id) return DK2ML_SKIP_ORIGINAL;
        }
        if (tps::multi_action::ShouldHoldTrooperAtWaypoint(id, curIdx, origin)) {
            return DK2ML_SKIP_ORIGINAL;
        }
    }
    return DK2ML_CALL_ORIGINAL;
}

int Pre_ActionWPServerUpdate(DK2ML_Regs* regs, void*) {
    regs->scratch[0] = 0;
    regs->scratch[1] = 0;
    regs->scratch[2] = 0;
    regs->scratch[3] = 0;

    void* awp = dk2ml::Arg<void*>(regs, 0);
    if (!awp || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;

    const auto& raw = tps::sym::ActionWP_Server_m_action(awp);
    bool wasStarted = tps::sym::ActionWP_Server_m_actionStarted(awp);
    bool wasTriggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
    bool isRealAction = IsQueueableRealActionType(raw.type);

    regs->scratch[0] = reinterpret_cast<uint64_t>(awp);
    regs->scratch[1] = (wasStarted ? 1ull : 0ull) | (wasTriggered ? 2ull : 0ull) | (isRealAction ? 4ull : 0ull);
    regs->scratch[2] = raw.ownerId;
    regs->scratch[3] = static_cast<uint64_t>(static_cast<uint32_t>(raw.wpIndex));
    return DK2ML_CALL_ORIGINAL;
}

void Post_ActionWPServerUpdate(DK2ML_Regs* regs, void*) {
    void* awp = reinterpret_cast<void*>(regs->scratch[0]);
    if (!awp || !tps::config::Get().enableMultiAction) return;

    uint32_t ownerId = static_cast<uint32_t>(regs->scratch[2]);
    int32_t wpIndex = static_cast<int32_t>(static_cast<uint32_t>(regs->scratch[3]));
    bool wasStarted = (regs->scratch[1] & 1ull) != 0;
    bool wasTriggered = (regs->scratch[1] & 2ull) != 0;
    bool isRealAction = (regs->scratch[1] & 4ull) != 0;

    bool completed = false;
    if (!tps::bridge::IsServerActionAlive(awp)) {
        // ActionWP deleted itself after completing its execution
        completed = wasStarted || wasTriggered;
    } else {
        bool nowStarted = tps::sym::ActionWP_Server_m_actionStarted(awp);
        bool nowTriggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
        // Either finished a multi-tick action (started->stopped) or instant trigger completed
        completed = (wasStarted && !nowStarted) || (!wasTriggered && nowTriggered && !nowStarted);
    }

    if (completed) {
        const uint64_t mkey = MakeMultiActionKey(ownerId, wpIndex);
        auto it = g_activeMultiActionPtrs.find(mkey);
        if (it != g_activeMultiActionPtrs.end() && it->second == awp) {
            g_activeMultiActionPtrs.erase(it);
            tps::RawActionWP nextAction{};
            if (tps::multi_action::OnMountedActionCompleted(ownerId, wpIndex, nextAction)) {
                ExecuteMultiActionChain(ownerId, wpIndex, nextAction);
            } else {
                tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
            }
        } else if (isRealAction) {
            // Only a real native Action #1 (never LookAtDir/Point) triggers follow-up queue handoff
            tps::RawActionWP firstFollowUp{};
            if (tps::multi_action::OnNativeFirstActionCompleted(ownerId, wpIndex, firstFollowUp)) {
                ExecuteMultiActionChain(ownerId, wpIndex, firstFollowUp);
                tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
            }
        }
    }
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

    uint32_t allMask = static_cast<uint32_t>(tps::sym::NetMaskAll.Get());
    uint32_t senderBit = (senderIdx < 4u) ? (1u << senderIdx) : 0u;
    uint32_t targetMask = (decoded && env.type == tps::net::MsgType::Hello)
        ? (allMask & ~senderBit)
        : (tps::net::GetModdedPeerMask() & ~senderBit);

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
        std::vector<tps::WaypointActionQueue> queues;
        if (tps::multi_action::DecodeAllQueues(env.payload, queues)) {
            g_activeMultiActionPtrs.clear();
            tps::multi_action::ReplaceAllQueues(queues);
        }
    });
    tps::net::RegisterHandler(tps::net::MsgType::SyncRuleSync, [](const tps::net::Envelope& env) {
        std::vector<tps::SyncPointRule> rules;
        if (tps::sync_points::DecodeAllRules(env.payload, rules)) {
            tps::sync_points::ReplaceAllRules(rules);
        }
    });
    tps::net::RegisterHandler(tps::net::MsgType::SyncRuleRelease, [](const tps::net::Envelope& env) {
        uint32_t sid = static_cast<uint32_t>(std::strtoul(env.payload.c_str(), nullptr, 10));
        if (sid != 0) tps::sync_points::MarkRuleReleased(sid);
    });
    tps::net::RegisterHandler(tps::net::MsgType::SquadSync, [](const tps::net::Envelope& env) {
        std::vector<tps::SquadGroup> squads;
        if (tps::squad_formation::DecodeAllSquads(env.payload, squads)) {
            tps::squad_formation::ReplaceAllSquads(squads);
        }
    });
}

void OnMapLoaded(const DK2ML_Event*, void*) {
    tps::multi_action::Reset();
    g_activeMultiActionPtrs.clear();
    g_lastSquadLeaderHash.clear();
    tps::sync_points::Reset();
    tps::squad_formation::Reset();
    tps::speed_control::Reset();
    tps::plan_history::Reset(50);
    tps::bridge::ResetIconCache();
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

void HandleHotkeysAndSquadClick(const std::vector<tps::TrooperSnapshot>& troopers, bool isCoop, bool isHost) {
    if (!g_api) return;
    const auto& cfg = tps::config::Get();
    bool menuOpen = g_api->IsGameMenuOpen() != 0;
    bool typingInImGui = tps::sym::WantImGuiKeyboardCapture();
    bool allowPlain = !menuOpen && !typingInImGui;
    bool inPlanning = tps::bridge::GetGameTimeMs() == 0;

    // Always poll edge trackers unconditionally so no stale edge fires after closing menus/inputs
    if (g_keyPanel.CheckPlain(g_api, cfg.vkTogglePanel, !menuOpen)) {
        tps::ui::ToggleMainPanel();
    }

    // Undo / Redo (Ctrl+Z / Ctrl+Y in Planning Mode)
    if (g_keyUndo.CheckCtrl(g_api, cfg.vkUndo, inPlanning && allowPlain)) {
        bool ok = PerformUndo();
        tps::ui::SetStatusToast(tps::i18n::Tr(ok ? "toast_undo_done" : "toast_undo_unavailable"));
    }
    if (g_keyRedo.CheckCtrl(g_api, cfg.vkRedo, inPlanning && allowPlain)) {
        bool ok = PerformRedo();
        tps::ui::SetStatusToast(tps::i18n::Tr(ok ? "toast_redo_done" : "toast_redo_unavailable"));
    }

    bool canSpeed = cfg.enableSpeedControl && allowPlain &&
                    tps::speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm));
    if (g_keySpeedUp.CheckPlain(g_api, cfg.vkSpeedUp, canSpeed)) {
        tps::speed_control::StepUp();
        tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                            tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
    }
    if (g_keySpeedDown.CheckPlain(g_api, cfg.vkSpeedDown, canSpeed)) {
        tps::speed_control::StepDown();
        tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                            tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
    }
    if (g_keySpeedToggle.CheckPlain(g_api, cfg.vkSpeedToggle, canSpeed)) {
        tps::speed_control::ToggleNormalAndCustom(cfg.defaultCustomSpeed);
        tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                            tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
    }

    int slot = tps::plan_staging::GetActiveQuickSlot();
    std::string slotId = "quick_" + std::to_string(slot + 1);
    if (g_keyQuickSave.CheckPlain(g_api, cfg.vkQuickSavePlan, cfg.enablePlanStaging && allowPlain)) {
        if (tps::plan_staging::CaptureAndSaveCurrentPlan(
                slotId, "Slot " + std::to_string(slot + 1), troopers,
                tps::multi_action::GetAllQueues(),
                tps::sync_points::GetAllRules(),
                tps::squad_formation::GetAllSquads())) {
            tps::ui::SetStatusToast(tps::i18n::Tr("toast_plan_saved"));
        }
    }
    if (g_keyQuickLoad.CheckPlain(g_api, cfg.vkQuickLoadPlan, cfg.enablePlanStaging && allowPlain)) {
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
            tps::multi_action::ReplaceAllQueues(loaded.multiActions);
            tps::sync_points::ReplaceAllRules(loaded.syncRules);
            tps::squad_formation::ReplaceAllSquads(loaded.squads);
            auto refreshed = tps::bridge::CollectClientTroopers();
            RefreshAllSquadLeaderHashes(refreshed);
            CommitCurrentState("quick_load");
            BeginPlanningSettleWindow(350);
            tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
            tps::net::Broadcast(tps::net::MsgType::SyncRuleSync, tps::sync_points::EncodeAllRules());
            tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
            tps::ui::SetStatusToast(tps::i18n::Tr("toast_plan_loaded"));
        }
    }

    // Ctrl+Shift+M toggles Split/Merge point at active squad leader's last waypoint
    if (g_keySplitMerge.CheckCtrlShift(g_api, cfg.vkSquadSplitMerge, cfg.enableSquadFormation && allowPlain)) {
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
                    mergeSyncId = tps::sync_points::CreateAllReachBarrierRule(
                        sq->name + " Merge", participants, 0);
                }
                tps::squad_formation::MarkMergePoint(sid, wpIdx, true, mergeSyncId);
                if (mergeSyncId != 0) {
                    tps::net::Broadcast(tps::net::MsgType::SyncRuleSync, tps::sync_points::EncodeAllRules());
                }
            } else {
                tps::squad_formation::MarkSplitPoint(sid, wpIdx);
            }
            tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
            RegenerateSquadPaths(sid, troopers, false, "hotkey_split_merge");
            CommitCurrentState("hotkey_split_merge");
        }
    }

    // Configurable modifier (default Alt) + Left Click on a trooper toggles squad membership
    // and immediately generates follower paths.
    bool lmb = g_api->IsGameFocused() && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    bool modHeld = IsSquadModifierPressedExclusive(cfg.vkSquadModifier);
    bool edge = cfg.enableSquadFormation && !menuOpen && !g_capturingInput &&
                modHeld && lmb && !g_squadClickWasDown;
    g_squadClickWasDown = lmb;

    if (edge) {
        tps::ImVec2 mousePos{}, disp{};
        if (tps::sym::GetImGuiMousePos(mousePos, disp)) {
            uint32_t bestId = 0;
            float bestDistSq = 30.0f * 30.0f;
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
                    CommitCurrentState("squad_hotkey_toggle");
                    tps::ui::SetStatusToast(tps::i18n::Tr(
                        generated ? "toast_formation_generated" : "toast_squad_member_updated"));
                }
            }
        }
    }
}

void TickPlanningSyncAndHistory(std::vector<tps::TrooperSnapshot>& troopers) {
    if (!g_api || tps::bridge::GetGameTimeMs() != 0 || troopers.empty() || IsInPlanningSettleWindow()) return;

    const auto& cfg = tps::config::Get();
    bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool rmbDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (lmbDown || rmbDown || g_api->IsGameMenuOpen() != 0) return;

    // 1. Seed initial baseline snapshot once troopers exist in Planning Mode
    if (tps::plan_history::CurrentFingerprint() == 0) {
        EnsureCurrentBaseline(troopers, "initial");
        RefreshAllSquadLeaderHashes(troopers);
        return;
    }

    // 2. Live leader-path auto-sync for all active squads when user finishes dragging leader's path
    bool regeneratedAny = false;
    if (cfg.enableSquadFormation && !g_capturingInput) {
        const auto squads = tps::squad_formation::GetAllSquads();
        for (const auto& sq : squads) {
            if (!sq.active || sq.memberIds.size() < 2) continue;
            uint32_t leaderId = sq.memberIds[0];
            for (const auto& t : troopers) {
                if (t.entityId == leaderId && t.localControlled) {
                    uint64_t h = HashPathPoints(t.pathPoints);
                    auto it = g_lastSquadLeaderHash.find(sq.squadId);
                    if (it == g_lastSquadLeaderHash.end()) {
                        g_lastSquadLeaderHash[sq.squadId] = h;
                    } else if (it->second != h) {
                        it->second = h;
                        if (!t.pathPoints.empty()) {
                            if (RegenerateSquadPaths(sq.squadId, troopers, false, "leader_path_changed")) {
                                regeneratedAny = true;
                            }
                        }
                    }
                    break;
                }
            }
        }
    }

    if (regeneratedAny) {
        troopers = tps::bridge::CollectClientTroopers();
    }

    // 3. Auto-commit manual planning edits (dragged paths, native actions, or squad auto-sync)
    auto snap = CaptureCurrentPlanningSnapshot(troopers, regeneratedAny ? "squad_leader_sync" : "manual_edit");
    if (snap.fingerprint != tps::plan_history::CurrentFingerprint()) {
        tps::plan_history::CommitState(snap);
    }
}

void OnFrame(const DK2ML_Event*, void*) {
    if (!g_api) return;
    SyncOptionsFromConfig();
    bool inMission = tps::bridge::IsInMission();

    // R28: capture game input when ImGui wants mouse/keyboard over ANY interactive window (main panel OR HUD bar)
    bool anyInteractive = tps::ui::IsMainPanelOpen() || tps::config::Get().showHudSpeedBar;
    bool wantCapture = inMission && tps::sym::ShouldCaptureImGuiInput(anyInteractive, false);
    if (wantCapture != g_capturingInput && dk2ml::CaptureInput(g_api, wantCapture)) {
        g_capturingInput = wantCapture;
    }

    if (!inMission) return;

    bool isCoop = tps::bridge::IsCoopGame();
    bool isHost = tps::bridge::IsLocalHost();
    auto troopers = tps::bridge::CollectClientTroopers();
    PruneStaleSquadMembersInPlanning(troopers);
    PromoteDeletedNativeFirstActionsInPlanning(troopers);
    TickPlanningSyncAndHistory(troopers);

    HandleHotkeysAndSquadClick(troopers, isCoop, isHost);

    tps::HoverPathInfo hoverInfo;
    if (tps::config::Get().enablePathHover && !g_capturingInput && !g_api->IsGameMenuOpen()) {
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
        }
    }

    float curSpeed = tps::speed_control::GetTargetMultiplier();
    tps::ui::RenderFrame(troopers, hoverInfo, curSpeed, isCoop, isHost);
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
        o.min = 0.8f;
        o.max = 2.5f;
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
    if (tps::sym::ActionWP_Server_Update.Resolved()) {
        dk2ml::Hook(api, tps::sym::ActionWP_Server_Update, Pre_ActionWPServerUpdate, Post_ActionWPServerUpdate);
    }
    if (tps::sym::Human_Server_OnPlayerRequestedWaypointCreation.Resolved()) {
        dk2ml::Hook(api, tps::sym::Human_Server_OnPlayerRequestedWaypointCreation,
                    Pre_HumanServerOnPlayerRequestedWaypointCreation, nullptr);
    }
    if (tps::sym::ActionWP_Client_OnChangeAction.Resolved()) {
        dk2ml::Hook(api, tps::sym::ActionWP_Client_OnChangeAction,
                    Pre_ActionWPClientOnChangeAction, nullptr);
    }
    dk2ml::Hook(api, tps::sym::GameServer_Net_OnClientCommand, Pre_GameServerNetOnClientCommand, nullptr);
    dk2ml::Hook(api, tps::sym::GameClient_Net_ProcessCommand, Pre_GameClientNetProcessCommand, nullptr);

    if (!dk2ml::On(api, DK2ML_EVENT_FRAME, OnFrame) ||
        !dk2ml::On(api, DK2ML_EVENT_MAP_LOADED, OnMapLoaded)) {
        api->Log("Failed to subscribe to loader events");
        return 4;
    }

    api->Log("Tactical Planning Suite v1.1.0 initialized.");
    return 0;
}
