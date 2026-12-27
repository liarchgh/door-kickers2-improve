#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "core/types.h"

namespace tps::multi_action {

void Reset();

// Queue editing (planning phase)
uint32_t AppendAction(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos, const QueuedAction& action);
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
bool ShouldHoldTrooperAtWaypoint(uint32_t trooperId, int32_t currentWpIndex,
                                 const Vec3& trooperOrigin, float arrivalRadiusM = 0.35f);

// Returns true once per active item when the trooper reaches anchorPos and the current item
// has not yet been mounted into the game's ActionWP_Server.
bool TryConsumePendingMount(uint32_t trooperId, int32_t currentWpIndex,
                            const Vec3& trooperOrigin, RawActionWP& outAction,
                            float arrivalRadiusM = 0.45f);

// Called when the currently mounted ActionWP on (trooperId, wpIndex) finishes.
// If a next action exists in queue, writes it to outNextAction and returns true.
bool OnMountedActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outNextAction);

// Compact NetBus payload encode/decode
std::string EncodeAllQueues();
bool DecodeAllQueues(const std::string& payload, std::vector<WaypointActionQueue>& outQueues);

} // namespace tps::multi_action
