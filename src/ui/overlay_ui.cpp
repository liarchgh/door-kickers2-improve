#include "ui/overlay_ui.h"

namespace tps::ui {
void Init() {}
void ToggleMainPanel() {}
bool IsMainPanelOpen() { return false; }
void SetStatusToast(const std::string&, float) {}
void RenderFrame(const std::vector<TrooperSnapshot>&, const HoverPathInfo&, float, bool, bool) {}
} // namespace tps::ui
