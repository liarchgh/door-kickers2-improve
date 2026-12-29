#include "core/game_bridge.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include "core/i18n.h"
#include "core/symbols.h"

namespace tps::bridge {

namespace {
const DK2ML_API* g_api = nullptr;
constexpr int kMaxEntityListWalk = 2048;
constexpr int kInventorySlotCount = 27;

void MulMat4Vec4RowMajor(const Mat4& mat, float x, float y, float z, float w, float out[4]) {
    out[0] = mat.m[0] * x + mat.m[1] * y + mat.m[2] * z + mat.m[3] * w;
    out[1] = mat.m[4] * x + mat.m[5] * y + mat.m[6] * z + mat.m[7] * w;
    out[2] = mat.m[8] * x + mat.m[9] * y + mat.m[10] * z + mat.m[11] * w;
    out[3] = mat.m[12] * x + mat.m[13] * y + mat.m[14] * z + mat.m[15] * w;
}

std::string ReadCStringSafe(const char* p, size_t maxLen) {
    if (!p) return {};
    size_t n = 0;
    while (n < maxLen && p[n] != '\0') ++n;
    return std::string(p, n);
}
} // namespace

void Init(const DK2ML_API* api) {
    g_api = api;
}

const DK2ML_API* Api() {
    return g_api;
}

bool IsInMission() {
    if (!sym::g_pGameClient.Resolved()) return false;
    void* client = *sym::g_pGameClient;
    if (!client) return false;
    return sym::GameClient_m_state(client) == sym::StateRunning.Get();
}

bool IsCoopGame() {
    if (!sym::g_pGameClient.Resolved() || !sym::GameClient_Net_IsCoopGame.Resolved()) return false;
    void* client = *sym::g_pGameClient;
    return client ? sym::GameClient_Net_IsCoopGame(client) : false;
}

int32_t GetLocalClientIndex() {
    if (!sym::g_pGameClient.Resolved()) return 0;
    void* client = *sym::g_pGameClient;
    if (!client) return 0;
    int off = sym::GameClient_m_server.Offset() + sym::GameClient_Server_clientIndex.Offset();
    return dk2ml::At<int32_t>(client, off);
}

bool IsLocalHost() {
    if (sym::g_pGameServer.Resolved() && *sym::g_pGameServer != nullptr) {
        return true;
    }
    return !IsCoopGame() || GetLocalClientIndex() == 0;
}

bool IsGamePaused() {
    if (sym::g_pGameServer.Resolved() && *sym::g_pGameServer && sym::GameServer_IsGamePaused.Resolved()) {
        return sym::GameServer_IsGamePaused(*sym::g_pGameServer);
    }
    if (sym::g_pGameClient.Resolved() && *sym::g_pGameClient) {
        uint32_t flags = sym::GameCommon_m_gameFlags(*sym::g_pGameClient);
        return (flags & static_cast<uint32_t>(sym::FlagPaused.Get())) != 0;
    }
    return false;
}

bool IsReplaying() {
    if (g_api && dk2ml::IsReplaying(g_api)) return true;
    if (sym::g_pGameClient.Resolved() && *sym::g_pGameClient &&
        sym::GameClient_m_flags.Resolved() && sym::CGameFlagReplaying.Resolved()) {
        return (sym::GameClient_m_flags(*sym::g_pGameClient) &
                static_cast<uint32_t>(sym::CGameFlagReplaying.Get())) != 0;
    }
    return false;
}

bool IsServerGameRunning(const void* server) {
    if (!server) return false;
    if (!sym::GameCommon_m_gameState.Resolved() || !sym::GameStateRunning.Resolved()) return true;
    return sym::GameCommon_m_gameState(server) == static_cast<int32_t>(sym::GameStateRunning.Get());
}

bool ReadReplaySnapshotTiming(const void* client, ReplaySnapshotTiming& out) {
    if (!client) return false;
    if (!sym::GameClient_m_interpTimeSource.Resolved() ||
        !sym::GameClient_m_interpTimeTarget.Resolved() ||
        !sym::GameClient_m_interpGameTimeSource.Resolved() ||
        !sym::GameClient_m_interpGameTimeTarget.Resolved() ||
        !sym::GameCommon_m_gameState.Resolved() ||
        !sym::GameCommon_m_gameFlags.Resolved() ||
        !sym::GameStateRunning.Resolved() ||
        !sym::GameStateEnded.Resolved() ||
        !sym::FlagSlowMo.Resolved() ||
        !sym::FlagPaused.Resolved() ||
        !sym::FlagDeploy.Resolved()) {
        return false;
    }
    const uint32_t tSrc = sym::GameClient_m_interpTimeSource(client);
    const uint32_t tDst = sym::GameClient_m_interpTimeTarget(client);
    const int32_t gSrc = sym::GameClient_m_interpGameTimeSource(client);
    const int32_t gDst = sym::GameClient_m_interpGameTimeTarget(client);
    const int32_t gState = sym::GameCommon_m_gameState(client);
    const uint32_t gFlags = sym::GameCommon_m_gameFlags(client);
    out.interpTimeSource = tSrc;
    out.dtServerMs = static_cast<int32_t>(tDst - tSrc);
    const int64_t gameDiff = static_cast<int64_t>(gDst) - static_cast<int64_t>(gSrc);
    out.dtGameMs = (gameDiff >= std::numeric_limits<int32_t>::min() &&
                    gameDiff <= std::numeric_limits<int32_t>::max())
                       ? static_cast<int32_t>(gameDiff)
                       : 0;
    out.isGameRunning = (gState == static_cast<int32_t>(sym::GameStateRunning.Get()));
    out.isGameEnded = (gState == static_cast<int32_t>(sym::GameStateEnded.Get()));
    out.isSlowMo = (gFlags & static_cast<uint32_t>(sym::FlagSlowMo.Get())) != 0;
    const uint32_t pauseDeployMask =
        static_cast<uint32_t>(sym::FlagPaused.Get()) | static_cast<uint32_t>(sym::FlagDeploy.Get());
    out.isPausedOrDeploy = (gFlags & pauseDeployMask) != 0;
    return true;
}

void SetReplayInterpTimeTarget(void* client, uint32_t newTarget) {
    if (client && sym::GameClient_m_interpTimeTarget.Resolved()) {
        sym::GameClient_m_interpTimeTarget(client) = newTarget;
    }
}

int32_t GetGameTimeMs() {
    if (sym::g_pGameServer.Resolved() && *sym::g_pGameServer) {
        return sym::GameCommon_m_gameTime(*sym::g_pGameServer);
    }
    if (sym::g_pGameClient.Resolved() && *sym::g_pGameClient) {
        return sym::GameCommon_m_gameTime(*sym::g_pGameClient);
    }
    return 0;
}

std::string GetCurrentMapKey() {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient) return "unknown_map";
    void* mapPtr = sym::GameCommon_m_pMap(*sym::g_pGameClient);
    if (!mapPtr) return "unknown_map";
    uint32_t hash = sym::Map_m_xmlHash(mapPtr);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "map_%08x", hash);
    return buf;
}

std::string GetCurrentMapName() {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient) return "Unknown";
    void* mapPtr = sym::GameCommon_m_pMap(*sym::g_pGameClient);
    if (!mapPtr) return "Unknown";
    const char* name = sym::Map_m_szName(mapPtr);
    std::string s = ReadCStringSafe(name, 128);
    return s.empty() ? GetCurrentMapKey() : s;
}

void* FindClientTrooperPtr(uint32_t entityId) {
    if (!sym::Human_Client_typeList.Resolved() || entityId == 0) return nullptr;
    auto* head = &(*sym::Human_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner && sym::Entity_Common_m_id(node->owner) == entityId) {
            return node->owner;
        }
        node = node->next;
    }
    return nullptr;
}

void* FindServerTrooperPtr(uint32_t entityId) {
    if (!sym::Human_Server_typeList.Resolved() || entityId == 0) return nullptr;
    auto* head = &(*sym::Human_Server_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner && sym::Entity_Common_m_id(node->owner) == entityId) {
            return node->owner;
        }
        node = node->next;
    }
    return nullptr;
}

bool IsServerActionAlive(void* awpPtr) {
    if (!awpPtr || !sym::ActionWP_Server_typeList.Resolved()) return false;
    auto* head = &(*sym::ActionWP_Server_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner == awpPtr) return true;
        node = node->next;
    }
    return false;
}

std::vector<TrooperSnapshot> CollectClientTroopers() {
    std::vector<TrooperSnapshot> result;
    if (!IsInMission() || !sym::Human_Client_typeList.Resolved()) return result;

    std::vector<RawActionWP> allActions;
    if (sym::ActionWP_Client_typeList.Resolved()) {
        auto* ahead = &(*sym::ActionWP_Client_typeList);
        auto* anode = ahead->next;
        int guard = 0;
        void* potentialPtr = sym::ActionWP_Client_s_potential.Resolved() ? *sym::ActionWP_Client_s_potential : nullptr;
        while (anode && anode != ahead && ++guard < kMaxEntityListWalk) {
            if (anode->owner && anode->owner != potentialPtr) {
                allActions.push_back(sym::ActionWP_Client_m_action(anode->owner));
            }
            anode = anode->next;
        }
    }

    const uint32_t eqStride = sym::Equipment_Client_size.Get();
    auto* head = &(*sym::Human_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        void* h = node->owner;
        if (h && sym::Human_Client_m_isControlable(h)) {
            TrooperSnapshot snap;
            snap.entityId = sym::Entity_Common_m_id(h);
            snap.health = sym::Entity_Common_m_health(h);
            snap.origin = sym::Entity_Common_m_origin(h);
            snap.aimDir = sym::Human_Client_m_aimDirection(h);
            snap.ownerMask = sym::Human_Client_m_ownerMask(h);
            snap.colorIndex = sym::Human_Client_m_assignedColorIndex(h);
            snap.controllable = true;
            snap.localControlled = sym::Human_Client_Net_CanLocalClientControl.Resolved()
                ? sym::Human_Client_Net_CanLocalClientControl(h)
                : true;
            snap.crouched = sym::Human_Client_m_isCrouched(h);
            snap.sprinting = sym::Human_Client_m_sprinting(h);
            snap.syncingSpeed = sym::Human_Client_m_isSyncingSpeed(h);
            snap.spotted = sym::Human_Client_m_isSpotted(h);
            snap.concealed = !snap.spotted && !sym::Human_Client_m_currentCommandIsRevealing(h);

            int roeOff = sym::Human_Client_m_roe.Offset();
            snap.silent = dk2ml::At<bool>(h, roeOff + sym::ROE_silent.Offset());
            snap.alwaysWait = dk2ml::At<bool>(h, roeOff + sym::ROE_alwaysWait.Offset());

            int nameOff = sym::Human_Client_m_humanId.Offset() + sym::sHumanId_name.Offset();
            const char* namePtr = reinterpret_cast<const char*>(static_cast<const uint8_t*>(h) + nameOff);
            snap.name = ReadCStringSafe(namePtr, 48);
            if (snap.name.empty()) {
                char buf[64];
                const char* fmt = i18n::Tr("label_trooper_id_fmt");
                std::snprintf(buf, sizeof(buf), (fmt && fmt[0]) ? fmt : "Trooper #%u", snap.entityId);
                snap.name = buf;
            }

            // Read trooper inventory equipment names for single-operator auto selection
            if (eqStride >= 16) {
                const uint8_t* invBase = static_cast<const uint8_t*>(h) + sym::Human_Client_m_inventory.Offset();
                for (int slot = 0; slot < kInventorySlotCount; ++slot) {
                    const uint8_t* eqPtr = invBase + static_cast<size_t>(slot) * eqStride;
                    void* tmpl = dk2ml::At<void*>(eqPtr, sym::Equipment_Client_pItem.Offset());
                    int32_t qty = dk2ml::At<int32_t>(eqPtr, sym::Equipment_Client_quantity.Offset());
                    if (tmpl && qty > 0) {
                        int strOff = sym::Equipment_Template_name.Offset() + sym::HashedString_m_pString.Offset();
                        const char* eqName = dk2ml::At<const char*>(tmpl, strOff);
                        std::string s = ReadCStringSafe(eqName, 64);
                        if (!s.empty()) {
                            snap.equipmentNames.push_back(std::move(s));
                        }
                    }
                }
            }

            // Read waypoints & current waypoint index
            int wpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
            snap.currentWpIndex = dk2ml::At<int32_t>(h, wpOff + sym::Waypoints_m_iCurrentIndex.Offset());
            if (snap.currentWpIndex < 0) snap.currentWpIndex = 0;
            const auto& pts = dk2ml::At<GameList<Vec3>>(h, wpOff + sym::Waypoints_m_vPoints.Offset());
            if (pts.m_list && pts.m_elements > 0 && pts.m_elements < 4096) {
                snap.pathPoints.assign(pts.m_list, pts.m_list + pts.m_elements);
            }

            for (const auto& a : allActions) {
                if (a.ownerId == snap.entityId) {
                    snap.actions.push_back(a);
                }
            }

            result.push_back(std::move(snap));
        }
        node = node->next;
    }
    return result;
}

bool FindClientTrooper(uint32_t entityId, TrooperSnapshot& out) {
    auto all = CollectClientTroopers();
    for (auto& t : all) {
        if (t.entityId == entityId) {
            out = std::move(t);
            return true;
        }
    }
    return false;
}

bool GetLiveEditedPath(uint32_t trooperId, std::vector<Vec3>& outPoints) {
    outPoints.clear();
    void* h = FindClientTrooperPtr(trooperId);
    if (!h) return false;
    const int baseWpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    const auto& pts = dk2ml::At<GameList<Vec3>>(h, baseWpOff + sym::Waypoints_m_vPoints.Offset());
    if (pts.m_list && pts.m_elements > 0 && pts.m_elements < 4096) {
        outPoints.assign(pts.m_list, pts.m_list + pts.m_elements);
    }

    // If the user is actively dragging a middle-segment replacement branch (m_pathEditMode == 2),
    // splice m_pathBranch live! Never splice stale m_pathBranch contents when m_pathEditMode != 2.
    const bool isBranchEdit = !sym::Human_Client_m_pathEditMode.Resolved() ||
                              (dk2ml::At<int32_t>(h, sym::Human_Client_m_pathEditMode.Offset()) == 2);
    if (isBranchEdit && sym::Human_Client_m_pathBranch.Resolved() &&
        sym::Human_Client_m_pathEditBranchIndices.Resolved()) {
        const int brWpOff = sym::Human_Client_m_pathBranch.Offset() + sym::Path_m_waypoints.Offset();
        const auto& brPts = dk2ml::At<GameList<Vec3>>(h, brWpOff + sym::Waypoints_m_vPoints.Offset());
        if (brPts.m_list && brPts.m_elements > 0 && brPts.m_elements < 4096) {
            int32_t startIdx = dk2ml::At<int32_t>(h, sym::Human_Client_m_pathEditBranchIndices.Offset());
            int32_t endIdx = dk2ml::At<int32_t>(h, sym::Human_Client_m_pathEditBranchIndices.Offset() + 4);
            if (startIdx >= 0 && static_cast<size_t>(startIdx) <= outPoints.size()) {
                std::vector<Vec3> merged;
                merged.reserve(static_cast<size_t>(startIdx) + static_cast<size_t>(brPts.m_elements) + outPoints.size());
                merged.insert(merged.end(), outPoints.begin(), outPoints.begin() + startIdx);
                merged.insert(merged.end(), brPts.m_list, brPts.m_list + brPts.m_elements);
                if (endIdx > startIdx && static_cast<size_t>(endIdx) < outPoints.size()) {
                    merged.insert(merged.end(), outPoints.begin() + endIdx, outPoints.end());
                }
                outPoints = std::move(merged);
            }
        }
    }
    return true;
}

bool ScreenToMap(float screenX, float screenY, Vec3& outWorld) {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient ||
        !sym::GameClient_ConvertScreenToMapCoords.Resolved()) {
        return false;
    }
    void* client = *sym::g_pGameClient;
    const int32_t* vp = &dk2ml::At<int32_t>(client, sym::GameClient_m_viewport.Offset());
    float glX = screenX;
    float glY = screenY;
    ImVec2 mousePos{}, disp{};
    if (vp[2] > 0 && vp[3] > 0 && sym::GetImGuiMousePos(mousePos, disp) && disp.x > 0.0f && disp.y > 0.0f) {
        // Convert ImGui top-down DisplaySize coords into OpenGL bottom-up viewport coords
        // (exact inverse of WorldToScreen, verified via GameClient::ConvertScreenToMapCoords 0x1401a2c50).
        glX = static_cast<float>(vp[0]) + (screenX / disp.x) * static_cast<float>(vp[2]);
        glY = static_cast<float>(vp[1]) + (1.0f - (screenY / disp.y)) * static_cast<float>(vp[3]);
    }
    sym::GameClient_ConvertScreenToMapCoords(client, &outWorld, glX, glY);
    return std::isfinite(outWorld.x) && std::isfinite(outWorld.y) && std::isfinite(outWorld.z);
}

bool WorldToScreen(const Vec3& world, ImVec2& outScreen) {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient) return false;
    void* client = *sym::g_pGameClient;
    int camOff = sym::GameClient_m_camera.Offset();
    const Mat4& view = dk2ml::At<Mat4>(client, camOff + sym::Camera_m_matView.Offset());
    const Mat4& proj = dk2ml::At<Mat4>(client, camOff + sym::Camera_m_matProjection.Offset());
    const int32_t* vp = &dk2ml::At<int32_t>(client, sym::GameClient_m_viewport.Offset());
    if (vp[2] <= 0 || vp[3] <= 0) return false;

    Vec2 proj2D{};
    if (sym::Math_ProjectToScreen.Resolved()) {
        // Verified native engine call: Math::ProjectToScreen(&out, &world, &m_matProjection, &m_matView, m_viewport)
        // Outputs OpenGL bottom-up viewport coordinates.
        sym::Math_ProjectToScreen(&proj2D, &world, &proj, &view, vp);
        if (!std::isfinite(proj2D.x) || !std::isfinite(proj2D.y)) return false;
    } else {
        float vEye[4], vClip[4];
        MulMat4Vec4RowMajor(view, world.x, world.y, world.z, 1.0f, vEye);
        MulMat4Vec4RowMajor(proj, vEye[0], vEye[1], vEye[2], vEye[3], vClip);
        if (std::fabs(vClip[3]) < 1e-6f || vClip[3] < 0.0f) return false;
        float ndcX = vClip[0] / vClip[3];
        float ndcY = vClip[1] / vClip[3];
        proj2D.x = (ndcX + 1.0f) * 0.5f * static_cast<float>(vp[0] + vp[2]);
        proj2D.y = (ndcY + 1.0f) * 0.5f * static_cast<float>(vp[1] + vp[3]);
    }

    // Convert OpenGL bottom-up viewport coords to ImGui top-down DisplaySize coords
    ImVec2 mousePos{}, disp{};
    if (sym::GetImGuiMousePos(mousePos, disp) && disp.x > 0.0f && disp.y > 0.0f) {
        outScreen.x = ((proj2D.x - static_cast<float>(vp[0])) / static_cast<float>(vp[2])) * disp.x;
        outScreen.y = (1.0f - (proj2D.y - static_cast<float>(vp[1])) / static_cast<float>(vp[3])) * disp.y;
    } else {
        outScreen.x = proj2D.x;
        outScreen.y = static_cast<float>(vp[1] + vp[3]) - proj2D.y;
    }
    return std::isfinite(outScreen.x) && std::isfinite(outScreen.y);
}

uint32_t GetMovementBlockMask() {
    uint32_t m = 0;
    m |= static_cast<uint32_t>(sym::ColWorld.Get());
    m |= static_cast<uint32_t>(sym::ColSolid.Get());
    m |= static_cast<uint32_t>(sym::ColMovementBlock.Get());
    m |= static_cast<uint32_t>(sym::ColInaccessible.Get());
    return m ? m : 0x0807u;
}

bool IsPointClear(const Vec2& p, uint32_t mask) {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient || !sym::Pathfinder_IsPointClear.Resolved()) {
        return true;
    }
    void* pf = sym::GameCommon_m_pPathfinder(*sym::g_pGameClient);
    uint32_t useMask = mask ? mask : GetMovementBlockMask();
    return pf ? sym::Pathfinder_IsPointClear(pf, p, useMask) : true;
}

bool FindClosestClearPoint(const Vec2& p, Vec2& outClear, uint32_t mask) {
    outClear = p;
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient || !sym::Pathfinder_ClosestEmptyCell.Resolved()) {
        return true;
    }
    void* pf = sym::GameCommon_m_pPathfinder(*sym::g_pGameClient);
    uint32_t useMask = mask ? mask : GetMovementBlockMask();
    return pf ? sym::Pathfinder_ClosestEmptyCell(pf, &outClear, p, useMask) : true;
}

bool LineHitsObstacle(const Vec2& a, const Vec2& b, uint32_t mask) {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient || !sym::Pathfinder_LineHitsAny.Resolved()) {
        return false;
    }
    void* pf = sym::GameCommon_m_pPathfinder(*sym::g_pGameClient);
    uint32_t useMask = mask ? mask : GetMovementBlockMask();
    return pf ? sym::Pathfinder_LineHitsAny(pf, a, b, useMask) : false;
}

bool ClearTrooperPath(uint32_t trooperId) {
    void* h = FindClientTrooperPtr(trooperId);
    if (!h || !sym::Human_Client_DeletePathFromIndexOnward.Resolved()) return false;
    if (sym::Human_Client_Net_CanLocalClientControl.Resolved() && !sym::Human_Client_Net_CanLocalClientControl(h)) {
        return false;
    }
    Vec3 origin = sym::Entity_Common_m_origin(h);
    // Door Kickers 2 ground plane is (X, Z) with Y as elevation.
    sym::Human_Client_DeletePathFromIndexOnward(h, 0, origin.x, origin.z, true);
    return true;
}

bool SubmitTrooperPlanWithActions(uint32_t trooperId, const std::vector<Vec3>& points, const std::vector<RawActionWP>& actions) {
    void* h = FindClientTrooperPtr(trooperId);
    if (!h || !sym::Human_Client_NotifyServerOfPathModification.Resolved() ||
        !sym::Waypoints_Resize.Resolved() || !sym::Waypoints_Add.Resolved()) {
        return false;
    }
    if (sym::Human_Client_Net_CanLocalClientControl.Resolved() && !sym::Human_Client_Net_CanLocalClientControl(h)) {
        return false;
    }

    ClearTrooperPath(trooperId);
    if (points.empty()) {
        return true;
    }

    uint8_t* pathPtr = static_cast<uint8_t*>(h) + sym::Human_Client_m_path.Offset();
    void* wps = pathPtr + sym::Path_m_waypoints.Offset();
    const int numPoints = static_cast<int>(points.size());
    if (sym::Path_ReplacePoints.Resolved()) {
        // Native Path::ReplacePoints copies waypoints AND refreshes m_pathEndPoint,
        // m_coarseWaypoints, m_renderObjectDirtyIndex, and m_pathBounds for instant visual redraw.
        sym::Waypoints_Resize(wps, 0);
        dk2ml::At<int32_t>(wps, sym::Waypoints_m_iCurrentIndex.Offset()) = 0;
        sym::Path_ReplacePoints(pathPtr, 0, 0, numPoints, points.data());
        if (sym::Path_m_bPathRedrawUnconfirmed.Resolved()) {
            sym::Path_m_bPathRedrawUnconfirmed(pathPtr) = false;
        }
    } else {
        sym::Waypoints_Resize(wps, 0);
        dk2ml::At<int32_t>(wps, sym::Waypoints_m_iCurrentIndex.Offset()) = 0;
        for (const auto& pt : points) {
            sym::Waypoints_Add(wps, &pt);
        }
    }

    // Verified native ABI: (wps, startIdx=0, numPoints, numActions, actionsArray, insertMid=false)
    std::vector<RawActionWP> ownedActions;
    ownedActions.reserve(actions.size());
    for (const auto& a : actions) {
        RawActionWP copy = a;
        copy.ownerId = trooperId;
        ownedActions.push_back(copy);
    }
    const int numActions = static_cast<int>(ownedActions.size());
    const RawActionWP* actionsPtr = ownedActions.empty() ? nullptr : ownedActions.data();
    if (numActions > 0) {
        MarkServerActionRebuildExempt(trooperId, 450);
    }
    sym::Human_Client_NotifyServerOfPathModification(h, wps, 0, numPoints, numActions, actionsPtr, false);
    return true;
}

bool SubmitTrooperPath(uint32_t trooperId, const std::vector<Vec3>& points, const RawActionWP* firstAction) {
    std::vector<RawActionWP> actions;
    if (firstAction) {
        actions.push_back(*firstAction);
    }
    return SubmitTrooperPlanWithActions(trooperId, points, actions);
}

bool MountServerActionAtWaypoint(uint32_t trooperId, const RawActionWP& action) {
    bool completedImmediately = false;
    return MountAndTriggerServerAction(trooperId, action, completedImmediately) != nullptr;
}

void* MountAndTriggerServerAction(uint32_t trooperId, const RawActionWP& action, bool& outCompletedImmediately) {
    outCompletedImmediately = false;
    if (!IsLocalHost()) return nullptr;
    void* hs = FindServerTrooperPtr(trooperId);
    if (!hs || !sym::Human_Server_OnPlayerRequestedWaypointCreation.Resolved()) return nullptr;
    int mask = static_cast<int>(sym::Human_Server_m_ownerMask(hs));
    // x64 MSVC ABI: pass local copy via pointer (84-byte struct passed by value uses caller-owned copy).
    // Verified via disassembly:
    // - arg4 (isBranch) MUST be false so the action enters Human_Server::m_actionWaypoints (+0x1528),
    //   which Human_Server::Update() actually executes via DoAction().
    // - Set wpIndex = 0 so OnPlayerRequestedWaypointCreation always inserts this immediately-triggered
    //   action at m_actionWaypoints[0] ahead of any pending future waypoints or LookAt actions.
    const Vec3 hsOrigin = sym::Entity_Common_m_origin(hs);
    RawActionWP localCopy = action;
    localCopy.ownerId = trooperId;
    localCopy.flags = 0;
    localCopy.state = 0;
    localCopy.wpIndex = 0;
    localCopy.origin = hsOrigin;

    // For ACTION_THROW_GRENADE (23), Grenade::Update spawns Projectile_Server using:
    //   m_throwOrigin = localCopy.direction (hand height y + 0.9m),
    //   m_target      = localCopy.v1 (landing pos, y >= 0.11m),
    //   m_throwAngle  = localCopy.v2.x (45 deg).
    // Always launch from the trooper's actual current position and enforce valid horizontal range
    // [0.35m, 20.0m] so Ballistics::GetInitialVelocity never divides by zero (even for legacy plans
    // or doorway early-trigger offsets).
    if (localCopy.type == 23) {
        localCopy.targetId = 0;
        localCopy.direction = Vec3{hsOrigin.x, hsOrigin.y + 0.9f, hsOrigin.z};
        if (localCopy.v1.y < 0.05f) localCopy.v1.y = 0.11f;
        float dx = localCopy.v1.x - localCopy.direction.x;
        float dz = localCopy.v1.z - localCopy.direction.z;
        float dist = std::sqrt(dx * dx + dz * dz);
        if (dist < 0.35f) {
            float nx = (dist > 1e-4f) ? (dx / dist) : 1.0f;
            float nz = (dist > 1e-4f) ? (dz / dist) : 0.0f;
            localCopy.v1.x = localCopy.direction.x + nx * 0.35f;
            localCopy.v1.z = localCopy.direction.z + nz * 0.35f;
        } else if (dist > 20.0f) {
            float scale = 20.0f / dist;
            localCopy.v1.x = localCopy.direction.x + dx * scale;
            localCopy.v1.z = localCopy.direction.z + dz * scale;
        }
        if (!(localCopy.v2.x > 5.0f && localCopy.v2.x < 85.0f)) {
            localCopy.v2.x = 45.0f;
        }
    }

    void* created = sym::Human_Server_OnPlayerRequestedWaypointCreation(hs, mask, &localCopy, false, false);
    if (!created) return nullptr;

    // Trigger() sets m_action.flags |= 0x2 (ACTIVE/TRIGGERED). Human_Server::Update() then calls
    // ActionWP_Server::DoAction() each tick until the action finishes and calls ActionWP_Server::Disable(),
    // which sets m_action.flags |= 0x1 (DISABLED/COMPLETED).
    if (sym::ActionWP_Server_Trigger.Resolved()) {
        sym::ActionWP_Server_Trigger(created);
    }

    if (!IsServerActionAlive(created)) {
        outCompletedImmediately = true;
    } else {
        const auto& raw = sym::ActionWP_Server_m_action(created);
        // ONLY bit 0x1 means disabled/completed; bit 0x2 means triggered & waiting for DoAction()!
        if ((raw.flags & 0x1u) != 0) {
            outCompletedImmediately = true;
        }
    }
    return created;
}

bool TriggerGoCode(int32_t goCode) {
    if (sym::g_pGameClient.Resolved() && *sym::g_pGameClient && sym::GameClient_ExecuteGoCode.Resolved()) {
        sym::GameClient_ExecuteGoCode(*sym::g_pGameClient, goCode);
        return true;
    }
    return false;
}

namespace {
bool IsRealActionTypeLocal(int32_t actionType) {
    return actionType > 0 && actionType != 4 && actionType != 5 &&
           actionType != 6 && actionType != 19 && actionType != 50 && actionType != 51;
}

float DistXZ(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x;
    float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

void CollectClientActionsForTrooper(uint32_t trooperId,
                                    std::vector<RawActionWP>& outAllActions,
                                    std::unordered_set<int32_t>& outOccupiedRealWps) {
    outAllActions.clear();
    outOccupiedRealWps.clear();
    if (!sym::ActionWP_Client_typeList.Resolved() || trooperId == 0) return;
    void* potentialPtr = sym::ActionWP_Client_s_potential.Resolved() ? *sym::ActionWP_Client_s_potential : nullptr;
    auto* head = &(*sym::ActionWP_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner && node->owner != potentialPtr) {
            const auto& raw = sym::ActionWP_Client_m_action(node->owner);
            if (raw.ownerId == trooperId && (raw.flags & 0x1u) == 0 && raw.type > 0) {
                outAllActions.push_back(raw);
                if (IsRealActionTypeLocal(raw.type) && raw.wpIndex >= 0) {
                    outOccupiedRealWps.insert(raw.wpIndex);
                }
            }
        }
        node = node->next;
    }
    std::sort(outAllActions.begin(), outAllActions.end(),
              [](const RawActionWP& a, const RawActionWP& b) { return a.wpIndex < b.wpIndex; });
}

bool IsTargetInteractionActionLocal(int32_t actionType) {
    switch (actionType) {
        case 20: // DoorKick
        case 21: // DoorOpen
        case 22: // DoorClose
        case 24: // PlantExplosives
        case 26: // SpyCamera
        case 27: // Crowbar
        case 29: // DynamicHammer
        case 30: // PickLock
        case 33: // TimebombDefuse
        case 35: // BoltCutter
        case 39: // Interact
            return true;
        default:
            return false;
    }
}

Vec3 ComputeClearMicroExtension(const std::vector<Vec3>& path, const Vec3& aimDir, float desiredStep) {
    const Vec3 last = path.back();
    float dirX = 1.0f;
    float dirZ = 0.0f;
    if (path.size() >= 2) {
        const Vec3& prev = path[path.size() - 2];
        float dx = last.x - prev.x;
        float dz = last.z - prev.z;
        float len = std::sqrt(dx * dx + dz * dz);
        if (len > 1e-4f) {
            dirX = dx / len;
            dirZ = dz / len;
        }
    } else {
        float len = std::sqrt(aimDir.x * aimDir.x + aimDir.z * aimDir.z);
        if (len > 1e-4f) {
            dirX = aimDir.x / len;
            dirZ = aimDir.z / len;
        }
    }

    static constexpr float kAnglesRad[] = {
        0.0f, 0.785398f, -0.785398f, 1.570796f, -1.570796f, 2.356194f, -2.356194f, 3.141593f
    };
    const float primaryStep = std::clamp(desiredStep, 0.04f, 0.22f);
    const float secondaryStep = std::max(0.04f, primaryStep * 0.8f);
    const float stepDists[2] = {primaryStep, secondaryStep};
    const Vec2 last2{last.x, last.z};

    for (float step : stepDists) {
        for (float ang : kAnglesRad) {
            float ca = std::cos(ang);
            float sa = std::sin(ang);
            float rx = dirX * ca - dirZ * sa;
            float rz = dirX * sa + dirZ * ca;
            Vec2 cand{last.x + rx * step, last.z + rz * step};
            if (IsPointClear(cand) && !LineHitsObstacle(last2, cand)) {
                return Vec3{cand.x, last.y, cand.y};
            }
        }
    }

    Vec2 fallback{last.x + dirX * primaryStep, last.z + dirZ * primaryStep};
    Vec2 snapped = fallback;
    if (FindClosestClearPoint(fallback, snapped) &&
        !LineHitsObstacle(last2, snapped)) {
        return Vec3{snapped.x, last.y, snapped.y};
    }
    return Vec3{last.x + dirX * secondaryStep, last.y, last.z + dirZ * secondaryStep};
}

struct CameraZoomBaseline {
    bool valid = false;
    float origMinY = 0.0f;
    float origMinHeight = 0.0f;
    float origNearPlane = 0.0f;
};
CameraZoomBaseline g_camZoomBaseline{};
bool g_activeExtendedZoomEnabled = true;
float g_activeMaxZoomFactor = 3.0f;
float g_lastActionNodeZoomScale = 1.0f;

// Mid-game safe path/action submission: when gameTimeMs > 0 && currentWpIndex > 0,
// slices the path from [origin, fullPath[curIdx..end]] and shifts surviving actions' wpIndex
// so troopers never rubber-band back to spawn!
bool SubmitTrooperPlanSafeMidGame(uint32_t trooperId,
                                  const std::vector<Vec3>& fullPath,
                                  const std::vector<RawActionWP>& fullActions,
                                  int32_t* inOutTargetWpIdx = nullptr) {
    if (GetGameTimeMs() <= 0) {
        return SubmitTrooperPlanWithActions(trooperId, fullPath, fullActions);
    }
    void* h = FindClientTrooperPtr(trooperId);
    if (!h) return false;
    const int wpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    const int32_t curIdx = dk2ml::At<int32_t>(h, wpOff + sym::Waypoints_m_iCurrentIndex.Offset());
    if (curIdx <= 0 || curIdx >= static_cast<int32_t>(fullPath.size())) {
        return SubmitTrooperPlanWithActions(trooperId, fullPath, fullActions);
    }
    if (inOutTargetWpIdx && *inOutTargetWpIdx >= 0 && *inOutTargetWpIdx < curIdx) {
        return false;
    }

    std::vector<Vec3> slicedPath;
    slicedPath.reserve(fullPath.size() - static_cast<size_t>(curIdx) + 1);
    slicedPath.push_back(sym::Entity_Common_m_origin(h));
    for (size_t i = static_cast<size_t>(curIdx); i < fullPath.size(); ++i) {
        slicedPath.push_back(fullPath[i]);
    }
    std::vector<RawActionWP> slicedActions;
    slicedActions.reserve(fullActions.size());
    for (auto a : fullActions) {
        if (a.wpIndex < curIdx) continue;
        a.wpIndex = a.wpIndex - curIdx + 1;
        slicedActions.push_back(a);
    }
    if (!SubmitTrooperPlanWithActions(trooperId, slicedPath, slicedActions)) {
        return false;
    }
    if (inOutTargetWpIdx && *inOutTargetWpIdx >= curIdx) {
        *inOutTargetWpIdx = *inOutTargetWpIdx - curIdx + 1;
    }
    return true;
}

int32_t ComputeClusterTailWp(const std::vector<RawActionWP>& allActions,
                             const Vec3* pts, int32_t count, int32_t startWp) {
    int32_t tailWp = std::clamp(startWp, -1, count - 1);
    if (tailWp < 0 || !pts || count <= 0) return tailWp;
    for (const auto& a : allActions) {
        if (!IsRealActionTypeLocal(a.type) || a.wpIndex <= tailWp) continue;
        const int32_t clampedIdx = std::min(a.wpIndex, count - 1);
        const int32_t wpDiff = a.wpIndex - tailWp;
        const float d = DistXZ(pts[clampedIdx], pts[tailWp]);
        if (wpDiff <= 6 || (d <= 0.65f && wpDiff <= 20)) {
            tailWp = clampedIdx;
        } else {
            break;
        }
    }
    return tailWp;
}

void UpdateActionNodeZoomScaling(float targetScale) {
    g_lastActionNodeZoomScale = targetScale;
    if (!sym::ActionWP_Client_typeList.Resolved() ||
        !sym::Entity_Common_m_scale.Resolved()) {
        return;
    }
    const bool canRebuildCollision =
        sym::Entity_Common_SetTransform.Resolved() &&
        sym::Entity_Common_m_left.Resolved() &&
        sym::Entity_Common_m_up.Resolved() &&
        sym::Entity_Common_m_forward.Resolved();
    const bool canScaleVisual =
        sym::Entity_Client_m_pRenderObject2D.Resolved() &&
        sym::RenderObject2D_scale.Resolved() &&
        sym::RenderObject2D_bNeedsUpdate.Resolved();
    if (!canRebuildCollision && !canScaleVisual) return;

    void* potentialPtr = sym::ActionWP_Client_s_potential.Resolved() ? *sym::ActionWP_Client_s_potential : nullptr;
    auto* head = &(*sym::ActionWP_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        void* awp = node->owner;
        if (awp && awp != potentialPtr) {
            const auto& raw = sym::ActionWP_Client_m_action(awp);
            if (raw.ownerId != 0 && (raw.flags & 0x1u) == 0 && raw.type > 0) {
                if (canRebuildCollision) {
                    const float curScale = sym::Entity_Common_m_scale(awp);
                    const float eps = (targetScale >= 0.999f) ? 0.002f : 0.003f;
                    if (std::fabs(curScale - targetScale) > eps) {
                        const Vec3 origin = sym::Entity_Common_m_origin(awp);
                        const Vec3 left = sym::Entity_Common_m_left(awp);
                        const Vec3 up = sym::Entity_Common_m_up(awp);
                        const Vec3 fwd = sym::Entity_Common_m_forward(awp);
                        const float lLen = left.x * left.x + left.y * left.y + left.z * left.z;
                        const float uLen = up.x * up.x + up.y * up.y + up.z * up.z;
                        const float fLen = fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z;
                        float rot[9] = {
                            1.0f, 0.0f, 0.0f,
                            0.0f, 1.0f, 0.0f,
                            0.0f, 0.0f, 1.0f
                        };
                        if (lLen > 0.25f && uLen > 0.25f && fLen > 0.25f) {
                            rot[0] = left.x; rot[1] = up.x; rot[2] = fwd.x;
                            rot[3] = left.y; rot[4] = up.y; rot[5] = fwd.y;
                            rot[6] = left.z; rot[7] = up.z; rot[8] = fwd.z;
                        }
                        sym::Entity_Common_SetTransform(awp, &origin, rot, targetScale);
                    }
                }
                if (canScaleVisual) {
                    void* ro2d = sym::Entity_Client_m_pRenderObject2D(awp);
                    if (ro2d) {
                        Vec2& roScale = sym::RenderObject2D_scale(ro2d);
                        if (std::fabs(roScale.x - targetScale) > 0.002f ||
                            std::fabs(roScale.y - targetScale) > 0.002f) {
                            roScale = Vec2{targetScale, targetScale};
                            sym::RenderObject2D_bNeedsUpdate(ro2d) = true;
                        }
                    }
                }
            }
        }
        node = node->next;
    }
}
} // namespace

float GetSequentialActionMinSpacing() {
    constexpr float kVanillaMinSpacing = 0.16f;
    if (!g_activeExtendedZoomEnabled || g_activeMaxZoomFactor <= 1.01f) {
        return kVanillaMinSpacing;
    }
    // Match zoom-scaled ActionWP icon diameter (~0.40m / maxZoom) so nodes stay ultra-tight at 1x
    // (~0.107m at 3x, ~0.065m at 5x) and cleanly separate into independently clickable icons at max zoom!
    return std::clamp(0.32f / g_activeMaxZoomFactor, 0.065f, kVanillaMinSpacing);
}

float GetCurrentActionNodeZoomScale() {
    return g_lastActionNodeZoomScale;
}

bool FindNextFreeSequentialWaypoint(uint32_t trooperId, int32_t afterWpIndex,
                                    int32_t& outWpIndex, Vec3& outPos) {
    outWpIndex = -1;
    outPos = Vec3{};
    void* h = FindClientTrooperPtr(trooperId);
    if (!h) return false;

    const int wpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    const auto& pts = dk2ml::At<GameList<Vec3>>(h, wpOff + sym::Waypoints_m_vPoints.Offset());
    if (!pts.m_list || pts.m_elements <= 0 || pts.m_elements >= 4096) return false;

    std::vector<RawActionWP> allActions;
    std::unordered_set<int32_t> occupied;
    CollectClientActionsForTrooper(trooperId, allActions, occupied);

    const int32_t count = pts.m_elements;
    const int32_t tailWp = ComputeClusterTailWp(allActions, pts.m_list, count, afterWpIndex);
    const Vec3 refPos = (tailWp >= 0) ? pts.m_list[tailWp] : sym::Entity_Common_m_origin(h);
    const float minSp = GetSequentialActionMinSpacing();
    const float maxTightSp = std::max(minSp * 1.55f, minSp + 0.04f);

    // If the immediate next waypoint is unoccupied and already within our tight spacing band,
    // use it directly without rebuilding the path; if the segment is wider than maxTightSp,
    // return false so CreateNativeSequentialAction inserts an exact minSp waypoint along it!
    int32_t firstFree = -1;
    for (int32_t idx = tailWp + 1; idx < count; ++idx) {
        if (occupied.count(idx) != 0) continue;
        if (firstFree < 0) firstFree = idx;
        const float d = DistXZ(pts.m_list[idx], refPos);
        if (d >= minSp * 0.75f) {
            if (d <= maxTightSp) {
                outWpIndex = idx;
                outPos = pts.m_list[idx];
                return true;
            }
            // Existing path points are too sparse here -> let CreateNativeSequentialAction subdivide at minSp!
            return false;
        }
        if (idx >= firstFree + 4) break;
    }
    if (firstFree >= 0 && DistXZ(pts.m_list[firstFree], refPos) <= maxTightSp) {
        outWpIndex = firstFree;
        outPos = pts.m_list[firstFree];
        return true;
    }
    return false;
}

bool CreateNativeSequentialAction(uint32_t trooperId, int32_t afterWpIndex,
                                  int32_t actionType, int32_t invItem, uint32_t targetId,
                                  int32_t* outAssignedWpIndex,
                                  int32_t goCode) {
    if (outAssignedWpIndex) *outAssignedWpIndex = -1;
    if (trooperId == 0 || actionType <= 0) return false;
    if (!sym::ActionWP_Client_s_potential.Resolved() ||
        !sym::ActionWP_Client_OnChangeAction.Resolved() ||
        !sym::ActionWP_Client_RequestActionWaypointCreation.Resolved()) {
        return false;
    }
    void* pot = *sym::ActionWP_Client_s_potential;
    void* h = FindClientTrooperPtr(trooperId);
    if (!pot || !h) return false;
    if (sym::Human_Client_Net_CanLocalClientControl.Resolved() &&
        !sym::Human_Client_Net_CanLocalClientControl(h)) {
        return false;
    }

    const int wpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    const auto& pts = dk2ml::At<GameList<Vec3>>(h, wpOff + sym::Waypoints_m_vPoints.Offset());
    std::vector<Vec3> path;
    if (pts.m_list && pts.m_elements > 0 && pts.m_elements < 4096) {
        path.assign(pts.m_list, pts.m_list + pts.m_elements);
    }
    if (path.empty()) return false;

    std::vector<RawActionWP> allActions;
    std::unordered_set<int32_t> occupied;
    CollectClientActionsForTrooper(trooperId, allActions, occupied);

    int32_t targetWpIdx = -1;
    Vec3 targetPos{};
    if (afterWpIndex >= 0 && afterWpIndex < static_cast<int32_t>(path.size()) &&
        occupied.count(afterWpIndex) == 0) {
        // Requested waypoint itself is unoccupied -> place directly there!
        targetWpIdx = afterWpIndex;
        targetPos = path[static_cast<size_t>(afterWpIndex)];
    } else if (!FindNextFreeSequentialWaypoint(trooperId, afterWpIndex, targetWpIdx, targetPos)) {
        const float minSp = GetSequentialActionMinSpacing();
        const int32_t tailWp = ComputeClusterTailWp(
            allActions, path.data(), static_cast<int32_t>(path.size()), afterWpIndex);

        bool insertedMidPath = false;
        if (tailWp >= 0 && tailWp + 1 < static_cast<int32_t>(path.size()) && path.size() < 4090) {
            // Subdivide segment [tailWp -> tailWp + 1] at exact zoom-proportional minSp
            // so sequential actions stay tightly clustered right on the same spot!
            const Vec3 p0 = path[static_cast<size_t>(tailWp)];
            const Vec3 p1 = path[static_cast<size_t>(tailWp + 1)];
            const float segLen = DistXZ(p0, p1);
            if (segLen > minSp * 1.1f) {
                const float t = std::clamp(minSp / segLen, 0.05f, 0.90f);
                const Vec3 insPt{
                    p0.x + (p1.x - p0.x) * t,
                    p0.y + (p1.y - p0.y) * t,
                    p0.z + (p1.z - p0.z) * t
                };
                path.insert(path.begin() + tailWp + 1, insPt);
                for (auto& a : allActions) {
                    if (a.wpIndex > tailWp) ++a.wpIndex;
                }
                targetWpIdx = tailWp + 1;
                targetPos = insPt;
                insertedMidPath = true;
            }
        }
        if (!insertedMidPath) {
            // At path end (or tightly packed segment) -> append one clear minSp micro-step
            Vec3 extPt = ComputeClearMicroExtension(path, sym::Human_Client_m_aimDirection(h), minSp);
            path.push_back(extPt);
            targetWpIdx = static_cast<int32_t>(path.size()) - 1;
            targetPos = extPt;
        }
        if (!SubmitTrooperPlanSafeMidGame(trooperId, path, allActions, &targetWpIdx)) {
            return false;
        }
    }

    // Configure ActionWP_Client::s_potential so OnChangeAction sees a fresh change (r15b = 1)
    // and RequestActionWaypointCreation sends native Entity Event 0x22.
    RawActionWP& potAct = sym::ActionWP_Client_m_action(pot);
    potAct = RawActionWP{};
    potAct.ownerId = trooperId;
    potAct.wpIndex = targetWpIdx;
    potAct.origin = targetPos;
    sym::Entity_Common_m_origin(pot) = targetPos;

    sym::ActionWP_Client_OnChangeAction(pot, actionType, invItem, targetId);
    if (actionType == 7 /* ACTION_WAIT_FOR_GOCODE */) {
        if (goCode > 0) potAct.gocode = goCode;
        else if (potAct.gocode == 0) potAct.gocode = 1; // GoCode A
    }
    sym::ActionWP_Client_RequestActionWaypointCreation(pot);

    if (outAssignedWpIndex) *outAssignedWpIndex = targetWpIdx;
    if (g_api) {
        char buf[224];
        std::snprintf(buf, sizeof(buf),
                      "[TPS] Created native sequential ActionWP: trooper=%u afterWp=%d -> wp=%d type=%d inv=%d tgt=%u minSp=%.3f",
                      trooperId, afterWpIndex, targetWpIdx, actionType, invItem, targetId,
                      GetSequentialActionMinSpacing());
        g_api->Log(buf);
    }
    return true;
}

bool ModifyNativeActionInPlace(uint32_t trooperId, int32_t wpIndex, int32_t oldActionType,
                               int32_t newActionType, int32_t invItem,
                               uint32_t overrideTargetId) {
    if (trooperId == 0 || newActionType <= 0 ||
        !IsTrooperLocalControlled(trooperId) ||
        !sym::ActionWP_Client_typeList.Resolved() ||
        !sym::ActionWP_Client_OnChangeAction.Resolved()) {
        return false;
    }
    void* potentialPtr = sym::ActionWP_Client_s_potential.Resolved() ? *sym::ActionWP_Client_s_potential : nullptr;
    auto* head = &(*sym::ActionWP_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner && node->owner != potentialPtr) {
            auto& raw = sym::ActionWP_Client_m_action(node->owner);
            if (raw.ownerId == trooperId && (raw.flags & 0x1u) == 0 && raw.wpIndex == wpIndex &&
                (oldActionType <= 0 || raw.type == oldActionType)) {
                uint32_t targetId = overrideTargetId;
                if (targetId == 0 && raw.targetId != 0 && IsTargetInteractionActionLocal(newActionType)) {
                    targetId = raw.targetId;
                }
                sym::ActionWP_Client_OnChangeAction(node->owner, newActionType, invItem, targetId);
                if (newActionType == 7 /* ACTION_WAIT_FOR_GOCODE */ && raw.gocode == 0) {
                    raw.gocode = 1;
                }
                if (g_api) {
                    char buf[208];
                    std::snprintf(buf, sizeof(buf),
                                  "[TPS] Modified native ActionWP in-place: trooper=%u wp=%d %d->%d inv=%d tgt=%u",
                                  trooperId, wpIndex, oldActionType, newActionType, invItem, targetId);
                    g_api->Log(buf);
                }
                return true;
            }
        }
        node = node->next;
    }
    return false;
}

bool SwapNativeActionOrder(uint32_t trooperId, int32_t wpA, int32_t typeA,
                           int32_t wpB, int32_t typeB) {
    if (trooperId == 0 || wpA == wpB) return false;
    void* h = FindClientTrooperPtr(trooperId);
    if (!h) return false;
    if (sym::Human_Client_Net_CanLocalClientControl.Resolved() &&
        !sym::Human_Client_Net_CanLocalClientControl(h)) {
        return false;
    }

    const int wpOff = sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    const int32_t curIdx = dk2ml::At<int32_t>(h, wpOff + sym::Waypoints_m_iCurrentIndex.Offset());
    if (GetGameTimeMs() > 0 && curIdx > 0 && (wpA < curIdx || wpB < curIdx)) {
        return false;
    }
    const auto& pts = dk2ml::At<GameList<Vec3>>(h, wpOff + sym::Waypoints_m_vPoints.Offset());
    if (!pts.m_list || pts.m_elements <= 0 || pts.m_elements >= 4096) return false;
    std::vector<Vec3> path(pts.m_list, pts.m_list + pts.m_elements);

    std::vector<RawActionWP> allActions;
    std::unordered_set<int32_t> occupied;
    CollectClientActionsForTrooper(trooperId, allActions, occupied);

    int idxA = -1;
    int idxB = -1;
    for (int i = 0; i < static_cast<int>(allActions.size()); ++i) {
        if (idxA < 0 && allActions[static_cast<size_t>(i)].wpIndex == wpA &&
            (typeA <= 0 || allActions[static_cast<size_t>(i)].type == typeA)) {
            idxA = i;
        } else if (idxB < 0 && allActions[static_cast<size_t>(i)].wpIndex == wpB &&
                   (typeB <= 0 || allActions[static_cast<size_t>(i)].type == typeB)) {
            idxB = i;
        }
    }
    if (idxA < 0 || idxB < 0) return false;

    auto& a = allActions[static_cast<size_t>(idxA)];
    auto& b = allActions[static_cast<size_t>(idxB)];
    std::swap(a.wpIndex, b.wpIndex);
    std::swap(a.origin, b.origin);
    if (a.type == 23) {
        a.direction = Vec3{a.origin.x, a.origin.y + 0.9f, a.origin.z};
    }
    if (b.type == 23) {
        b.direction = Vec3{b.origin.x, b.origin.y + 0.9f, b.origin.z};
    }
    std::sort(allActions.begin(), allActions.end(),
              [](const RawActionWP& x, const RawActionWP& y) { return x.wpIndex < y.wpIndex; });
    return SubmitTrooperPlanSafeMidGame(trooperId, path, allActions);
}

bool DeleteNativeAction(uint32_t trooperId, int32_t wpIndex, int32_t actionType) {
    if (trooperId == 0 || !IsTrooperLocalControlled(trooperId) ||
        !sym::ActionWP_Client_typeList.Resolved() ||
        !sym::ActionWP_Client_OnDelete.Resolved()) {
        return false;
    }
    void* potentialPtr = sym::ActionWP_Client_s_potential.Resolved() ? *sym::ActionWP_Client_s_potential : nullptr;
    auto* head = &(*sym::ActionWP_Client_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner && node->owner != potentialPtr) {
            const auto& raw = sym::ActionWP_Client_m_action(node->owner);
            if (raw.ownerId == trooperId && (raw.flags & 0x1u) == 0 && raw.wpIndex == wpIndex &&
                (actionType <= 0 || raw.type == actionType)) {
                sym::ActionWP_Client_OnDelete(node->owner);
                return true;
            }
        }
        node = node->next;
    }
    return false;
}

std::vector<TrooperEquipmentSlot> GetTrooperThrowableSlots(uint32_t trooperId) {
    std::vector<TrooperEquipmentSlot> out;
    void* h = FindClientTrooperPtr(trooperId);
    const uint32_t eqStride = sym::Equipment_Client_size.Get();
    if (!h || eqStride < 16) return out;
    const uint8_t* invBase = static_cast<const uint8_t*>(h) + sym::Human_Client_m_inventory.Offset();
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        const uint8_t* eqPtr = invBase + static_cast<size_t>(slot) * eqStride;
        void* tmpl = dk2ml::At<void*>(eqPtr, sym::Equipment_Client_pItem.Offset());
        int32_t qty = dk2ml::At<int32_t>(eqPtr, sym::Equipment_Client_quantity.Offset());
        if (!tmpl || qty <= 0) continue;
        int strOff = sym::Equipment_Template_name.Offset() + sym::HashedString_m_pString.Offset();
        const char* eqName = dk2ml::At<const char*>(tmpl, strOff);
        std::string rawName = ReadCStringSafe(eqName, 64);
        if (rawName.empty()) continue;
        std::string lower = rawName;
        for (char& c : lower) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        int32_t actType = 0;
        // Check launchers / rockets BEFORE generic "grenade" so "GrenadeLauncher" maps to 15, not 23!
        if (lower.find("at4") != std::string::npos || lower.find("rpg") != std::string::npos ||
            lower.find("law") != std::string::npos || lower.find("rocket") != std::string::npos) {
            actType = 16;
        } else if (lower.find("m320") != std::string::npos || lower.find("m203") != std::string::npos ||
                   lower.find("gl_") != std::string::npos || lower.find("launcher") != std::string::npos) {
            actType = 15;
        } else if (lower.find("flash") != std::string::npos || lower.find("bang") != std::string::npos ||
                   lower.find("grenade") != std::string::npos || lower.find("frag") != std::string::npos ||
                   lower.find("smoke") != std::string::npos || lower.find("stinger") != std::string::npos ||
                   lower.find("molotov") != std::string::npos || lower.find("m67") != std::string::npos ||
                   lower.find("m84") != std::string::npos) {
            actType = 23;
        }
        if (actType != 0) {
            out.push_back(TrooperEquipmentSlot{slot, actType, rawName});
        }
    }
    return out;
}

void ApplyExtendedCameraZoom(bool enabled, float maxZoomInFactor, bool resetBaseline) {
    if (resetBaseline) {
        g_camZoomBaseline = CameraZoomBaseline{};
        g_lastActionNodeZoomScale = 1.0f;
        return;
    }
    const float factor = std::clamp(maxZoomInFactor, 1.0f, 5.0f);
    g_activeExtendedZoomEnabled = enabled;
    g_activeMaxZoomFactor = factor;

    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient ||
        !sym::Camera_m_bounds.Resolved() || !sym::Camera_m_minHeight.Resolved() ||
        !sym::Camera_m_nearPlane.Resolved() || !sym::Camera_m_farPlane.Resolved() ||
        !sym::Camera_m_fov.Resolved() || !sym::Camera_m_aspectRatio.Resolved()) {
        return;
    }
    void* client = *sym::g_pGameClient;
    uint8_t* cam = static_cast<uint8_t*>(client) + sym::GameClient_m_camera.Offset();

    Vec3& boundsMin = sym::Camera_m_bounds(cam);
    const float curMinHeight = sym::Camera_m_minHeight(cam);
    const float curNear = sym::Camera_m_nearPlane(cam);
    const float curFar = sym::Camera_m_farPlane(cam);
    const float curFov = sym::Camera_m_fov(cam);
    const float curAspect = sym::Camera_m_aspectRatio(cam);
    const float curCamY = sym::Camera_m_actualPos.Resolved() ? sym::Camera_m_actualPos(cam).y : 0.0f;

    // Never modify Camera::m_minHeight! Binary disassembly of Camera::CollideWithBounds (0x1401c0610)
    // and Camera::Update (0x1401c1139) proves zoom-in clamping uses ONLY Camera::m_bounds[0].y,
    // while Camera::m_minHeight is used by GameRenderer::GetPathUIScale to compute t = 0 at vanilla
    // max zoom-in. Keeping m_minHeight untouched guarantees t == 0 for all camY <= origMinY and also
    // lets us detect genuine map/setting changes automatically.
    if (g_camZoomBaseline.valid && curMinHeight > 5.0f &&
        std::fabs(curMinHeight - g_camZoomBaseline.origMinHeight) > 0.5f) {
        g_camZoomBaseline.valid = false;
    }

    if (!g_camZoomBaseline.valid) {
        if (curMinHeight > 5.0f && boundsMin.y >= curMinHeight - 0.5f &&
            curNear > 1.0f && curFar > curNear && curFov > 1.0f && curAspect > 0.1f) {
            g_camZoomBaseline.valid = true;
            g_camZoomBaseline.origMinY = boundsMin.y;
            g_camZoomBaseline.origMinHeight = curMinHeight;
            g_camZoomBaseline.origNearPlane = curNear;
        } else {
            return;
        }
    }

    float targetMinY = g_camZoomBaseline.origMinY;
    float targetNear = g_camZoomBaseline.origNearPlane;

    if (enabled && factor > 1.01f) {
        targetMinY = std::max(2.5f, g_camZoomBaseline.origMinY / factor);
        const float safeCamY = (curCamY > 0.5f) ? std::min(targetMinY, curCamY) : targetMinY;
        targetNear = std::max(0.5f, std::min(g_camZoomBaseline.origNearPlane, safeCamY * 0.45f));
    } else if (curCamY > 0.5f && curCamY < g_camZoomBaseline.origMinY) {
        // User disabled extended zoom while still zoomed below vanilla min height:
        // keep nearPlane strictly below curCamY so the map never near-clips to black.
        targetNear = std::max(0.5f, std::min(g_camZoomBaseline.origNearPlane, curCamY * 0.45f));
    }

    if (curCamY > 0.5f && curCamY < targetMinY && sym::Camera_m_pos.Resolved()) {
        Vec3& desiredPos = sym::Camera_m_pos(cam);
        if (desiredPos.y < targetMinY) {
            desiredPos.y = targetMinY;
        }
    }

    if (std::fabs(boundsMin.y - targetMinY) > 0.01f) {
        boundsMin.y = targetMinY;
    }
    if (std::fabs(curNear - targetNear) > 0.05f && sym::Camera_SetProjectionPerspective.Resolved() &&
        curAspect > 0.1f && curFov > 1.0f && curFar > targetNear + 1.0f) {
        sym::Camera_SetProjectionPerspective(cam, curAspect, 1.0f, curFov, targetNear, curFar);
    }

    // v1.2.3: Whenever camera is zoomed closer than vanilla origMinY, scale every placed
    // ActionWP_Client's CollisionWorld hitbox (via Entity_Common::SetTransform) proportionally
    // to (curCamY / origMinY). Paired with exact-frame Post_GameRendererGetPathUIScale (and
    // untouched Camera::m_minHeight), both the visual icon diameter and clickable radius stay
    // strictly constant at their vanilla max-zoom screen pixel size all the way down to 5x!
    float nodeScale = 1.0f;
    if (curCamY > 0.5f && g_camZoomBaseline.origMinY > 5.0f && curCamY < g_camZoomBaseline.origMinY) {
        nodeScale = std::clamp(curCamY / g_camZoomBaseline.origMinY, 0.10f, 1.0f);
    }
    UpdateActionNodeZoomScaling(nodeScale);
}

bool SendClientModFrame(const std::string& frame) {
    if (frame.empty() || !sym::g_pGameClient.Resolved() || !*sym::g_pGameClient ||
        !sym::GameClient_Net_AddNetworkCommand.Resolved() || !sym::BitPacker_WriteBytes.Resolved()) {
        return false;
    }
    void* bp = sym::GameClient_Net_AddNetworkCommand(
        *sym::g_pGameClient,
        true,
        static_cast<int>(sym::CmdChatMsg.Get()),
        static_cast<int>(sym::NetMaskAll.Get()),
        nullptr,
        0);
    if (!bp) return false;
    sym::BitPacker_WriteBytes(bp, frame.c_str(), static_cast<int>(frame.size() + 1));
    return true;
}

bool RelayServerModFrame(void* gameServer, uint32_t senderClientIndex, uint32_t targetMask, const std::string& frame) {
    if (!gameServer || targetMask == 0 || frame.empty() ||
        !sym::GameServer_Net_AddNetworkCommand.Resolved() ||
        !sym::BitPacker_WriteBits.Resolved() || !sym::BitPacker_WriteBytes.Resolved()) {
        return false;
    }
    void* bp = sym::GameServer_Net_AddNetworkCommand(
        gameServer,
        true,
        static_cast<int>(sym::ScmdChatMsg.Get()),
        static_cast<int>(targetMask),
        nullptr,
        0);
    if (!bp) return false;
    // Matches vanilla SCMD_CHAT_MSG wire format: 8-bit sender client index + null-terminated bytes
    sym::BitPacker_WriteBits(bp, static_cast<int>(senderClientIndex & 0xFFu), 8);
    sym::BitPacker_WriteBytes(bp, frame.c_str(), static_cast<int>(frame.size() + 1));
    return true;
}

bool GetServerTrooperCurrentWpIndex(uint32_t trooperId, int32_t& outIndex, Vec3* outPos) {
    void* hs = FindServerTrooperPtr(trooperId);
    if (!hs) return false;
    int wpOff = sym::Human_Server_m_waypoints.Offset();
    outIndex = dk2ml::At<int32_t>(hs, wpOff + sym::Waypoints_m_iCurrentIndex.Offset());
    if (outPos) {
        *outPos = sym::Entity_Common_m_origin(hs);
    }
    return true;
}

bool FindPendingServerActionAtWaypoint(uint32_t trooperId, int32_t wpIndex, const Vec3& origin,
                                       int32_t& outExistingWpIdx, Vec3& outExistingAnchor) {
    if (!sym::ActionWP_Server_typeList.Resolved()) return false;
    auto* head = &(*sym::ActionWP_Server_typeList);
    auto* node = head->next;
    int guard = 0;
    while (node && node != head && ++guard < kMaxEntityListWalk) {
        if (node->owner) {
            bool triggered = sym::ActionWP_Server_m_alreadyTriggered(node->owner);
            const auto& raw = sym::ActionWP_Server_m_action(node->owner);
            const bool isRealAction = raw.type > 0 && raw.type != 4 && raw.type != 5 &&
                                      raw.type != 6 && raw.type != 19 && raw.type != 50 && raw.type != 51;
            if (!triggered && raw.ownerId == trooperId && isRealAction) {
                bool sameNode = false;
                if (wpIndex >= 0 && raw.wpIndex >= 0) {
                    sameNode = (raw.wpIndex == wpIndex);
                } else {
                    float dx = raw.origin.x - origin.x;
                    float dz = raw.origin.z - origin.z;
                    sameNode = (dx * dx + dz * dz) <= (0.25f * 0.25f);
                }
                if (sameNode) {
                    outExistingWpIdx = raw.wpIndex;
                    outExistingAnchor = raw.origin;
                    return true;
                }
            }
        }
        node = node->next;
    }
    return false;
}

namespace {
using BridgeClock = std::chrono::steady_clock;
std::unordered_map<uint32_t, BridgeClock::time_point> g_rebuildExemptUntil;
int32_t g_lastScannedTextureCount = -1;
std::unordered_map<int32_t, GameIconInfo> g_actionIconCache;

bool LookupTextureHandle(uint32_t texHandle, GameIconInfo& out) {
    out = GameIconInfo{};
    if (texHandle == 0 || !sym::g_textureManager.Resolved() || !*sym::g_textureManager ||
        !sym::TextureManagerImpl_m_pTextures.Resolved() || !sym::TextureManagerImpl_m_numTextures.Resolved() ||
        !sym::Texture_id.Resolved() || !sym::Texture_size.Resolved()) {
        return false;
    }
    void* tm = *sym::g_textureManager;
    uint8_t* arr = sym::TextureManagerImpl_m_pTextures(tm);
    int32_t num = sym::TextureManagerImpl_m_numTextures(tm);
    size_t stride = static_cast<size_t>(sym::Texture_size.Get());
    if (!arr || num <= 0 || stride == 0 || texHandle >= static_cast<uint32_t>(num)) {
        return false;
    }
    uint8_t* texPtr = arr + static_cast<size_t>(texHandle) * stride;
    uint32_t glId = sym::Texture_id(texPtr);
    if (glId == 0) return false;

    out.texId = reinterpret_cast<void*>(static_cast<uintptr_t>(glId));
    if (sym::Texture_bAtlassed.Resolved() && sym::Texture_atlasCoordsMin.Resolved() &&
        sym::Texture_atlasCoordsMax.Resolved() && sym::Texture_bAtlassed(texPtr)) {
        Vec2 uvMin = sym::Texture_atlasCoordsMin(texPtr);
        Vec2 uvMax = sym::Texture_atlasCoordsMax(texPtr);
        out.uv0 = ImVec2{uvMin.x, uvMin.y};
        out.uv1 = ImVec2{uvMax.x, uvMax.y};
    } else {
        out.uv0 = ImVec2{0.0f, 0.0f};
        out.uv1 = ImVec2{1.0f, 1.0f};
    }
    out.valid = true;
    return true;
}

std::string ToLowerAscii(const std::string& s) {
    std::string r = s;
    for (char& c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        else if (c == '\\') c = '/';
    }
    return r;
}

const char* ActionIconFilePattern(int32_t actionType) {
    switch (actionType) {
        case 1: return "waypoints/reload";
        case 2: return "waypoints/switch";
        case 3: return "concealed_covert";
        case 8: return "waypoints/sprint";
        case 9: return "waypoints/crouch_toggle";
        case 10: return "waypoints/go_silent";
        case 11: return "waypoints/always_wait";
        case 12: return "waypoints/speed_sync";
        case 13:
        case 14: return "waypoints/jump";
        case 20: return "waypoints/door_kick";
        case 21: return "waypoints/door_open";
        case 22: return "waypoints/door_close";
        case 23: return "waypoints/flash";
        case 24: return "waypoints/breach";
        case 26: return "waypoints/spycam";
        case 27: return "waypoints/crowbar";
        case 29: return "waypoints/hammer";
        case 30: return "waypoints/lockpick";
        case 33: return "waypoints/defuse";
        case 35: return "waypoints/boltcutter";
        case 39: return "waypoints/interact";
        default: return nullptr;
    }
}

void EnsureActionIconCacheBuilt() {
    if (!sym::g_textureManager.Resolved() || !*sym::g_textureManager ||
        !sym::TextureManagerImpl_m_pTextures.Resolved() || !sym::TextureManagerImpl_m_numTextures.Resolved() ||
        !sym::Texture_fileName.Resolved() || !sym::Texture_size.Resolved()) {
        return;
    }
    void* tm = *sym::g_textureManager;
    uint8_t* arr = sym::TextureManagerImpl_m_pTextures(tm);
    int32_t num = sym::TextureManagerImpl_m_numTextures(tm);
    size_t stride = static_cast<size_t>(sym::Texture_size.Get());
    if (!arr || num <= 0 || stride == 0) return;
    if (num == g_lastScannedTextureCount) return;
    g_lastScannedTextureCount = num;

    int32_t safeNum = std::min<int32_t>(num, 16384);
    int fnOff = sym::Texture_fileName.Offset();

    // Scan loaded textures once per texture-count change to map action waypoint path/normal icons
    static const int32_t kKnownTypes[] = {1, 2, 3, 8, 9, 10, 11, 12, 13, 14, 20, 21, 22, 23, 24, 26, 27, 29, 30, 33, 35, 39};
    for (int32_t idx = 1; idx < safeNum; ++idx) {
        uint8_t* texPtr = arr + static_cast<size_t>(idx) * stride;
        const char* fn = reinterpret_cast<const char*>(texPtr + fnOff);
        std::string lower = ToLowerAscii(ReadCStringSafe(fn, 256));
        if (lower.empty()) continue;
        bool isPathIcon = (lower.find("_path") != std::string::npos);
        bool isNormalIcon = (lower.find("_normal") != std::string::npos);
        for (int32_t act : kKnownTypes) {
            const char* pat = ActionIconFilePattern(act);
            if (!pat) continue;
            if (lower.find(pat) != std::string::npos) {
                auto it = g_actionIconCache.find(act);
                // Prefer _path icons over _normal, and prefer any match over none
                if (it == g_actionIconCache.end() || isPathIcon) {
                    GameIconInfo info{};
                    if (LookupTextureHandle(static_cast<uint32_t>(idx), info)) {
                        if (isPathIcon || isNormalIcon || it == g_actionIconCache.end()) {
                            g_actionIconCache[act] = info;
                        }
                    }
                }
            }
        }
    }
}
} // namespace

void MarkServerActionRebuildExempt(uint32_t trooperId, int32_t durationMs) {
    if (trooperId == 0 || durationMs <= 0) return;
    g_rebuildExemptUntil[trooperId] = BridgeClock::now() + std::chrono::milliseconds(durationMs);
}

bool IsServerActionRebuildExempt(uint32_t trooperId) {
    auto it = g_rebuildExemptUntil.find(trooperId);
    if (it == g_rebuildExemptUntil.end()) return false;
    if (BridgeClock::now() <= it->second) return true;
    g_rebuildExemptUntil.erase(it);
    return false;
}

bool IsTrooperLocalControlled(uint32_t trooperId) {
    void* h = FindClientTrooperPtr(trooperId);
    if (!h) return false;
    return sym::Human_Client_Net_CanLocalClientControl(h);
}

void ResetIconCache() {
    g_lastScannedTextureCount = -1;
    g_actionIconCache.clear();
    g_rebuildExemptUntil.clear();
}

GameIconInfo GetActionIcon(int32_t actionType) {
    EnsureActionIconCacheBuilt();
    auto it = g_actionIconCache.find(actionType);
    if (it != g_actionIconCache.end()) return it->second;
    return GameIconInfo{};
}

GameIconInfo GetStatusIcon(StatusIconKind kind) {
    GameIconInfo out{};
    switch (kind) {
        case StatusIconKind::Concealed:
            if (sym::g_covertStatusTexture.Resolved()) LookupTextureHandle(*sym::g_covertStatusTexture, out);
            return out;
        case StatusIconKind::Suspicious:
            if (sym::g_suspiciousStatusTexture.Resolved()) LookupTextureHandle(*sym::g_suspiciousStatusTexture, out);
            return out;
        case StatusIconKind::InShadow:
            if (sym::g_inShadowStatusTexture.Resolved()) LookupTextureHandle(*sym::g_inShadowStatusTexture, out);
            return out;
        case StatusIconKind::Silent:
            if (sym::g_goSilentStatusTexture.Resolved()) LookupTextureHandle(*sym::g_goSilentStatusTexture, out);
            return out;
        case StatusIconKind::AlwaysWait:
            if (sym::g_alwaysWaitStatusTexture.Resolved()) LookupTextureHandle(*sym::g_alwaysWaitStatusTexture, out);
            return out;
        case StatusIconKind::SpeedSync:
            if (sym::g_speedSyncStatusTexture.Resolved()) LookupTextureHandle(*sym::g_speedSyncStatusTexture, out);
            return out;
        case StatusIconKind::Crouch:
            return GetActionIcon(9);
        case StatusIconKind::Sprint:
            return GetActionIcon(8);
        default:
            return out;
    }
}

int32_t FindTrooperInventorySlotForAction(uint32_t trooperId, int32_t actionType) {
    void* h = FindClientTrooperPtr(trooperId);
    const uint32_t eqStride = sym::Equipment_Client_size.Get();
    if (!h || eqStride < 16) return 0;
    const uint8_t* invBase = static_cast<const uint8_t*>(h) + sym::Human_Client_m_inventory.Offset();
    int32_t fallbackUtility = 0;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        const uint8_t* eqPtr = invBase + static_cast<size_t>(slot) * eqStride;
        void* tmpl = dk2ml::At<void*>(eqPtr, sym::Equipment_Client_pItem.Offset());
        int32_t qty = dk2ml::At<int32_t>(eqPtr, sym::Equipment_Client_quantity.Offset());
        if (!tmpl || qty <= 0) continue;
        int strOff = sym::Equipment_Template_name.Offset() + sym::HashedString_m_pString.Offset();
        const char* eqName = dk2ml::At<const char*>(tmpl, strOff);
        std::string lower = ToLowerAscii(ReadCStringSafe(eqName, 64));
        if (actionType == 23) {
            const bool isLauncher = (lower.find("launcher") != std::string::npos ||
                                     lower.find("m320") != std::string::npos ||
                                     lower.find("m203") != std::string::npos ||
                                     lower.find("gl_") != std::string::npos ||
                                     lower.find("at4") != std::string::npos ||
                                     lower.find("rpg") != std::string::npos ||
                                     lower.find("law") != std::string::npos);
            if (!isLauncher &&
                (lower.find("flash") != std::string::npos || lower.find("bang") != std::string::npos ||
                 lower.find("grenade") != std::string::npos || lower.find("frag") != std::string::npos ||
                 lower.find("smoke") != std::string::npos || lower.find("stinger") != std::string::npos ||
                 lower.find("molotov") != std::string::npos || lower.find("m67") != std::string::npos ||
                 lower.find("m84") != std::string::npos)) {
                return slot;
            }
            if (slot >= 6 && slot <= 15 && fallbackUtility == 0) fallbackUtility = slot;
        } else if (actionType == 15) {
            if (lower.find("launcher") != std::string::npos || lower.find("m320") != std::string::npos ||
                lower.find("m203") != std::string::npos || lower.find("gl_") != std::string::npos) {
                return slot;
            }
        } else if (actionType == 16) {
            if (lower.find("at4") != std::string::npos || lower.find("rpg") != std::string::npos ||
                lower.find("law") != std::string::npos || lower.find("rocket") != std::string::npos) {
                return slot;
            }
        }
    }
    return fallbackUtility;
}

bool DetectChineseGameLocale() {
    LANGID lang = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lang) == LANG_CHINESE;
}

} // namespace tps::bridge
