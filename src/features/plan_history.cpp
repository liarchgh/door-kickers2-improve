#include "features/plan_history.h"

namespace tps::plan_history {

void Reset(size_t) {}
PlanningSnapshot CaptureSnapshot(const std::vector<TrooperSnapshot>&,
                                 const std::vector<WaypointActionQueue>&,
                                 const std::vector<SyncPointRule>&,
                                 const std::vector<SquadGroup>&,
                                 const std::string&) { return {}; }
uint64_t ComputeFingerprint(const PlanningSnapshot&) { return 0; }
bool CommitState(const PlanningSnapshot&) { return false; }
bool EnsureBaseline(const PlanningSnapshot&) { return false; }
bool CanUndo() { return false; }
bool CanRedo() { return false; }
size_t UndoDepth() { return 0; }
size_t RedoDepth() { return 0; }
uint64_t CurrentFingerprint() { return 0; }
bool Undo(PlanningSnapshot&) { return false; }
bool Redo(PlanningSnapshot&) { return false; }

} // namespace tps::plan_history
