#include "features/path_hover.h"

#include <cmath>
#include <cstdint>
#include <limits>

namespace tps::path_hover {
namespace {

// Door Kickers 2 eActionType values relevant to path state prediction.
enum ActionId : int32_t {
    ACTION_HIDE = 3,
    ACTION_LOOK_AT_DIR = 4,
    ACTION_LOOK_AT_DIR_LOCKED = 5,
    ACTION_LOOK_AT_POINT = 6,
    ACTION_WAIT_FOR_GOCODE = 7,
    ACTION_SPRINT_TOGGLE = 8,
    ACTION_CROUCH_TOGGLE = 9,
    ACTION_GO_SILENT_TOGGLE = 10,
    ACTION_ALWAYS_WAIT_TOGGLE = 11,
    ACTION_SPEED_SYNC_TOGGLE = 12,
    ACTION_DOOR_KICK = 20,
    ACTION_THROW_GRENADE = 23,
    ACTION_PLANT_EXPLOSIVES = 24,
    ACTION_DYNAMIC_HAMMER = 29,
    ACTION_BREACHER_SHOTGUN = 34,
};

constexpr float kSprintSpeedMps = 4.2f;
constexpr float kStandSpeedMps = 2.4f;
constexpr float kCrouchSpeedMps = 1.5f;
constexpr float kSpeedSyncMps = 1.8f;

bool IsLoudAction(int32_t actionType) {
    switch (actionType) {
    case ACTION_DOOR_KICK:
    case ACTION_THROW_GRENADE:
    case ACTION_PLANT_EXPLOSIVES:
    case ACTION_DYNAMIC_HAMMER:
    case ACTION_BREACHER_SHOTGUN:
        return true;
    default:
        return false;
    }
}

void ApplyActionState(int32_t actionType, HoverPathInfo& info) {
    switch (actionType) {
    case ACTION_CROUCH_TOGGLE:
        info.isCrouched = !info.isCrouched;
        if (info.isCrouched) info.isSprinting = false;
        break;
    case ACTION_SPRINT_TOGGLE:
        info.isSprinting = !info.isSprinting;
        if (info.isSprinting) info.isCrouched = false;
        break;
    case ACTION_GO_SILENT_TOGGLE:
        info.isSilent = !info.isSilent;
        break;
    case ACTION_ALWAYS_WAIT_TOGGLE:
        info.isAlwaysWait = !info.isAlwaysWait;
        break;
    case ACTION_SPEED_SYNC_TOGGLE:
        info.isSpeedSync = !info.isSpeedSync;
        break;
    case ACTION_HIDE:
        info.isConcealed = true;
        break;
    case ACTION_LOOK_AT_DIR:
        info.lookMode = 1;
        break;
    case ACTION_LOOK_AT_DIR_LOCKED:
        info.lookMode = 2;
        break;
    case ACTION_LOOK_AT_POINT:
        info.lookMode = 3;
        break;
    default:
        if (IsLoudAction(actionType)) info.isConcealed = false;
        break;
    }
}

// Sprint takes priority, then crouch, then speed-sync pace.
float EstimateMoveSpeed(const HoverPathInfo& info) {
    if (info.isSprinting) return kSprintSpeedMps;
    if (info.isCrouched) return kCrouchSpeedMps;
    if (info.isSpeedSync) return kSpeedSyncMps;
    return kStandSpeedMps;
}

double Distance3D(const Vec3& a, const Vec3& b) {
    const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
    const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
    const double dz = static_cast<double>(b.z) - static_cast<double>(a.z);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float LerpComponent(float a, float b, double t) {
    return static_cast<float>(static_cast<double>(a) + (static_cast<double>(b) - static_cast<double>(a)) * t);
}

void ApplyNativeActionsAt(const TrooperSnapshot& trooper,
                          int32_t wpIndex,
                          int32_t targetWpIndex,
                          HoverPathInfo& info) {
    for (const auto& action : trooper.actions) {
        if (action.wpIndex != wpIndex || (action.flags & 0x1u) != 0) continue;
        ApplyActionState(action.type, info);
        if (wpIndex == targetWpIndex && action.gocode != 0) {
            info.pendingGoCode = action.gocode;
        }
    }
}

void ApplyQueuedActionsAt(uint32_t trooperId,
                          int32_t wpIndex,
                          int32_t targetWpIndex,
                          const std::vector<WaypointActionQueue>& multiQueues,
                          HoverPathInfo& info) {
    const bool isTarget = (wpIndex == targetWpIndex);
    for (const auto& queue : multiQueues) {
        if (queue.trooperId != trooperId || queue.wpIndex != wpIndex) continue;
        for (const auto& item : queue.items) {
            ApplyActionState(item.actionType, info);
            if (isTarget) {
                info.queuedActionTypes.push_back(item.actionType);
                if (item.goCode != 0) info.pendingGoCode = item.goCode;
            }
        }
    }
}

uint32_t FindSquadId(const std::vector<SquadGroup>& squads, uint32_t trooperId) {
    for (const auto& squad : squads) {
        for (uint32_t memberId : squad.memberIds) {
            if (memberId == trooperId) return squad.squadId;
        }
    }
    return 0;
}

// Returns the clamped parameter t in [0, 1] of the closest point on segment AB.
double ClosestParamOnSegment(const ImVec2& point,
                             const ImVec2& a,
                             const ImVec2& b,
                             double& outDistance) {
    const double abx = static_cast<double>(b.x) - static_cast<double>(a.x);
    const double aby = static_cast<double>(b.y) - static_cast<double>(a.y);
    const double apx = static_cast<double>(point.x) - static_cast<double>(a.x);
    const double apy = static_cast<double>(point.y) - static_cast<double>(a.y);
    const double len2 = abx * abx + aby * aby;

    double t = 0.0;
    if (len2 > 0.0) {
        t = (apx * abx + apy * aby) / len2;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
    }
    const double dx = apx - t * abx;
    const double dy = apy - t * aby;
    outDistance = std::sqrt(dx * dx + dy * dy);
    return t;
}

void SimulatePathToFraction(const TrooperSnapshot& trooper,
                            int32_t targetWpIndex,
                            double targetFraction,
                            const std::vector<WaypointActionQueue>& multiQueues,
                            const std::vector<SyncPointRule>& syncRules,
                            HoverPathInfo& outInfo) {
    outInfo.trooperId = trooper.entityId;
    outInfo.trooperName = trooper.name;

    // Seed the predicted state from the live snapshot.
    outInfo.isConcealed = trooper.concealed;
    outInfo.isSpotted = trooper.spotted;
    outInfo.isCrouched = trooper.crouched;
    outInfo.isSprinting = trooper.sprinting;
    outInfo.isSilent = trooper.silent;
    outInfo.isAlwaysWait = trooper.alwaysWait;
    outInfo.isSpeedSync = trooper.syncingSpeed;
    outInfo.lookMode = 0;
    outInfo.pendingGoCode = 0;
    outInfo.estimatedEtaSec = 0.0f;
    outInfo.distanceFromTrooperM = 0.0f;
    outInfo.queuedActionTypes.clear();
    outInfo.activeSyncIds.clear();

    const int32_t pointCount = static_cast<int32_t>(trooper.pathPoints.size());
    int32_t startIdx = trooper.currentWpIndex;
    if (startIdx < 0) startIdx = 0;
    if (startIdx > pointCount) startIdx = pointCount;

    int32_t effectiveTarget = targetWpIndex;
    if (effectiveTarget > pointCount - 1) effectiveTarget = pointCount - 1;
    if (effectiveTarget < startIdx) return;

    double fraction = targetFraction;
    if (!(fraction >= 0.0)) fraction = 0.0;
    if (fraction > 1.0) fraction = 1.0;

    Vec3 cursor = trooper.origin;
    double totalDistance = 0.0;
    double totalEta = 0.0;
    for (int32_t i = startIdx; i <= effectiveTarget; ++i) {
        const Vec3& waypoint = trooper.pathPoints[static_cast<size_t>(i)];
        const double segmentLength = Distance3D(cursor, waypoint);
        const double segmentFraction = (i == effectiveTarget) ? fraction : 1.0;
        const double traveled = segmentLength * segmentFraction;
        totalDistance += traveled;
        totalEta += traveled / static_cast<double>(EstimateMoveSpeed(outInfo));
        cursor = waypoint;

        // Actions on waypoint i affect posture and speed from this waypoint onward.
        ApplyNativeActionsAt(trooper, i, effectiveTarget, outInfo);
        ApplyQueuedActionsAt(trooper.entityId, i, effectiveTarget, multiQueues, outInfo);
    }
    outInfo.distanceFromTrooperM = static_cast<float>(totalDistance);
    outInfo.estimatedEtaSec = static_cast<float>(totalEta);

    for (const auto& rule : syncRules) {
        if (rule.released) continue;
        bool referencesPoint = false;
        for (const auto& participant : rule.participants) {
            if (participant.trooperId == trooper.entityId && participant.wpIndex == effectiveTarget) {
                referencesPoint = true;
                break;
            }
        }
        if (referencesPoint) outInfo.activeSyncIds.push_back(rule.syncId);
    }
}

} // namespace

HoverPathInfo EvaluateHover(const ImVec2& mouseScreenPos,
                            float hitRadiusPx,
                            const std::vector<TrooperSnapshot>& troopers,
                            const std::vector<WaypointActionQueue>& multiQueues,
                            const std::vector<SyncPointRule>& syncRules,
                            const std::vector<SquadGroup>& squads,
                            const WorldToScreenFn& projectFn) {
    HoverPathInfo bestInfo;
    if (!projectFn) return bestInfo;

    const TrooperSnapshot* bestTrooper = nullptr;
    double bestDistance = std::numeric_limits<double>::infinity();
    double bestFraction = 0.0;

    for (const auto& trooper : troopers) {
        const int32_t pointCount = static_cast<int32_t>(trooper.pathPoints.size());
        if (pointCount < 1) continue;

        int32_t startIdx = trooper.currentWpIndex;
        if (startIdx < 0) startIdx = 0;
        if (startIdx > pointCount) startIdx = pointCount;
        if (startIdx >= pointCount) continue;

        // Active route: origin -> pathPoints[startIdx], then pathPoints[i] -> pathPoints[i + 1].
        const int32_t activeCount = pointCount - startIdx;
        std::vector<ImVec2> screenPoints(static_cast<size_t>(activeCount) + 1);
        std::vector<bool> projected(static_cast<size_t>(activeCount) + 1, false);
        projected[0] = projectFn(trooper.origin, screenPoints[0]);
        for (int32_t i = startIdx; i < pointCount; ++i) {
            const size_t slot = static_cast<size_t>(i - startIdx) + 1;
            projected[slot] =
                projectFn(trooper.pathPoints[static_cast<size_t>(i)], screenPoints[slot]);
        }

        for (int32_t i = startIdx; i < pointCount; ++i) {
            const size_t aSlot = static_cast<size_t>(i - startIdx);
            const size_t bSlot = aSlot + 1;
            if (!projected[aSlot] || !projected[bSlot]) continue;

            const Vec3& worldA =
                (i == startIdx) ? trooper.origin : trooper.pathPoints[static_cast<size_t>(i - 1)];
            const Vec3& worldB = trooper.pathPoints[static_cast<size_t>(i)];
            double distance = 0.0;
            const double t = ClosestParamOnSegment(mouseScreenPos, screenPoints[aSlot],
                                                   screenPoints[bSlot], distance);
            if (!(distance <= static_cast<double>(hitRadiusPx)) || !(distance < bestDistance)) continue;

            bestDistance = distance;
            bestTrooper = &trooper;
            bestFraction = t;
            bestInfo = HoverPathInfo{};
            bestInfo.valid = true;
            bestInfo.trooperId = trooper.entityId;
            bestInfo.trooperName = trooper.name;
            bestInfo.squadId = FindSquadId(squads, trooper.entityId);
            bestInfo.segmentIndex = i;
            bestInfo.nearestWpIndex = i;
            bestInfo.worldPos.x = LerpComponent(worldA.x, worldB.x, t);
            bestInfo.worldPos.y = LerpComponent(worldA.y, worldB.y, t);
            bestInfo.worldPos.z = LerpComponent(worldA.z, worldB.z, t);
            bestInfo.screenPos.x = LerpComponent(screenPoints[aSlot].x, screenPoints[bSlot].x, t);
            bestInfo.screenPos.y = LerpComponent(screenPoints[aSlot].y, screenPoints[bSlot].y, t);
        }
    }

    if (bestTrooper) {
        SimulatePathToFraction(*bestTrooper, bestInfo.nearestWpIndex, bestFraction, multiQueues, syncRules,
                               bestInfo);
    }
    return bestInfo;
}

void SimulateStateUpToWaypoint(const TrooperSnapshot& trooper,
                               int32_t targetWpIndex,
                               const std::vector<WaypointActionQueue>& multiQueues,
                               const std::vector<SyncPointRule>& syncRules,
                               HoverPathInfo& outInfo) {
    SimulatePathToFraction(trooper, targetWpIndex, 1.0, multiQueues, syncRules, outInfo);
}

} // namespace tps::path_hover
