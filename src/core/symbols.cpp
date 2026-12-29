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
dk2ml::Global<void*> ActionWP_Client_s_potential{"?s_potential@ActionWP_Client@@2PEAV1@EA", dk2ml::Optional};
dk2ml::Global<void*> g_textureManager{"?g_textureManager@@3PEAVTextureManager@@EA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_covertStatusTexture{"?g_covertStatusTexture@@3IA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_suspiciousStatusTexture{"?g_suspiciousStatusTexture@@3IA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_inShadowStatusTexture{"?g_inShadowStatusTexture@@3IA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_goSilentStatusTexture{"?g_goSilentStatusTexture@@3IA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_alwaysWaitStatusTexture{"?g_alwaysWaitStatusTexture@@3IA", dk2ml::Optional};
dk2ml::Global<uint32_t> g_speedSyncStatusTexture{"?g_speedSyncStatusTexture@@3IA", dk2ml::Optional};

// GameClient / Math functions
dk2ml::Fn<Vec3*(const void*, Vec3*, float, float)> GameClient_ConvertScreenToMapCoords{"GameClient::ConvertScreenToMapCoords"};
dk2ml::Fn<Vec2*(Vec2*, const Vec3*, const Mat4*, const Mat4*, const int32_t*)> Math_ProjectToScreen{"?ProjectToScreen@Math@@YA?AVVector2@@AEBVVector3@@AEBVMatrix@@1PEBH@Z", dk2ml::Optional};
dk2ml::Fn<bool(const void*)> GameClient_Net_IsCoopGame{"GameClient::Net_IsCoopGame"};
dk2ml::Fn<void*(void*, bool, int, int, uint8_t*, int)> GameClient_Net_AddNetworkCommand{"GameClient::Net_AddNetworkCommand", dk2ml::Optional};
dk2ml::Fn<void(void*, int, uint32_t, const void*, char)> GameClient_Net_ProcessCommand{"GameClient::Net_ProcessCommand"};
dk2ml::Fn<void(void*, int)> GameClient_ExecuteGoCode{"GameClient::ExecuteGoCode"};
dk2ml::Fn<void(void* client)> GameClient_AdvanceSnapshot{"GameClient::AdvanceSnapshot", dk2ml::Optional};
dk2ml::Fn<void(void*)> GameInput_CheckKeyboardEvents{"GameInput::CheckKeyboardEvents", dk2ml::Optional};

// GameServer functions
dk2ml::Fn<void(void*, uint64_t)> GameServer_Update{"GameServer::Update"};
dk2ml::Fn<bool(const void*)> GameServer_IsGamePaused{"GameServer::IsGamePaused"};
dk2ml::Fn<void(void*, void*, int, uint32_t, const void*)> GameServer_Net_OnClientCommand{"GameServer::Net_OnClientCommand"};
dk2ml::Fn<void*(void*, bool, int, int, uint8_t*, int)> GameServer_Net_AddNetworkCommand{"GameServer::Net_AddNetworkCommand", dk2ml::Optional};

// Human_Client functions
dk2ml::Fn<bool(const void*)> Human_Client_Net_CanLocalClientControl{"Human_Client::Net_CanLocalClientControl"};
dk2ml::Fn<void(void*, const void*, int, int, int, const RawActionWP*, bool)> Human_Client_NotifyServerOfPathModification{"Human_Client::NotifyServerOfPathModification"};
dk2ml::Fn<void(void*, int, float, float, bool)> Human_Client_DeletePathFromIndexOnward{"Human_Client::DeletePathFromIndexOnward"};
dk2ml::Fn<void(void*, int32_t, int32_t, uint32_t)> ActionWP_Client_OnChangeAction{"?OnChangeAction@ActionWP_Client@@QEAAXW4eActionType@@W4eType@Inventory@@I@Z", dk2ml::Optional};
dk2ml::Fn<void(void*)> ActionWP_Client_RequestActionWaypointCreation{"?RequestActionWaypointCreation@ActionWP_Client@@QEAAXXZ", dk2ml::Optional};
dk2ml::Fn<void(void*)> ActionWP_Client_OnDelete{"?OnDelete@ActionWP_Client@@QEAAXXZ", dk2ml::Optional};
dk2ml::Fn<void(void*, float, float, float, float, float)> Camera_SetProjectionPerspective{"?SetProjectionPerspective@Camera@@QEAAXMMMMM@Z", dk2ml::Optional};
dk2ml::Fn<float(const void*, float, float)> GameRenderer_GetPathUIScale{"GameRenderer::GetPathUIScale", dk2ml::Optional};
dk2ml::Fn<void(void*, const Vec3*, const float*, float)> Entity_Common_SetTransform{"?SetTransform@Entity_Common@@QEAAXAEBVVector3@@AEBVMatrix3@@M@Z", dk2ml::Optional};

// Human_Server & ActionWP_Server functions (x64 ABI hidden pointer for 84-byte RawActionWP)
dk2ml::Fn<void(void*, int)> Human_Server_UpdateWaypointsMove{"Human_Server::UpdateWaypointsMove"};
dk2ml::Fn<void*(void*, int, const RawActionWP*, bool, bool)> Human_Server_OnPlayerRequestedWaypointCreation{"Human_Server::OnPlayerRequestedWaypointCreation", dk2ml::Optional};
dk2ml::Fn<void(void*, int)> ActionWP_Server_Update{"ActionWP_Server::Update", dk2ml::Optional};
dk2ml::Fn<void(void*)> ActionWP_Server_Trigger{"?Trigger@ActionWP_Server@@QEAAXXZ", dk2ml::Optional};
dk2ml::Fn<void(void*)> ActionWP_Server_Disable{"?Disable@ActionWP_Server@@QEAAXXZ", dk2ml::Optional};

// Pathfinder, Path, Waypoints, BitPacker
dk2ml::Fn<bool(const void*, Vec2, uint32_t)> Pathfinder_IsPointClear{"?IsPointClear@Pathfinder@@QEBA_NVVector2@@I@Z", dk2ml::Optional};
dk2ml::Fn<bool(const void*, Vec2*, Vec2, uint32_t)> Pathfinder_ClosestEmptyCell{"?ClosestEmptyCell@Pathfinder@@QEBA_NAEAVVector2@@V2@I@Z", dk2ml::Optional};
dk2ml::Fn<bool(const void*, Vec2, Vec2, uint32_t)> Pathfinder_LineHitsAny{"?LineHitsAny@Pathfinder@@QEBA_NVVector2@@0I@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, int, int, int, const Vec3*)> Path_ReplacePoints{"?ReplacePoints@Path@@QEAAXHHHPEBVVector3@@@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const Vec3*)> Waypoints_Add{"Waypoints::Add", dk2ml::Optional};
dk2ml::Fn<void(void*, int)> Waypoints_Resize{"Waypoints::Resize", dk2ml::Optional};
dk2ml::Fn<void(void*, int, int)> BitPacker_WriteBits{"?WriteBits@BitPacker@@QEAAXHH@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const void*, int)> BitPacker_WriteBytes{"?WriteBytes@BitPacker@@QEAAXPEBXH@Z", dk2ml::Optional};

// ImGui functions (decorated names where overloaded)
dk2ml::Fn<bool(const char*, bool*, int)> ImGui_Begin{"ImGui::Begin", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_End{"ImGui::End", dk2ml::Optional};
dk2ml::Fn<void(const char*, ...)> ImGui_Text{"ImGui::Text", dk2ml::Optional};
dk2ml::Fn<void(const ImVec4*, const char*, ...)> ImGui_TextColored{"ImGui::TextColored", dk2ml::Optional};
dk2ml::Fn<void(const char*, ...)> ImGui_TextWrapped{"ImGui::TextWrapped", dk2ml::Optional};
dk2ml::Fn<bool(const char*, const ImVec2*)> ImGui_Button{"ImGui::Button", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool*)> ImGui_Checkbox{"ImGui::Checkbox", dk2ml::Optional};
dk2ml::Fn<void(float, float)> ImGui_SameLine{"ImGui::SameLine", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_Separator{"ImGui::Separator", dk2ml::Optional};
dk2ml::Fn<bool(const char*, int, void*, const void*, const void*, const char*, int)> ImGui_SliderScalar{"?SliderScalar@ImGui@@YA_NPEBDHPEAXPEBX20H@Z", dk2ml::Optional};
dk2ml::Fn<bool(const char*, const char*, char*, int, const ImVec2*, int, void*, void*)> ImGui_InputTextEx{"?InputTextEx@ImGui@@YA_NPEBD0PEADHAEBUImVec2@@HP6AHPEAUImGuiInputTextCallbackData@@@ZPEAX@Z", dk2ml::Optional};
dk2ml::Fn<bool(const char*, int)> ImGui_BeginTabBar{"ImGui::BeginTabBar", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndTabBar{"ImGui::EndTabBar", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool*, int)> ImGui_BeginTabItem{"ImGui::BeginTabItem", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndTabItem{"ImGui::EndTabItem", dk2ml::Optional};
dk2ml::Fn<bool(const char*, bool, int, const ImVec2*)> ImGui_Selectable{"?Selectable@ImGui@@YA_NPEBD_NHAEBUImVec2@@@Z", dk2ml::Optional};
dk2ml::Fn<bool(const char*, const char*, int)> ImGui_BeginCombo{"ImGui::BeginCombo", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_EndCombo{"ImGui::EndCombo", dk2ml::Optional};
dk2ml::Fn<void(int, uint32_t)> ImGui_PushStyleColorU32{"?PushStyleColor@ImGui@@YAXHI@Z", dk2ml::Optional};
dk2ml::Fn<void(int)> ImGui_PopStyleColor{"ImGui::PopStyleColor", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, const ImVec2*, const ImVec2*, const ImVec4*, const ImVec4*)> ImGui_Image{"?Image@ImGui@@YAXPEAXAEBUImVec2@@11AEBUImVec4@@2@Z", dk2ml::Optional};
dk2ml::Fn<void(const ImVec2*, int)> ImGui_SetWindowSize{"?SetWindowSize@ImGui@@YAXAEBUImVec2@@H@Z", dk2ml::Optional};
dk2ml::Fn<void(const ImVec2*)> ImGui_Dummy{"?Dummy@ImGui@@YAXAEBUImVec2@@@Z", dk2ml::Optional};
dk2ml::Fn<void()> ImGui_NewLine{"?NewLine@ImGui@@YAXXZ", dk2ml::Optional};
dk2ml::Fn<void*()> ImGui_GetForegroundDrawList{"?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ", dk2ml::Optional};

// ImDrawList primitives (verified decorated names taking const ImVec2&)
dk2ml::Fn<void(void*, const ImVec2*, const ImVec2*, uint32_t, float)> ImDrawList_AddLine{"?AddLine@ImDrawList@@QEAAXAEBUImVec2@@0IM@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, float, uint32_t, int, float)> ImDrawList_AddCircle{"?AddCircle@ImDrawList@@QEAAXAEBUImVec2@@MIHM@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, float, uint32_t, int)> ImDrawList_AddCircleFilled{"?AddCircleFilled@ImDrawList@@QEAAXAEBUImVec2@@MIH@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, const ImVec2*, uint32_t, float, int, float)> ImDrawList_AddRect{"?AddRect@ImDrawList@@QEAAXAEBUImVec2@@0IMHM@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, const ImVec2*, uint32_t, float, int)> ImDrawList_AddRectFilled{"?AddRectFilled@ImDrawList@@QEAAXAEBUImVec2@@0IMH@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, const ImVec2*, uint32_t, const char*, const char*)> ImDrawList_AddText{"?AddText@ImDrawList@@QEAAXAEBUImVec2@@IPEBD1@Z", dk2ml::Optional};
dk2ml::Fn<void(void*, void*, const ImVec2*, const ImVec2*, const ImVec2*, const ImVec2*, uint32_t)> ImDrawList_AddImage{"?AddImage@ImDrawList@@QEAAXPEAXAEBUImVec2@@111I@Z", dk2ml::Optional};

// Fields: GameCommon / GameClient / GameServer / Camera / Map / BitPacker / sClient
dk2ml::Field<int32_t> GameCommon_m_gameTime{"GameCommon", "m_gameTime"};
dk2ml::Field<void*> GameCommon_m_pPathfinder{"GameCommon", "m_pPathfinder"};
dk2ml::Field<void*> GameCommon_m_pMap{"GameCommon", "m_pMap"};
dk2ml::Field<uint32_t> GameCommon_m_gameFlags{"GameCommon", "m_gameFlags"};
dk2ml::Field<int32_t> GameCommon_m_gameState{"GameCommon", "m_gameState", dk2ml::Optional};
dk2ml::Field<int32_t> GameClient_m_state{"GameClient", "m_state"};
dk2ml::Field<uint32_t> GameClient_m_flags{"GameClient", "m_flags", dk2ml::Optional};
dk2ml::Field<uint32_t> GameClient_m_interpTimeSource{"GameClient", "m_interpTimeSource", dk2ml::Optional};
dk2ml::Field<uint32_t> GameClient_m_interpTimeTarget{"GameClient", "m_interpTimeTarget", dk2ml::Optional};
dk2ml::Field<int32_t> GameClient_m_interpGameTimeSource{"GameClient", "m_interpGameTimeSource", dk2ml::Optional};
dk2ml::Field<int32_t> GameClient_m_interpGameTimeTarget{"GameClient", "m_interpGameTimeTarget", dk2ml::Optional};
dk2ml::Field<uint8_t> GameClient_m_server{"GameClient", "m_server"};
dk2ml::Field<int32_t> GameClient_Server_clientIndex{"GameClient::Server", "clientIndex"};
dk2ml::Field<uint8_t> GameClient_m_camera{"GameClient", "m_camera"};
dk2ml::Field<uint8_t> GameRenderer_m_camera{"GameRenderer", "m_camera", dk2ml::Optional};
dk2ml::Field<int32_t> GameClient_m_viewport{"GameClient", "m_viewport"};
dk2ml::Field<float> GameServer_m_gameSpeed{"GameServer", "m_gameSpeed"};
dk2ml::Field<Mat4> Camera_m_matView{"Camera", "m_matView"};
dk2ml::Field<Mat4> Camera_m_matProjection{"Camera", "m_matProjection"};
dk2ml::Field<Vec3> Camera_m_pos{"Camera", "m_pos", dk2ml::Optional};
dk2ml::Field<Vec3> Camera_m_actualPos{"Camera", "m_actualPos", dk2ml::Optional};
dk2ml::Field<float> Camera_m_minHeight{"Camera", "m_minHeight", dk2ml::Optional};
dk2ml::Field<Vec3> Camera_m_bounds{"Camera", "m_bounds", dk2ml::Optional};
dk2ml::Field<float> Camera_m_nearPlane{"Camera", "m_nearPlane", dk2ml::Optional};
dk2ml::Field<float> Camera_m_farPlane{"Camera", "m_farPlane", dk2ml::Optional};
dk2ml::Field<float> Camera_m_fov{"Camera", "m_fov", dk2ml::Optional};
dk2ml::Field<float> Camera_m_aspectRatio{"Camera", "m_aspectRatio", dk2ml::Optional};
dk2ml::Field<uint32_t> Map_m_xmlHash{"Map", "m_xmlHash"};
dk2ml::Field<const char*> Map_m_szName{"Map", "m_szName"};
dk2ml::Field<uint8_t*> BitPacker_m_pData{"BitPacker", "m_pData"};
dk2ml::Field<int32_t> BitPacker_m_dataSize{"BitPacker", "m_dataSize"};
dk2ml::Field<int32_t> BitPacker_m_cursor{"BitPacker", "m_cursor"};
dk2ml::Field<int32_t> BitPacker_m_bitCursor{"BitPacker", "m_bitCursor", dk2ml::Optional};
dk2ml::Field<uint32_t> sClient_index{"sClient", "index"};

// Fields: Entity / Human / ActionWP / Waypoints / Equipment
dk2ml::Field<uint32_t> Entity_Common_m_id{"Entity_Common", "m_id"};
dk2ml::Field<float> Entity_Common_m_health{"Entity_Common", "m_health"};
dk2ml::Field<Vec3> Entity_Common_m_origin{"Entity_Common", "m_origin"};
dk2ml::Field<Vec3> Entity_Common_m_left{"Entity_Common", "m_left", dk2ml::Optional};
dk2ml::Field<Vec3> Entity_Common_m_up{"Entity_Common", "m_up", dk2ml::Optional};
dk2ml::Field<Vec3> Entity_Common_m_forward{"Entity_Common", "m_forward", dk2ml::Optional};
dk2ml::Field<float> Entity_Common_m_scale{"Entity_Common", "m_scale", dk2ml::Optional};
dk2ml::Field<void*> Entity_Client_m_pRenderObject2D{"Entity_Client", "m_pRenderObject2D", dk2ml::Optional};
dk2ml::Field<bool> RenderObject2D_bNeedsUpdate{"RenderObject2D", "bNeedsUpdate", dk2ml::Optional};
dk2ml::Field<Vec2> RenderObject2D_scale{"RenderObject2D", "scale", dk2ml::Optional};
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
dk2ml::Field<uint8_t> Human_Client_m_pathBranch{"Human_Client", "m_pathBranch", dk2ml::Optional};
dk2ml::Field<int32_t> Human_Client_m_pathEditMode{"Human_Client", "m_pathEditMode", dk2ml::Optional};
dk2ml::Field<int32_t> Human_Client_m_pathEditBranchIndices{"Human_Client", "m_pathEditBranchIndices", dk2ml::Optional};
dk2ml::Field<uint8_t> Path_m_waypoints{"Path", "m_waypoints"};
dk2ml::Field<bool> Path_m_bPathRedrawUnconfirmed{"Path", "m_bPathRedrawUnconfirmed", dk2ml::Optional};
dk2ml::Field<int32_t> Waypoints_m_iCurrentIndex{"Waypoints", "m_iCurrentIndex"};
dk2ml::Field<GameList<Vec3>> Waypoints_m_vPoints{"Waypoints", "m_vPoints"};
dk2ml::Field<uint8_t> sHumanId_name{"sHumanId", "name"};
dk2ml::Field<bool> ROE_silent{"ROE", "silent"};
dk2ml::Field<bool> ROE_alwaysWait{"ROE", "alwaysWait"};
dk2ml::Field<void*> Equipment_Client_pItem{"Equipment_Client", "pItem"};
dk2ml::Field<int32_t> Equipment_Client_quantity{"Equipment_Client", "quantity"};
dk2ml::TypeSize Equipment_Client_size{"Equipment_Client"};
dk2ml::Field<uint8_t> Equipment_Template_name{"Equipment_Template", "name"};
dk2ml::Field<const char*> HashedString_m_pString{"HashedString", "m_pString"};

dk2ml::Field<uint32_t> Human_Server_m_ownerMask{"Human_Server", "m_ownerMask"};
dk2ml::Field<uint8_t> Human_Server_m_waypoints{"Human_Server", "m_waypoints"};
dk2ml::Field<RawActionWP> ActionWP_Client_m_action{"ActionWP_Client", "m_action"};
dk2ml::Field<bool> ActionWP_Server_m_alreadyTriggered{"ActionWP_Server", "m_alreadyTriggered"};
dk2ml::Field<bool> ActionWP_Server_m_actionStarted{"ActionWP_Server", "m_actionStarted"};
dk2ml::Field<RawActionWP> ActionWP_Server_m_action{"ActionWP_Server", "m_action"};

// Fields: TextureManagerImpl / Texture
dk2ml::Field<uint8_t*> TextureManagerImpl_m_pTextures{"TextureManagerImpl", "m_pTextures", dk2ml::Optional};
dk2ml::Field<int32_t> TextureManagerImpl_m_numTextures{"TextureManagerImpl", "m_numTextures", dk2ml::Optional};
dk2ml::Field<uint32_t> Texture_id{"Texture", "id", dk2ml::Optional};
dk2ml::Field<bool> Texture_bAtlassed{"Texture", "bAtlassed", dk2ml::Optional};
dk2ml::Field<Vec2> Texture_atlasCoordsMin{"Texture", "atlasCoordsMin", dk2ml::Optional};
dk2ml::Field<Vec2> Texture_atlasCoordsMax{"Texture", "atlasCoordsMax", dk2ml::Optional};
dk2ml::Field<uint8_t> Texture_fileName{"Texture", "fileName", dk2ml::Optional};
dk2ml::TypeSize Texture_size{"Texture", dk2ml::Optional};

// Fields: ImGui
dk2ml::Field<uint8_t> ImGuiContext_IO{"ImGuiContext", "IO", dk2ml::Optional};
dk2ml::Field<uint8_t> ImGuiContext_NextWindowData{"ImGuiContext", "NextWindowData", dk2ml::Optional};
dk2ml::Field<void*> ImGuiContext_CurrentWindow{"ImGuiContext", "CurrentWindow", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiWindow_Size{"ImGuiWindow", "Size", dk2ml::Optional};
dk2ml::Field<uint8_t> ImGuiWindow_DC{"ImGuiWindow", "DC", dk2ml::Optional};
dk2ml::Field<ImVec2> ImGuiWindowTempData_CursorPos{"ImGuiWindowTempData", "CursorPos", dk2ml::Optional};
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
dk2ml::Enum FlagSlowMo{"GameCommon::eGameFlags", "GAMEFLAG_SLOWMO"};
dk2ml::Enum FlagPaused{"GameCommon::eGameFlags", "GAMEFLAG_PAUSED"};
dk2ml::Enum CGameFlagReplaying{"GameClient::eCGameFlags", "CGAMEFLAG_REPLAYING", dk2ml::Optional};
dk2ml::Enum GameStateRunning{"GameCommon::eGameState", "GAMESTATE_RUNNING", dk2ml::Optional};
dk2ml::Enum GameStateEnded{"GameCommon::eGameState", "GAMESTATE_ENDED", dk2ml::Optional};
dk2ml::Enum FlagDeploy{"GameCommon::eGameFlags", "GAMEFLAG_DEPLOY", dk2ml::Optional};
dk2ml::Enum CmdChatMsg{"eClientCommand", "CCMD_CHAT_MSG"};
dk2ml::Enum ScmdChatMsg{"eServerCommand", "SCMD_CHAT_MSG"};
dk2ml::Enum NetMaskAll{"eNetworkMask", "NET_ALL"};
dk2ml::Enum ColWorld{"eCollisionFlags", "COL_WORLD"};
dk2ml::Enum ColSolid{"eCollisionFlags", "COL_SOLID"};
dk2ml::Enum ColMovementBlock{"eCollisionFlags", "COL_MOVEMENT_BLOCK"};
dk2ml::Enum ColInaccessible{"eCollisionFlags", "COL_INACCESSIBLE"};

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
dk2ml::Enum ImGuiCol_ChildBg{"ImGuiCol_", "ImGuiCol_ChildBg", dk2ml::Optional};
dk2ml::Enum ImGuiCol_PopupBg{"ImGuiCol_", "ImGuiCol_PopupBg", dk2ml::Optional};
dk2ml::Enum ImGuiCol_TitleBg{"ImGuiCol_", "ImGuiCol_TitleBg", dk2ml::Optional};
dk2ml::Enum ImGuiCol_TitleBgActive{"ImGuiCol_", "ImGuiCol_TitleBgActive", dk2ml::Optional};
dk2ml::Enum ImGuiCol_Text{"ImGuiCol_", "ImGuiCol_Text", dk2ml::Optional};

void SetNextWindowPos(float x, float y, int cond, float pivotX, float pivotY) {
    if (!GImGui.Resolved() || !ImGuiContext_NextWindowData.Resolved() ||
        !ImGuiNextWindowData_Flags.Resolved() || !ImGuiNextWindowData_PosCond.Resolved() ||
        !ImGuiNextWindowData_PosVal.Resolved() || !ImGuiNextWindowData_PosPivotVal.Resolved() ||
        !ImGuiNextWinFlag_HasPos.Resolved()) {
        return;
    }
    void* ctx = *GImGui;
    if (!ctx) return;
    int base = ImGuiContext_NextWindowData.Offset();
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_Flags.Offset()) |= static_cast<int32_t>(ImGuiNextWinFlag_HasPos.Get());
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_PosCond.Offset()) = cond;
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_PosVal.Offset()) = ImVec2{x, y};
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_PosPivotVal.Offset()) = ImVec2{pivotX, pivotY};
}

void SetNextWindowSize(float w, float h, int cond) {
    if (!GImGui.Resolved() || !ImGuiContext_NextWindowData.Resolved() ||
        !ImGuiNextWindowData_Flags.Resolved() || !ImGuiNextWindowData_SizeCond.Resolved() ||
        !ImGuiNextWindowData_SizeVal.Resolved() || !ImGuiNextWinFlag_HasSize.Resolved()) {
        return;
    }
    void* ctx = *GImGui;
    if (!ctx) return;
    int base = ImGuiContext_NextWindowData.Offset();
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_Flags.Offset()) |= static_cast<int32_t>(ImGuiNextWinFlag_HasSize.Get());
    dk2ml::At<int32_t>(ctx, base + ImGuiNextWindowData_SizeCond.Offset()) = cond;
    dk2ml::At<ImVec2>(ctx, base + ImGuiNextWindowData_SizeVal.Offset()) = ImVec2{w, h};
}

bool GetImGuiMousePos(ImVec2& outPos, ImVec2& outDisplay) {
    if (!GImGui.Resolved() || !ImGuiContext_IO.Resolved() ||
        !ImGuiIO_MousePos.Resolved() || !ImGuiIO_DisplaySize.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    int io = ImGuiContext_IO.Offset();
    outPos = dk2ml::At<ImVec2>(ctx, io + ImGuiIO_MousePos.Offset());
    outDisplay = dk2ml::At<ImVec2>(ctx, io + ImGuiIO_DisplaySize.Offset());
    return outDisplay.x > 1.0f && outDisplay.y > 1.0f;
}

bool GetCurrentImGuiWindowSize(ImVec2& outSize) {
    if (!GImGui.Resolved() || !ImGuiContext_CurrentWindow.Resolved() || !ImGuiWindow_Size.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    void* win = ImGuiContext_CurrentWindow(ctx);
    if (!win) return false;
    outSize = ImGuiWindow_Size(win);
    return outSize.x > 1.0f && outSize.y > 1.0f;
}

bool GetCurrentImGuiCursorScreenPos(ImVec2& outPos) {
    if (!GImGui.Resolved() || !ImGuiContext_CurrentWindow.Resolved() ||
        !ImGuiWindow_DC.Resolved() || !ImGuiWindowTempData_CursorPos.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    void* win = ImGuiContext_CurrentWindow(ctx);
    if (!win) return false;
    outPos = dk2ml::At<ImVec2>(win, ImGuiWindow_DC.Offset() + ImGuiWindowTempData_CursorPos.Offset());
    return true;
}

bool WantImGuiKeyboardCapture() {
    if (!GImGui.Resolved() || !ImGuiContext_IO.Resolved() || !ImGuiIO_WantCaptureKeyboard.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    return dk2ml::At<bool>(ctx, ImGuiContext_IO.Offset() + ImGuiIO_WantCaptureKeyboard.Offset());
}

bool WantImGuiMouseCapture() {
    if (!GImGui.Resolved() || !ImGuiContext_IO.Resolved() || !ImGuiIO_WantCaptureMouse.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    return dk2ml::At<bool>(ctx, ImGuiContext_IO.Offset() + ImGuiIO_WantCaptureMouse.Offset());
}

bool ShouldCaptureImGuiInput(bool anyInteractiveWindowOpen, bool waitingKeyBind) {
    if (!anyInteractiveWindowOpen || !GImGui.Resolved() || !ImGuiContext_IO.Resolved() ||
        !ImGuiIO_WantCaptureMouse.Resolved() || !ImGuiIO_WantCaptureKeyboard.Resolved()) {
        return false;
    }
    void* ctx = *GImGui;
    if (!ctx) return false;
    int io = ImGuiContext_IO.Offset();
    return waitingKeyBind ||
           dk2ml::At<bool>(ctx, io + ImGuiIO_WantCaptureMouse.Offset()) ||
           dk2ml::At<bool>(ctx, io + ImGuiIO_WantCaptureKeyboard.Offset());
}

} // namespace tps::sym
