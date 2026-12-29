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
extern dk2ml::Global<void*> ActionWP_Client_s_potential;
extern dk2ml::Global<void*> g_textureManager;
extern dk2ml::Global<uint32_t> g_covertStatusTexture;
extern dk2ml::Global<uint32_t> g_suspiciousStatusTexture;
extern dk2ml::Global<uint32_t> g_inShadowStatusTexture;
extern dk2ml::Global<uint32_t> g_goSilentStatusTexture;
extern dk2ml::Global<uint32_t> g_alwaysWaitStatusTexture;
extern dk2ml::Global<uint32_t> g_speedSyncStatusTexture;

// GameClient / Math functions
extern dk2ml::Fn<Vec3*(const void* client, Vec3* out, float x, float y)> GameClient_ConvertScreenToMapCoords;
extern dk2ml::Fn<Vec2*(Vec2* out, const Vec3* world, const Mat4* proj, const Mat4* view, const int32_t* viewport)> Math_ProjectToScreen;
extern dk2ml::Fn<bool(const void* client)> GameClient_Net_IsCoopGame;
extern dk2ml::Fn<void*(void* client, bool reliable, int cmd, int mask, uint8_t* data, int size)> GameClient_Net_AddNetworkCommand;
extern dk2ml::Fn<void(void* client, int cmd, uint32_t id, const void* packer, char arg4)> GameClient_Net_ProcessCommand;
extern dk2ml::Fn<void(void* client, int goCode)> GameClient_ExecuteGoCode;
extern dk2ml::Fn<void(void* client)> GameClient_AdvanceSnapshot;
extern dk2ml::Fn<void(void* input)> GameInput_CheckKeyboardEvents;

// GameServer functions
extern dk2ml::Fn<void(void* server, uint64_t dt)> GameServer_Update;
extern dk2ml::Fn<bool(const void* server)> GameServer_IsGamePaused;
extern dk2ml::Fn<void(void* server, void* clientStruct, int cmd, uint32_t id, const void* packer)> GameServer_Net_OnClientCommand;
extern dk2ml::Fn<void*(void* server, bool reliable, int cmd, int mask, uint8_t* data, int size)> GameServer_Net_AddNetworkCommand;

// Human_Client & ActionWP_Client functions
extern dk2ml::Fn<bool(const void* human)> Human_Client_Net_CanLocalClientControl;
extern dk2ml::Fn<void(void* human, const void* waypoints, int a, int b, int c, const RawActionWP* wp, bool flag)> Human_Client_NotifyServerOfPathModification;
extern dk2ml::Fn<void(void* human, int idx, float x, float y, bool flag)> Human_Client_DeletePathFromIndexOnward;
extern dk2ml::Fn<void(void* awpClient, int32_t actionType, int32_t invItem, uint32_t targetId)> ActionWP_Client_OnChangeAction;
extern dk2ml::Fn<void(void* awpClient)> ActionWP_Client_RequestActionWaypointCreation;
extern dk2ml::Fn<void(void* awpClient)> ActionWP_Client_OnDelete;
extern dk2ml::Fn<void(void* cam, float width, float height, float fovDegrees, float nearPlane, float farPlane)> Camera_SetProjectionPerspective;
extern dk2ml::Fn<float(const void* renderer, float baseSize, float maxMultiplier)> GameRenderer_GetPathUIScale;
extern dk2ml::Fn<void(void* entity, const Vec3* origin, const float* rot3x3, float scale)> Entity_Common_SetTransform;

// Human_Server & ActionWP_Server functions (x64 ABI: structs > 8 bytes pass via const T*)
extern dk2ml::Fn<void(void* human, int dt)> Human_Server_UpdateWaypointsMove;
extern dk2ml::Fn<void*(void* human, int mask, const RawActionWP* action, bool flag1, bool flag2)> Human_Server_OnPlayerRequestedWaypointCreation;
extern dk2ml::Fn<void(void* awp, int dt)> ActionWP_Server_Update;
extern dk2ml::Fn<void(void* awp)> ActionWP_Server_Trigger;
extern dk2ml::Fn<void(void* awp)> ActionWP_Server_Disable;

// Pathfinder (verified PDB mangling: Vec2 is 8 bytes passed by value), Path, Waypoints, BitPacker
extern dk2ml::Fn<bool(const void* pf, Vec2 pos, uint32_t mask)> Pathfinder_IsPointClear;
extern dk2ml::Fn<bool(const void* pf, Vec2* outPos, Vec2 pos, uint32_t mask)> Pathfinder_ClosestEmptyCell;
extern dk2ml::Fn<bool(const void* pf, Vec2 a, Vec2 b, uint32_t mask)> Pathfinder_LineHitsAny;
extern dk2ml::Fn<void(void* path, int startIdx, int endIdx, int numNewPoints, const Vec3* newPoints)> Path_ReplacePoints;
extern dk2ml::Fn<void(void* wps, const Vec3* pt)> Waypoints_Add;
extern dk2ml::Fn<void(void* wps, int count)> Waypoints_Resize;
extern dk2ml::Fn<void(void* packer, int value, int numBits)> BitPacker_WriteBits;
extern dk2ml::Fn<void(void* packer, const void* data, int size)> BitPacker_WriteBytes;

// ImGui functions (verified x64 MSVC signatures & decorated names for overloads)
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
extern dk2ml::Fn<bool(const char* label, const char* hint, char* buf, int bufSize, const ImVec2* sizeArg, int flags, void* cb, void* user)> ImGui_InputTextEx;
extern dk2ml::Fn<bool(const char* id, int flags)> ImGui_BeginTabBar;
extern dk2ml::Fn<void()> ImGui_EndTabBar;
extern dk2ml::Fn<bool(const char* label, bool* pOpen, int flags)> ImGui_BeginTabItem;
extern dk2ml::Fn<void()> ImGui_EndTabItem;
extern dk2ml::Fn<bool(const char* label, bool selected, int flags, const ImVec2* size)> ImGui_Selectable;
extern dk2ml::Fn<bool(const char* label, const char* preview, int flags)> ImGui_BeginCombo;
extern dk2ml::Fn<void()> ImGui_EndCombo;
extern dk2ml::Fn<void(int idx, uint32_t col)> ImGui_PushStyleColorU32;
extern dk2ml::Fn<void(int count)> ImGui_PopStyleColor;
extern dk2ml::Fn<void(void* texId, const ImVec2* size, const ImVec2* uv0, const ImVec2* uv1, const ImVec4* tintCol, const ImVec4* borderCol)> ImGui_Image;
extern dk2ml::Fn<void(const ImVec2* size, int cond)> ImGui_SetWindowSize;
extern dk2ml::Fn<void(const ImVec2* size)> ImGui_Dummy;
extern dk2ml::Fn<void()> ImGui_NewLine;
extern dk2ml::Fn<void*()> ImGui_GetForegroundDrawList;

// ImDrawList primitives: ALL ImVec2 args are const ImVec2& in Dear ImGui -> const ImVec2* in x64 ABI
extern dk2ml::Fn<void(void* dl, const ImVec2* p1, const ImVec2* p2, uint32_t col, float thickness)> ImDrawList_AddLine;
extern dk2ml::Fn<void(void* dl, const ImVec2* center, float radius, uint32_t col, int numSeg, float thickness)> ImDrawList_AddCircle;
extern dk2ml::Fn<void(void* dl, const ImVec2* center, float radius, uint32_t col, int numSeg)> ImDrawList_AddCircleFilled;
extern dk2ml::Fn<void(void* dl, const ImVec2* pMin, const ImVec2* pMax, uint32_t col, float rounding, int flags, float thickness)> ImDrawList_AddRect;
extern dk2ml::Fn<void(void* dl, const ImVec2* pMin, const ImVec2* pMax, uint32_t col, float rounding, int flags)> ImDrawList_AddRectFilled;
extern dk2ml::Fn<void(void* dl, const ImVec2* pos, uint32_t col, const char* textBegin, const char* textEnd)> ImDrawList_AddText;
extern dk2ml::Fn<void(void* dl, void* texId, const ImVec2* pMin, const ImVec2* pMax, const ImVec2* uvMin, const ImVec2* uvMax, uint32_t col)> ImDrawList_AddImage;

// Fields: GameCommon / GameClient / GameServer / Camera / Map / BitPacker / sClient
extern dk2ml::Field<int32_t> GameCommon_m_gameTime;
extern dk2ml::Field<void*> GameCommon_m_pPathfinder;
extern dk2ml::Field<void*> GameCommon_m_pMap;
extern dk2ml::Field<uint32_t> GameCommon_m_gameFlags;
extern dk2ml::Field<int32_t> GameCommon_m_gameState;
extern dk2ml::Field<int32_t> GameClient_m_state;
extern dk2ml::Field<uint32_t> GameClient_m_flags;
extern dk2ml::Field<uint32_t> GameClient_m_interpTimeSource;
extern dk2ml::Field<uint32_t> GameClient_m_interpTimeTarget;
extern dk2ml::Field<int32_t> GameClient_m_interpGameTimeSource;
extern dk2ml::Field<int32_t> GameClient_m_interpGameTimeTarget;
extern dk2ml::Field<uint8_t> GameClient_m_server;
extern dk2ml::Field<int32_t> GameClient_Server_clientIndex;
extern dk2ml::Field<uint8_t> GameClient_m_camera;
extern dk2ml::Field<uint8_t> GameRenderer_m_camera;
extern dk2ml::Field<int32_t> GameClient_m_viewport;
extern dk2ml::Field<float> GameServer_m_gameSpeed;
extern dk2ml::Field<Mat4> Camera_m_matView;
extern dk2ml::Field<Mat4> Camera_m_matProjection;
extern dk2ml::Field<Vec3> Camera_m_pos;
extern dk2ml::Field<Vec3> Camera_m_actualPos;
extern dk2ml::Field<float> Camera_m_minHeight;
extern dk2ml::Field<Vec3> Camera_m_bounds;
extern dk2ml::Field<float> Camera_m_nearPlane;
extern dk2ml::Field<float> Camera_m_farPlane;
extern dk2ml::Field<float> Camera_m_fov;
extern dk2ml::Field<float> Camera_m_aspectRatio;
extern dk2ml::Field<uint32_t> Map_m_xmlHash;
extern dk2ml::Field<const char*> Map_m_szName;
extern dk2ml::Field<uint8_t*> BitPacker_m_pData;
extern dk2ml::Field<int32_t> BitPacker_m_dataSize;
extern dk2ml::Field<int32_t> BitPacker_m_cursor;
extern dk2ml::Field<int32_t> BitPacker_m_bitCursor;
extern dk2ml::Field<uint32_t> sClient_index;

// Fields: Entity / Human / ActionWP / Waypoints / Equipment
extern dk2ml::Field<uint32_t> Entity_Common_m_id;
extern dk2ml::Field<float> Entity_Common_m_health;
extern dk2ml::Field<Vec3> Entity_Common_m_origin;
extern dk2ml::Field<Vec3> Entity_Common_m_left;
extern dk2ml::Field<Vec3> Entity_Common_m_up;
extern dk2ml::Field<Vec3> Entity_Common_m_forward;
extern dk2ml::Field<float> Entity_Common_m_scale;
extern dk2ml::Field<void*> Entity_Client_m_pRenderObject2D;
extern dk2ml::Field<bool> RenderObject2D_bNeedsUpdate;
extern dk2ml::Field<Vec2> RenderObject2D_scale;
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
extern dk2ml::Field<uint8_t> Human_Client_m_pathBranch;
extern dk2ml::Field<int32_t> Human_Client_m_pathEditMode;
extern dk2ml::Field<int32_t> Human_Client_m_pathEditBranchIndices;
extern dk2ml::Field<uint8_t> Path_m_waypoints;
extern dk2ml::Field<bool> Path_m_bPathRedrawUnconfirmed;
extern dk2ml::Field<int32_t> Waypoints_m_iCurrentIndex;
extern dk2ml::Field<GameList<Vec3>> Waypoints_m_vPoints;
extern dk2ml::Field<uint8_t> sHumanId_name;
extern dk2ml::Field<bool> ROE_silent;
extern dk2ml::Field<bool> ROE_alwaysWait;
extern dk2ml::Field<void*> Equipment_Client_pItem;
extern dk2ml::Field<int32_t> Equipment_Client_quantity;
extern dk2ml::TypeSize Equipment_Client_size;
extern dk2ml::Field<uint8_t> Equipment_Template_name;
extern dk2ml::Field<const char*> HashedString_m_pString;

extern dk2ml::Field<uint32_t> Human_Server_m_ownerMask;
extern dk2ml::Field<uint8_t> Human_Server_m_waypoints;
extern dk2ml::Field<RawActionWP> ActionWP_Client_m_action;
extern dk2ml::Field<bool> ActionWP_Server_m_alreadyTriggered;
extern dk2ml::Field<bool> ActionWP_Server_m_actionStarted;
extern dk2ml::Field<RawActionWP> ActionWP_Server_m_action;

// Fields: TextureManagerImpl / Texture
extern dk2ml::Field<uint8_t*> TextureManagerImpl_m_pTextures;
extern dk2ml::Field<int32_t> TextureManagerImpl_m_numTextures;
extern dk2ml::Field<uint32_t> Texture_id;
extern dk2ml::Field<bool> Texture_bAtlassed;
extern dk2ml::Field<Vec2> Texture_atlasCoordsMin;
extern dk2ml::Field<Vec2> Texture_atlasCoordsMax;
extern dk2ml::Field<uint8_t> Texture_fileName;
extern dk2ml::TypeSize Texture_size;

// Fields: ImGuiContext / ImGuiWindow / ImGuiIO / ImGuiNextWindowData
extern dk2ml::Field<uint8_t> ImGuiContext_IO;
extern dk2ml::Field<uint8_t> ImGuiContext_NextWindowData;
extern dk2ml::Field<void*> ImGuiContext_CurrentWindow;
extern dk2ml::Field<ImVec2> ImGuiWindow_Size;
extern dk2ml::Field<uint8_t> ImGuiWindow_DC;
extern dk2ml::Field<ImVec2> ImGuiWindowTempData_CursorPos;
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
extern dk2ml::Enum FlagSlowMo;
extern dk2ml::Enum FlagPaused;
extern dk2ml::Enum CGameFlagReplaying;
extern dk2ml::Enum GameStateRunning;
extern dk2ml::Enum GameStateEnded;
extern dk2ml::Enum FlagDeploy;
extern dk2ml::Enum CmdChatMsg;
extern dk2ml::Enum ScmdChatMsg;
extern dk2ml::Enum NetMaskAll;
extern dk2ml::Enum ColWorld;
extern dk2ml::Enum ColSolid;
extern dk2ml::Enum ColMovementBlock;
extern dk2ml::Enum ColInaccessible;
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
extern dk2ml::Enum ImGuiCol_ChildBg;
extern dk2ml::Enum ImGuiCol_PopupBg;
extern dk2ml::Enum ImGuiCol_TitleBg;
extern dk2ml::Enum ImGuiCol_TitleBgActive;
extern dk2ml::Enum ImGuiCol_Text;

// Safe helpers (every optional field & enum checked with .Resolved())
void SetNextWindowPos(float x, float y, int cond, float pivotX = 0.0f, float pivotY = 0.0f);
void SetNextWindowSize(float w, float h, int cond);
bool GetImGuiMousePos(ImVec2& outPos, ImVec2& outDisplay);
bool GetCurrentImGuiWindowSize(ImVec2& outSize);
bool GetCurrentImGuiCursorScreenPos(ImVec2& outPos);
bool WantImGuiKeyboardCapture();
bool WantImGuiMouseCapture();
bool ShouldCaptureImGuiInput(bool anyInteractiveWindowOpen, bool waitingKeyBind);

} // namespace tps::sym
