#include "core/game_bridge.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/symbols.h"

namespace tps::bridge {

namespace {
const DK2ML_API* g_api = nullptr;
constexpr int kMaxEntityListWalk = 2048;
constexpr int kInventorySlotCount = 27;

void MulMat4Vec4(const Mat4& mat, float x, float y, float z, float w, float out[4]) {
    out[0] = mat.m[0] * x + mat.m[4] * y + mat.m[8] * z + mat.m[12] * w;
    out[1] = mat.m[1] * x + mat.m[5] * y + mat.m[9] * z + mat.m[13] * w;
    out[2] = mat.m[2] * x + mat.m[6] * y + mat.m[10] * z + mat.m[14] * w;
    out[3] = mat.m[3] * x + mat.m[7] * y + mat.m[11] * z + mat.m[15] * w;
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
        while (anode && anode != ahead && ++guard < kMaxEntityListWalk) {
            if (anode->owner) {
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
                char buf[32];
                std::snprintf(buf, sizeof(buf), "Trooper #%u", snap.entityId);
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

bool ScreenToMap(float screenX, float screenY, Vec3& outWorld) {
    if (!sym::g_pGameClient.Resolved() || !*sym::g_pGameClient ||
        !sym::GameClient_ConvertScreenToMapCoords.Resolved()) {
        return false;
    }
    sym::GameClient_ConvertScreenToMapCoords(*sym::g_pGameClient, &outWorld, screenX, screenY);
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

    float vEye[4], vClip[4];
    MulMat4Vec4(view, world.x, world.y, world.z, 1.0f, vEye);
    MulMat4Vec4(proj, vEye[0], vEye[1], vEye[2], vEye[3], vClip);
    if (std::fabs(vClip[3]) < 1e-6f || vClip[3] < 0.0f) return false;

    float ndcX = vClip[0] / vClip[3];
    float ndcY = vClip[1] / vClip[3];
    outScreen.x = static_cast<float>(vp[0]) + (ndcX * 0.5f + 0.5f) * static_cast<float>(vp[2]);
    outScreen.y = static_cast<float>(vp[1]) + (1.0f - (ndcY * 0.5f + 0.5f)) * static_cast<float>(vp[3]);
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
    sym::Human_Client_DeletePathFromIndexOnward(h, 0, origin.x, origin.y, true);
    return true;
}

bool SubmitTrooperPath(uint32_t trooperId, const std::vector<Vec3>& points, const RawActionWP* firstAction) {
    void* h = FindClientTrooperPtr(trooperId);
    if (!h || !sym::Human_Client_NotifyServerOfPathModification.Resolved() ||
        !sym::Waypoints_Resize.Resolved() || !sym::Waypoints_Add.Resolved()) {
        return false;
    }
    if (sym::Human_Client_Net_CanLocalClientControl.Resolved() && !sym::Human_Client_Net_CanLocalClientControl(h)) {
        return false;
    }

    // Clear existing server & client path first to avoid stale segments/index mismatch
    ClearTrooperPath(trooperId);
    if (points.empty()) {
        return true;
    }

    void* wps = static_cast<uint8_t*>(h) + sym::Human_Client_m_path.Offset() + sym::Path_m_waypoints.Offset();
    sym::Waypoints_Resize(wps, 0);
    dk2ml::At<int32_t>(wps, sym::Waypoints_m_iCurrentIndex.Offset()) = 0;
    for (const auto& pt : points) {
        sym::Waypoints_Add(wps, &pt);
    }
    sym::Human_Client_NotifyServerOfPathModification(h, wps, 0, 0, static_cast<int>(points.size()) - 1, firstAction, true);
    return true;
}

bool SubmitTrooperPlanWithActions(uint32_t trooperId, const std::vector<Vec3>& points, const std::vector<RawActionWP>& actions) {
    const RawActionWP* first = actions.empty() ? nullptr : &actions[0];
    if (!SubmitTrooperPath(trooperId, points, first)) {
        return false;
    }
    // Mount remaining native actions when running as host (or queued on server)
    if (IsLocalHost() && actions.size() > 1) {
        for (size_t i = 1; i < actions.size(); ++i) {
            RawActionWP copy = actions[i];
            copy.ownerId = trooperId;
            MountServerActionAtWaypoint(trooperId, copy);
        }
    }
    return true;
}

bool MountServerActionAtWaypoint(uint32_t trooperId, const RawActionWP& action) {
    if (!IsLocalHost()) return false;
    void* hs = FindServerTrooperPtr(trooperId);
    if (!hs || !sym::Human_Server_OnPlayerRequestedWaypointCreation.Resolved()) return false;
    int mask = static_cast<int>(sym::Human_Server_m_ownerMask(hs));
    // x64 MSVC ABI: pass local copy via pointer (84-byte struct passed by value uses caller-owned copy)
    RawActionWP localCopy = action;
    localCopy.ownerId = trooperId;
    void* created = sym::Human_Server_OnPlayerRequestedWaypointCreation(hs, mask, &localCopy, true, false);
    return created != nullptr;
}

bool TriggerGoCode(int32_t goCode) {
    if (sym::g_pGameClient.Resolved() && *sym::g_pGameClient && sym::GameClient_ExecuteGoCode.Resolved()) {
        sym::GameClient_ExecuteGoCode(*sym::g_pGameClient, goCode);
        return true;
    }
    return false;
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

bool DetectChineseGameLocale() {
    LANGID lang = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lang) == LANG_CHINESE;
}

} // namespace tps::bridge
