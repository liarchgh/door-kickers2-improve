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
};

void Init();
void SetCallbacks(UiCallbacks callbacks);
void ToggleMainPanel();
void SetMainPanelOpen(bool open);
bool IsMainPanelOpen();
void SetStatusToast(const std::string& text, float durationSec = 2.5f);

// Called every frame inside DK2ML_EVENT_FRAME (main thread, inside ImGui frame)
void RenderFrame(const std::vector<TrooperSnapshot>& troopers,
                 const HoverPathInfo& hoverInfo,
                 float currentSpeed,
                 bool isCoop,
                 bool isHost,
                 bool gameMenuOpen = false);

} // namespace tps::ui
