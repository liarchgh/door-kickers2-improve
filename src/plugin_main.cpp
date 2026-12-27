#include <windows.h>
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
#include "features/plan_staging.h"
#include "features/speed_control.h"
#include "features/squad_formation.h"
#include "features/sync_points.h"
#include "net/net_bus.h"
#include "ui/overlay_ui.h"

DK2ML_PLUGIN_MANIFEST(DK2ML_API_VERSION,
                      "Tactical Planning Suite",
                      "1.0.0",
                      "TacticalOps",
                      "https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066",
                      116);

namespace {

const DK2ML_API* g_api = nullptr;
std::wstring g_configDir;
bool g_capturingInput = false;
bool g_speedOverridden = false;

constexpr int kMaxServerHumanWalk = 2048;

// Hotkey edge trackers (strict R27 compliance: plain keys ignore Ctrl/Alt/Shift; always update wasDown)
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
bool g_ctrlClickWasDown = false;

// Backing ints for Modloader options; kept in sync with ModConfig
int g_optLang = 0;
int g_optCoopSpeed = 1;
static const char* const kLangChoices[] = {"自动 / Auto", "简体中文", "English"};
static const char* const kCoopSpeedChoices[] = {
    "仅房主 / Host Only",
    "房主主导 / Host + Vote",
    "任意玩家 / Any Player"
};

void SyncOptionsFromConfig() {
    const auto& cfg = tps::config::Get();
    g_optLang = static_cast<int>(cfg.language);
    g_optCoopSpeed = static_cast<int>(cfg.coopSpeedPerm);
}

void OnOptionChanged(const DK2ML_Option*, void*) {
    auto& cfg = tps::config::Get();
    cfg.language = static_cast<tps::Language>(g_optLang);
    cfg.coopSpeedPerm = static_cast<tps::CoopSpeedPermission>(g_optCoopSpeed);
    tps::i18n::SetLanguagePreference(cfg.language);
    tps::config::Save(g_configDir);
}

void OnResetOptionsClicked(const DK2ML_Option*, void*) {
    tps::config::ResetDefaults();
    SyncOptionsFromConfig();
    tps::i18n::SetLanguagePreference(tps::config::Get().language);
    tps::config::Save(g_configDir);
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

// Track active mounted ActionWP_Server* per (trooperId, wpIndex) to prevent deadlocks
// if an action finishes synchronously or is destroyed outside ActionWP_Server::Update.
std::unordered_map<uint64_t, void*> g_activeMultiActionPtrs;

uint64_t MakeMultiActionKey(uint32_t trooperId, int32_t wpIndex) {
    return (static_cast<uint64_t>(trooperId) << 32) | static_cast<uint32_t>(wpIndex);
}

void ExecuteMultiActionChain(uint32_t trooperId, int32_t wpIndex, tps::RawActionWP currentAction) {
    const uint64_t key = MakeMultiActionKey(trooperId, wpIndex);
    bool synced = false;
    for (int step = 0; step < 16; ++step) {
        bool completedImmediately = false;
        void* awp = tps::bridge::MountAndTriggerServerAction(trooperId, currentAction, completedImmediately);
        if (!awp || completedImmediately) {
            g_activeMultiActionPtrs.erase(key);
            synced = true;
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

// ============================================================================
// SafeHook callbacks (R1, R5, R6, R10)
// ============================================================================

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
                        const uint64_t mkey = MakeMultiActionKey(id, curIdx);
                        auto activeIt = g_activeMultiActionPtrs.find(mkey);
                        if (activeIt != g_activeMultiActionPtrs.end()) {
                            void* awp = activeIt->second;
                            bool done = !tps::bridge::IsServerActionAlive(awp);
                            if (!done) {
                                bool started = tps::sym::ActionWP_Server_m_actionStarted(awp);
                                bool triggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
                                const auto& raw = tps::sym::ActionWP_Server_m_action(awp);
                                if (!started && (triggered || (raw.flags & 0x3u) != 0)) {
                                    done = true;
                                }
                            }
                            if (done) {
                                g_activeMultiActionPtrs.erase(activeIt);
                                tps::RawActionWP nextAction{};
                                if (tps::multi_action::OnMountedActionCompleted(id, curIdx, nextAction)) {
                                    ExecuteMultiActionChain(id, curIdx, nextAction);
                                } else {
                                    tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
                                }
                            }
                        } else {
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
            int32_t gameTime = tps::sym::GameCommon_m_gameTime(server);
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
    if (cfg.enableMultiAction && tps::multi_action::ShouldHoldTrooperAtWaypoint(id, curIdx, origin)) {
        return DK2ML_SKIP_ORIGINAL;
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

    regs->scratch[0] = reinterpret_cast<uint64_t>(awp);
    regs->scratch[1] = (wasStarted ? 1ull : 0ull) | (wasTriggered ? 2ull : 0ull);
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

    // Relay frame to remote clients:
    // - Hello frames go to all remote clients so modded peers discover each other.
    // - Other frames go strictly to known modded peers so unmodded clients never see raw frames.
    tps::net::Envelope env;
    bool decoded = tps::net::DecodeFrame(frame.c_str(), env);
    // Reject relaying unauthorized client SpeedSync when HostOnly is active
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
    // SCMD_CHAT_MSG wire format: 1-byte sender client index followed by null-terminated string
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
        // Enforce HostOnly speed permission authoritatively on host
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
    tps::sync_points::Reset();
    tps::squad_formation::Reset();
    tps::speed_control::Reset();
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

void HandleHotkeysAndCtrlClick(const std::vector<tps::TrooperSnapshot>& troopers, bool isCoop, bool isHost) {
    if (!g_api) return;
    const auto& cfg = tps::config::Get();
    bool menuOpen = g_api->IsGameMenuOpen() != 0;
    bool typingInImGui = tps::sym::WantImGuiKeyboardCapture();
    bool allowPlain = !menuOpen && !typingInImGui;

    // Always poll edge trackers unconditionally so no stale edge fires after closing menus/inputs
    if (g_keyPanel.CheckPlain(g_api, cfg.vkTogglePanel, !menuOpen)) {
        tps::ui::ToggleMainPanel();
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
            std::unordered_map<uint32_t, uint32_t> idRemap;
            for (const auto& tp : loaded.troopers) {
                uint32_t resolvedId = ResolveTrooperIdForRecall(tp, troopers);
                if (resolvedId != 0) {
                    tps::bridge::SubmitTrooperPlanWithActions(resolvedId, tp.waypoints, tp.nativeActions);
                    if (tp.trooperId != 0 && resolvedId != tp.trooperId) {
                        idRemap[tp.trooperId] = resolvedId;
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
                std::vector<tps::SyncParticipant> participants;
                for (uint32_t mid : sq->memberIds) {
                    tps::SyncParticipant sp{};
                    sp.trooperId = mid;
                    sp.wpIndex = wpIdx;
                    for (const auto& t : troopers) {
                        if (t.entityId == mid) {
                            if (wpIdx >= 0 && static_cast<size_t>(wpIdx) < t.pathPoints.size()) {
                                sp.anchorPos = t.pathPoints[static_cast<size_t>(wpIdx)];
                            } else if (!t.pathPoints.empty()) {
                                sp.anchorPos = t.pathPoints.back();
                                sp.wpIndex = static_cast<int32_t>(t.pathPoints.size()) - 1;
                            } else {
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
        }
    }

    // Ctrl + Left Click on a trooper toggles squad membership (unconditionally track LMB state)
    bool lmb = g_api->IsGameFocused() && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool edge = cfg.enableSquadFormation && !menuOpen && !g_capturingInput &&
                ctrl && lmb && !alt && !shift && !g_ctrlClickWasDown;
    g_ctrlClickWasDown = lmb;

    if (edge) {
        tps::ImVec2 mousePos{}, disp{};
        if (tps::sym::GetImGuiMousePos(mousePos, disp)) {
            uint32_t bestId = 0;
            float bestDistSq = 28.0f * 28.0f;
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
                tps::squad_formation::ToggleMemberInActiveSquad(bestId);
                tps::net::Broadcast(tps::net::MsgType::SquadSync, tps::squad_formation::EncodeAllSquads());
            }
        }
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

    HandleHotkeysAndCtrlClick(troopers, isCoop, isHost);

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
    dk2ml::Hook(api, tps::sym::GameServer_Net_OnClientCommand, Pre_GameServerNetOnClientCommand, nullptr);
    dk2ml::Hook(api, tps::sym::GameClient_Net_ProcessCommand, Pre_GameClientNetProcessCommand, nullptr);

    if (!dk2ml::On(api, DK2ML_EVENT_FRAME, OnFrame) ||
        !dk2ml::On(api, DK2ML_EVENT_MAP_LOADED, OnMapLoaded)) {
        api->Log("Failed to subscribe to loader events");
        return 4;
    }

    api->Log("Tactical Planning Suite v1.0.0 initialized.");
    return 0;
}
