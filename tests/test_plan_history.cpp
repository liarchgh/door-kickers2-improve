#include "features/plan_history.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace ph = tps::plan_history;
using tps::FormationType;
using tps::QueuedAction;
using tps::RawActionWP;
using tps::SingleOpAssignMode;
using tps::SingleOpAssignment;
using tps::SquadGroup;
using tps::SquadSplitSegment;
using tps::StagedTrooperPlan;
using tps::SyncParticipant;
using tps::SyncPointMode;
using tps::SyncPointRule;
using tps::TrooperSnapshot;
using tps::Vec3;
using tps::WaypointActionQueue;

int g_checks = 0;
int g_failures = 0;
const char* g_currentTest = "";

void ReportFailure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::cerr << "[FAIL] " << g_currentTest << " @ " << file << ":" << line << " : " << message << "\n";
}

#define CHECK(cond)                                            \
    do {                                                       \
        ++g_checks;                                            \
        if (!(cond)) ReportFailure(__FILE__, __LINE__, #cond); \
    } while (false)

#define CHECK_FP_DIFF(base, changed, description)                                             \
    do {                                                                                      \
        ++g_checks;                                                                           \
        if (ph::ComputeFingerprint(changed) == (base).fingerprint) {                          \
            ReportFailure(__FILE__, __LINE__,                                                 \
                          std::string(description) + " did not change the fingerprint");     \
        }                                                                                     \
    } while (false)

// ============================================================================
// Deep comparison helpers
// ============================================================================

bool SameVec3(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

template <typename T, typename Same>
bool SameList(const std::vector<T>& a, const std::vector<T>& b, Same same) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!same(a[i], b[i])) return false;
    }
    return true;
}

bool SameRawAction(const RawActionWP& a, const RawActionWP& b) {
    return a.type == b.type && a.targetId == b.targetId && SameVec3(a.direction, b.direction) &&
           SameVec3(a.v1, b.v1) && SameVec3(a.v2, b.v2) && a.inventoryItem == b.inventoryItem &&
           a.ownerId == b.ownerId && a.flags == b.flags && a.gocode == b.gocode &&
           SameVec3(a.origin, b.origin) && a.wpIndex == b.wpIndex && a.state == b.state &&
           a.waitForClearTime == b.waitForClearTime;
}

bool SameQueuedAction(const QueuedAction& a, const QueuedAction& b) {
    return a.queueItemId == b.queueItemId && a.actionType == b.actionType &&
           a.targetEntityId == b.targetEntityId && a.inventoryItem == b.inventoryItem &&
           SameVec3(a.direction, b.direction) && SameVec3(a.targetPos, b.targetPos) &&
           SameVec3(a.extraVec, b.extraVec) && a.goCode == b.goCode &&
           a.waitForClearTime == b.waitForClearTime;
}

bool SameQueue(const WaypointActionQueue& a, const WaypointActionQueue& b) {
    return a.trooperId == b.trooperId && a.wpIndex == b.wpIndex &&
           SameVec3(a.anchorPos, b.anchorPos) && a.activeIndex == b.activeIndex &&
           a.completed == b.completed && a.hasNativeFirst == b.hasNativeFirst &&
           SameList(a.items, b.items, SameQueuedAction);
}

bool SameParticipant(const SyncParticipant& a, const SyncParticipant& b) {
    return a.trooperId == b.trooperId && a.wpIndex == b.wpIndex &&
           SameVec3(a.anchorPos, b.anchorPos) && a.isTriggerOnly == b.isTriggerOnly &&
           a.arrived == b.arrived;
}

bool SameSyncRule(const SyncPointRule& a, const SyncPointRule& b) {
    return a.syncId == b.syncId && a.label == b.label && a.mode == b.mode &&
           a.delayMs == b.delayMs && a.satisfiedAtMs == b.satisfiedAtMs &&
           a.released == b.released && SameList(a.participants, b.participants, SameParticipant);
}

bool SameSplit(const SquadSplitSegment& a, const SquadSplitSegment& b) {
    return a.splitWpIndex == b.splitWpIndex && a.mergeWpIndex == b.mergeWpIndex &&
           a.autoSyncAtMerge == b.autoSyncAtMerge && a.mergeSyncId == b.mergeSyncId;
}

bool SameSingleOp(const SingleOpAssignment& a, const SingleOpAssignment& b) {
    return a.leaderWpIndex == b.leaderWpIndex && a.targetEntityId == b.targetEntityId &&
           a.actionType == b.actionType && a.mode == b.mode &&
           a.assignedTrooperId == b.assignedTrooperId;
}

bool SameSquad(const SquadGroup& a, const SquadGroup& b) {
    return a.squadId == b.squadId && a.name == b.name && a.memberIds == b.memberIds &&
           a.formation == b.formation && a.spacing == b.spacing && a.active == b.active &&
           SameList(a.splits, b.splits, SameSplit) && SameList(a.singleOps, b.singleOps, SameSingleOp);
}

bool SameStagedTrooper(const StagedTrooperPlan& a, const StagedTrooperPlan& b) {
    return a.trooperId == b.trooperId && a.trooperName == b.trooperName &&
           SameList(a.waypoints, b.waypoints, SameVec3) &&
           SameList(a.nativeActions, b.nativeActions, SameRawAction);
}

bool SameSnapshot(const ph::PlanningSnapshot& a, const ph::PlanningSnapshot& b) {
    return a.fingerprint == b.fingerprint && a.label == b.label &&
           SameList(a.troopers, b.troopers, SameStagedTrooper) &&
           SameList(a.multiActions, b.multiActions, SameQueue) &&
           SameList(a.syncRules, b.syncRules, SameSyncRule) &&
           SameList(a.squads, b.squads, SameSquad);
}

// ============================================================================
// Test data builders
// ============================================================================

RawActionWP MakeActionA() {
    RawActionWP action;
    action.type = 3;
    action.targetId = 0xDEADBEEFu;
    action.direction = Vec3{-1.5f, 0.25f, 0.75f};
    action.v1 = Vec3{10.5f, 20.25f, -30.125f};
    action.v2 = Vec3{100.0f, -0.5f, 42.0f};
    action.inventoryItem = 7;
    action.ownerId = 4000000000u;
    action.flags = 0x12345678u;
    action.gocode = -12;
    action.origin = Vec3{5.5f, 6.25f, -7.125f};
    action.wpIndex = 2;
    action.state = 4;
    action.waitForClearTime = 250;
    return action;
}

RawActionWP MakeActionB() {
    RawActionWP action;
    action.type = 5;
    action.targetId = 42u;
    action.direction = Vec3{0.0f, 1.0f, -0.5f};
    action.v1 = Vec3{-3.0f, 0.125f, 9.0f};
    action.v2 = Vec3{-1.5f, 7.25f, 0.0f};
    action.inventoryItem = -2;
    action.ownerId = 123u;
    action.flags = 0xABCDEF01u;
    action.gocode = 9;
    action.origin = Vec3{-1.0f, -2.0f, 3.0f};
    action.wpIndex = 4;
    action.state = 1;
    action.waitForClearTime = 120;
    return action;
}

std::vector<TrooperSnapshot> MakeLiveTroopers() {
    TrooperSnapshot bravo;
    bravo.entityId = 202u;
    bravo.name = "Bravo";
    bravo.origin = Vec3{7.0f, 8.0f, 9.0f};
    bravo.controllable = true;
    bravo.localControlled = true;
    bravo.currentWpIndex = 1;
    bravo.pathPoints = {Vec3{7.0f, 8.0f, 9.0f}, Vec3{7.5f, 8.25f, 9.5f}};
    bravo.actions = {MakeActionB()};
    bravo.equipmentNames = {"flashbang"};

    TrooperSnapshot remote;
    remote.entityId = 150u;
    remote.name = "Remote";
    remote.origin = Vec3{90.0f, 91.0f, 92.0f};
    remote.controllable = true;
    remote.localControlled = false;
    remote.pathPoints = {Vec3{90.0f, 91.0f, 92.0f}};
    remote.actions = {MakeActionA()};
    remote.equipmentNames = {"breaching_charge"};

    TrooperSnapshot alpha;
    alpha.entityId = 101u;
    alpha.name = "Alpha";
    alpha.origin = Vec3{1.0f, 2.0f, 3.0f};
    alpha.controllable = true;
    alpha.localControlled = true;
    alpha.currentWpIndex = 2;
    alpha.pathPoints = {Vec3{1.25f, -2.5f, 0.0f}, Vec3{3.0f, 4.125f, -6.5f}};
    alpha.actions = {MakeActionA(), MakeActionB()};
    alpha.equipmentNames = {"rifle", "smoke"};

    TrooperSnapshot neutral;
    neutral.entityId = 250u;
    neutral.name = "Neutral";
    neutral.origin = Vec3{-50.0f, -51.0f, -52.0f};
    neutral.controllable = false;
    neutral.localControlled = false;
    neutral.pathPoints = {Vec3{-50.0f, -51.0f, -52.0f}};
    neutral.actions = {MakeActionB()};

    TrooperSnapshot charlie;
    charlie.entityId = 303u;
    charlie.name = "Charlie";
    charlie.origin = Vec3{-4.0f, 0.5f, 2.0f};
    charlie.controllable = false;
    charlie.localControlled = true;
    charlie.pathPoints = {Vec3{-4.0f, 0.5f, 2.0f}};

    return {bravo, remote, alpha, neutral, charlie};
}

std::vector<WaypointActionQueue> MakeQueues() {
    QueuedAction first;
    first.queueItemId = 501u;
    first.actionType = 4;
    first.targetEntityId = 0xCAFEBABEu;
    first.inventoryItem = 11;
    first.direction = Vec3{0.25f, -0.5f, 0.75f};
    first.targetPos = Vec3{12.5f, -3.25f, 4.0f};
    first.extraVec = Vec3{-8.0f, 2.5f, 0.125f};
    first.goCode = -5;
    first.waitForClearTime = 300;

    QueuedAction second;
    second.queueItemId = 502u;
    second.actionType = 8;
    second.targetEntityId = 77u;
    second.inventoryItem = 0;
    second.direction = Vec3{1.0f, 0.0f, -0.25f};
    second.targetPos = Vec3{-4.5f, 5.75f, 6.0f};
    second.extraVec = Vec3{0.5f, -1.25f, 3.0f};
    second.goCode = 12;
    second.waitForClearTime = 90;

    WaypointActionQueue queueOne;
    queueOne.trooperId = 101u;
    queueOne.wpIndex = 1;
    queueOne.anchorPos = Vec3{1.0f, 2.0f, 3.0f};
    queueOne.activeIndex = 1;
    queueOne.completed = false;
    queueOne.hasNativeFirst = true;
    queueOne.items = {first, second};

    QueuedAction third;
    third.queueItemId = 503u;
    third.actionType = 2;
    third.targetEntityId = 88u;
    third.inventoryItem = 3;
    third.direction = Vec3{-0.75f, 0.5f, 0.0f};
    third.targetPos = Vec3{2.25f, -6.5f, 1.75f};
    third.extraVec = Vec3{4.0f, 5.0f, -6.0f};
    third.goCode = 6;
    third.waitForClearTime = 120;

    WaypointActionQueue queueTwo;
    queueTwo.trooperId = 202u;
    queueTwo.wpIndex = 0;
    queueTwo.anchorPos = Vec3{7.0f, 8.0f, 9.0f};
    queueTwo.activeIndex = 0;
    queueTwo.completed = true;
    queueTwo.hasNativeFirst = false;
    queueTwo.items = {third};

    return {queueOne, queueTwo};
}

std::vector<SyncPointRule> MakeSyncRules() {
    SyncParticipant trigger;
    trigger.trooperId = 101u;
    trigger.wpIndex = 2;
    trigger.anchorPos = Vec3{1.0f, 2.0f, 3.0f};
    trigger.isTriggerOnly = true;
    trigger.arrived = false;

    SyncParticipant waiter;
    waiter.trooperId = 202u;
    waiter.wpIndex = 1;
    waiter.anchorPos = Vec3{4.0f, 5.0f, 6.0f};
    waiter.isTriggerOnly = false;
    waiter.arrived = true;

    SyncPointRule first;
    first.syncId = 11u;
    first.label = "Breach";
    first.mode = SyncPointMode::WaitForTarget;
    first.delayMs = 250;
    first.satisfiedAtMs = 1250;
    first.released = false;
    first.participants = {trigger, waiter};

    SyncParticipant solo;
    solo.trooperId = 303u;
    solo.wpIndex = 0;
    solo.anchorPos = Vec3{-1.0f, 0.5f, 2.0f};
    solo.isTriggerOnly = true;
    solo.arrived = true;

    SyncPointRule second;
    second.syncId = 22u;
    second.label = "Barrier";
    second.mode = SyncPointMode::AllReachBarrier;
    second.delayMs = 0;
    second.satisfiedAtMs = -1;
    second.released = true;
    second.participants = {solo};

    return {first, second};
}

std::vector<SquadGroup> MakeSquads() {
    SquadSplitSegment firstSplit;
    firstSplit.splitWpIndex = 1;
    firstSplit.mergeWpIndex = 4;
    firstSplit.autoSyncAtMerge = true;
    firstSplit.mergeSyncId = 55u;

    SquadSplitSegment secondSplit;
    secondSplit.splitWpIndex = 5;
    secondSplit.mergeWpIndex = -1;
    secondSplit.autoSyncAtMerge = false;
    secondSplit.mergeSyncId = 0u;

    SingleOpAssignment firstOp;
    firstOp.leaderWpIndex = 2;
    firstOp.targetEntityId = 0x12345678u;
    firstOp.actionType = 6;
    firstOp.mode = SingleOpAssignMode::AutoBest;
    firstOp.assignedTrooperId = 101u;

    SingleOpAssignment secondOp;
    secondOp.leaderWpIndex = 3;
    secondOp.targetEntityId = 99u;
    secondOp.actionType = 7;
    secondOp.mode = SingleOpAssignMode::Manual;
    secondOp.assignedTrooperId = 202u;

    SquadGroup alpha;
    alpha.squadId = 7u;
    alpha.name = "Alpha Squad";
    alpha.memberIds = {101u, 202u, 303u};
    alpha.formation = FormationType::Wedge;
    alpha.spacing = 1.25f;
    alpha.active = true;
    alpha.splits = {firstSplit, secondSplit};
    alpha.singleOps = {firstOp, secondOp};

    SquadGroup bravo;
    bravo.squadId = 8u;
    bravo.name = "Bravo Squad";
    bravo.memberIds = {202u};
    bravo.formation = FormationType::Line;
    bravo.spacing = 2.0f;
    bravo.active = false;

    return {alpha, bravo};
}

ph::PlanningSnapshot MakeBaseSnapshot() {
    return ph::CaptureSnapshot(MakeLiveTroopers(), MakeQueues(), MakeSyncRules(), MakeSquads(), "base");
}

ph::PlanningSnapshot MakeVariant(const ph::PlanningSnapshot& base, float waypointShift,
                                 const std::string& label) {
    ph::PlanningSnapshot variant = base;
    variant.label = label;
    variant.troopers[0].waypoints[0].x += waypointShift;
    variant.fingerprint = ph::ComputeFingerprint(variant);
    return variant;
}

// ============================================================================
// History stack tests
// ============================================================================

void TestInitialEmptyStack() {
    ph::Reset();
    CHECK(!ph::CanUndo());
    CHECK(!ph::CanRedo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(ph::CurrentFingerprint() == 0u);

    ph::PlanningSnapshot sentinel;
    sentinel.fingerprint = 42u;
    sentinel.label = "untouched";
    ph::PlanningSnapshot out = sentinel;
    CHECK(!ph::Undo(out));
    CHECK(!ph::Redo(out));
    CHECK(SameSnapshot(out, sentinel));
}

void TestCaptureFiltersSortsAndCopies() {
    ph::Reset();
    std::vector<TrooperSnapshot> live = MakeLiveTroopers();
    std::vector<WaypointActionQueue> queues = MakeQueues();
    std::vector<SyncPointRule> syncRules = MakeSyncRules();
    std::vector<SquadGroup> squads = MakeSquads();
    const std::string label = "Breach and clear";

    ph::PlanningSnapshot snap = ph::CaptureSnapshot(live, queues, syncRules, squads, label);
    CHECK(snap.fingerprint != 0u);
    CHECK(snap.fingerprint == ph::ComputeFingerprint(snap));
    CHECK(snap.label == label);

    CHECK(snap.troopers.size() == 3u);
    if (snap.troopers.size() == 3u) {
        CHECK(snap.troopers[0].trooperId == 101u);
        CHECK(snap.troopers[1].trooperId == 202u);
        CHECK(snap.troopers[2].trooperId == 303u);

        const TrooperSnapshot& alpha = live[2];
        const StagedTrooperPlan& stagedAlpha = snap.troopers[0];
        CHECK(stagedAlpha.trooperId == alpha.entityId);
        CHECK(stagedAlpha.trooperName == alpha.name);
        CHECK(SameList(stagedAlpha.waypoints, alpha.pathPoints, SameVec3));
        CHECK(SameList(stagedAlpha.nativeActions, alpha.actions, SameRawAction));

        const TrooperSnapshot& bravo = live[0];
        const StagedTrooperPlan& stagedBravo = snap.troopers[1];
        CHECK(stagedBravo.trooperId == bravo.entityId);
        CHECK(stagedBravo.trooperName == bravo.name);
        CHECK(SameList(stagedBravo.waypoints, bravo.pathPoints, SameVec3));
        CHECK(SameList(stagedBravo.nativeActions, bravo.actions, SameRawAction));

        const TrooperSnapshot& charlie = live[4];
        const StagedTrooperPlan& stagedCharlie = snap.troopers[2];
        CHECK(stagedCharlie.trooperId == charlie.entityId);
        CHECK(stagedCharlie.trooperName == charlie.name);
        CHECK(SameList(stagedCharlie.waypoints, charlie.pathPoints, SameVec3));
        CHECK(SameList(stagedCharlie.nativeActions, charlie.actions, SameRawAction));
    }
    CHECK(SameList(snap.multiActions, queues, SameQueue));
    CHECK(SameList(snap.syncRules, syncRules, SameSyncRule));
    CHECK(SameList(snap.squads, squads, SameSquad));

    // Non-local troopers are excluded even when controllable; their edits are invisible.
    std::vector<TrooperSnapshot> liveChanged = MakeLiveTroopers();
    liveChanged[1].pathPoints.clear();
    liveChanged[1].actions.push_back(MakeActionA());
    liveChanged[3].pathPoints.push_back(Vec3{123.0f, 456.0f, 789.0f});
    liveChanged[3].actions.clear();
    ph::PlanningSnapshot filtered = ph::CaptureSnapshot(liveChanged, queues, syncRules, squads, label);
    CHECK(filtered.troopers.size() == 3u);
    CHECK(filtered.fingerprint == snap.fingerprint);

    // Local troopers are ordered by trooperId, not by engine list order.
    std::vector<TrooperSnapshot> reordered = {live[4], live[3], live[2], live[1], live[0]};
    ph::PlanningSnapshot sorted = ph::CaptureSnapshot(reordered, queues, syncRules, squads, label);
    CHECK(sorted.troopers.size() == 3u);
    CHECK(SameSnapshot(sorted, snap));

    // Flipping localControlled includes the previously excluded trooper.
    liveChanged[1].localControlled = true;
    ph::PlanningSnapshot withRemote =
        ph::CaptureSnapshot(liveChanged, queues, syncRules, squads, label);
    CHECK(withRemote.troopers.size() == 4u);
    CHECK(withRemote.fingerprint != snap.fingerprint);

    // Captured state owns deep copies of the live and mod containers.
    live[2].pathPoints[0].x = 999.0f;
    live[2].actions[0].type = -99;
    queues[0].items[0].actionType = -99;
    syncRules[0].delayMs = -99;
    squads[0].spacing = 99.0f;
    CHECK(snap.troopers[0].waypoints[0].x == 1.25f);
    CHECK(snap.troopers[0].nativeActions[0].type == MakeActionA().type);
    CHECK(snap.multiActions[0].items[0].actionType == MakeQueues()[0].items[0].actionType);
    CHECK(snap.syncRules[0].delayMs == 250);
    CHECK(snap.squads[0].spacing == 1.25f);
    CHECK(ph::ComputeFingerprint(snap) == snap.fingerprint);
}

void TestEnsureBaselineDeduplicates() {
    ph::Reset();
    ph::PlanningSnapshot baseline = MakeBaseSnapshot();
    baseline.label = "Baseline label";
    baseline.fingerprint = 0;

    CHECK(ph::EnsureBaseline(baseline));
    const uint64_t baselineFp = ph::CurrentFingerprint();
    CHECK(baselineFp != 0u);
    CHECK(baselineFp == ph::ComputeFingerprint(baseline));
    CHECK(!ph::CanUndo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(!ph::CanRedo());
    CHECK(ph::RedoDepth() == 0u);

    CHECK(!ph::EnsureBaseline(baseline));
    ph::PlanningSnapshot relabeled = baseline;
    relabeled.label = "Same plan, different label";
    relabeled.fingerprint = 0;
    CHECK(!ph::EnsureBaseline(relabeled));
    CHECK(!ph::CommitState(relabeled));
    CHECK(ph::CurrentFingerprint() == baselineFp);
    CHECK(ph::UndoDepth() == 0u);

    ph::PlanningSnapshot next = MakeVariant(baseline, 1.0f, "next");
    CHECK(next.fingerprint != baselineFp);
    CHECK(ph::CommitState(next));
    CHECK(ph::UndoDepth() == 1u);
    CHECK(ph::CurrentFingerprint() == next.fingerprint);
    CHECK(ph::CanUndo());
    CHECK(!ph::EnsureBaseline(next));

    ph::PlanningSnapshot expectedBaseline = baseline;
    expectedBaseline.fingerprint = baselineFp;
    ph::PlanningSnapshot restored;
    CHECK(ph::Undo(restored));
    CHECK(SameSnapshot(restored, expectedBaseline));
    CHECK(restored.label == "Baseline label");
    CHECK(ph::RedoDepth() == 1u);
}

void TestCommitUndoRedoRoundTrip() {
    ph::Reset();
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    ph::PlanningSnapshot s0 = MakeVariant(base, 0.0f, "state-0");
    ph::PlanningSnapshot s1 = MakeVariant(base, 1.0f, "state-1");
    ph::PlanningSnapshot s2 = MakeVariant(base, 2.0f, "state-2");
    CHECK(s0.fingerprint == base.fingerprint);
    CHECK(s1.fingerprint != s0.fingerprint);
    CHECK(s2.fingerprint != s1.fingerprint);

    CHECK(ph::CommitState(s0));
    CHECK(ph::CommitState(s1));
    CHECK(ph::CommitState(s2));
    CHECK(!ph::CommitState(s2));
    CHECK(ph::CanUndo());
    CHECK(!ph::CanRedo());
    CHECK(ph::UndoDepth() == 2u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(ph::CurrentFingerprint() == s2.fingerprint);

    ph::PlanningSnapshot out;
    CHECK(!ph::Redo(out));

    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, s1));
    CHECK(out.label == "state-1");
    CHECK(ph::CurrentFingerprint() == s1.fingerprint);
    CHECK(ph::UndoDepth() == 1u);
    CHECK(ph::RedoDepth() == 1u);
    CHECK(ph::CanUndo());
    CHECK(ph::CanRedo());

    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, s0));
    CHECK(out.label == "state-0");
    CHECK(ph::CurrentFingerprint() == s0.fingerprint);
    CHECK(ph::UndoDepth() == 0u);
    CHECK(!ph::CanUndo());
    CHECK(ph::RedoDepth() == 2u);

    ph::PlanningSnapshot unchanged = out;
    CHECK(!ph::Undo(out));
    CHECK(SameSnapshot(out, unchanged));

    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, s1));
    CHECK(ph::CurrentFingerprint() == s1.fingerprint);
    CHECK(ph::UndoDepth() == 1u);
    CHECK(ph::RedoDepth() == 1u);

    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, s2));
    CHECK(out.label == "state-2");
    CHECK(ph::CurrentFingerprint() == s2.fingerprint);
    CHECK(ph::UndoDepth() == 2u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(!ph::CanRedo());

    unchanged = out;
    CHECK(!ph::Redo(out));
    CHECK(SameSnapshot(out, unchanged));
}

void TestNewCommitClearsRedo() {
    ph::Reset();
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    ph::PlanningSnapshot a = MakeVariant(base, 0.0f, "A");
    ph::PlanningSnapshot b = MakeVariant(base, 1.0f, "B");
    ph::PlanningSnapshot c = MakeVariant(base, 2.0f, "C");
    ph::PlanningSnapshot d = MakeVariant(base, 3.0f, "D");
    CHECK(ph::CommitState(a));
    CHECK(ph::CommitState(b));
    CHECK(ph::CommitState(c));

    ph::PlanningSnapshot out;
    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, b));
    CHECK(ph::RedoDepth() == 1u);

    ph::PlanningSnapshot sameB = b;
    sameB.label = "B with another label";
    sameB.fingerprint = 0;
    CHECK(!ph::CommitState(sameB));
    CHECK(ph::CanRedo());
    CHECK(ph::RedoDepth() == 1u);
    CHECK(ph::CurrentFingerprint() == b.fingerprint);

    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, c));
    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, b));
    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, a));
    CHECK(ph::RedoDepth() == 2u);

    ph::PlanningSnapshot sameA = a;
    sameA.label = "A with another label";
    CHECK(!ph::CommitState(sameA));
    CHECK(ph::RedoDepth() == 2u);
    CHECK(ph::CanRedo());

    CHECK(ph::CommitState(d));
    CHECK(ph::CurrentFingerprint() == d.fingerprint);
    CHECK(ph::UndoDepth() == 1u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(!ph::CanRedo());

    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, a));
    CHECK(!ph::CanUndo());
    CHECK(ph::RedoDepth() == 1u);
    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, d));
    CHECK(!ph::CanRedo());
    CHECK(ph::RedoDepth() == 0u);
}

void TestHistoryLimitTruncatesOldest() {
    ph::Reset(3);
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    ph::PlanningSnapshot v0 = MakeVariant(base, 0.0f, "v0");
    ph::PlanningSnapshot v1 = MakeVariant(base, 1.0f, "v1");
    ph::PlanningSnapshot v2 = MakeVariant(base, 2.0f, "v2");
    ph::PlanningSnapshot v3 = MakeVariant(base, 3.0f, "v3");

    CHECK(ph::CommitState(v0));
    CHECK(ph::CommitState(v1));
    CHECK(ph::CommitState(v2));
    CHECK(ph::UndoDepth() == 2u);
    CHECK(ph::CurrentFingerprint() == v2.fingerprint);

    CHECK(ph::CommitState(v3));
    CHECK(ph::UndoDepth() == 2u);
    CHECK(ph::CurrentFingerprint() == v3.fingerprint);

    ph::PlanningSnapshot out;
    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, v2));
    CHECK(ph::Undo(out));
    CHECK(SameSnapshot(out, v1));
    CHECK(!ph::CanUndo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 2u);
    CHECK(ph::CurrentFingerprint() == v1.fingerprint);

    ph::PlanningSnapshot unchanged = out;
    CHECK(!ph::Undo(out));
    CHECK(SameSnapshot(out, unchanged));

    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, v2));
    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, v3));
    CHECK(!ph::CanRedo());
    CHECK(!ph::Redo(out));
    CHECK(ph::UndoDepth() == 2u);
}

void TestDefaultHistoryLimitIsFifty() {
    ph::Reset();
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    std::vector<ph::PlanningSnapshot> states;
    states.reserve(55u);
    for (int i = 0; i < 55; ++i) {
        states.push_back(MakeVariant(base, static_cast<float>(i), "state-" + std::to_string(i)));
    }
    for (const ph::PlanningSnapshot& state : states) {
        CHECK(ph::CommitState(state));
    }
    CHECK(ph::UndoDepth() == 49u);
    CHECK(ph::CurrentFingerprint() == states[54].fingerprint);

    ph::PlanningSnapshot out;
    for (int i = 53; i >= 5; --i) {
        CHECK(ph::Undo(out));
        CHECK(SameSnapshot(out, states[static_cast<std::size_t>(i)]));
    }
    CHECK(!ph::CanUndo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 49u);
    CHECK(ph::CurrentFingerprint() == states[5].fingerprint);
    CHECK(!ph::Undo(out));

    CHECK(ph::Redo(out));
    CHECK(SameSnapshot(out, states[6]));
}

void TestResetClampsHistoryAndClearsStacks() {
    ph::Reset();
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    ph::PlanningSnapshot a = MakeVariant(base, 0.0f, "A");
    ph::PlanningSnapshot b = MakeVariant(base, 1.0f, "B");
    ph::PlanningSnapshot c = MakeVariant(base, 2.0f, "C");

    CHECK(ph::CommitState(a));
    CHECK(ph::CommitState(b));
    CHECK(ph::CommitState(c));
    ph::PlanningSnapshot out;
    CHECK(ph::Undo(out));
    CHECK(ph::CanUndo());
    CHECK(ph::CanRedo());

    ph::Reset(10);
    CHECK(!ph::CanUndo());
    CHECK(!ph::CanRedo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(ph::CurrentFingerprint() == 0u);
    CHECK(!ph::Undo(out));
    CHECK(!ph::Redo(out));

    const std::size_t smallLimits[] = {0u, 1u};
    for (std::size_t limit : smallLimits) {
        ph::Reset(limit);
        CHECK(ph::CurrentFingerprint() == 0u);
        CHECK(ph::CommitState(a));
        CHECK(ph::UndoDepth() == 0u);
        CHECK(ph::CommitState(b));
        CHECK(ph::CommitState(c));
        CHECK(ph::UndoDepth() == 1u);
        CHECK(ph::CurrentFingerprint() == c.fingerprint);
        CHECK(ph::Undo(out));
        CHECK(SameSnapshot(out, b));
        CHECK(!ph::CanUndo());
        CHECK(ph::UndoDepth() == 0u);
        CHECK(ph::RedoDepth() == 1u);
        CHECK(ph::Redo(out));
        CHECK(SameSnapshot(out, c));
    }

    ph::Reset();
    CHECK(ph::CurrentFingerprint() == 0u);
    CHECK(ph::CommitState(a));
    CHECK(ph::CommitState(b));
    CHECK(ph::CommitState(c));
    CHECK(ph::UndoDepth() == 2u);
    ph::Reset();
    CHECK(!ph::CanUndo());
    CHECK(!ph::CanRedo());
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 0u);
    CHECK(ph::CurrentFingerprint() == 0u);
}

// ============================================================================
// Fingerprint tests
// ============================================================================

void TestFingerprintZeroSignsAndMillimeters() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    CHECK(base.fingerprint != 0u);
    CHECK(ph::ComputeFingerprint(base) == base.fingerprint);

    ph::PlanningSnapshot empty;
    const uint64_t emptyFp = ph::ComputeFingerprint(empty);
    CHECK(emptyFp != 0u);
    CHECK(emptyFp == ph::ComputeFingerprint(empty));
    CHECK(emptyFp != base.fingerprint);

    const float posZero = +0.0f;
    const float negZero = -0.0f;
    CHECK(!std::signbit(posZero));
    CHECK(std::signbit(negZero));

    ph::PlanningSnapshot plus = base;
    ph::PlanningSnapshot minus = base;
    plus.label = "positive zero";
    minus.label = "negative zero";
    plus.troopers[0].waypoints[0] = Vec3{posZero, posZero, posZero};
    minus.troopers[0].waypoints[0] = Vec3{negZero, negZero, negZero};
    plus.troopers[0].nativeActions[0].origin = Vec3{posZero, posZero, posZero};
    minus.troopers[0].nativeActions[0].origin = Vec3{negZero, negZero, negZero};
    plus.troopers[0].nativeActions[0].direction = Vec3{posZero, posZero, posZero};
    minus.troopers[0].nativeActions[0].direction = Vec3{negZero, negZero, negZero};
    plus.troopers[0].nativeActions[0].v1 = Vec3{posZero, posZero, posZero};
    minus.troopers[0].nativeActions[0].v1 = Vec3{negZero, negZero, negZero};
    plus.squads[0].spacing = posZero;
    minus.squads[0].spacing = negZero;
    plus.squads[1].spacing = posZero;
    minus.squads[1].spacing = negZero;

    const uint64_t plusFp = ph::ComputeFingerprint(plus);
    const uint64_t minusFp = ph::ComputeFingerprint(minus);
    CHECK(plusFp != 0u);
    CHECK(plusFp == minusFp);
    CHECK(plusFp != base.fingerprint);

    // Sub-millimeter jitter collapses to the same quantized state.
    ph::PlanningSnapshot jitterA = base;
    ph::PlanningSnapshot jitterB = base;
    jitterA.troopers[0].waypoints[0].x = 1.2502f;
    jitterB.troopers[0].waypoints[0].x = 1.2504f;
    CHECK(ph::ComputeFingerprint(jitterA) == base.fingerprint);
    CHECK(ph::ComputeFingerprint(jitterB) == base.fingerprint);

    ph::PlanningSnapshot moved = jitterA;
    moved.troopers[0].waypoints[0].x = 1.2510f;
    CHECK_FP_DIFF(base, moved, "waypoint millimeter change");

    // llround rounds to nearest and treats positive and negative zero alike.
    ph::PlanningSnapshot zero = base;
    zero.troopers[0].waypoints[0].x = posZero;
    ph::PlanningSnapshot nearPositive = base;
    nearPositive.troopers[0].waypoints[0].x = 0.0004f;
    ph::PlanningSnapshot nearNegative = base;
    nearNegative.troopers[0].waypoints[0].x = -0.0004f;
    const uint64_t zeroFp = ph::ComputeFingerprint(zero);
    CHECK(ph::ComputeFingerprint(nearPositive) == zeroFp);
    CHECK(ph::ComputeFingerprint(nearNegative) == zeroFp);

    ph::PlanningSnapshot positiveMm = base;
    positiveMm.troopers[0].waypoints[0].x = 0.0006f;
    ph::PlanningSnapshot negativeMm = base;
    negativeMm.troopers[0].waypoints[0].x = -0.0006f;
    CHECK(ph::ComputeFingerprint(positiveMm) != zeroFp);
    CHECK(ph::ComputeFingerprint(negativeMm) != zeroFp);
    CHECK(ph::ComputeFingerprint(positiveMm) != ph::ComputeFingerprint(negativeMm));

    ph::PlanningSnapshot spacingJitter = base;
    spacingJitter.squads[0].spacing = 1.2504f;
    CHECK(ph::ComputeFingerprint(spacingJitter) == base.fingerprint);
}

void TestFingerprintTracksTrooperFields() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    CHECK(base.troopers.size() >= 2u);
    CHECK(base.troopers[0].waypoints.size() >= 2u);
    CHECK(base.troopers[0].nativeActions.size() >= 2u);

    {
        ph::PlanningSnapshot changed = base;
        changed.troopers.push_back(changed.troopers[0]);
        CHECK_FP_DIFF(base, changed, "troopers count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers.pop_back();
        CHECK_FP_DIFF(base, changed, "troopers count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].trooperId += 1u;
        CHECK_FP_DIFF(base, changed, "trooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[1].trooperId += 1u;
        CHECK_FP_DIFF(base, changed, "second trooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints.push_back(Vec3{10.0f, 11.0f, 12.0f});
        CHECK_FP_DIFF(base, changed, "waypoint count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints.pop_back();
        CHECK_FP_DIFF(base, changed, "waypoint count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints[0].x += 0.005f;
        CHECK_FP_DIFF(base, changed, "waypoint x");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints[0].y += 0.005f;
        CHECK_FP_DIFF(base, changed, "waypoint y");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints[0].z += 0.005f;
        CHECK_FP_DIFF(base, changed, "waypoint z");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].waypoints[1].z -= 0.005f;
        CHECK_FP_DIFF(base, changed, "second waypoint z");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[1].waypoints[0].y += 0.005f;
        CHECK_FP_DIFF(base, changed, "second trooper waypoint y");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions.push_back(MakeActionA());
        CHECK_FP_DIFF(base, changed, "native action count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions.pop_back();
        CHECK_FP_DIFF(base, changed, "native action count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].type += 1;
        CHECK_FP_DIFF(base, changed, "native action type");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].targetId += 1u;
        CHECK_FP_DIFF(base, changed, "native action targetId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].wpIndex += 1;
        CHECK_FP_DIFF(base, changed, "native action wpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].gocode += 1;
        CHECK_FP_DIFF(base, changed, "native action gocode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].inventoryItem += 1;
        CHECK_FP_DIFF(base, changed, "native action inventoryItem");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].origin.x += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action origin.x");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].origin.y += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action origin.y");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].origin.z += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action origin.z");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].direction.x += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action direction.x");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].direction.y += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action direction.y");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].direction.z += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action direction.z");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].v1.x += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action v1.x");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].v1.y += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action v1.y");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[0].v1.z += 0.005f;
        CHECK_FP_DIFF(base, changed, "native action v1.z");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[0].nativeActions[1].type += 1;
        CHECK_FP_DIFF(base, changed, "second native action type");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.troopers[1].nativeActions[0].targetId += 1u;
        CHECK_FP_DIFF(base, changed, "second trooper native action targetId");
    }
}

void TestFingerprintTracksMultiActionFields() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    CHECK(base.multiActions.size() >= 2u);
    CHECK(base.multiActions[0].items.size() >= 2u);

    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions.push_back(changed.multiActions[1]);
        CHECK_FP_DIFF(base, changed, "multiActions count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions.pop_back();
        CHECK_FP_DIFF(base, changed, "multiActions count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].trooperId += 1u;
        CHECK_FP_DIFF(base, changed, "queue trooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].wpIndex += 1;
        CHECK_FP_DIFF(base, changed, "queue wpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].hasNativeFirst = false;
        CHECK_FP_DIFF(base, changed, "queue hasNativeFirst");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].completed = true;
        CHECK_FP_DIFF(base, changed, "queue completed");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].activeIndex += 1;
        CHECK_FP_DIFF(base, changed, "queue activeIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items.push_back(changed.multiActions[0].items[0]);
        CHECK_FP_DIFF(base, changed, "queue items count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items.pop_back();
        CHECK_FP_DIFF(base, changed, "queue items count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[0].actionType += 1;
        CHECK_FP_DIFF(base, changed, "queued actionType");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[0].targetEntityId += 1u;
        CHECK_FP_DIFF(base, changed, "queued targetEntityId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[0].inventoryItem += 1;
        CHECK_FP_DIFF(base, changed, "queued inventoryItem");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[0].goCode += 1;
        CHECK_FP_DIFF(base, changed, "queued goCode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[0].waitForClearTime += 1;
        CHECK_FP_DIFF(base, changed, "queued waitForClearTime");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[0].items[1].goCode -= 1;
        CHECK_FP_DIFF(base, changed, "second queued item goCode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[1].completed = false;
        CHECK_FP_DIFF(base, changed, "second queue completed");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[1].activeIndex += 1;
        CHECK_FP_DIFF(base, changed, "second queue activeIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.multiActions[1].items[0].targetEntityId += 1u;
        CHECK_FP_DIFF(base, changed, "second queue targetEntityId");
    }
}

void TestFingerprintTracksSyncRuleFields() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    CHECK(base.syncRules.size() >= 2u);
    CHECK(base.syncRules[0].participants.size() >= 2u);

    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules.push_back(changed.syncRules[1]);
        CHECK_FP_DIFF(base, changed, "syncRules count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules.pop_back();
        CHECK_FP_DIFF(base, changed, "syncRules count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].syncId += 1u;
        CHECK_FP_DIFF(base, changed, "syncId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].mode = SyncPointMode::AllReachBarrier;
        CHECK_FP_DIFF(base, changed, "sync mode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].delayMs += 1;
        CHECK_FP_DIFF(base, changed, "sync delayMs");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants.push_back(changed.syncRules[0].participants[0]);
        CHECK_FP_DIFF(base, changed, "participants count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants.pop_back();
        CHECK_FP_DIFF(base, changed, "participants count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants[0].trooperId += 1u;
        CHECK_FP_DIFF(base, changed, "participant trooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants[0].wpIndex += 1;
        CHECK_FP_DIFF(base, changed, "participant wpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants[0].isTriggerOnly = false;
        CHECK_FP_DIFF(base, changed, "participant isTriggerOnly");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants[1].trooperId += 1u;
        CHECK_FP_DIFF(base, changed, "second participant trooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[0].participants[1].isTriggerOnly = true;
        CHECK_FP_DIFF(base, changed, "second participant isTriggerOnly");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[1].syncId += 1u;
        CHECK_FP_DIFF(base, changed, "second syncId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[1].mode = SyncPointMode::WaitForTarget;
        CHECK_FP_DIFF(base, changed, "second sync mode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.syncRules[1].delayMs += 1;
        CHECK_FP_DIFF(base, changed, "second sync delayMs");
    }
}

void TestFingerprintTracksSquadFields() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    CHECK(base.squads.size() >= 2u);
    CHECK(base.squads[0].memberIds.size() >= 3u);
    CHECK(base.squads[0].splits.size() >= 2u);
    CHECK(base.squads[0].singleOps.size() >= 2u);

    {
        ph::PlanningSnapshot changed = base;
        changed.squads.push_back(changed.squads[1]);
        CHECK_FP_DIFF(base, changed, "squads count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads.pop_back();
        CHECK_FP_DIFF(base, changed, "squads count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].squadId += 1u;
        CHECK_FP_DIFF(base, changed, "squadId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].memberIds.push_back(404u);
        CHECK_FP_DIFF(base, changed, "memberIds count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].memberIds.pop_back();
        CHECK_FP_DIFF(base, changed, "memberIds count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].memberIds[1] += 1u;
        CHECK_FP_DIFF(base, changed, "memberId value");
    }
    {
        ph::PlanningSnapshot changed = base;
        std::swap(changed.squads[0].memberIds[0], changed.squads[0].memberIds[1]);
        CHECK_FP_DIFF(base, changed, "memberIds order");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].formation = FormationType::Line;
        CHECK_FP_DIFF(base, changed, "squad formation");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].spacing += 0.005f;
        CHECK_FP_DIFF(base, changed, "squad spacing");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits.push_back(changed.squads[0].splits[0]);
        CHECK_FP_DIFF(base, changed, "splits count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits.pop_back();
        CHECK_FP_DIFF(base, changed, "splits count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits[0].splitWpIndex += 1;
        CHECK_FP_DIFF(base, changed, "splitWpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits[0].mergeWpIndex += 1;
        CHECK_FP_DIFF(base, changed, "mergeWpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits[0].autoSyncAtMerge = false;
        CHECK_FP_DIFF(base, changed, "split autoSyncAtMerge");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits[1].mergeWpIndex -= 1;
        CHECK_FP_DIFF(base, changed, "second split mergeWpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].splits[1].autoSyncAtMerge = true;
        CHECK_FP_DIFF(base, changed, "second split autoSyncAtMerge");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps.push_back(changed.squads[0].singleOps[0]);
        CHECK_FP_DIFF(base, changed, "singleOps count (append)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps.pop_back();
        CHECK_FP_DIFF(base, changed, "singleOps count (remove)");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[0].leaderWpIndex += 1;
        CHECK_FP_DIFF(base, changed, "singleOp leaderWpIndex");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[0].actionType += 1;
        CHECK_FP_DIFF(base, changed, "singleOp actionType");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[0].mode = SingleOpAssignMode::Manual;
        CHECK_FP_DIFF(base, changed, "singleOp mode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[0].assignedTrooperId += 1u;
        CHECK_FP_DIFF(base, changed, "singleOp assignedTrooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[1].mode = SingleOpAssignMode::AutoBest;
        CHECK_FP_DIFF(base, changed, "second singleOp mode");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[0].singleOps[1].assignedTrooperId += 1u;
        CHECK_FP_DIFF(base, changed, "second singleOp assignedTrooperId");
    }
    {
        ph::PlanningSnapshot changed = base;
        changed.squads[1].spacing += 0.005f;
        CHECK_FP_DIFF(base, changed, "second squad spacing");
    }
}

void TestFingerprintIgnoresMetadataAndIsDeterministic() {
    ph::PlanningSnapshot first = MakeBaseSnapshot();
    ph::PlanningSnapshot second = MakeBaseSnapshot();
    CHECK(first.fingerprint != 0u);
    CHECK(first.fingerprint == second.fingerprint);
    CHECK(first.fingerprint == ph::ComputeFingerprint(first));

    ph::PlanningSnapshot relabeled = first;
    relabeled.label = "Metadata only";
    relabeled.fingerprint = 0;
    CHECK(ph::ComputeFingerprint(relabeled) == first.fingerprint);

    relabeled.fingerprint = 0x123456789ABCDEF0ULL;
    CHECK(ph::ComputeFingerprint(relabeled) == first.fingerprint);

    ph::PlanningSnapshot renamedRule = first;
    renamedRule.syncRules[0].label = "Renamed sync rule";
    CHECK(ph::ComputeFingerprint(renamedRule) == first.fingerprint);
}

void TestSyncCurrentAfterRestorePreservesRedoAndManualEditClearsAll() {
    ph::Reset();
    ph::PlanningSnapshot s0 = MakeBaseSnapshot();
    ph::PlanningSnapshot s1 = MakeVariant(s0, 1.0f, "step1");
    ph::PlanningSnapshot s2 = MakeVariant(s0, 2.0f, "step2");
    CHECK(ph::CommitState(s0));
    CHECK(ph::CommitState(s1));
    CHECK(ph::CommitState(s2));
    CHECK(ph::UndoDepth() == 2u);
    CHECK(ph::RedoDepth() == 0u);

    // Undo twice -> 2 redo steps available
    ph::PlanningSnapshot out;
    CHECK(ph::Undo(out));
    CHECK(out.fingerprint == s1.fingerprint);
    CHECK(ph::Undo(out));
    CHECK(out.fingerprint == s0.fingerprint);
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 2u);

    // Simulate server path quantization drift (3mm shift) after Undo settles:
    // SyncCurrentAfterRestore updates active fingerprint WITHOUT wiping redo stack!
    ph::PlanningSnapshot quantizedS0 = s0;
    quantizedS0.troopers[0].waypoints[0].x += 0.003f;
    quantizedS0.fingerprint = ph::ComputeFingerprint(quantizedS0);
    CHECK(quantizedS0.fingerprint != s0.fingerprint);
    CHECK(ph::SyncCurrentAfterRestore(quantizedS0));
    CHECK(ph::CurrentFingerprint() == quantizedS0.fingerprint);
    CHECK(ph::UndoDepth() == 0u);
    CHECK(ph::RedoDepth() == 2u);
    CHECK(ph::CanRedo());

    // Redo step 1 still replays cleanly!
    CHECK(ph::Redo(out));
    CHECK(out.fingerprint == s1.fingerprint);
    CHECK(ph::UndoDepth() == 1u);
    CHECK(ph::RedoDepth() == 1u);

    // Now simulate ANY manual edit -> ALL remaining redo records MUST be cleared immediately!
    ph::PlanningSnapshot manualEdit = MakeVariant(s1, 0.5f, "manual");
    CHECK(ph::CommitState(manualEdit));
    CHECK(!ph::CanRedo());
    CHECK(ph::RedoDepth() == 0u);
    CHECK(!ph::Redo(out));
}

void TestFingerprintActionOrderIndependenceAndTargetPos() {
    ph::PlanningSnapshot base = MakeBaseSnapshot();
    // Reversing nativeActions order (as server linked-list replication can do) yields identical fingerprint
    ph::PlanningSnapshot reordered = base;
    std::reverse(reordered.troopers[0].nativeActions.begin(),
                 reordered.troopers[0].nativeActions.end());
    CHECK(ph::ComputeFingerprint(reordered) == ph::ComputeFingerprint(base));

    // Changing a queued throwable's targetPos MUST change fingerprint (so re-aiming clears redo & is undoable)
    ph::PlanningSnapshot reaimed = base;
    reaimed.multiActions[0].items[0].targetPos.x += 1.5f;
    CHECK(ph::ComputeFingerprint(reaimed) != ph::ComputeFingerprint(base));
}

void RunTest(const char* name, void (*fn)()) {
    g_currentTest = name;
    const int failuresBefore = g_failures;
    ph::Reset();
    fn();
    std::cout << (g_failures == failuresBefore ? "[PASS] " : "[FAIL] ") << name << "\n";
}

} // namespace

int main() {
    RunTest("initial_empty_stack", TestInitialEmptyStack);
    RunTest("capture_filters_sorts_and_copies", TestCaptureFiltersSortsAndCopies);
    RunTest("ensure_baseline_deduplicates", TestEnsureBaselineDeduplicates);
    RunTest("commit_undo_redo_roundtrip", TestCommitUndoRedoRoundTrip);
    RunTest("new_commit_clears_redo", TestNewCommitClearsRedo);
    RunTest("history_limit_truncates_oldest", TestHistoryLimitTruncatesOldest);
    RunTest("default_history_limit_is_fifty", TestDefaultHistoryLimitIsFifty);
    RunTest("reset_clamps_history_and_clears_stacks", TestResetClampsHistoryAndClearsStacks);
    RunTest("fingerprint_zero_signs_and_millimeters", TestFingerprintZeroSignsAndMillimeters);
    RunTest("fingerprint_tracks_trooper_fields", TestFingerprintTracksTrooperFields);
    RunTest("fingerprint_tracks_multi_action_fields", TestFingerprintTracksMultiActionFields);
    RunTest("fingerprint_tracks_sync_rule_fields", TestFingerprintTracksSyncRuleFields);
    RunTest("fingerprint_tracks_squad_fields", TestFingerprintTracksSquadFields);
    RunTest("fingerprint_ignores_metadata_and_is_deterministic",
            TestFingerprintIgnoresMetadataAndIsDeterministic);
    RunTest("sync_current_after_restore_preserves_redo_and_manual_edit_clears_all",
            TestSyncCurrentAfterRestorePreservesRedoAndManualEditClearsAll);
    RunTest("fingerprint_action_order_independence_and_target_pos",
            TestFingerprintActionOrderIndependenceAndTargetPos);

    std::cout << "Checks: " << g_checks << ", failures: " << g_failures << "\n";
    if (g_failures == 0) {
        std::cout << "ALL PLAN HISTORY TESTS PASSED\n";
        return 0;
    }
    std::cerr << "PLAN HISTORY TESTS FAILED\n";
    return 1;
}
