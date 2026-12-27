#include "features/path_hover.h"

namespace tps::path_hover {
HoverPathInfo EvaluateHover(const ImVec2&, float, const std::vector<TrooperSnapshot>&,
                            const std::vector<WaypointActionQueue>&, const std::vector<SyncPointRule>&,
                            const std::vector<SquadGroup>&, const WorldToScreenFn&) { return {}; }
void SimulateStateUpToWaypoint(const TrooperSnapshot&, int32_t, const std::vector<WaypointActionQueue>&,
                               const std::vector<SyncPointRule>&, HoverPathInfo&) {}
} // namespace tps::path_hover
