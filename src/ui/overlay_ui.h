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
    // Removes native Action #1 at (trooperId, wpIndex) and promotes queue[0] to #1.
    std::function<bool(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos)> onRemoveNativeFirstAction;
};

void Init();
void SetCallbacks(UiCallbacks callbacks);
void ToggleMainPanel();
void SetMainPanelOpen(bool open);
bool IsMainPanelOpen();
void SetStatusToast(const std::string& text, float durationSec = 2.5f);

// Interactive in-world throw / aimed action target picker
void BeginTargetPicker(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos,
                       int32_t actionType, int32_t inventoryItem, uint32_t targetEntityId,
                       bool appendAfterNative = true, uint32_t editQueueItemId = 0);
void CancelTargetPicker(bool showToast = false);
bool IsTargetPickerActive();
// True while Target Picker is active OR mouse is hovering an interactive world overlay control (e.g. red-X delete).
bool IsInteractingWithWorldOverlay();

// Called every frame inside DK2ML_EVENT_FRAME (main thread, inside ImGui frame)
void RenderFrame(const std::vector<TrooperSnapshot>& troopers,
                 const HoverPathInfo& hoverInfo,
                 float currentSpeed,
                 bool isCoop,
                 bool isHost,
                 bool gameMenuOpen = false);

} // namespace tps::ui
