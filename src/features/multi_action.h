#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "core/types.h"

namespace tps::multi_action {

void Reset();

// Aimed / throwable action helpers (Grenade=23, GrenadeLauncher=15, RocketLauncher=16, Suppress=17)
bool IsAimedActionType(int32_t actionType);
void ConfigureAimedActionTarget(QueuedAction& item, const Vec3& anchorPos, const Vec3& targetWorldPos);
bool UpdateQueuedActionTarget(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId, const Vec3& targetWorldPos);

// Queue editing (planning phase)
uint32_t AppendAction(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos, const QueuedAction& action);
// Appends a follow-up action after an existing native ActionWP #1 (sets hasNativeFirst=true on new queue).
uint32_t AppendFollowUpAfterNative(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos, const QueuedAction& action);
// If native Action #1 was deleted by the user in planning mode, clears hasNativeFirst so items[0] becomes #1.
bool PromoteNativeFirstToQueue(uint32_t trooperId, int32_t wpIndex);
bool RemoveAction(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId);
bool MoveActionUp(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId);
bool MoveActionDown(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId);
bool ClearQueue(uint32_t trooperId, int32_t wpIndex);
void ClearTrooperQueues(uint32_t trooperId);

const WaypointActionQueue* FindQueue(uint32_t trooperId, int32_t wpIndex);
std::vector<WaypointActionQueue> GetAllQueues();
void ReplaceAllQueues(const std::vector<WaypointActionQueue>& queues);

// Execution engine (authoritative on host / singleplayer)
// Only holds trooper once trooper has physically arrived at anchorPos (within arrivalRadiusM).
// Keep hold radius >= mount radius (0.45m) so trooper stops before advancing past the waypoint.
bool ShouldHoldTrooperAtWaypoint(uint32_t trooperId, int32_t currentWpIndex,
                                 const Vec3& trooperOrigin, float arrivalRadiusM = 0.55f);

// Scans all active queues for trooperId: unconditionally holds when a queue has already been
// triggered (e.g. after native Action #1 finished via Disable(), even if curIdx != wpIndex
// such as at a door), or when arriving at a non-native queue. Releases while ActionSprint is mounted.
bool ShouldHoldTrooper(uint32_t trooperId, int32_t currentWpIndex,
                       const Vec3& trooperOrigin, float arrivalRadiusM = 0.75f);

// Returns true once per active item when the trooper reaches anchorPos and the current item
// has not yet been mounted into the game's ActionWP_Server.
bool TryConsumePendingMount(uint32_t trooperId, int32_t currentWpIndex,
                            const Vec3& trooperOrigin, RawActionWP& outAction,
                            float arrivalRadiusM = 0.45f);

// Scans all queues for trooperId, prioritizing already-triggered queues regardless of curIdx
// or arrival radius, then proximity-matching non-native queues.
bool TryConsumeNextPendingMountForTrooper(uint32_t trooperId, int32_t currentWpIndex,
                                         const Vec3& trooperOrigin, int32_t& outQueueWpIndex,
                                         RawActionWP& outAction, float arrivalRadiusM = 0.75f);

// Called when native Action #1 completes on a waypoint that has follow-up queued items (hasNativeFirst=true).
// Flips hasNativeFirst=false, marks items[0] as mounted, writes it to outFirstFollowUp, and returns true.
bool OnNativeFirstActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outFirstFollowUp);

// Called when the currently mounted ActionWP on (trooperId, wpIndex) finishes.
// If a next action exists in queue, writes it to outNextAction and returns true.
bool OnMountedActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outNextAction);

// Two-tick safe handoff helpers (called from ActionWP_Server::Disable so Human_Server::Update
// deletes the disabled ActionWP on the next tick before Pre_GameServerUpdate mounts the next item).
bool MarkNativeFirstFinished(uint32_t trooperId, int32_t wpIndex);
// Matches exact hintWpIndex first, then nearest non-completed hasNativeFirst queue within
// |wpIndex - hintWpIndex| <= 4 or Distance2D(actionOrigin, anchorPos) <= maxDistM.
// Returns matched wpIndex or -1 if none matched.
int32_t MarkNearestNativeFirstFinished(uint32_t trooperId, int32_t hintWpIndex,
                                       const Vec3& actionOrigin, float maxDistM = 1.8f);
bool IsQueueTriggered(uint32_t trooperId, int32_t wpIndex);
bool MarkMountedActionFinished(uint32_t trooperId, int32_t wpIndex);
bool MarkQueueCompleted(uint32_t trooperId, int32_t wpIndex);

// Compact NetBus payload encode/decode
std::string EncodeAllQueues();
bool DecodeAllQueues(const std::string& payload, std::vector<WaypointActionQueue>& outQueues);

} // namespace tps::multi_action
