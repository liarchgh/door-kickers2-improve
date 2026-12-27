#include "features/multi_action.h"

namespace tps::multi_action {
void Reset() {}
uint32_t AppendAction(uint32_t, int32_t, const Vec3&, const QueuedAction&) { return 0; }
bool RemoveAction(uint32_t, int32_t, uint32_t) { return false; }
bool MoveActionUp(uint32_t, int32_t, uint32_t) { return false; }
bool MoveActionDown(uint32_t, int32_t, uint32_t) { return false; }
void ClearTrooperQueues(uint32_t) {}
const WaypointActionQueue* FindQueue(uint32_t, int32_t) { return nullptr; }
std::vector<WaypointActionQueue> GetAllQueues() { return {}; }
void ReplaceAllQueues(const std::vector<WaypointActionQueue>&) {}
bool ShouldHoldTrooperAtWaypoint(uint32_t, int32_t) { return false; }
bool OnMountedActionCompleted(uint32_t, int32_t, RawActionWP&) { return false; }
std::string EncodeAllQueues() { return {}; }
bool DecodeAllQueues(const std::string&, std::vector<WaypointActionQueue>&) { return false; }
} // namespace tps::multi_action
