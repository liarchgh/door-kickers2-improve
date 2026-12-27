#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/types.h"

namespace tps::sync_points {

struct TrooperProgress {
    int32_t currentWpIndex = 0;
    Vec3 origin{};
};

void Reset();

// Rule authoring (rejects self-deadlock waiterId == triggerId && waiterWp <= triggerWp)
uint32_t CreateWaitForTargetRule(const std::string& label,
                                 uint32_t waiterTrooperId, int32_t waiterWpIndex, const Vec3& waiterPos,
                                 uint32_t triggerTrooperId, int32_t triggerWpIndex, const Vec3& triggerPos,
                                 int32_t delayMs = 0);

uint32_t CreateAllReachBarrierRule(const std::string& label,
                                   const std::vector<SyncParticipant>& participants,
                                   int32_t delayMs = 0);

bool DeleteRule(uint32_t syncId);
const SyncPointRule* FindRule(uint32_t syncId);
std::vector<SyncPointRule> GetAllRules();
void ReplaceAllRules(const std::vector<SyncPointRule>& rules);

// Runtime evaluation (authoritative on host / singleplayer)
// Arrival requires (currentWpIndex > wpIndex) || (currentWpIndex == wpIndex && dist2D(origin, anchorPos) <= arrivalRadiusM).
std::vector<uint32_t> EvaluateTick(int32_t gameTimeMs,
                                   const std::unordered_map<uint32_t, TrooperProgress>& trooperProgress,
                                   float arrivalRadiusM = 0.35f);

// Returns true iff trooperId has physically arrived at an unreleased waiter sync node and must hold.
bool ShouldTrooperWaitAt(uint32_t trooperId, int32_t currentWpIndex,
                         const Vec3& trooperOrigin, float arrivalRadiusM = 0.35f);

void MarkRuleReleased(uint32_t syncId);
void GetRuleProgress(const SyncPointRule& rule, int& outArrived, int& outRequired);

// Compact NetBus payload encode/decode
std::string EncodeAllRules();
bool DecodeAllRules(const std::string& payload, std::vector<SyncPointRule>& outRules);

} // namespace tps::sync_points
