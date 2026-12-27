#pragma once

#include <cstdint>
#include "dk2ml.hpp"
#include "core/types.h"

namespace tps::sym {

// Global pointers / lists
extern dk2ml::Global<void*> g_pGameClient;
extern dk2ml::Global<void*> g_pGameServer;
extern dk2ml::Global<void*> GImGui;
extern dk2ml::Global<GameLinkedList<void>> Human_Client_typeList;
extern dk2ml::Global<GameLinkedList<void>> ActionWP_Client_typeList;
extern dk2ml::Global<GameLinkedList<void>> Human_Server_typeList;
extern dk2ml::Global<GameLinkedList<void>> ActionWP_Server_typeList;

// GameClient functions
extern dk2ml::Fn<Vec3*(const void* client, Vec3* out, float x, float y)> GameClient_ConvertScreenToMapCoords;
extern dk2ml::Fn<bool(const void* client)> GameClient_Net_IsCoopGame;
extern dk2ml::Fn<void(void* client, const char* msg)> GameClient_Net_SendChatMessage;
extern dk2ml::Fn<void(void* client, int cmd, uint32_t id, const void* packer, char arg4)> GameClient_Net_ProcessCommand;
extern dk2ml::Fn<void(void* client, int goCode)> GameClient_ExecuteGoCode;

// GameServer functions
extern dk2ml::Fn<void(void* server, uint64_t dt)> GameServer_Update;
extern dk2ml::Fn<bool(const void* server)> GameServer_IsGamePaused;
extern dk2ml::Fn<void(void* server, void* clientStruct, int cmd, uint32_t id, const void* packer)> GameServer_Net_OnClientCommand;
extern dk2ml::Fn<void*(void* server, bool reliable, int cmd, int mask, uint8_t* data, int size)> GameServer_Net_AddNetworkCommand;

// Human_Client & ActionWP_Client functions
extern dk2ml::Fn<bool(const void* human)> Human_Client_Net_CanLocalClientControl;
extern dk2ml::Fn<void(void* human, const void* waypoints, int a, int b, int c, const RawActionWP* wp, bool flag)> Human_Client_NotifyServerOfPathModification;
extern dk2ml::Fn<void(void* human, int idx, float x, float y, bool flag)> Human_Client_DeletePathFromIndexOnward;
extern dk2ml::Fn<bool(const void* awp)> ActionWP_Client_Net_CanLocalClientControl;
extern dk2ml::Fn<void(void* awp)> ActionWP_Client_RequestActionWaypointCreation;
extern dk2ml::Fn<void(void* awp, int actionType, int invItem, uint32_t targetId)> ActionWP_Client_OnChangeAction;
extern dk2ml::Fn<void(void* awp, int goCode)> ActionWP_Client_OnChangeGoCode;
extern dk2ml::Fn<void(void* awp)> ActionWP_Client_OnDelete;

// Human_Server & ActionWP_Server functions
extern dk2ml::Fn<void(void* human, int dt)> Human_Server_UpdateWaypointsMove;
extern dk2ml::Fn<bool(void* human, void* awp, int idx, Vec3 pos, int* outInt, Vec3* outVec)> Human_Server_OnActionWaypointCollision;
extern dk2ml::Fn<void*(void* human, int mask, RawActionWP action, bool flag1, bool flag2)> Human_Server_OnPlayerRequestedWaypointCreation;
extern dk2ml::Fn<void(int goCode, int mask)> Human_Server_ExecuteGoCode;
extern dk2ml::Fn<void(void* awp, int dt)> ActionWP_Server_Update;

// Pathfinder & Waypoints & BitPacker functions
extern dk2ml::Fn<bool(const void* pf, Vec2 pos, uint32_t mask)> Pathfinder_IsPointClear;
extern dk2ml::Fn<bool(const void* pf, Vec2* outPos, Vec2 pos, uint32_t mask)> Pathfinder_ClosestEmptyCell;
extern dk2ml::Fn<bool(const void* pf, Vec2 a, Vec2 b, uint32_t mask)> Pathfinder_LineHitsAny;
extern dk2ml::Fn<void(void* wps, const Vec3* pt)> Waypoints_Add;
extern dk2ml::Fn<void(void* wps, int count)> Waypoints_Resize;
extern dk2ml::Fn<void(const void* packer, char* outBuf, int maxLen)> BitPacker_ReadString;

// ImGui functions (optional where build-dependent)
extern dk2ml::Fn<bool(const char* name, bool* pOpen, int flags)> ImGui_Begin;
extern dk2ml::Fn<void()> ImGui_End;
extern dk2ml::Fn<void(const char* fmt, ...)> ImGui_Text;
extern dk2ml::Fn<void(const ImVec4* col, const char* fmt, ...)> ImGui_TextColored;
extern dk2ml::Fn<void(const char* fmt, ...)> ImGui_TextWrapped;
extern dk2ml::Fn<bool(const char* label, const ImVec2* size)> ImGui_Button;
extern dk2ml::Fn<bool(const char* label, bool* v)> ImGui_Checkbox;
extern dk2ml::Fn<void(float offsetFromStartX, float spacing)> ImGui_SameLine;
extern dk2ml::Fn<void()> ImGui_Separator;
extern dk2ml::Fn<bool(const char* label, int dataType, void* pData, const void* pMin, const void* pMax, const char* fmt, int flags)> ImGui_SliderScalar;
extern dk2ml::Fn<bool(const char* id, int flags)> ImGui_BeginTabBar;
extern dk2ml::Fn<void()> ImGui_EndTabBar;
extern dk2ml::Fn<bool(const char* label, bool* pOpen, int flags)> ImGui_BeginTabItem;
extern dk2ml::Fn<void()> ImGui_EndTabItem;
extern dk2ml::Fn<bool(const char* label, bool selected, int flags, const ImVec2* size)> ImGui_Selectable;
extern dk2ml::Fn<bool(const char* label, const char* preview, int flags)> ImGui_BeginCombo;
extern dk2ml::Fn<void()> ImGui_EndCombo;
extern dk2ml::Fn<void()> ImGui_BeginTooltip;
extern dk2ml::Fn<void(const char* fmt, ...)> ImGui_SetTooltip;
extern dk2ml::Fn<void(int idx, uint32_t col)> ImGui_PushStyleColorU32;
extern dk2ml::Fn<void(int count)> ImGui_PopStyleColor;
extern dk2ml::Fn<void(int idx, float val)> ImGui_PushStyleVarF;
extern dk2ml::Fn<void(int count)> ImGui_PopStyleVar;
extern dk2ml::Fn<void*()> ImGui_GetForegroundDrawList;
extern dk2ml::Fn<void(void* dl, ImVec2 p1, ImVec2 p2, uint32_t col, float thickness)> ImDrawList_AddLine;
extern dk2ml::Fn<void(void* dl, ImVec2 center, float radius, uint32_t col, int numSeg, float thickness)> ImDrawList_AddCircle;
extern dk2ml::Fn<void(void* dl, ImVec2 center, float radius, uint32_t col, int numSeg)> ImDrawList_AddCircleFilled;
extern dk2ml::Fn<void(void* dl, ImVec2 pMin, ImVec2 pMax, uint32_t col, float rounding, int flags, float thickness)> ImDrawList_AddRect;
extern dk2ml::Fn<void(void* dl, ImVec2 pMin, ImVec2 pMax, uint32_t col, float rounding, int flags)> ImDrawList_AddRectFilled;

// Fields: GameCommon / GameClient / GameServer / Camera / Map
extern dk2ml::Field<int32_t> GameCommon_m_gameTime;
extern dk2ml::Field<void*> GameCommon_m_pPathfinder;
extern dk2ml::Field<void*> GameCommon_m_pMap;
extern dk2ml::Field<uint32_t> GameCommon_m_gameFlags;
extern dk2ml::Field<int32_t> GameClient_m_state;
extern dk2ml::Field<uint8_t> GameClient_m_server;
extern dk2ml::Field<int32_t> GameClient_Server_clientIndex;
extern dk2ml::Field<uint8_t> GameClient_m_camera;
extern dk2ml::Field<int32_t> GameClient_m_viewport;
extern dk2ml::Field<float> GameServer_m_gameSpeed;
extern dk2ml::Field<int32_t> GameServer_m_gameTimeFrameDT;
extern dk2ml::Field<Mat4> Camera_m_matView;
extern dk2ml::Field<Mat4> Camera_m_matProjection;
extern dk2ml::Field<uint32_t> Map_m_xmlHash;
extern dk2ml::Field<const char*> Map_m_szName;

// Fields: Entity_Common / Human_Client / Human_Server / ActionWP / Waypoints
extern dk2ml::Field<uint32_t> Entity_Common_m_id;
extern dk2ml::Field<float> Entity_Common_m_health;
extern dk2ml::Field<Vec3> Entity_Common_m_origin;
extern dk2ml::Field<uint8_t> Human_Client_m_humanId;
extern dk2ml::Field<uint32_t> Human_Client_m_ownerMask;
extern dk2ml::Field<bool> Human_Client_m_isCrouched;
extern dk2ml::Field<bool> Human_Client_m_isSpotted;
extern dk2ml::Field<bool> Human_Client_m_isControlable;
extern dk2ml::Field<bool> Human_Client_m_isSyncingSpeed;
extern dk2ml::Field<Vec3> Human_Client_m_aimDirection;
extern dk2ml::Field<bool> Human_Client_m_sprinting;
extern dk2ml::Field<uint8_t> Human_Client_m_roe;
extern dk2ml::Field<uint32_t> Human_Client_m_assignedColorIndex;
extern dk2ml::Field<bool> Human_Client_m_currentCommandIsRevealing;
extern dk2ml::Field<uint8_t> Human_Client_m_inventory;
extern dk2ml::Field<uint8_t> Human_Client_m_path;
extern dk2ml::Field<uint8_t> Path_m_waypoints;
extern dk2ml::Field<int32_t> Waypoints_m_iCurrentIndex;
extern dk2ml::Field<GameList<Vec3>> Waypoints_m_vPoints;
extern dk2ml::Field<uint8_t> sHumanId_name;
extern dk2ml::Field<bool> ROE_silent;
extern dk2ml::Field<bool> ROE_alwaysWait;
extern dk2ml::Field<void*> Equipment_Client_pItem;
extern dk2ml::Field<int32_t> Equipment_Client_quantity;
extern dk2ml::TypeSize Equipment_Client_size;

extern dk2ml::Field<uint32_t> Human_Server_m_ownerMask;
extern dk2ml::Field<uint8_t> Human_Server_m_waypoints;
extern dk2ml::Field<uint32_t> Human_Server_m_moveFlags;
extern dk2ml::Field<GameList<void*>> Human_Server_m_actionWaypoints;
extern dk2ml::Field<RawActionWP> ActionWP_Client_m_action;
extern dk2ml::Field<bool> ActionWP_Server_m_alreadyTriggered;
extern dk2ml::Field<bool> ActionWP_Server_m_actionStarted;
extern dk2ml::Field<RawActionWP> ActionWP_Server_m_action;

// Fields: ImGuiContext / ImGuiIO / ImGuiNextWindowData
extern dk2ml::Field<uint8_t> ImGuiContext_IO;
extern dk2ml::Field<uint8_t> ImGuiContext_NextWindowData;
extern dk2ml::Field<ImVec2> ImGuiIO_DisplaySize;
extern dk2ml::Field<bool> ImGuiIO_WantCaptureMouse;
extern dk2ml::Field<bool> ImGuiIO_WantCaptureKeyboard;
extern dk2ml::Field<ImVec2> ImGuiIO_MousePos;
extern dk2ml::Field<int32_t> ImGuiNextWindowData_Flags;
extern dk2ml::Field<int32_t> ImGuiNextWindowData_PosCond;
extern dk2ml::Field<int32_t> ImGuiNextWindowData_SizeCond;
extern dk2ml::Field<ImVec2> ImGuiNextWindowData_PosVal;
extern dk2ml::Field<ImVec2> ImGuiNextWindowData_PosPivotVal;
extern dk2ml::Field<ImVec2> ImGuiNextWindowData_SizeVal;

// Enums
extern dk2ml::Enum StateRunning;
extern dk2ml::Enum StateMainMenu;
extern dk2ml::Enum FlagSlowMo;
extern dk2ml::Enum FlagPaused;
extern dk2ml::Enum FlagReplaying;
extern dk2ml::Enum CmdChatMsg;
extern dk2ml::Enum ScmdChatMsg;
extern dk2ml::Enum GoCodeNone;
extern dk2ml::Enum GoCodeA;
extern dk2ml::Enum GoCodeB;
extern dk2ml::Enum GoCodeC;
extern dk2ml::Enum GoCodeD;
extern dk2ml::Enum GoCodeWaitForClear;
extern dk2ml::Enum GoCodeWaitInPlace;
extern dk2ml::Enum ActionReload;
extern dk2ml::Enum ActionSwitchWeapon;
extern dk2ml::Enum ActionHide;
extern dk2ml::Enum ActionLookAtDir;
extern dk2ml::Enum ActionLookAtDirLocked;
extern dk2ml::Enum ActionLookAtPoint;
extern dk2ml::Enum ActionWaitForGoCode;
extern dk2ml::Enum ActionSprintToggle;
extern dk2ml::Enum ActionCrouchToggle;
extern dk2ml::Enum ActionGoSilentToggle;
extern dk2ml::Enum ActionAlwaysWaitToggle;
extern dk2ml::Enum ActionSpeedSyncToggle;
extern dk2ml::Enum ActionDoorKick;
extern dk2ml::Enum ActionDoorOpen;
extern dk2ml::Enum ActionDoorClose;
extern dk2ml::Enum ActionThrowGrenade;
extern dk2ml::Enum ActionPlantExplosives;
extern dk2ml::Enum ActionSpyCamera;
extern dk2ml::Enum ActionPickLock;
extern dk2ml::Enum ActionBoltCutter;
extern dk2ml::Enum ActionDynamicHammer;
extern dk2ml::Enum ActionTimebombDefuse;
extern dk2ml::Enum ActionInteract;
extern dk2ml::Enum ImGuiWinFlag_NoTitleBar;
extern dk2ml::Enum ImGuiWinFlag_NoResize;
extern dk2ml::Enum ImGuiWinFlag_NoMove;
extern dk2ml::Enum ImGuiWinFlag_AlwaysAutoResize;
extern dk2ml::Enum ImGuiWinFlag_NoSavedSettings;
extern dk2ml::Enum ImGuiWinFlag_NoFocusOnAppearing;
extern dk2ml::Enum ImGuiWinFlag_NoInputs;
extern dk2ml::Enum ImGuiDataType_Float;
extern dk2ml::Enum ImGuiDataType_S32;
extern dk2ml::Enum ImGuiCond_Always;
extern dk2ml::Enum ImGuiCond_FirstUseEver;
extern dk2ml::Enum ImGuiNextWinFlag_HasPos;
extern dk2ml::Enum ImGuiNextWinFlag_HasSize;
extern dk2ml::Enum ImGuiCol_WindowBg;
extern dk2ml::Enum ImGuiCol_Text;
extern dk2ml::Enum ImGuiCol_Button;

// Helpers that set ImGuiNextWindowData safely (works even when SetNextWindowPos/Size are inlined)
void SetNextWindowPos(float x, float y, int cond, float pivotX = 0.0f, float pivotY = 0.0f);
void SetNextWindowSize(float w, float h, int cond);
bool GetImGuiMousePos(ImVec2& outPos, ImVec2& outDisplay);
bool ShouldCaptureImGuiInput(bool windowOpen, bool waitingKeyBind);

} // namespace tps::sym
