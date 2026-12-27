#include "core/symbols.h"

namespace tps::sym {

// Global pointers / lists
dk2ml::Global<void*> g_pGameClient{"g_pGameClient"};
dk2ml::Global<void*> g_pGameServer{"g_pGameServer", dk2ml::Optional};
dk2ml::Global<void*> GImGui{"GImGui", dk2ml::Optional};
dk2ml::Global<GameLinkedList<void>> Human_Client_typeList{"Human_Client::typeList"};
dk2ml::Global<GameLinkedList<void>> ActionWP_Client_typeList{"ActionWP_Client::typeList"};
dk2ml::Global<GameLinkedList<void>> Human_Server_typeList{"Human_Server::typeList", dk2ml::Optional};
dk2ml::Global<GameLinkedList<void>> ActionWP_Server_typeList{"ActionWP_Server::typeList", dk2ml::Optional};

// GameClient functions
dk2ml::Fn<Vec3*(const void*, Vec3*, float, float)> GameClient_ConvertScreenToMapCoords{"GameClient::ConvertScreenToMapCoords"};
dk2ml::Fn<bool(const void*)> GameClient_Net_IsCoopGame{"GameClient::Net_IsCoopGame"};
dk2ml::Fn<void(void*, const char*)> GameClient_Net_SendChatMessage{"GameClient::Net_SendChatMessage"};
dk2ml::Fn<void(void*, int, uint32_t, const void*, char)> GameClient_Net_ProcessCommand{"GameClient::Net_ProcessCommand"};
dk2ml::Fn<void(void*, int)> GameClient_ExecuteGoCode{"GameClient::ExecuteGoCode"};

// GameServer functions
dk2ml::Fn<void(void*, uint64_t)> GameServer_Update{"GameServer::Update"};
dk2ml::Fn<bool(const void*)> GameServer_IsGamePaused{"GameServer::IsGamePaused"};
dk2ml::Fn<void(void*, void*, int, uint32_t, const void*)> GameServer_Net_OnClientCommand{"GameServer::Net_OnClientCommand"};
dk2ml::Fn<void*(void*, bool, int, int, uint8_t*, int)> GameServer_Net_AddNetworkCommand{"GameServer::Net_AddNetworkCommand", dk2ml::Optional};

// Human_Client & ActionWP_Client functions
dk2ml::Fn<bool(const void*)> Human_Client_Net_CanLocalClientControl{"Human_Client::Net_CanLocalClientControl"};
dk2ml::Fn<void(void*, const void*, int, int, int, const RawActionWP*, bool)> Human_Client_NotifyServerOfPathModification{"Human_Client::NotifyServerOfPathModification"};
dk2ml::Fn<void(void*, int, float, float, bool)> Human_Client_DeletePathFromIndexOnward{"Human_Client::DeletePathFromIndexOnward"};
dk2ml::Fn<bool(const void*)> ActionWP_Client_Net_CanLocalClientControl{"ActionWP_Client::Net_CanLocalClientControl"};
dk2ml::Fn<void(void*)> ActionWP_Client_RequestActionWaypointCreation{"ActionWP_Client::RequestActionWaypointCreation"};
dk2ml::Fn<void(void*, int, int, uint32_t)> ActionWP_Client_OnChangeAction{"ActionWP_Client::OnChangeAction"};
dk2ml::Fn<void(void*, int)> ActionWP_Client_OnChangeGoCode{"ActionWP_Client::OnChangeGoCode"};
dk2ml::Fn<void(void*)> ActionWP_Client_OnDelete{"ActionWP_Client::OnDelete"};

// Human_Server & ActionWP_Server functions
dk2ml::Fn<void(void*, int)> Human_Server_UpdateWaypointsMove{"Human_Server::UpdateWaypointsMove"};
dk2ml::Fn<bool(void*, void*, int, Vec3, int*, Vec3*)> Human_Server_OnActionWaypointCollision{"Human_Server::OnActionWaypointCollision", dk2ml::Optional};
dk2ml::Fn<void*(void*, int, RawActionWP, bool, bool)> Human_Server_OnPlayerRequestedWaypointCreation{"Human_Server::OnPlayerRequestedWaypointCreation", dk2ml::Optional};
dk2ml::Fn<void(int, int)> Human_Server_ExecuteGoCode{"Human_Server::ExecuteGoCode", dk2ml::Optional};
dk2ml::Fn<void(void*, int)> ActionWP_Server_Update{"ActionWP_Server::Update", dk2ml::Optional};

// Pathfinder & Waypoints & BitPacker functions
dk2ml::Fn<bool(const void*, Vec2, uint32_t)> Pathfinder_IsPointClear{"Pathfinder::IsPointClear", dk2ml::Optional};
dk2ml::Fn<bool(const void*, Vec2*, Vec2, uint32_t)> Pathfinder_ClosestEmptyCell{"Pathfinder::ClosestEmptyCell", dk2ml::Optional};
dk2ml::Fn<bool(const void*, Vec2, Vec2, uint32_t)> Pathfinder_LineHitsAny{"Pathfinder::LineHitsAny", dk2ml::Optional};
dk2ml::Fn<void(void*, const Vec3*)> Waypoints_Add{"Waypoints::Add", dk2ml::Optional};
dk2ml::Fn<void(void*, int)> Waypoints_Resize{"Waypoints::Resize", dk2ml::Optional};
dk2ml::Fn<void(const void*, char*, int)> BitPacker_ReadString{"BitPacker::ReadString", dk2ml::Optional};

// ImGui functions (decorated names for overloads)
dk2ml::Fn<bool(const char*, bool*, int)> ImGui_Begin{"ImGui::Begin", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_End{"ImGui::End", dk2ml::Optional};
dk2ml::Fn<void(const char*, ...)> ImGui_Text{"ImGui::Text", dk2ml::Optional};
dk2ml::Fn<void(const ImVec4*, const char*, ...)> ImGui_TextColored{"ImGui::TextColored", dk2ml::Optional};
dk2ml::Fn<void(const char*, ...)> ImGui_TextWrapped{"ImGui::TextWrapped", dk2ml::Optional};
dk2ml::Fn<bool(const char*, const ImVec2*)> ImGui_Button{"ImGui::Button", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool*)> ImGui_Checkbox{"ImGui::Checkbox", dk2ml::Optional};
dk2ml::Fn<void(float, float)> ImGui_SameLine{"ImGui::SameLine", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_Separator{"ImGui::Separator", dk2ml::Optional};
dk2ml::Fn<bool(const char*, int, void*, const void*, const void*, const char*, int)> ImGui_SliderScalar{"ImGui::SliderScalar", dk2ml::Optional};
dk2ml::Fn<bool(const char*, int)> ImGui_BeginTabBar{"ImGui::BeginTabBar", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndTabBar{"ImGui::EndTabBar", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool*, int)> ImGui_BeginTabItem{"ImGui::BeginTabItem", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndTabItem{"ImGui::EndTabItem", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool, int, const ImVec2*)> ImGui_Selectable{"ImGui::Selectable", dk2ml::Optional};
dk2ml::Fn<bool(const char*, const char*, int)> ImGui_BeginCombo{"ImGui::BeginCombo", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndCombo{"ImGui::EndCombo", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_BeginTooltip{"ImGui::BeginTooltip", dk2ml::Optional};
dk2ml::Fn<void(const char*, ...)> ImGui_SetTooltip{"ImGui::SetTooltip", dk2ml::Optional};
dk2ml::Fn<void(int, uint32_t)> ImGui_PushStyleColorU32{"?PushStyleColor@ImGui@@YAXHI@Z", dk2ml::Optional};
dk2ml::Fn<void(int)> ImGui_PopStyleColor{"ImGui::PopStyleColor", dk2ml::Optional};
dk2ml::Fn<void(int, float)> ImGui_PushStyleVarF{"?PushStyleVar@ImGui@@YAXHM@Z", dk2ml::Optional};
dk2ml::Fn<void(int)> ImGui_PopStyleVar{"ImGui::PopStyleVar", dk2ml::Optional};
dk2ml::Fn<void*()> ImGui_GetForegroundDrawList{"?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ", dk2ml::Optional};
dk2ml::Fn<void(void*, ImVec2, ImVec2, uint32_t, float)> ImDrawList_AddLine{"ImDrawList::AddLine", dk2ml::Optional};
dk2ml::Fn<void(void*, ImVec2, float, uint32_t, int, float)> ImDrawList_AddCircle{"ImDrawList::AddCircle", dk2ml::Optional};
dk2ml::Fn<void(void*, ImVec2, float, uint32_t, int)> ImDrawList_AddCircleFilled{"ImDrawList::AddCircleFilled", dk2ml::Optional};
dk2ml::Fn<void(void*, ImVec2, ImVec2, uint32_t, float, int, float)> ImDrawList_AddRect{"ImDrawList::AddRect", dk2ml::Optional};
dk2ml::Fn<void(void*, ImVec2, ImVec2, uint32_t, float, int)> ImDrawList_AddRectFilled{"ImDrawList::AddRectFilled", dk2ml::Optional};

// Fields: GameCommon / GameClient / GameServer / Camera / Map
dk2ml::Field<int32_t> GameCommon_m_gameTime{"GameCommon", "m_gameTime"};
dk2ml::Field<void*> GameCommon_m_pPathfinder{"GameCommon", "m_pPathfinder"};
dk2ml::Field<void*> GameCommon_m_pMap{"GameCommon", "m_pMap"};
dk2ml::Field<uint32_t> GameCommon_m_gameFlags{"GameCommon", "m_gameFlags"};
dk2ml::Field<int32_t> GameClient_m_state{"GameClient", "m_state"};
dk2ml::Field<uint8_t> GameClient_m_server{"GameClient", "m_server"};
dk2ml::Field<int32_t> GameClient_Server_clientIndex{"GameClient::Server", "clientIndex"};
dk2ml::Field<uint8_t> GameClient_m_camera{"GameClient", "m_camera"};
dk2ml::Field<int32_t> GameClient_m_viewport{"GameClient", "m_viewport"};
dk2ml::Field<float> GameServer_m_gameSpeed{"GameServer", "m_gameSpeed"};
dk2ml::Field<int32_t> GameServer_m_gameTimeFrameDT{"GameServer", "m_gameTimeFrameDT"};
dk2ml::Field<Mat4> Camera_m_matView{"Camera", "m_matView"};
dk2ml::Field<Mat4> Camera_m_matProjection{"Camera", "m_matProjection"};
dk2ml::Field<uint32_t> Map_m_xmlHash{"Map", "m_xmlHash"};
dk2ml::Field<const char*> Map_m_szName{"Map", "m_szName"};

// Fields: Entity / Human / ActionWP / Waypoints
dk2ml::Field<uint32_t> Entity_Common_m_id{"Entity_Common", "m_id"};
dk2ml::Field<float> Entity_Common_m_health{"Entity_Common", "m_health"};
dk2ml::Field<Vec3> Entity_Common_m_origin{"Entity_Common", "m_origin"};
dk2ml::Field<uint8_t> Human_Client_m_humanId{"Human_Client", "m_humanId"};
dk2ml::Field<uint32_t> Human_Client_m_ownerMask{"Human_Client", "m_ownerMask"};
dk2ml::Field<bool> Human_Client_m_isCrouched{"Human_Client", "m_isCrouched"};
dk2ml::Field<bool> Human_Client_m_isSpotted{"Human_Client", "m_isSpotted"};
dk2ml::Field<bool> Human_Client_m_isControlable{"Human_Client", "m_isControlable"};
dk2ml::Field<bool> Human_Client_m_isSyncingSpeed{"Human_Client", "m_isSyncingSpeed"};
dk2ml::Field<Vec3> Human_Client_m_aimDirection{"Human_Client", "m_aimDirection"};
dk2ml::Field<bool> Human_Client_m_sprinting{"Human_Client", "m_sprinting"};
dk2ml::Field<uint8_t> Human_Client_m_roe{"Human_Client", "m_roe"};
dk2ml::Field<uint32_t> Human_Client_m_assignedColorIndex{"Human_Client", "m_assignedColorIndex"};
dk2ml::Field<bool> Human_Client_m_currentCommandIsRevealing{"Human_Client", "m_currentCommandIsRevealing"};
dk2ml::Field<uint8_t> Human_Client_m_inventory{"Human_Client", "m_inventory"};
dk2ml::Field<uint8_t> Human_Client_m_path{"Human_Client", "m_path"};
dk2ml::Field<uint8_t> Path_m_waypoints{"Path", "m_waypoints"};
dk2ml::Field<int32_t> Waypoints_m_iCurrentIndex{"Waypoints", "m_iCurrentIndex"};
dk2ml::Field<GameList<Vec3>> Waypoints_m_vPoints{"Waypoints", "m_vPoints"};
dk2ml::Field<uint8_t> sHumanId_name{"sHumanId", "name"};
dk2ml::Field<bool> ROE_silent{"ROE", "silent"};
dk2ml::Field<bool> ROE_alwaysWait{"ROE", "alwaysWait"};
dk2ml::Field<void*> Equipment_Client_pItem{"Equipment_Client", "pItem"};
dk2ml::Field<int32_t> Equipment_Client_quantity{"Equipment_Client", "quantity"};
dk2ml::TypeSize Equipment_Client_size{"Equipment_Client"};

dk2ml::Field<uint32_t> Human_Server_m_ownerMask{"Human_Server", "m_ownerMask"};
dk2ml::Field<uint8_t> Human_Server_m_waypoints{"Human_Server", "m_waypoints"};
dk2ml::Field<uint32_t> Human_Server_m_moveFlags{"Human_Server", "m_moveFlags"};
dk2ml::Field<GameList<void*>> Human_Server_m_actionWaypoints{"Human_Server", "m_actionWaypoints"};
dk2ml::Field<RawActionWP> ActionWP_Client_m_action{"ActionWP_Client", "m_action"};
dk2ml::Field<bool> ActionWP_Server_m_alreadyTriggered{"ActionWP_Server", "m_alreadyTriggered"};
dk2ml::Field<bool> ActionWP_Server_m_actionStarted{"ActionWP_Server", "m_actionStarted"};
dk2ml::Field<RawActionWP> ActionWP_Server_m_action{"ActionWP_Server", "m_action"};

// Fields: ImGui
dk2ml::Field<uint8_t> ImGuiContext_IO{"ImGuiContext", "IO", dk2ml::Optional};
dk2ml::Field<uint8_t> ImGuiContext_NextWindowData{"ImGuiContext", "NextWindowData", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiIO_DisplaySize{"ImGuiIO", "DisplaySize", dk2ml::Optional};
dk2ml::Field<bool> ImGuiIO_WantCaptureMouse{"ImGuiIO", "WantCaptureMouse", dk2ml::Optional};
dk2ml::Field<bool> ImGuiIO_WantCaptureKeyboard{"ImGuiIO", "WantCaptureKeyboard", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiIO_MousePos{"ImGuiIO", "MousePos", dk2ml::Optional};
dk2ml::Field<int32_t> ImGuiNextWindowData_Flags{"ImGuiNextWindowData", "Flags", dk2ml::Optional};
dk2ml::Field<int32_t> ImGuiNextWindowData_PosCond{"ImGuiNextWindowData", "PosCond", dk2ml::Optional};
dk2ml::Field<int32_t> ImGuiNextWindowData_SizeCond{"ImGuiNextWindowData", "SizeCond", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiNextWindowData_PosVal{"ImGuiNextWindowData", "PosVal", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiNextWindowData_PosPivotVal{"ImGuiNextWindowData", "PosPivotVal", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiNextWindowData_SizeVal{"ImGuiNextWindowData", "SizeVal", dk2ml::Optional};

// Enums
dk2ml::Enum StateRunning{"GameClient::eCGameState", "CGAMESTATE_RUNNING"};
dk2ml::Enum StateMainMenu{"GameClient::eCGameState", "CGAMESTATE_MAIN_MENU"};
dk2ml::Enum FlagSlowMo{"GameCommon::eGameFlags", "GAMEFLAG_SLOWMO"};
dk2ml::Enum FlagPaused{"GameCommon::eGameFlags", "GAMEFLAG_PAUSED"};
dk2ml::Enum FlagReplaying{"GameClient::eCGameFlags", "CGAMEFLAG_REPLAYING"};
dk2ml::Enum CmdChatMsg{"eClientCommand", "CCMD_CHAT_MSG"};
dk2ml::Enum ScmdChatMsg{"eServerCommand", "SCMD_CHAT_MSG"};
dk2ml::Enum GoCodeNone{"eGoCode", "GOCODE_NONE"};
dk2ml::Enum GoCodeA{"eGoCode", "GOCODE_A"};
dk2ml::Enum GoCodeB{"eGoCode", "GOCODE_B"};
dk2ml::Enum GoCodeC{"eGoCode", "GOCODE_C"};
dk2ml::Enum GoCodeD{"eGoCode", "GOCODE_D"};
dk2ml::Enum GoCodeWaitForClear{"eGoCode", "GOCODE_WAIT_FOR_CLEAR"};
dk2ml::Enum GoCodeWaitInPlace{"eGoCode", "GOCODE_WAIT_IN_PLACE"};

dk2ml::Enum ActionReload{"eActionType", "ACTION_RELOAD_WEAPON"};
dk2ml::Enum ActionSwitchWeapon{"eActionType", "ACTION_SWITCH_WEAPON"};
dk2ml::Enum ActionHide{"eActionType", "ACTION_HIDE"};
dk2ml::Enum ActionLookAtDir{"eActionType", "ACTION_LOOK_AT_DIR"};
dk2ml::Enum ActionLookAtDirLocked{"eActionType", "ACTION_LOOK_AT_DIR_LOCKED"};
dk2ml::Enum ActionLookAtPoint{"eActionType", "ACTION_LOOK_AT_POINT"};
dk2ml::Enum ActionWaitForGoCode{"eActionType", "ACTION_WAIT_FOR_GOCODE"};
dk2ml::Enum ActionSprintToggle{"eActionType", "ACTION_SPRINT_TOGGLE"};
dk2ml::Enum ActionCrouchToggle{"eActionType", "ACTION_CROUCH_TOGGLE"};
dk2ml::Enum ActionGoSilentToggle{"eActionType", "ACTION_GO_SILENT_TOGGLE"};
dk2ml::Enum ActionAlwaysWaitToggle{"eActionType", "ACTION_ALWAYS_WAIT_TOGGLE"};
dk2ml::Enum ActionSpeedSyncToggle{"eActionType", "ACTION_SPEED_SYNC_TOGGLE"};
dk2ml::Enum ActionDoorKick{"eActionType", "ACTION_DOOR_KICK"};
dk2ml::Enum ActionDoorOpen{"eActionType", "ACTION_DOOR_OPEN"};
dk2ml::Enum ActionDoorClose{"eActionType", "ACTION_DOOR_CLOSE"};
dk2ml::Enum ActionThrowGrenade{"eActionType", "ACTION_THROW_GRENADE"};
dk2ml::Enum ActionPlantExplosives{"eActionType", "ACTION_PLANT_EXPLOSIVES"};
dk2ml::Enum ActionSpyCamera{"eActionType", "ACTION_SPY_CAMERA"};
dk2ml::Enum ActionPickLock{"eActionType", "ACTION_PICK_LOCK"};
dk2ml::Enum ActionBoltCutter{"eActionType", "ACTION_BOLT_CUTTER"};
dk2ml::Enum ActionDynamicHammer{"eActionType", "ACTION_DYNAMIC_HAMMER"};
dk2ml::Enum ActionTimebombDefuse{"eActionType", "ACTION_TIMEBOMB_DEFUSE"};
dk2ml::Enum ActionInteract{"eActionType", "ACTION_INTERACT"};

dk2ml::Enum ImGuiWinFlag_NoTitleBar{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoTitleBar", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_NoResize{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoResize", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_NoMove{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoMove", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_AlwaysAutoResize{"ImGuiWindowFlags_", "ImGuiWindowFlags_AlwaysAutoResize", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_NoSavedSettings{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoSavedSettings", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_NoFocusOnAppearing{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoFocusOnAppearing", dk2ml::Optional};
dk2ml::Enum ImGuiWinFlag_NoInputs{"ImGuiWindowFlags_", "ImGuiWindowFlags_NoInputs", dk2ml::Optional};
dk2ml::Enum ImGuiDataType_Float{"ImGuiDataType_", "ImGuiDataType_Float", dk2ml::Optional};
dk2ml::Enum ImGuiDataType_S32{"ImGuiDataType_", "ImGuiDataType_S32", dk2ml::Optional};
dk2ml::Enum ImGuiCond_Always{"ImGuiCond_", "ImGuiCond_Always", dk2ml::Optional};
dk2ml::Enum ImGuiCond_FirstUseEver{"ImGuiCond_", "ImGuiCond_FirstUseEver", dk2ml::Optional};
dk2ml::Enum ImGuiNextWinFlag_HasPos{"ImGuiNextWindowDataFlags_", "ImGuiNextWindowDataFlags_HasPos", dk2ml::Optional};
dk2ml::Enum ImGuiNextWinFlag_HasSize{"ImGuiNextWindowDataFlags_", "ImGuiNextWindowDataFlags_HasSize", dk2ml::Optional};
dk2ml::Enum ImGuiCol_WindowBg{"ImGuiCol_", "ImGuiCol_WindowBg", dk2ml::Optional};
dk2ml::Enum ImGuiCol_Text{"ImGuiCol_", "ImGuiCol_Text", dk2ml::Optional};
dk2ml::Enum ImGuiCol_Button{"ImGuiCol_", "ImGuiCol_Button", dk2ml::Optional};

void SetNextWindowPos(float x, float y, int cond, float pivotX, float pivotY) {
    if (!GImGui.Resolved() || !ImGuiContext_NextWindowData.Resolved()) return;
    void* ctx = *GImGui;
    if (!ctx) return;
    int base = ImGuiContext_NextWindowData.Offset();
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_Flags.Offset()) |= static_cast<int32_t>(ImGuiNextWinFlag_HasPos.Get());
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_PosCond.Offset()) = cond;
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_PosVal.Offset()) = ImVec2{x, y};
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_PosPivotVal.Offset()) = ImVec2{pivotX, pivotY};
}

void SetNextWindowSize(float w, float h, int cond) {
    if (!GImGui.Resolved() || !ImGuiContext_NextWindowData.Resolved()) return;
    void* ctx = *GImGui;
    if (!ctx) return;
    int base = ImGuiContext_NextWindowData.Offset();
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_Flags.Offset()) |= static_cast<int32_t>(ImGuiNextWinFlag_HasSize.Get());
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_SizeCond.Offset()) = cond;
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_SizeVal.Offset()) = ImVec2{w, h};
}

bool GetImGuiMousePos(ImVec2& outPos, ImVec2& outDisplay) {
    if (!GImGui.Resolved() || !ImGuiContext_IO.Resolved()) return false;
    void* ctx = *GImGui;
    if (!ctx) return false;
    int io = ImGuiContext_IO.Offset();
    outPos = dk2ml::At<ImVec2>(ctx, io + ImGuiIO_MousePos.Offset());
    outDisplay = dk2ml::At<ImVec2>(ctx, io + ImGuiIO_DisplaySize.Offset());
    return outDisplay.x > 1.0f && outDisplay.y > 1.0f;
}

bool ShouldCaptureImGuiInput(bool windowOpen, bool waitingKeyBind) {
    if (!windowOpen || !GImGui.Resolved() || !ImGuiContext_IO.Resolved()) return false;
    void* ctx = *GImGui;
    if (!ctx) return false;
    int io = ImGuiContext_IO.Offset();
    return waitingKeyBind ||
           dk2ml::At<bool>(ctx, io + ImGuiIO_WantCaptureMouse.Offset()) ||
           dk2ml::At<bool>(ctx, io + ImGuiIO_WantCaptureKeyboard.Offset());
}

} // namespace tps::sym
