#pragma once

#include <vector>
#include "core/types.h"

namespace tps::ui {

void Init();
void ToggleMainPanel();
bool IsMainPanelOpen();
void SetStatusToast(const std::string& text, float durationSec = 2.5f);

// Called every frame inside DK2ML_EVENT_FRAME (main thread, inside ImGui frame)
void RenderFrame(const std::vector<TrooperSnapshot>& troopers,
                 const HoverPathInfo& hoverInfo,
                 float currentSpeed,
                 bool isCoop,
                 bool isHost);

} // namespace tps::ui
