#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "core/types.h"

namespace tps::plan_history {

struct PlanningSnapshot {
    uint64_t fingerprint = 0;
    std::string label;
    std::vector<StagedTrooperPlan> troopers;
    std::vector<WaypointActionQueue> multiActions;
    std::vector<SyncPointRule> syncRules;
    std::vector<SquadGroup> squads;
};

void Reset(size_t maxHistory = 50);

// Captures a snapshot from live local-controlled troopers + mod state and computes its fingerprint.
PlanningSnapshot CaptureSnapshot(const std::vector<TrooperSnapshot>& liveTroopers,
                                 const std::vector<WaypointActionQueue>& multiActions,
                                 const std::vector<SyncPointRule>& syncRules,
                                 const std::vector<SquadGroup>& squads,
                                 const std::string& label = "");

// Deterministic 64-bit FNV-1a fingerprint of local troopers' paths/actions + mod metadata.
uint64_t ComputeFingerprint(const PlanningSnapshot& snap);

// Records a new state on the undo stack if its fingerprint differs from the current top.
// Clears the redo stack when a new distinct state is pushed. Returns true if pushed.
bool CommitState(const PlanningSnapshot& snap);

// Convenience: commits a pre-mutation baseline if different from current top (no-op if already current).
bool EnsureBaseline(const PlanningSnapshot& baseline);

bool CanUndo();
bool CanRedo();
size_t UndoDepth();
size_t RedoDepth();
uint64_t CurrentFingerprint();

// Pops current state onto redo stack and outputs the previous state to restore.
bool Undo(PlanningSnapshot& outRestore);

// Pops top redo state onto undo stack and outputs it to restore.
bool Redo(PlanningSnapshot& outRestore);

// Refreshes the active undo top's fingerprint/trooper geometry after an Undo/Redo restore settles
// (e.g. engine waypoint quantization or server action replication) WITHOUT pushing a new entry
// and WITHOUT clearing the redo stack.
bool SyncCurrentAfterRestore(const PlanningSnapshot& settledSnap);

} // namespace tps::plan_history
