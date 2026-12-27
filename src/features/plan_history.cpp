#include "features/plan_history.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>

namespace tps::plan_history {
namespace {

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;

class FingerprintHasher {
public:
    void AddByte(uint8_t byte) {
        value_ ^= static_cast<uint64_t>(byte);
        value_ *= kFnvPrime;
    }

    void AddBool(bool value) { AddByte(value ? 1u : 0u); }

    void AddU16(uint16_t value) { AddUnsigned(value); }
    void AddI16(int16_t value) { AddU16(static_cast<uint16_t>(value)); }
    void AddU32(uint32_t value) { AddUnsigned(value); }
    void AddI32(int32_t value) { AddU32(static_cast<uint32_t>(value)); }
    void AddU64(uint64_t value) { AddUnsigned(value); }
    void AddI64(int64_t value) { AddU64(static_cast<uint64_t>(value)); }

    void AddCount(std::size_t value) { AddU64(static_cast<uint64_t>(value)); }

    void AddMillimeters(float value) {
        const double scaled = static_cast<double>(value) * 1000.0;
        AddI64(static_cast<int64_t>(std::llround(scaled)));
    }

    void AddVec3(const Vec3& value) {
        AddMillimeters(value.x);
        AddMillimeters(value.y);
        AddMillimeters(value.z);
    }

    uint64_t Finish() const { return value_ == 0 ? 1 : value_; }

private:
    template <typename T>
    void AddUnsigned(T value) {
        const uint64_t widened = static_cast<uint64_t>(value);
        for (int shift = 0; shift < 64; shift += 8) {
            AddByte(static_cast<uint8_t>((widened >> shift) & 0xFFu));
        }
    }

    uint64_t value_ = kFnvOffsetBasis;
};

void HashAction(FingerprintHasher& hasher, const RawActionWP& action) {
    hasher.AddI32(action.type);
    hasher.AddU32(action.targetId);
    hasher.AddI32(action.wpIndex);
    hasher.AddI32(action.gocode);
    hasher.AddI32(action.inventoryItem);
    hasher.AddVec3(action.origin);
    hasher.AddVec3(action.direction);
    hasher.AddVec3(action.v1);
}

void HashTrooper(FingerprintHasher& hasher, const StagedTrooperPlan& trooper) {
    hasher.AddU32(trooper.trooperId);
    hasher.AddCount(trooper.waypoints.size());
    for (const Vec3& waypoint : trooper.waypoints) {
        hasher.AddVec3(waypoint);
    }
    // Canonicalize nativeActions ordering so server linked-list replication order flips never cause false diffs.
    std::vector<RawActionWP> sortedActions = trooper.nativeActions;
    std::sort(sortedActions.begin(), sortedActions.end(),
              [](const RawActionWP& a, const RawActionWP& b) {
                  if (a.wpIndex != b.wpIndex) return a.wpIndex < b.wpIndex;
                  if (a.type != b.type) return a.type < b.type;
                  if (a.inventoryItem != b.inventoryItem) return a.inventoryItem < b.inventoryItem;
                  if (a.targetId != b.targetId) return a.targetId < b.targetId;
                  if (a.gocode != b.gocode) return a.gocode < b.gocode;
                  if (a.origin.x != b.origin.x) return a.origin.x < b.origin.x;
                  return a.origin.z < b.origin.z;
              });
    hasher.AddCount(sortedActions.size());
    for (const RawActionWP& action : sortedActions) {
        HashAction(hasher, action);
    }
}

void HashQueuedAction(FingerprintHasher& hasher, const QueuedAction& action) {
    hasher.AddI32(action.actionType);
    hasher.AddU32(action.targetEntityId);
    hasher.AddI32(action.inventoryItem);
    hasher.AddI32(action.goCode);
    hasher.AddI16(action.waitForClearTime);
    hasher.AddVec3(action.direction);
    hasher.AddVec3(action.targetPos);
}

void HashMultiAction(FingerprintHasher& hasher, const WaypointActionQueue& queue) {
    hasher.AddU32(queue.trooperId);
    hasher.AddI32(queue.wpIndex);
    hasher.AddBool(queue.hasNativeFirst);
    hasher.AddBool(queue.completed);
    hasher.AddI32(queue.activeIndex);
    hasher.AddCount(queue.items.size());
    for (const QueuedAction& item : queue.items) {
        HashQueuedAction(hasher, item);
    }
}

void HashSyncRule(FingerprintHasher& hasher, const SyncPointRule& rule) {
    hasher.AddU32(rule.syncId);
    hasher.AddI32(static_cast<int32_t>(rule.mode));
    hasher.AddI32(rule.delayMs);
    hasher.AddCount(rule.participants.size());
    for (const SyncParticipant& participant : rule.participants) {
        hasher.AddU32(participant.trooperId);
        hasher.AddI32(participant.wpIndex);
        hasher.AddBool(participant.isTriggerOnly);
    }
}

void HashSquad(FingerprintHasher& hasher, const SquadGroup& squad) {
    hasher.AddU32(squad.squadId);
    hasher.AddCount(squad.memberIds.size());
    for (uint32_t memberId : squad.memberIds) {
        hasher.AddU32(memberId);
    }
    hasher.AddI32(static_cast<int32_t>(squad.formation));
    hasher.AddMillimeters(squad.spacing);
    hasher.AddCount(squad.splits.size());
    for (const SquadSplitSegment& split : squad.splits) {
        hasher.AddI32(split.splitWpIndex);
        hasher.AddI32(split.mergeWpIndex);
        hasher.AddBool(split.autoSyncAtMerge);
    }
    hasher.AddCount(squad.singleOps.size());
    for (const SingleOpAssignment& op : squad.singleOps) {
        hasher.AddI32(op.leaderWpIndex);
        hasher.AddI32(op.actionType);
        hasher.AddI32(static_cast<int32_t>(op.mode));
        hasher.AddU32(op.assignedTrooperId);
    }
}

struct HistoryState {
    std::size_t maxHistory = 50;
    std::deque<PlanningSnapshot> undo;
    std::deque<PlanningSnapshot> redo;
};

HistoryState& History() {
    static HistoryState history;
    return history;
}

} // namespace

void Reset(size_t maxHistory) {
    HistoryState& history = History();
    history.maxHistory = std::max<std::size_t>(2, maxHistory);
    history.undo.clear();
    history.redo.clear();
}

PlanningSnapshot CaptureSnapshot(const std::vector<TrooperSnapshot>& liveTroopers,
                                 const std::vector<WaypointActionQueue>& multiActions,
                                 const std::vector<SyncPointRule>& syncRules,
                                 const std::vector<SquadGroup>& squads,
                                 const std::string& label) {
    PlanningSnapshot snapshot;
    snapshot.label = label;
    snapshot.multiActions = multiActions;
    snapshot.syncRules = syncRules;
    snapshot.squads = squads;

    snapshot.troopers.reserve(liveTroopers.size());
    for (const TrooperSnapshot& trooper : liveTroopers) {
        if (!trooper.localControlled) continue;
        StagedTrooperPlan staged;
        staged.trooperId = trooper.entityId;
        staged.trooperName = trooper.name;
        staged.waypoints = trooper.pathPoints;
        staged.nativeActions = trooper.actions;
        snapshot.troopers.push_back(std::move(staged));
    }
    std::sort(snapshot.troopers.begin(), snapshot.troopers.end(),
              [](const StagedTrooperPlan& left, const StagedTrooperPlan& right) {
                  return left.trooperId < right.trooperId;
              });

    snapshot.fingerprint = ComputeFingerprint(snapshot);
    return snapshot;
}

uint64_t ComputeFingerprint(const PlanningSnapshot& snap) {
    FingerprintHasher hasher;
    hasher.AddCount(snap.troopers.size());
    for (const StagedTrooperPlan& trooper : snap.troopers) {
        HashTrooper(hasher, trooper);
    }
    hasher.AddCount(snap.multiActions.size());
    for (const WaypointActionQueue& queue : snap.multiActions) {
        HashMultiAction(hasher, queue);
    }
    hasher.AddCount(snap.syncRules.size());
    for (const SyncPointRule& rule : snap.syncRules) {
        HashSyncRule(hasher, rule);
    }
    hasher.AddCount(snap.squads.size());
    for (const SquadGroup& squad : snap.squads) {
        HashSquad(hasher, squad);
    }
    return hasher.Finish();
}

bool CommitState(const PlanningSnapshot& snap) {
    HistoryState& history = History();
    PlanningSnapshot state = snap;
    if (state.fingerprint == 0) {
        state.fingerprint = ComputeFingerprint(state);
    }
    if (!history.undo.empty() && history.undo.back().fingerprint == state.fingerprint) {
        return false;
    }
    history.undo.push_back(std::move(state));
    history.redo.clear();
    while (history.undo.size() > history.maxHistory) {
        history.undo.pop_front();
    }
    return true;
}

bool EnsureBaseline(const PlanningSnapshot& baseline) {
    return CommitState(baseline);
}

bool CanUndo() { return History().undo.size() >= 2; }

bool CanRedo() { return !History().redo.empty(); }

size_t UndoDepth() {
    const size_t size = History().undo.size();
    return size > 1 ? size - 1 : 0;
}

size_t RedoDepth() { return History().redo.size(); }

uint64_t CurrentFingerprint() {
    const HistoryState& history = History();
    return history.undo.empty() ? 0 : history.undo.back().fingerprint;
}

bool Undo(PlanningSnapshot& outRestore) {
    HistoryState& history = History();
    if (!CanUndo()) return false;
    history.redo.push_back(std::move(history.undo.back()));
    history.undo.pop_back();
    outRestore = history.undo.back();
    return true;
}

bool Redo(PlanningSnapshot& outRestore) {
    HistoryState& history = History();
    if (history.redo.empty()) return false;
    history.undo.push_back(std::move(history.redo.back()));
    history.redo.pop_back();
    outRestore = history.undo.back();
    return true;
}

bool SyncCurrentAfterRestore(const PlanningSnapshot& settledSnap) {
    HistoryState& history = History();
    if (history.undo.empty()) return false;
    PlanningSnapshot& top = history.undo.back();
    top.troopers = settledSnap.troopers;
    top.multiActions = settledSnap.multiActions;
    top.syncRules = settledSnap.syncRules;
    top.squads = settledSnap.squads;
    top.fingerprint = (settledSnap.fingerprint != 0) ? settledSnap.fingerprint : ComputeFingerprint(top);
    return true;
}

} // namespace tps::plan_history
