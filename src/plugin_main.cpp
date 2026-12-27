#include <windows.h>
#include <cstdio>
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
                      "",
                      116);

namespace {

const DK2ML_API* g_api = nullptr;
std::wstring g_configDir;
bool g_capturingInput = false;

// Hotkey edge trackers (respecting R27 modifier rules)
struct KeyEdge {
    bool wasDown = false;
    bool CheckPlain(const DK2ML_API* api, int vk) {
        if (vk <= 0) return false;
        bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool chord = (vk != VK_CONTROL && vk != VK_MENU) &&
                     (((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000) != 0);
        bool fired = down && !wasDown && !chord;
        wasDown = down;
        return fired;
    }
    bool CheckCtrlShift(const DK2ML_API* api, int vk) {
        if (vk <= 0) return false;
        bool down = api->IsGameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool fired = down && !wasDown && ctrl && shift && !alt;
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

// Static option backing values for dk2ml AddOption (R11/R15)
int g_optLang = 0;
int g_optCoopSpeed = 1;
static const char* const kLangChoices[] = {"Auto / 自动", "简体中文", "English"};
static const char* const kCoopSpeedChoices[] = {
    "Host Only / 仅房主",
    "Host + Vote / 房主主导",
    "Any Player / 任意玩家"
};

void OnOptionChanged(const DK2ML_Option*, void*) {
    auto& cfg = tps::config::Get();
    cfg.language = static_cast<tps::Language>(g_optLang);
    cfg.coopSpeedPerm = static_cast<tps::CoopSpeedPermission>(g_optCoopSpeed);
    tps::i18n::SetLanguagePreference(cfg.language);
    tps::config::Save(g_configDir);
}

void OnResetOptionsClicked(const DK2ML_Option*, void*) {
    tps::config::ResetDefaults();
    auto& cfg = tps::config::Get();
    g_optLang = static_cast<int>(cfg.language);
    g_optCoopSpeed = static_cast<int>(cfg.coopSpeedPerm);
    tps::i18n::SetLanguagePreference(cfg.language);
    tps::config::Save(g_configDir);
}

// ============================================================================
// SafeHook callbacks (R1, R5, R6, R10)
// ============================================================================

// Hook: GameServer::Update(uint64_t dt) -> drives Speed Multiplier + Host SyncPoint / MultiAction
int Pre_GameServerUpdate(DK2ML_Regs* regs, void*) {
    void* server = dk2ml::Arg<void*>(regs, 0);
    if (!server) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    bool paused = tps::bridge::IsGamePaused();
    bool replaying = g_api && g_api->IsReplaying && g_api->IsReplaying() != 0;

    // 1. Speed multiplier (respects vanilla slow-mo, pause, and replay)
    if (cfg.enableSpeedControl) {
        uint32_t flags = tps::sym::GameCommon_m_gameFlags(server);
        bool vanillaSlowMo = (flags & static_cast<uint32_t>(tps::sym::FlagSlowMo.Get())) != 0;
        float eff = tps::speed_control::GetEffectiveMultiplier(vanillaSlowMo, replaying, paused);
        if (!vanillaSlowMo && !replaying && !paused && eff > 0.05f) {
            tps::sym::GameServer_m_gameSpeed(server) = eff;
        }
    }

    // 2. Authoritative custom SyncPoint evaluation on host
    if (cfg.enableSyncPoints && !paused && !replaying) {
        std::unordered_map<uint32_t, int32_t> progress;
        if (tps::sym::Human_Server_typeList.Resolved()) {
            auto* head = &(*tps::sym::Human_Server_typeList);
            auto* node = head->next;
            int guard = 0;
            while (node && node != head && ++guard < 256) {
                if (node->owner) {
                    uint32_t id = tps::sym::Entity_Common_m_id(node->owner);
                    int wpOff = tps::sym::Human_Server_m_waypoints.Offset();
                    int32_t curIdx = dk2ml::At<int32_t>(node->owner, wpOff + tps::sym::Waypoints_m_iCurrentIndex.Offset());
                    progress[id] = curIdx;
                }
                node = node->next;
            }
        }
        int32_t gameTime = tps::sym::GameCommon_m_gameTime(server);
        auto releasedIds = tps::sync_points::EvaluateTick(gameTime, progress);
        for (uint32_t sid : releasedIds) {
            tps::net::Broadcast(tps::net::MsgType::SyncRuleRelease, std::to_string(sid));
        }
    }

    return DK2ML_CALL_ORIGINAL;
}

// Hook: Human_Server::UpdateWaypointsMove(int dt) -> hold trooper when waiting at custom SyncPoint or MultiAction queue
int Pre_HumanServerUpdateWaypointsMove(DK2ML_Regs* regs, void*) {
    void* hs = dk2ml::Arg<void*>(regs, 0);
    if (!hs) return DK2ML_CALL_ORIGINAL;

    const auto& cfg = tps::config::Get();
    if (!cfg.enableSyncPoints && !cfg.enableMultiAction) return DK2ML_CALL_ORIGINAL;

    uint32_t id = tps::sym::Entity_Common_m_id(hs);
    int wpOff = tps::sym::Human_Server_m_waypoints.Offset();
    int32_t curIdx = dk2ml::At<int32_t>(hs, wpOff + tps::sym::Waypoints_m_iCurrentIndex.Offset());

    if (cfg.enableSyncPoints && tps::sync_points::ShouldTrooperWaitAt(id, curIdx)) {
        return DK2ML_SKIP_ORIGINAL;
    }
    if (cfg.enableMultiAction && tps::multi_action::ShouldHoldTrooperAtWaypoint(id, curIdx)) {
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

// Hook: ActionWP_Server::Update(int dt) -> detect when a mounted action finishes and mount next queued action
int Pre_ActionWPServerUpdate(DK2ML_Regs* regs, void*) {
    void* awp = dk2ml::Arg<void*>(regs, 0);
    if (!awp || !tps::config::Get().enableMultiAction) return DK2ML_CALL_ORIGINAL;
    bool wasTriggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
    regs->scratch[0] = reinterpret_cast<uint64_t>(awp);
    regs->scratch[1] = wasTriggered ? 1u : 0u;
    return DK2ML_CALL_ORIGINAL;
}

void Post_ActionWPServerUpdate(DK2ML_Regs* regs, void*) {
    void* awp = reinterpret_cast<void*>(regs->scratch[0]);
    if (!awp || !tps::config::Get().enableMultiAction) return;
    bool wasTriggered = regs->scratch[1] != 0;
    bool nowTriggered = tps::sym::ActionWP_Server_m_alreadyTriggered(awp);
    if (!wasTriggered && nowTriggered) {
        const auto& raw = tps::sym::ActionWP_Server_m_action(awp);
        tps::RawActionWP nextAction{};
        if (tps::multi_action::OnMountedActionCompleted(raw.ownerId, raw.wpIndex, nextAction)) {
            tps::bridge::MountServerActionAtWaypoint(raw.ownerId, nextAction);
            tps::net::Broadcast(tps::net::MsgType::MultiActionSync, tps::multi_action::EncodeAllQueues());
        }
    }
}

// Hook: GameServer::Net_OnClientCommand -> intercept hidden TPS NetBus control frames sent over CCMD_CHAT_MSG
int Pre_GameServerNetOnClientCommand(DK2ML_Regs* regs, void*) {
    int cmd = dk2ml::Arg<int>(regs, 2);
    if (cmd != static_cast<int>(tps::sym::CmdChatMsg.Get())) return DK2ML_CALL_ORIGINAL;
    const void* packer = dk2ml::Arg<const void*>(regs, 4);
    if (!packer || !tps::sym::BitPacker_ReadString.Resolved()) return DK2ML_CALL_ORIGINAL;

    // Peek BitPacker string by backing up cursor/bitCursor/accumulator (first 32 bytes of BitPacker)
    struct BitPackerBackup {
        uint8_t* pData;
        int32_t dataSize;
        int32_t cursor;
        int32_t bitCursor;
        uint64_t accumulator;
    };
    auto* bp = reinterpret_cast<BitPackerBackup*>(const_cast<void*>(packer));
    BitPackerBackup saved = *bp;

    char buf[1024] = {};
    tps::sym::BitPacker_ReadString(packer, buf, static_cast<int>(sizeof(buf) - 1));
    *bp = saved; // restore reader state if not ours

    if (tps::net::IsModFrame(buf)) {
        // Consume control frame without forwarding to normal chat log
        tps::net::HandleIncomingServerChat(buf, 0);
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

// Hook: GameClient::Net_ProcessCommand -> intercept hidden TPS NetBus frames on client
int Pre_GameClientNetProcessCommand(DK2ML_Regs* regs, void*) {
    int cmd = dk2ml::Arg<int>(regs, 1);
    if (cmd != static_cast<int>(tps::sym::ScmdChatMsg.Get())) return DK2ML_CALL_ORIGINAL;
    const void* packer = dk2ml::Arg<const void*>(regs, 3);
    if (!packer || !tps::sym::BitPacker_ReadString.Resolved()) return DK2ML_CALL_ORIGINAL;

    struct BitPackerBackup {
        uint8_t* pData;
        int32_t dataSize;
        int32_t cursor;
        int32_t bitCursor;
        uint64_t accumulator;
    };
    auto* bp = reinterpret_cast<BitPackerBackup*>(const_cast<void*>(packer));
    BitPackerBackup saved = *bp;

    char buf[1024] = {};
    tps::sym::BitPacker_ReadString(packer, buf, static_cast<int>(sizeof(buf) - 1));
    *bp = saved;

    if (tps::net::IsModFrame(buf)) {
        tps::net::HandleIncomingClientChat(buf);
        return DK2ML_SKIP_ORIGINAL;
    }
    return DK2ML_CALL_ORIGINAL;
}

// ============================================================================
// Events
// ============================================================================

void RegisterNetHandlers() {
    tps::net::RegisterHandler(tps::net::MsgType::SpeedSync, [](const tps::net::Envelope& env) {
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
    tps::sync_points::Reset();
    tps::squad_formation::Reset();
    tps::speed_control::Reset();

    std::string mapKey = tps::bridge::GetCurrentMapKey();
    tps::plan_staging::OnMapLoaded(mapKey);

    bool isCoop = tps::bridge::IsCoopGame();
    bool isHost = tps::bridge::IsLocalHost();
    tps::net::SetLocalClientIndex(tps::bridge::GetLocalClientIndex());
    tps::net::SetCoopMode(isCoop, isHost);
    if (isCoop) {
        tps::net::SendHelloHandshake();
    }
}

void HandleHotkeysAndCtrlClick(const std::vector<tps::TrooperSnapshot>& troopers, bool isCoop, bool isHost) {
    if (!g_api || g_api->IsGameMenuOpen()) return;
    const auto& cfg = tps::config::Get();

    if (g_keyPanel.CheckPlain(g_api, cfg.vkTogglePanel)) {
        tps::ui::ToggleMainPanel();
    }

    if (cfg.enableSpeedControl &&
        tps::speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm))) {
        if (g_keySpeedUp.CheckPlain(g_api, cfg.vkSpeedUp)) {
            tps::speed_control::StepUp();
            tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                                tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
        }
        if (g_keySpeedDown.CheckPlain(g_api, cfg.vkSpeedDown)) {
            tps::speed_control::StepDown();
            tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                                tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
        }
        if (g_keySpeedToggle.CheckPlain(g_api, cfg.vkSpeedToggle)) {
            tps::speed_control::ToggleNormalAndCustom(cfg.defaultCustomSpeed);
            tps::net::Broadcast(tps::net::MsgType::SpeedSync,
                                tps::speed_control::EncodeSpeedSync(tps::speed_control::GetTargetMultiplier()));
        }
    }

    if (cfg.enablePlanStaging) {
        int slot = tps::plan_staging::GetActiveQuickSlot();
        std::string slotId = "quick_" + std::to_string(slot + 1);
        if (g_keyQuickSave.CheckPlain(g_api, cfg.vkQuickSavePlan)) {
            if (tps::plan_staging::CaptureAndSaveCurrentPlan(
                    slotId, "Slot " + std::to_string(slot + 1), troopers,
                    tps::multi_action::GetAllQueues(),
                    tps::sync_points::GetAllRules(),
                    tps::squad_formation::GetAllSquads())) {
                tps::ui::SetStatusToast(tps::i18n::Tr("toast_plan_saved"));
            }
        }
        if (g_keyQuickLoad.CheckPlain(g_api, cfg.vkQuickLoadPlan)) {
            tps::StagedPlan loaded;
            if (tps::plan_staging::LoadAndPreparePlan(slotId, 0, loaded)) {
                for (const auto& tp : loaded.troopers) {
                    const tps::RawActionWP* firstAct = tp.nativeActions.empty() ? nullptr : &tp.nativeActions[0];
                    tps::bridge::SubmitTrooperPath(tp.trooperId, tp.waypoints, firstAct);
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
    }

    // Ctrl + Left Click on a trooper toggles squad membership (only when not hovering ImGui)
    if (cfg.enableSquadFormation && !g_capturingInput && g_api->IsGameFocused()) {
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool edge = ctrl && lmb && !alt && !shift && !g_ctrlClickWasDown;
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
}

void OnFrame(const DK2ML_Event*, void*) {
    if (!g_api) return;
    bool inMission = tps::bridge::IsInMission();

    // Update ImGui input capture strictly per R28 (only while ImGui actually wants input)
    bool wantCapture = inMission && tps::sym::ShouldCaptureImGuiInput(tps::ui::IsMainPanelOpen(), false);
    if (wantCapture != g_capturingInput && dk2ml::CaptureInput(g_api, wantCapture)) {
        g_capturingInput = wantCapture;
    }

    if (!inMission) return;

    bool isCoop = tps::bridge::IsCoopGame();
    bool isHost = tps::bridge::IsLocalHost();
    auto troopers = tps::bridge::CollectClientTroopers();

    HandleHotkeysAndCtrlClick(troopers, isCoop, isHost);

    // Feature 6: Path hover evaluation (only when not hovering ImGui windows and no game menu open)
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

    // Config & plans directory (R16: strictly under GetConfigDir())
    const wchar_t* cfgDir = api->GetConfigDir();
    if (cfgDir && cfgDir[0] != L'\0') {
        g_configDir = cfgDir;
        tps::config::Load(g_configDir);
        tps::plan_staging::Init(g_configDir + L"plans\\");
    }

    auto& cfg = tps::config::Get();
    tps::i18n::SetGameChineseDetected(tps::bridge::DetectChineseGameLocale());
    tps::i18n::SetLanguagePreference(cfg.language);
    g_optLang = static_cast<int>(cfg.language);
    g_optCoopSpeed = static_cast<int>(cfg.coopSpeedPerm);

    // NetBus setup
    tps::net::Reset();
    tps::net::SetTransportSendFn([](const std::string& frame) {
        if (tps::sym::g_pGameClient.Resolved() && *tps::sym::g_pGameClient &&
            tps::sym::GameClient_Net_SendChatMessage.Resolved()) {
            tps::sym::GameClient_Net_SendChatMessage(*tps::sym::g_pGameClient, frame.c_str());
        }
    });
    RegisterNetHandlers();
    tps::ui::Init();

    // Register main-menu Modloader options (R11)
    auto addOpt = [&](DK2ML_Option& opt) {
        opt.structSize = sizeof(DK2ML_Option);
        return api->AddOption(&opt) == DK2ML_OK;
    };

    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_HEADER;
        o.label = "General / 常规";
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "Language / 语言";
        o.value = &g_optLang;
        o.choices = kLangChoices;
        o.choiceCount = 3;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_CHOICE;
        o.label = "Co-op Speed Control / 联机倍速权限";
        o.value = &g_optCoopSpeed;
        o.choices = kCoopSpeedChoices;
        o.choiceCount = 3;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_FLOAT;
        o.label = "Formation Spacing / 队形间距";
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
        o.label = "HUD Speed Bar / 显示倍速条";
        o.value = &cfg.showHudSpeedBar;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BOOL;
        o.label = "Path Hover Tooltip / 路线悬停状态";
        o.value = &cfg.enablePathHover;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_KEY;
        o.label = "Toggle Tactical Panel / 开关战术面板";
        o.value = &cfg.vkTogglePanel;
        o.onChange = OnOptionChanged;
        addOpt(o);
    }
    {
        DK2ML_Option o{};
        o.type = DK2ML_OPTION_BUTTON;
        o.label = "Reset Defaults / 恢复默认设置";
        o.onChange = OnResetOptionsClicked;
        addOpt(o);
    }

    // Add Esc menu button (API 2+)
    if (api->apiVersion >= 2 && api->AddMenuButton) {
        DK2ML_MenuButton btn{};
        btn.structSize = sizeof(DK2ML_MenuButton);
        btn.label = "TPS";
        btn.tooltip = "Tactical Planning Suite / 战术规划增强套件";
        btn.onClick = [](void*, float, float, void*) { tps::ui::ToggleMainPanel(); };
        dk2ml::gui::AddMenuButton(api, btn);
    }

    // Install SafeHooks (R1)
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

    // Subscribe to loader events (R11)
    if (!dk2ml::On(api, DK2ML_EVENT_FRAME, OnFrame) ||
        !dk2ml::On(api, DK2ML_EVENT_MAP_LOADED, OnMapLoaded)) {
        api->Log("Failed to subscribe to loader events");
        return 4;
    }

    api->Log("Tactical Planning Suite v1.0.0 initialized.");
    return 0;
}
