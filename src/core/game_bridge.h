#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "dk2ml.h"
#include "core/types.h"

namespace tps::bridge {

void Init(const DK2ML_API* api);
const DK2ML_API* Api();

bool IsInMission();
bool IsCoopGame();
bool IsLocalHost();
bool IsGamePaused();
struct ReplaySnapshotTiming {
    uint32_t interpTimeSource = 0;
    int32_t dtServerMs = 0;
    int32_t dtGameMs = 0;
    bool isGameRunning = false;
    bool isGameEnded = false;
    bool isSlowMo = false;
    bool isPausedOrDeploy = false;
};

bool IsReplaying();
bool IsServerGameRunning(const void* server);
bool ReadReplaySnapshotTiming(const void* client, ReplaySnapshotTiming& out);
void SetReplayInterpTimeTarget(void* client, uint32_t newTarget);
int32_t GetLocalClientIndex();
int32_t GetGameTimeMs();
std::string GetCurrentMapKey();
std::string GetCurrentMapName();

// Entity queries (main thread only)
std::vector<TrooperSnapshot> CollectClientTroopers();
bool FindClientTrooper(uint32_t entityId, TrooperSnapshot& out);
void* FindClientTrooperPtr(uint32_t entityId);
void* FindServerTrooperPtr(uint32_t entityId);
// Returns the live edited path of a trooper, including any in-progress middle-segment branch drag.
bool GetLiveEditedPath(uint32_t trooperId, std::vector<Vec3>& outPoints);

// Coordinate projection
bool ScreenToMap(float screenX, float screenY, Vec3& outWorld);
bool WorldToScreen(const Vec3& world, ImVec2& outScreen);

// Pathfinder collision helpers (main thread only; mask == 0 uses resolved movement-blocking flags)
uint32_t GetMovementBlockMask();
bool IsPointClear(const Vec2& p, uint32_t mask = 0);
bool FindClosestClearPoint(const Vec2& p, Vec2& outClear, uint32_t mask = 0);
bool LineHitsObstacle(const Vec2& a, const Vec2& b, uint32_t mask = 0);

// Native path & action submission (commits via game protocol so co-op stays synced)
bool SubmitTrooperPath(uint32_t trooperId, const std::vector<Vec3>& points, const RawActionWP* firstAction = nullptr);
bool SubmitTrooperPlanWithActions(uint32_t trooperId, const std::vector<Vec3>& points, const std::vector<RawActionWP>& actions);
bool ClearTrooperPath(uint32_t trooperId);
bool MountServerActionAtWaypoint(uint32_t trooperId, const RawActionWP& action);
void* MountAndTriggerServerAction(uint32_t trooperId, const RawActionWP& action, bool& outCompletedImmediately);
bool TriggerGoCode(int32_t goCode);

// v1.2.0 / v1.2.1 Native micro-offset sequential action helpers (100% vanilla ActionWP + GrenadeTarget_Client)
struct TrooperEquipmentSlot {
    int32_t slotIndex = 0;
    int32_t actionType = 0; // 23=ThrowGrenade, 15=GrenadeLauncher, 16=RocketLauncher
    std::string displayName;
};

bool FindNextFreeSequentialWaypoint(uint32_t trooperId, int32_t afterWpIndex,
                                    int32_t& outWpIndex, Vec3& outPos);
bool CreateNativeSequentialAction(uint32_t trooperId, int32_t afterWpIndex,
                                  int32_t actionType, int32_t invItem, uint32_t targetId,
                                  int32_t* outAssignedWpIndex = nullptr,
                                  int32_t goCode = 0);
bool ModifyNativeActionInPlace(uint32_t trooperId, int32_t wpIndex, int32_t oldActionType,
                               int32_t newActionType, int32_t invItem,
                               uint32_t overrideTargetId = 0);
bool SwapNativeActionOrder(uint32_t trooperId, int32_t wpA, int32_t typeA,
                           int32_t wpB, int32_t typeB);
bool DeleteNativeAction(uint32_t trooperId, int32_t wpIndex, int32_t actionType);
std::vector<TrooperEquipmentSlot> GetTrooperThrowableSlots(uint32_t trooperId);

// v1.2.0 / v1.2.2 Camera max zoom-in extension + zoom-proportional ActionWP visual/hitbox scaling
void ApplyExtendedCameraZoom(bool enabled, float maxZoomInFactor, bool resetBaseline = false);
float GetSequentialActionMinSpacing();
float GetCurrentActionNodeZoomScale();

// Reliable co-op NetBus frame transport (bypasses 63-byte Net_SendChatMessage cap)
bool SendClientModFrame(const std::string& frame);
bool RelayServerModFrame(void* gameServer, uint32_t senderClientIndex, uint32_t targetMask, const std::string& frame);

// Server-side trooper waypoint progress & world position query (host only)
bool GetServerTrooperCurrentWpIndex(uint32_t trooperId, int32_t& outIndex, Vec3* outPos = nullptr);
bool IsServerActionAlive(void* awpPtr);
// Checks if a pending (untriggered) native ActionWP_Server already exists on this trooper at/near wpIndex.
bool FindPendingServerActionAtWaypoint(uint32_t trooperId, int32_t wpIndex, const Vec3& origin,
                                       int32_t& outExistingWpIdx, Vec3& outExistingAnchor);
// Short server-side exemption window for async action reconstruction after Undo/Redo/PlanRecall
void MarkServerActionRebuildExempt(uint32_t trooperId, int32_t durationMs = 400);
bool IsServerActionRebuildExempt(uint32_t trooperId);
bool IsTrooperLocalControlled(uint32_t trooperId);
// Finds a valid trooper inventory slot index (Inventory::eType) for throwable/launcher actions (0 if none).
int32_t FindTrooperInventorySlotForAction(uint32_t trooperId, int32_t actionType);

// Native game icon texture lookup (OpenGL ImTextureID + atlas UVs from TextureManagerImpl)
void ResetIconCache();
GameIconInfo GetActionIcon(int32_t actionType);
GameIconInfo GetStatusIcon(StatusIconKind kind);

// Detect if simplified Chinese localization is active
bool DetectChineseGameLocale();

} // namespace tps::bridge
