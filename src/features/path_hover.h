#pragma once

#include <functional>
#include <vector>
#include "core/types.h"

namespace tps::path_hover {

using WorldToScreenFn = std::function<bool(const Vec3&, ImVec2&)>;

// Pure geometric + state-simulation evaluator (unit-testable without game runtime)
HoverPathInfo EvaluateHover(const ImVec2& mouseScreenPos,
                            float hitRadiusPx,
                            const std::vector<TrooperSnapshot>& troopers,
                            const std::vector<WaypointActionQueue>& multiQueues,
                            const std::vector<SyncPointRule>& syncRules,
                            const std::vector<SquadGroup>& squads,
                            const WorldToScreenFn& projectFn);

// Simulate a single trooper's predicted state along their path up to targetWpIndex
void SimulateStateUpToWaypoint(const TrooperSnapshot& trooper,
                               int32_t targetWpIndex,
                               const std::vector<WaypointActionQueue>& multiQueues,
                               const std::vector<SyncPointRule>& syncRules,
                               HoverPathInfo& outInfo);

} // namespace tps::path_hover
