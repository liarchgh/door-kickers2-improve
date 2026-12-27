#include "features/sync_points.h"

namespace tps::sync_points {
void Reset() {}
uint32_t CreateWaitForTargetRule(const std::string&, uint32_t, int32_t, const Vec3&, uint32_t, int32_t, const Vec3&, int32_t) { return 0; }
uint32_t CreateAllReachBarrierRule(const std::string&, const std::vector<SyncParticipant>&, int32_t) { return 0; }
bool DeleteRule(uint32_t) { return false; }
const SyncPointRule* FindRule(uint32_t) { return nullptr; }
std::vector<SyncPointRule> GetAllRules() { return {}; }
void ReplaceAllRules(const std::vector<SyncPointRule>&) {}
std::vector<uint32_t> EvaluateTick(int32_t, const std::unordered_map<uint32_t, int32_t>&) { return {}; }
bool ShouldTrooperWaitAt(uint32_t, int32_t) { return false; }
void MarkRuleReleased(uint32_t) {}
void GetRuleProgress(const SyncPointRule&, int& a, int& b) { a = 0; b = 0; }
std::string EncodeAllRules() { return {}; }
bool DecodeAllRules(const std::string&, std::vector<SyncPointRule>&) { return false; }
} // namespace tps::sync_points
