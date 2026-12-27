#include "features/plan_staging.h"

namespace tps::plan_staging {
std::string SerializePlan(const StagedPlan&) { return {}; }
bool DeserializePlan(const std::string&, StagedPlan&) { return false; }
void Init(const std::wstring&) {}
void OnMapLoaded(const std::string&) {}
bool SavePlanToSlot(const std::string&, const std::string&, const StagedPlan&) { return false; }
bool LoadPlanFromSlot(const std::string&, StagedPlan&) { return false; }
bool DeleteSlot(const std::string&) { return false; }
std::vector<SlotSummary> ListSlotsForCurrentMap() { return {}; }
bool CaptureAndSaveCurrentPlan(const std::string&, const std::string&, const std::vector<TrooperSnapshot>&,
                               const std::vector<WaypointActionQueue>&, const std::vector<SyncPointRule>&,
                               const std::vector<SquadGroup>&) { return false; }
bool LoadAndPreparePlan(const std::string&, uint32_t, StagedPlan&) { return false; }
int GetActiveQuickSlot() { return 0; }
void SetActiveQuickSlot(int) {}
} // namespace tps::plan_staging
