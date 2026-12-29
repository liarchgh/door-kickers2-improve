#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tps {

// ============================================================================
// Game engine POD mirrors (verified via symtest --type against v1.16 PDB)
// ============================================================================

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Mat4 {
    float m[16] = {};
};

struct ImVec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct ImVec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

// Mirrors game's List<T> (24 bytes on x64)
template <typename T>
struct GameList {
    int32_t m_size;
    int32_t _pad0;
    T* m_list;
    int32_t m_elements;
    uint8_t m_bUserMemory;
    uint8_t _pad1[3];
};
static_assert(sizeof(GameList<Vec3>) == 24, "GameList<T> must be 24 bytes");

// Mirrors game's LinkedList<T> (32 bytes on x64)
template <typename T>
struct GameLinkedList {
    GameLinkedList<T>* head;
    GameLinkedList<T>* next;
    GameLinkedList<T>* prev;
    T* owner;
};
static_assert(sizeof(GameLinkedList<void>) == 32, "GameLinkedList<T> must be 32 bytes");

// Mirrors game's sActionWP (84 bytes on x64)
struct RawActionWP {
    int32_t type = 0;            // eActionType
    uint32_t targetId = 0;
    Vec3 direction{};
    Vec3 v1{};
    Vec3 v2{};
    int32_t inventoryItem = 0;   // Inventory::eType
    uint32_t ownerId = 0;
    uint32_t flags = 0;          // eActionWaypointFlags
    int32_t gocode = 0;          // eGoCode
    Vec3 origin{};
    int32_t wpIndex = -1;
    int32_t state = 0;
    int16_t waitForClearTime = 0;
    int16_t _pad = 0;
};
static_assert(sizeof(RawActionWP) == 84, "RawActionWP must be 84 bytes");

// ============================================================================
// Mod domain data models
// ============================================================================

enum class Language : int {
    Auto = 0,
    ZhCN = 1,
    EnUS = 2,
};

enum class CoopSpeedPermission : int {
    HostOnly = 0,
    HostWithVote = 1,
    AnyPlayer = 2,
};

struct ModConfig {
    Language language = Language::Auto;
    bool enablePlanStaging = true;
    bool enableMultiAction = true;
    bool enableSquadFormation = true;
    bool enableSyncPoints = true;
    bool enableSpeedControl = true;
    bool enablePathHover = true;
    bool enableExtendedZoom = true;

    CoopSpeedPermission coopSpeedPerm = CoopSpeedPermission::HostWithVote;
    float defaultFormationSpacing = 1.25f;
    float hoverHitRadiusPx = 18.0f;
    float defaultCustomSpeed = 2.0f;
    float savedSpeedMultiplier = 1.0f;
    float maxZoomInFactor = 3.0f;
    float panelBgAlpha = 0.88f;
    float panelWidth = 900.0f;
    float panelHeight = 740.0f;
    bool showHudSpeedBar = true;
    bool showOverlayBadges = true;

    // Virtual-key codes (rebindable via dk2ml options or in-mission panel)
    int vkTogglePanel = 0x78;     // F9 (avoids DevMode F8)
    int vkSpeedUp = 0x6B;         // VK_ADD (Numpad +)
    int vkSpeedDown = 0x6D;       // VK_SUBTRACT (Numpad -)
    int vkSpeedToggle = 0x6A;     // VK_MULTIPLY (Numpad *)
    int vkQuickSavePlan = 0x79;   // F10
    int vkQuickLoadPlan = 0x7A;   // F11
    static constexpr uint32_t kModCtrl = 1u << 0;
    static constexpr uint32_t kModShift = 1u << 1;
    static constexpr uint32_t kModAlt = 1u << 2;
    uint32_t splitMergeModifiers = kModCtrl; // 0=None, 1=Ctrl, 2=Shift, 4=Alt (combinable)
    int vkSquadSplitMerge = 0x47;            // Ctrl+G
    int vkSquadModifier = 0x12;   // VK_MENU (Alt) — rebindable: Alt(0x12) / Ctrl(0x11) / Shift(0x10)
    int vkUndo = 0x5A;            // Ctrl+Z
    int vkRedo = 0x59;            // Ctrl+Y
};

enum class StatusIconKind : int {
    None = 0,
    Concealed = 1,
    Suspicious = 2,
    Spotted = 3,
    InShadow = 4,
    Crouch = 5,
    Standing = 6,
    Sprint = 7,
    Silent = 8,
    AlwaysWait = 9,
    SpeedSync = 10,
    GoCode = 11,
    MultiAction = 12,
    SyncPoint = 13,
};

struct GameIconInfo {
    void* texId = nullptr; // OpenGL GLuint cast to ImTextureID
    ImVec2 uv0{0.0f, 0.0f};
    ImVec2 uv1{1.0f, 1.0f};
    bool valid = false;
};

// Lightweight snapshot of a single trooper read from engine
struct TrooperSnapshot {
    uint32_t entityId = 0;
    std::string name;
    Vec3 origin{};
    Vec3 aimDir{};
    uint32_t ownerMask = 0;
    uint32_t colorIndex = 0;
    bool controllable = false;
    bool localControlled = false;
    bool crouched = false;
    bool sprinting = false;
    bool syncingSpeed = false;
    bool silent = false;
    bool alwaysWait = false;
    bool concealed = false;
    bool spotted = false;
    float health = 100.0f;
    int32_t currentWpIndex = 0;
    std::vector<Vec3> pathPoints;
    std::vector<RawActionWP> actions;
    std::vector<std::string> equipmentNames; // inventory items with quantity > 0
};

// Feature 2: Multi-action queue item on a single waypoint
struct QueuedAction {
    uint32_t queueItemId = 0;
    int32_t actionType = 0;       // eActionType
    uint32_t targetEntityId = 0;
    int32_t inventoryItem = 0;
    Vec3 direction{};
    Vec3 targetPos{};             // v1 (e.g. grenade target / look-at point)
    Vec3 extraVec{};              // v2
    int32_t goCode = 0;
    int16_t waitForClearTime = 0;
};

struct WaypointActionQueue {
    uint32_t trooperId = 0;
    int32_t wpIndex = -1;
    Vec3 anchorPos{};
    int32_t activeIndex = 0;      // index currently mounted on the game's ActionWP
    bool completed = false;
    bool hasNativeFirst = false;  // true when Action #1 is a native ActionWP and items[] are follow-ups (#2, #3...)
    std::vector<QueuedAction> items;
};

// Feature 3: Squad & Formation models
enum class FormationType : int {
    Column = 0,         // Single file
    DoubleColumn = 1,   // Two parallel files
    Line = 2,           // Line abreast
    Wedge = 3,          // V-formation
    Staggered = 4,      // Alternating left/right file
};

enum class SingleOpAssignMode : int {
    AutoBest = 0,
    Manual = 1,
};

struct SquadSplitSegment {
    int32_t splitWpIndex = -1;
    int32_t mergeWpIndex = -1;    // -1 while split is still open
    bool autoSyncAtMerge = true;
    uint32_t mergeSyncId = 0;
};

struct SingleOpAssignment {
    int32_t leaderWpIndex = -1;
    uint32_t targetEntityId = 0;
    int32_t actionType = 0;
    SingleOpAssignMode mode = SingleOpAssignMode::AutoBest;
    uint32_t assignedTrooperId = 0;
};

struct SquadGroup {
    uint32_t squadId = 0;
    std::string name;
    std::vector<uint32_t> memberIds; // index 0 is leader
    FormationType formation = FormationType::Column;
    float spacing = 1.25f;
    bool active = true;
    std::vector<SquadSplitSegment> splits;
    std::vector<SingleOpAssignment> singleOps;
};

// Feature 4: Custom Sync Points
enum class SyncPointMode : int {
    WaitForTarget = 0, // Waiter(s) wait until trigger trooper(s) pass trigger node(s)
    AllReachBarrier = 1, // All participants reach their own nodes, then release together
};

struct SyncParticipant {
    uint32_t trooperId = 0;
    int32_t wpIndex = -1;
    Vec3 anchorPos{};
    bool isTriggerOnly = false; // for WaitForTarget: true = trigger (not blocked), false = waiter
    bool arrived = false;
};

struct SyncPointRule {
    uint32_t syncId = 0;        // S1, S2, ...
    std::string label;
    SyncPointMode mode = SyncPointMode::AllReachBarrier;
    int32_t delayMs = 0;        // optional post-condition delay (0..10000 ms)
    int32_t satisfiedAtMs = -1; // gameTime when arrival condition first became true
    bool released = false;
    std::vector<SyncParticipant> participants;
};

// Feature 1: Staged Plan
struct StagedTrooperPlan {
    uint32_t trooperId = 0;
    std::string trooperName;
    std::vector<Vec3> waypoints;
    std::vector<RawActionWP> nativeActions;
};

struct StagedPlan {
    uint32_t formatVersion = 1;
    std::string slotId;
    std::string displayName;
    std::string mapKey;
    std::string savedAtIso;
    std::vector<StagedTrooperPlan> troopers;
    std::vector<WaypointActionQueue> multiActions;
    std::vector<SyncPointRule> syncRules;
    std::vector<SquadGroup> squads;
};

// Feature 6: Path Hover simulated state
struct HoverPathInfo {
    bool valid = false;
    uint32_t trooperId = 0;
    std::string trooperName;
    uint32_t squadId = 0;
    int32_t segmentIndex = -1;
    int32_t nearestWpIndex = -1;
    Vec3 worldPos{};
    ImVec2 screenPos{};

    // Predicted trooper states at the hovered point
    bool isConcealed = false;
    bool isSpotted = false;
    bool isCrouched = false;
    bool isSprinting = false;
    bool isSilent = false;
    bool isAlwaysWait = false;
    bool isSpeedSync = false;
    int32_t lookMode = 0;         // 0=free, 1=dir, 2=locked_dir, 3=point
    int32_t pendingGoCode = 0;
    float estimatedEtaSec = 0.0f;
    float distanceFromTrooperM = 0.0f;

    std::vector<int32_t> queuedActionTypes;
    std::vector<uint32_t> activeSyncIds;
};

} // namespace tps
