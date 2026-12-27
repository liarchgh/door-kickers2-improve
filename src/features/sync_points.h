#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/types.h"

namespace tps::sync_points {

void Reset();

// Rule authoring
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
// trooperWpProgress maps trooperId -> current Waypoints::m_iCurrentIndex
// Returns list of syncIds that transitioned to released on this tick.
std::vector<uint32_t> EvaluateTick(int32_t gameTimeMs,
                                   const std::unordered_map<uint32_t, int32_t>& trooperWpProgress);

// Returns true if trooperId must wait at currentWpIndex due to any unreleased rule.
bool ShouldTrooperWaitAt(uint32_t trooperId, int32_t currentWpIndex);

// Mark a rule released (called on clients when Host broadcasts SyncRuleRelease)
void MarkRuleReleased(uint32_t syncId);

// Progress summary for UI badges (arrivedCount / requiredCount)
void GetRuleProgress(const SyncPointRule& rule, int& outArrived, int& outRequired);

// Compact NetBus payload encode/decode
std::string EncodeAllRules();
bool DecodeAllRules(const std::string& payload, std::vector<SyncPointRule>& outRules);

} // namespace tps::sync_points
