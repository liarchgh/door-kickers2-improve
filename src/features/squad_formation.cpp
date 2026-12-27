#include "features/squad_formation.h"

namespace tps::squad_formation {
void Reset() {}
uint32_t CreateSquad(const std::string&, const std::vector<uint32_t>&, FormationType, float) { return 0; }
bool ToggleMemberInActiveSquad(uint32_t) { return false; }
bool SetActiveSquad(uint32_t) { return false; }
uint32_t GetActiveSquadId() { return 0; }
bool DeleteSquad(uint32_t) { return false; }
bool SetSquadFormation(uint32_t, FormationType, float) { return false; }
const SquadGroup* FindSquad(uint32_t) { return nullptr; }
const SquadGroup* FindSquadByMember(uint32_t) { return nullptr; }
std::vector<SquadGroup> GetAllSquads() { return {}; }
void ReplaceAllSquads(const std::vector<SquadGroup>&) {}
bool MarkSplitPoint(uint32_t, int32_t) { return false; }
bool MarkMergePoint(uint32_t, int32_t, bool) { return false; }
bool IsSingleOperatorAction(int32_t) { return false; }
uint32_t SelectBestOperatorForAction(const SquadGroup&, const std::vector<TrooperSnapshot>&, int32_t, const Vec3&) { return 0; }
bool SetSingleOpAssignment(uint32_t, const SingleOpAssignment&) { return false; }
Vec2 ComputeFormationLocalOffset(FormationType, size_t, size_t, float) { return {}; }
std::vector<MemberGeneratedPath> GenerateFormationPaths(const SquadGroup&, const std::vector<Vec3>&, const ObstacleQueryFn&, const ClosestClearFn&) { return {}; }
std::string EncodeAllSquads() { return {}; }
bool DecodeAllSquads(const std::string&, std::vector<SquadGroup>&) { return false; }
} // namespace tps::squad_formation
