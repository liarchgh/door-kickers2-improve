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
void ClearTrooperQueues(uint32_t trooperId);

const WaypointActionQueue* FindQueue(uint32_t trooperId, int32_t wpIndex);
std::vector<WaypointActionQueue> GetAllQueues();
void ReplaceAllQueues(const std::vector<WaypointActionQueue>& queues);

// Execution engine (authoritative on host / singleplayer)
// Returns true if the trooper must hold at wpIndex because more queued actions remain.
bool ShouldHoldTrooperAtWaypoint(uint32_t trooperId, int32_t currentWpIndex);

// Called when the currently mounted ActionWP on (trooperId, wpIndex) finishes.
// If a next action exists in queue, writes it to outNextAction and returns true.
bool OnMountedActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outNextAction);

// Compact NetBus payload encode/decode
std::string EncodeAllQueues();
bool DecodeAllQueues(const std::string& payload, std::vector<WaypointActionQueue>& outQueues);

} // namespace tps::multi_action
