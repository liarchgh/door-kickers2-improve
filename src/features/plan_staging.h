#pragma once

#include <string>
#include <vector>
#include "core/types.h"

namespace tps::plan_staging {

struct SlotSummary {
    std::string slotId;
    std::string displayName;
    std::string savedAtIso;
    size_t trooperCount = 0;
    size_t multiActionCount = 0;
    size_t syncRuleCount = 0;
    size_t squadCount = 0;
};

// Pure serialization (unit-testable)
std::string SerializePlan(const StagedPlan& plan);
bool DeserializePlan(const std::string& text, StagedPlan& outPlan);

// File store rooted at baseDir (e.g. <configDir>/plans/)
void Init(const std::wstring& plansBaseDir);
void OnMapLoaded(const std::string& mapKey);

bool SavePlanToSlot(const std::string& slotId, const std::string& displayName, const StagedPlan& plan);
bool LoadPlanFromSlot(const std::string& slotId, StagedPlan& outPlan);
bool DeleteSlot(const std::string& slotId);
std::vector<SlotSummary> ListSlotsForCurrentMap();

// High-level runtime capture & apply (respects local m_ownerMask in co-op)
bool CaptureAndSaveCurrentPlan(const std::string& slotId, const std::string& displayName,
                               const std::vector<TrooperSnapshot>& troopers,
                               const std::vector<WaypointActionQueue>& queues,
                               const std::vector<SyncPointRule>& syncRules,
                               const std::vector<SquadGroup>& squads);

bool LoadAndPreparePlan(const std::string& slotId,
                        uint32_t filterOnlyTrooperId, // 0 = all local troopers
                        StagedPlan& outFilteredPlan);

int GetActiveQuickSlot();
void SetActiveQuickSlot(int slotIndex); // 0..4

} // namespace tps::plan_staging
