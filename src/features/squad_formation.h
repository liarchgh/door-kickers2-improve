#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/types.h"

namespace tps::squad_formation {

using ObstacleQueryFn = std::function<bool(const Vec2&)>;
using ClosestClearFn = std::function<bool(const Vec2&, Vec2&)>;
using LineHitsFn = std::function<bool(const Vec2&, const Vec2&)>;

void Reset();

// Squad management (Ctrl+Click toggles membership)
uint32_t CreateSquad(const std::string& name, const std::vector<uint32_t>& memberIds,
                     FormationType formation = FormationType::Column, float spacing = 1.25f);
bool ToggleMemberInActiveSquad(uint32_t trooperId);
bool SetActiveSquad(uint32_t squadId);
uint32_t GetActiveSquadId();
bool DeleteSquad(uint32_t squadId);
bool SetSquadFormation(uint32_t squadId, FormationType formation, float spacing);

const SquadGroup* FindSquad(uint32_t squadId);
const SquadGroup* FindSquadByMember(uint32_t trooperId);
std::vector<SquadGroup> GetAllSquads();
void ReplaceAllSquads(const std::vector<SquadGroup>& squads);

// Split & Merge path segments
bool MarkSplitPoint(uint32_t squadId, int32_t leaderWpIndex);
bool MarkMergePoint(uint32_t squadId, int32_t leaderWpIndex, bool autoSync = true, uint32_t mergeSyncId = 0);

// Single-operator interaction assignment (AutoBest vs Manual)
bool IsSingleOperatorAction(int32_t actionType);
uint32_t SelectBestOperatorForAction(const SquadGroup& squad,
                                     const std::vector<TrooperSnapshot>& troopers,
                                     int32_t actionType,
                                     const Vec3& interactionPos);
bool SetSingleOpAssignment(uint32_t squadId, const SingleOpAssignment& assign);

struct MemberGeneratedPath {
    uint32_t trooperId = 0;
    std::vector<Vec3> points;
};

Vec2 ComputeFormationLocalOffset(FormationType formation, size_t memberSlotIndex, size_t totalMembers, float spacing);

// Generates smooth, obstacle-safe paths for squad members on the X-Z ground plane.
// - existingMemberPaths: preserves independent waypoints strictly inside split segments.
// - memberOrigins: optional starting positions for smooth origin blend-in (avoids start U-turns).
// - lineHitsFn: optional segment collision test for corridor smoothing and LOS simplification.
std::vector<MemberGeneratedPath> GenerateFormationPaths(
    const SquadGroup& squad,
    const std::vector<Vec3>& leaderPath,
    const ObstacleQueryFn& isClearFn = nullptr,
    const ClosestClearFn& closestClearFn = nullptr,
    const std::unordered_map<uint32_t, std::vector<Vec3>>* existingMemberPaths = nullptr,
    const std::unordered_map<uint32_t, Vec3>* memberOrigins = nullptr,
    const LineHitsFn& lineHitsFn = nullptr);

// Compact NetBus payload encode/decode
std::string EncodeAllSquads();
bool DecodeAllSquads(const std::string& payload, std::vector<SquadGroup>& outSquads);

} // namespace tps::squad_formation
