#pragma once

#include <functional>
#include <string>
#include <vector>
#include "core/types.h"

namespace tps::ui {

struct UiCallbacks {
    std::function<void(const std::string& reason)> onBeforePlanMutate;
    std::function<void(const std::string& reason)> onAfterPlanMutate;
    std::function<bool(uint32_t squadId, const std::vector<TrooperSnapshot>& troopers, bool manageUndo)> onRegenerateSquadPaths;
    std::function<bool()> onRequestUndo;
    std::function<bool()> onRequestRedo;
    std::function<void()> onSaveConfig;
    // v1.2.0 / v1.2.1 / v1.2.2: Native micro-offset sequential action operations
    std::function<bool(uint32_t trooperId, int32_t afterWpIndex, int32_t actionType, int32_t invItem, uint32_t targetId)> onAddNativeSequentialAction;
    std::function<bool(uint32_t trooperId, int32_t wpIndex, int32_t oldActionType, int32_t newActionType, int32_t invItem, uint32_t targetId)> onModifyNativeAction;
    std::function<bool(uint32_t trooperId, int32_t wpA, int32_t typeA, int32_t wpB, int32_t typeB)> onSwapNativeActionOrder;
    std::function<bool(uint32_t trooperId, int32_t wpIndex, int32_t actionType)> onDeleteNativeAction;
};

void Init();
void OnMapLoaded();
void SetCallbacks(UiCallbacks callbacks);
void ToggleMainPanel();
void SetMainPanelOpen(bool open);
bool IsMainPanelOpen();
void CloseClusterPopup();
bool IsClusterPopupOpen();
bool IsInteractingWithWorldOverlay();
bool IsCapturingHotkey();
bool ShouldSwallowGameKeyboard();
void SetStatusToast(const std::string& text, float durationSec = 2.5f);

// Called every frame inside DK2ML_EVENT_FRAME (main thread, inside ImGui frame)
void RenderFrame(const std::vector<TrooperSnapshot>& troopers,
                 const HoverPathInfo& hoverInfo,
                 float currentSpeed,
                 bool isCoop,
                 bool isHost,
                 bool gameMenuOpen = false,
                 bool isReplaying = false);

} // namespace tps::ui
