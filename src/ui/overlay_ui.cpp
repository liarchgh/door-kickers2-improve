#include "ui/overlay_ui.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/config.h"
#include "core/game_bridge.h"
#include "core/i18n.h"
#include "core/symbols.h"
#include "core/types.h"
#include "features/multi_action.h"
#include "features/plan_staging.h"
#include "features/speed_control.h"
#include "features/squad_formation.h"
#include "features/sync_points.h"
#include "net/net_bus.h"

namespace tps::ui {
namespace {

using Clock = std::chrono::steady_clock;

// ============================================================================
// Small formatting / color helpers
// ============================================================================

std::string Fmt(const char* fmt, ...) {
    if (!fmt) return std::string();
    char stackBuf[2048];
    va_list args;
    va_start(args, fmt);
    int needed = std::vsnprintf(stackBuf, sizeof(stackBuf), fmt, args);
    va_end(args);
    if (needed <= 0) return std::string();
    if (static_cast<size_t>(needed) < sizeof(stackBuf)) {
        return std::string(stackBuf, static_cast<size_t>(needed));
    }
    std::vector<char> big(static_cast<size_t>(needed) + 1, '\0');
    va_start(args, fmt);
    std::vsnprintf(big.data(), big.size(), fmt, args);
    va_end(args);
    return std::string(big.data(), static_cast<size_t>(needed));
}

std::string St(const char* key) {
    const char* s = i18n::Tr(key);
    return s ? std::string(s) : std::string();
}

constexpr uint32_t Rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(r);
}

uint32_t WithAlpha(uint32_t col, uint8_t a) {
    return (col & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
}

const ImVec4 kColNormal{0.93f, 0.95f, 0.98f, 1.0f};
const ImVec4 kColGold{1.0f, 0.80f, 0.30f, 1.0f};
const ImVec4 kColMuted{0.66f, 0.72f, 0.80f, 1.0f};
const ImVec4 kColWarn{1.0f, 0.58f, 0.30f, 1.0f};
const ImVec4 kColCyan{0.42f, 0.84f, 1.0f, 1.0f};
const ImVec4 kColGreen{0.52f, 0.92f, 0.62f, 1.0f};

const uint32_t kGoldU32 = Rgba(255, 200, 80);
const uint32_t kCyanU32 = Rgba(82, 204, 255);
const uint32_t kGreenU32 = Rgba(96, 224, 138);
const uint32_t kOrangeU32 = Rgba(255, 168, 64);

constexpr int kQuickSlotCount = 5;

// eActionType / eGoCode ordinals (the updated ABI header exposes no enum bindings for these).
constexpr int32_t kActionReloadWeapon = 1;
constexpr int32_t kActionSwitchWeapon = 2;
constexpr int32_t kActionHide = 3;
constexpr int32_t kActionLookAtDir = 4;
constexpr int32_t kActionLookAtDirLocked = 5;
constexpr int32_t kActionLookAtPoint = 6;
constexpr int32_t kActionWaitForGoCode = 7;
constexpr int32_t kActionSprintToggle = 8;
constexpr int32_t kActionCrouchToggle = 9;
constexpr int32_t kActionGoSilentToggle = 10;
constexpr int32_t kActionAlwaysWaitToggle = 11;
constexpr int32_t kActionSpeedSyncToggle = 12;
constexpr int32_t kActionDoorKick = 20;
constexpr int32_t kActionDoorOpen = 21;
constexpr int32_t kActionDoorClose = 22;
constexpr int32_t kActionThrowGrenade = 23;
constexpr int32_t kActionPlantExplosives = 24;
constexpr int32_t kActionSpyCamera = 26;
constexpr int32_t kActionDynamicHammer = 29;
constexpr int32_t kActionPickLock = 30;
constexpr int32_t kActionTimebombDefuse = 33;
constexpr int32_t kActionBoltCutter = 35;
constexpr int32_t kActionInteract = 39;
constexpr int32_t kGoCodeA = 1;

float EstimateTextWidthPx(const std::string& text) {
    float width = 0.0f;
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            width += 7.0f;
            i += 1;
        } else if ((c & 0xE0) == 0xC0) {
            width += 13.0f;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            width += 13.0f;
            i += 3;
        } else {
            width += 13.0f;
            i += 4;
        }
    }
    return width;
}

std::string SpeedText(float speed) {
    if (!std::isfinite(speed)) speed = 1.0f;
    if (speed < 0.0f) speed = 0.0f;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(speed));
    std::string s(buf);
    size_t dot = s.find('.');
    if (dot != std::string::npos) {
        while (s.size() > dot + 2 && s.back() == '0') s.pop_back();
    }
    s += 'x';
    return s;
}

// ============================================================================
// Resolved ImGui / ImDrawList wrappers (never call an unresolved binding)
// ============================================================================

int Mask(std::initializer_list<const dk2ml::Enum*> flags) {
    int out = 0;
    for (const dk2ml::Enum* f : flags) {
        if (f && f->Resolved()) out |= static_cast<int>(f->Get());
    }
    return out;
}

int CondAlways() {
    return sym::ImGuiCond_Always.Resolved() ? static_cast<int>(sym::ImGuiCond_Always.Get()) : 0;
}

int CondFirstUseEver() {
    return sym::ImGuiCond_FirstUseEver.Resolved() ? static_cast<int>(sym::ImGuiCond_FirstUseEver.Get()) : 0;
}

ImVec2 DisplaySize() {
    ImVec2 mouse{}, disp{};
    if (sym::GetImGuiMousePos(mouse, disp)) return disp;
    return ImVec2{1920.0f, 1080.0f};
}

void UiText(const std::string& text) {
    if (sym::ImGui_Text.Resolved()) sym::ImGui_Text("%s", text.c_str());
}

void UiTextColored(const ImVec4& color, const std::string& text) {
    if (sym::ImGui_TextColored.Resolved()) sym::ImGui_TextColored(&color, "%s", text.c_str());
}

void UiTextWrapped(const std::string& text) {
    if (sym::ImGui_TextWrapped.Resolved()) sym::ImGui_TextWrapped("%s", text.c_str());
}

void UiSameLine() {
    if (sym::ImGui_SameLine.Resolved()) sym::ImGui_SameLine(0.0f, -1.0f);
}

void UiSeparator() {
    if (sym::ImGui_Separator.Resolved()) sym::ImGui_Separator();
}

bool UiButton(const std::string& visible, const std::string& id) {
    if (!sym::ImGui_Button.Resolved()) return false;
    std::string label = visible;
    if (!id.empty()) {
        label += "##";
        label += id;
    }
    ImVec2 size{0.0f, 0.0f};
    return sym::ImGui_Button(label.c_str(), &size);
}

bool UiSelectable(const std::string& visible, const std::string& id, bool selected) {
    if (!sym::ImGui_Selectable.Resolved()) return false;
    std::string label = visible;
    if (!id.empty()) {
        label += "##";
        label += id;
    }
    ImVec2 size{0.0f, 0.0f};
    return sym::ImGui_Selectable(label.c_str(), selected, 0, &size);
}

bool UiCheckbox(const std::string& visible, const std::string& id, bool* value) {
    if (!sym::ImGui_Checkbox.Resolved() || !value) return false;
    std::string label = visible;
    if (!id.empty()) {
        label += "##";
        label += id;
    }
    return sym::ImGui_Checkbox(label.c_str(), value);
}

bool UiSliderFloat(const std::string& visible, const std::string& id, float* value, float minValue, float maxValue,
                   const char* format) {
    if (!sym::ImGui_SliderScalar.Resolved() || !sym::ImGuiDataType_Float.Resolved() || !value) return false;
    std::string label = visible;
    if (!id.empty()) {
        label += "##";
        label += id;
    }
    int dataType = static_cast<int>(sym::ImGuiDataType_Float.Get());
    float lo = minValue;
    float hi = maxValue;
    return sym::ImGui_SliderScalar(label.c_str(), dataType, value, &lo, &hi, format ? format : "%.2f", 0);
}

bool UiTabItemBegin(const std::string& visible, const std::string& id) {
    if (!sym::ImGui_BeginTabItem.Resolved() || !sym::ImGui_EndTabItem.Resolved()) return false;
    std::string label = visible + "###" + id;
    return sym::ImGui_BeginTabItem(label.c_str(), nullptr, 0);
}

void UiTabItemEnd() {
    if (sym::ImGui_EndTabItem.Resolved()) sym::ImGui_EndTabItem();
}

// RAII pairing for window Begin/End; End must run even when Begin returns false.
class WindowScope {
  public:
    WindowScope(const std::string& name, bool* pOpen, int flags) {
        if (sym::ImGui_Begin.Resolved()) {
            began_ = true;
            visible_ = sym::ImGui_Begin(name.c_str(), pOpen, flags);
        }
    }
    ~WindowScope() {
        if (began_ && sym::ImGui_End.Resolved()) sym::ImGui_End();
    }
    WindowScope(const WindowScope&) = delete;
    WindowScope& operator=(const WindowScope&) = delete;
    explicit operator bool() const { return visible_; }

  private:
    bool began_ = false;
    bool visible_ = false;
};

struct Draw2D {
    void* dl = nullptr;
    bool line = false;
    bool circle = false;
    bool circleFilled = false;
    bool rect = false;
    bool rectFilled = false;
    bool text = false;

    explicit operator bool() const { return dl != nullptr; }
    bool HasAny() const { return line || circle || circleFilled || rect || rectFilled || text; }

    void Line(const ImVec2& a, const ImVec2& b, uint32_t col, float thickness) const {
        if (line && dl) sym::ImDrawList_AddLine(dl, &a, &b, col, thickness);
    }
    void Circle(const ImVec2& center, float radius, uint32_t col, int segments, float thickness) const {
        if (circle && dl) sym::ImDrawList_AddCircle(dl, &center, radius, col, segments, thickness);
    }
    void CircleFilled(const ImVec2& center, float radius, uint32_t col, int segments) const {
        if (circleFilled && dl) sym::ImDrawList_AddCircleFilled(dl, &center, radius, col, segments);
    }
    void Rect(const ImVec2& minPt, const ImVec2& maxPt, uint32_t col, float rounding, int flags,
              float thickness) const {
        if (rect && dl) sym::ImDrawList_AddRect(dl, &minPt, &maxPt, col, rounding, flags, thickness);
    }
    void RectFilled(const ImVec2& minPt, const ImVec2& maxPt, uint32_t col, float rounding, int flags) const {
        if (rectFilled && dl) sym::ImDrawList_AddRectFilled(dl, &minPt, &maxPt, col, rounding, flags);
    }
};

Draw2D AcquireDraw2D() {
    Draw2D d;
    if (!sym::ImGui_GetForegroundDrawList.Resolved()) return d;
    d.dl = sym::ImGui_GetForegroundDrawList();
    if (!d.dl) return d;
    d.line = sym::ImDrawList_AddLine.Resolved();
    d.circle = sym::ImDrawList_AddCircle.Resolved();
    d.circleFilled = sym::ImDrawList_AddCircleFilled.Resolved();
    d.rect = sym::ImDrawList_AddRect.Resolved();
    d.rectFilled = sym::ImDrawList_AddRectFilled.Resolved();
    d.text = sym::ImDrawList_AddText.Resolved();
    return d;
}

bool OnScreen(const ImVec2& p, const ImVec2& display, float margin) {
    return p.x >= -margin && p.y >= -margin && p.x <= display.x + margin && p.y <= display.y + margin;
}

// Draws a centered text tag with a dark pill directly on the foreground draw list (no ImGui window).
void DrawFloatingText(const Draw2D& d, const std::string& text, float centerX, float centerY, uint32_t textColor) {
    if (text.empty() || !d.dl || !d.text || !sym::ImDrawList_AddText.Resolved()) return;
    const float textW = EstimateTextWidthPx(text);
    const float textH = 13.0f;
    const ImVec2 minPt{centerX - textW * 0.5f - 6.0f, centerY - textH * 0.5f - 3.0f};
    const ImVec2 maxPt{centerX + textW * 0.5f + 6.0f, centerY + textH * 0.5f + 3.0f};
    d.RectFilled(minPt, maxPt, Rgba(8, 12, 20, 170), 4.0f, 0);
    const ImVec2 pos{centerX - textW * 0.5f, centerY - textH * 0.5f};
    sym::ImDrawList_AddText(d.dl, &pos, textColor, text.c_str(), nullptr);
}

// ============================================================================
// Runtime UI state
// ============================================================================

struct DraftParticipant {
    uint32_t trooperId = 0;
    int32_t wpIndex = 0;
};

struct UiRuntime {
    bool mainOpen = false;

    std::string toastText;
    Clock::time_point toastExpiry{};

    // Plan staging
    bool quickSlotInit = false;
    int quickSlot = 0;
    std::string selectedSlotId = "quick_1";
    std::string selectedSlotName;
    std::vector<plan_staging::SlotSummary> slotsCache;
    Clock::time_point slotsNextRefresh{};

    // Multi-action queue / selected trooper shared with other tabs
    uint32_t selectedTrooperId = 0;
    int32_t selectedWpIndex = 0;
    int selectedActionIdx = 0;

    // Squad & formation
    uint32_t activeSquadSeen = 0xFFFFFFFFu;
    FormationType formationChoice = FormationType::Column;
    float formationSpacing = 1.25f;
    bool autoSyncMerge = true;
    int32_t squadLeaderWp = 0;
    bool singleOpAuto = true;
    int singleOpActionIdx = 0;
    uint32_t manualOperatorId = 0;

    // Sync points
    SyncPointMode syncCreateMode = SyncPointMode::WaitForTarget;
    uint32_t syncWaiterId = 0;
    int32_t syncWaiterWp = 0;
    uint32_t syncTriggerId = 0;
    int32_t syncTriggerWp = 0;
    float syncWaitDelaySec = 0.0f;
    float syncBarrierDelaySec = 0.0f;
    std::vector<DraftParticipant> barrierDraft;
};

UiRuntime g_ui;
static char s_namedSlotBuf[64] = "";

// ============================================================================
// Domain helpers
// ============================================================================

const TrooperSnapshot* FindTrooper(const std::vector<TrooperSnapshot>& list, uint32_t id) {
    if (id == 0) return nullptr;
    for (const auto& t : list) {
        if (t.entityId == id) return &t;
    }
    return nullptr;
}

std::string TrimAsciiWhitespace(const char* raw) {
    if (!raw) return std::string();
    std::string text(raw);
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) --end;
    return text.substr(begin, end - begin);
}

// Prefer the live local entity ID; fall back to trooper name when a mission restart shifted IDs.
uint32_t ResolveStagedTrooperId(const StagedTrooperPlan& tp, const std::vector<TrooperSnapshot>& troopers) {
    if (tp.trooperId != 0) {
        for (const auto& t : troopers) {
            if (t.localControlled && t.entityId == tp.trooperId) return t.entityId;
        }
    }
    if (!tp.trooperName.empty()) {
        for (const auto& t : troopers) {
            if (t.localControlled && t.name == tp.trooperName) return t.entityId;
        }
    }
    return 0;
}

// Rewrites saved trooper IDs in staged metadata to the live IDs resolved during recall.
void RemapPlanTrooperIds(StagedPlan& plan, const std::unordered_map<uint32_t, uint32_t>& idMap) {
    if (idMap.empty()) return;
    auto remap = [&idMap](uint32_t savedId) -> uint32_t {
        const auto it = idMap.find(savedId);
        return it == idMap.end() ? savedId : it->second;
    };
    for (auto& queue : plan.multiActions) queue.trooperId = remap(queue.trooperId);
    for (auto& rule : plan.syncRules) {
        for (auto& participant : rule.participants) participant.trooperId = remap(participant.trooperId);
    }
    for (auto& squad : plan.squads) {
        for (auto& memberId : squad.memberIds) memberId = remap(memberId);
        for (auto& op : squad.singleOps) op.assignedTrooperId = remap(op.assignedTrooperId);
    }
}

bool ContainsId(const std::vector<uint32_t>& ids, uint32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::string TrooperName(const TrooperSnapshot& t) {
    if (!t.name.empty()) return t.name;
    std::string fmt = St("label_trooper_id_fmt");
    return Fmt(fmt.c_str(), static_cast<unsigned int>(t.entityId));
}

std::string TrooperNameById(const std::vector<TrooperSnapshot>& list, uint32_t id) {
    if (const TrooperSnapshot* t = FindTrooper(list, id)) return TrooperName(*t);
    std::string fmt = St("label_trooper_id_fmt");
    return Fmt(fmt.c_str(), static_cast<unsigned int>(id));
}

std::string SquadName(const SquadGroup& sq) {
    if (!sq.name.empty()) return sq.name;
    std::string fmt = St("label_squad_id_fmt");
    return Fmt(fmt.c_str(), static_cast<unsigned int>(sq.squadId));
}

void ClampWp(int32_t& wpIndex, int count) {
    if (count <= 0) {
        wpIndex = 0;
    } else if (wpIndex < 0) {
        wpIndex = 0;
    } else if (wpIndex >= count) {
        wpIndex = count - 1;
    }
}

void EnsureSelectedTrooper(const std::vector<TrooperSnapshot>& troopers) {
    if (troopers.empty()) {
        g_ui.selectedTrooperId = 0;
        return;
    }
    if (FindTrooper(troopers, g_ui.selectedTrooperId)) return;
    const TrooperSnapshot* pick = nullptr;
    for (const auto& t : troopers) {
        if (t.localControlled) {
            pick = &t;
            break;
        }
    }
    if (!pick) pick = &troopers.front();
    g_ui.selectedTrooperId = pick->entityId;
    g_ui.selectedWpIndex = 0;
}

std::string QuickSlotId(int slot) {
    return "quick_" + std::to_string(slot + 1);
}

int QuickSlotFromId(const std::string& id) {
    if (id.size() == 7 && id.compare(0, 6, "quick_") == 0 && id[6] >= '1' && id[6] < '1' + kQuickSlotCount) {
        return static_cast<int>(id[6] - '1');
    }
    return -1;
}

void BroadcastQueues() {
    net::Broadcast(net::MsgType::MultiActionSync, multi_action::EncodeAllQueues());
}

void BroadcastRules() {
    net::Broadcast(net::MsgType::SyncRuleSync, sync_points::EncodeAllRules());
}

void BroadcastSquads() {
    net::Broadcast(net::MsgType::SquadSync, squad_formation::EncodeAllSquads());
}

void BroadcastSpeed() {
    net::Broadcast(net::MsgType::SpeedSync, speed_control::EncodeSpeedSync(speed_control::GetTargetMultiplier()));
}

// Ordered list of eActionType ordinals offered by the action picker.
std::vector<int32_t> BuildActionChoices() {
    static constexpr int32_t kOrder[] = {
        kActionCrouchToggle,    kActionSprintToggle,    kActionGoSilentToggle,
        kActionAlwaysWaitToggle, kActionSpeedSyncToggle, kActionHide,
        kActionReloadWeapon,    kActionSwitchWeapon,    kActionWaitForGoCode,
        kActionLookAtDir,       kActionLookAtDirLocked, kActionLookAtPoint,
        kActionDoorOpen,        kActionDoorKick,        kActionDoorClose,
        kActionThrowGrenade,    kActionPlantExplosives, kActionSpyCamera,
        kActionPickLock,        kActionBoltCutter,      kActionDynamicHammer,
        kActionTimebombDefuse,  kActionInteract,
    };
    return std::vector<int32_t>(kOrder, kOrder + sizeof(kOrder) / sizeof(kOrder[0]));
}

std::vector<int32_t> BuildSingleOpChoices() {
    std::vector<int32_t> all = BuildActionChoices();
    std::vector<int32_t> out;
    for (int32_t a : all) {
        if (squad_formation::IsSingleOperatorAction(a)) out.push_back(a);
    }
    if (!out.empty()) return out;
    // Feature reports no explicit subset yet: offer the common interaction actions.
    constexpr int32_t kFallback[] = {
        kActionDoorOpen,         kActionDoorKick,         kActionDoorClose,
        kActionPickLock,         kActionBoltCutter,       kActionDynamicHammer,
        kActionTimebombDefuse,   kActionPlantExplosives,  kActionSpyCamera,
        kActionInteract,
    };
    for (int32_t v : kFallback) {
        if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

bool TrooperCombo(const std::string& id, const std::vector<TrooperSnapshot>& troopers, uint32_t& selectedId,
                  const char* placeholderKey) {
    if (!sym::ImGui_BeginCombo.Resolved() || !sym::ImGui_EndCombo.Resolved()) return false;
    const TrooperSnapshot* current = FindTrooper(troopers, selectedId);
    std::string preview = current ? TrooperName(*current) : St(placeholderKey);
    std::string comboId = "##tps_combo_" + id;
    bool changed = false;
    if (sym::ImGui_BeginCombo(comboId.c_str(), preview.c_str(), 0)) {
        for (const auto& t : troopers) {
            std::string itemId = id + "_" + std::to_string(t.entityId);
            if (UiSelectable(TrooperName(t), itemId, t.entityId == selectedId)) {
                if (selectedId != t.entityId) {
                    selectedId = t.entityId;
                    changed = true;
                }
            }
        }
        sym::ImGui_EndCombo();
    }
    return changed;
}

void DrawWpStepper(const std::string& idPrefix, const TrooperSnapshot* t, int32_t& wpIndex) {
    if (!t) return;
    int count = static_cast<int>(t->pathPoints.size());
    if (count <= 0) {
        UiTextColored(kColMuted, St("common_no_waypoints"));
        return;
    }
    ClampWp(wpIndex, count);
    if (UiButton("<", idPrefix + "_prev")) {
        if (wpIndex > 0) --wpIndex;
    }
    UiSameLine();
    std::string fmt = St("common_wp_fmt");
    UiText(Fmt(fmt.c_str(), wpIndex + 1, count));
    UiSameLine();
    if (UiButton(">", idPrefix + "_next")) {
        if (wpIndex + 1 < count) ++wpIndex;
    }
}

// ============================================================================
// Tab 1: Plan Staging
// ============================================================================

void RefreshSlots(bool force) {
    Clock::time_point now = Clock::now();
    if (!force && now < g_ui.slotsNextRefresh) return;
    g_ui.slotsCache = plan_staging::ListSlotsForCurrentMap();
    g_ui.slotsNextRefresh = now + std::chrono::seconds(1);
}

void RenderPlanTab(const std::vector<TrooperSnapshot>& troopers) {
    if (!g_ui.quickSlotInit) {
        g_ui.quickSlot = std::clamp(plan_staging::GetActiveQuickSlot(), 0, kQuickSlotCount - 1);
        g_ui.quickSlotInit = true;
        g_ui.selectedSlotId = QuickSlotId(g_ui.quickSlot);
        g_ui.selectedSlotName.clear();
    }
    EnsureSelectedTrooper(troopers);
    RefreshSlots(false);

    UiText(St("plan_quick_slots"));
    for (int i = 0; i < kQuickSlotCount; ++i) {
        if (i > 0) UiSameLine();
        std::string visible = std::to_string(i + 1);
        if (g_ui.quickSlot == i) visible = "[" + visible + "]";
        if (UiButton(visible, "plan_quick_" + std::to_string(i))) {
            g_ui.quickSlot = i;
            plan_staging::SetActiveQuickSlot(i);
            g_ui.selectedSlotId = QuickSlotId(i);
            g_ui.selectedSlotName.clear();
        }
    }

    int targetQuick = QuickSlotFromId(g_ui.selectedSlotId);
    std::string targetName;
    if (targetQuick >= 0) {
        std::string fmt = St("plan_slot_display_fmt");
        targetName = Fmt(fmt.c_str(), targetQuick + 1);
    } else {
        targetName = g_ui.selectedSlotName.empty() ? g_ui.selectedSlotId : g_ui.selectedSlotName;
    }
    std::string targetFmt = St("plan_target_slot_fmt");
    UiTextColored(kColGold, Fmt(targetFmt.c_str(), targetName.c_str()));

    std::string selectedName = TrooperNameById(troopers, g_ui.selectedTrooperId);
    std::string selFmt = St("plan_selected_trooper_fmt");
    UiText(Fmt(selFmt.c_str(), selectedName.c_str()));
    UiSameLine();
    if (TrooperCombo("plan_trooper", troopers, g_ui.selectedTrooperId, "sync_select_trooper")) {
        g_ui.selectedWpIndex = 0;
    }

    UiText(St("plan_named_slot_label"));
    UiSameLine();
    if (sym::ImGui_InputTextEx.Resolved()) {
        const std::string inputLabel = "##tps_plan_named_slot";
        const std::string hint = St("plan_named_slot_hint");
        const ImVec2 inputSize{0.0f, 0.0f};
        sym::ImGui_InputTextEx(inputLabel.c_str(), hint.c_str(), s_namedSlotBuf,
                               static_cast<int>(sizeof(s_namedSlotBuf)), &inputSize, 0, nullptr, nullptr);
    } else {
        UiTextColored(kColMuted, St("plan_named_slot_hint"));
    }
    UiSameLine();
    if (UiButton(St("plan_btn_save_named"), "plan_save_named")) {
        const std::string name = TrimAsciiWhitespace(s_namedSlotBuf);
        if (name.empty()) {
            SetStatusToast(St("toast_named_slot_empty"));
        } else {
            const std::string slotId = "named_" + name;
            if (plan_staging::CaptureAndSaveCurrentPlan(
                    slotId, name, troopers, multi_action::GetAllQueues(), sync_points::GetAllRules(),
                    squad_formation::GetAllSquads())) {
                g_ui.selectedSlotId = slotId;
                g_ui.selectedSlotName = name;
                s_namedSlotBuf[0] = '\0';
                RefreshSlots(true);
                SetStatusToast(St("toast_named_slot_saved"));
            } else {
                SetStatusToast(St("toast_plan_save_failed"));
            }
        }
    }

    if (UiButton(St("plan_btn_save"), "plan_save")) {
        bool ok = plan_staging::CaptureAndSaveCurrentPlan(
            g_ui.selectedSlotId, targetName, troopers, multi_action::GetAllQueues(), sync_points::GetAllRules(),
            squad_formation::GetAllSquads());
        if (ok) {
            SetStatusToast(St("toast_plan_saved"));
            RefreshSlots(true);
        } else {
            SetStatusToast(St("toast_plan_save_failed"));
        }
    }
    UiSameLine();
    if (UiButton(St("plan_btn_load_full"), "plan_load_full")) {
        StagedPlan loaded;
        if (plan_staging::LoadAndPreparePlan(g_ui.selectedSlotId, 0, loaded)) {
            std::unordered_map<uint32_t, uint32_t> resolvedIds;
            for (const auto& tp : loaded.troopers) {
                const uint32_t resolvedId = ResolveStagedTrooperId(tp, troopers);
                if (resolvedId == 0) continue;
                bridge::SubmitTrooperPlanWithActions(resolvedId, tp.waypoints, tp.nativeActions);
                if (tp.trooperId != 0 && resolvedId != tp.trooperId) resolvedIds[tp.trooperId] = resolvedId;
            }
            RemapPlanTrooperIds(loaded, resolvedIds);
            multi_action::ReplaceAllQueues(loaded.multiActions);
            sync_points::ReplaceAllRules(loaded.syncRules);
            squad_formation::ReplaceAllSquads(loaded.squads);
            BroadcastQueues();
            BroadcastRules();
            BroadcastSquads();
            SetStatusToast(St("toast_plan_loaded"));
        } else {
            SetStatusToast(St("toast_plan_load_failed"));
        }
    }

    if (UiButton(St("plan_btn_load_selected"), "plan_load_selected")) {
        uint32_t onlyId = g_ui.selectedTrooperId;
        if (onlyId == 0) {
            SetStatusToast(St("toast_no_trooper_selected"));
        } else {
            StagedPlan loaded;
            if (plan_staging::LoadAndPreparePlan(g_ui.selectedSlotId, 0, loaded)) {
                const StagedTrooperPlan* selectedPlan = nullptr;
                for (const auto& tp : loaded.troopers) {
                    if (ResolveStagedTrooperId(tp, troopers) == onlyId) {
                        selectedPlan = &tp;
                        break;
                    }
                }
                if (selectedPlan) {
                    bridge::SubmitTrooperPlanWithActions(onlyId, selectedPlan->waypoints, selectedPlan->nativeActions);
                    std::vector<WaypointActionQueue> allQueues = multi_action::GetAllQueues();
                    allQueues.erase(
                        std::remove_if(allQueues.begin(), allQueues.end(),
                                       [onlyId](const WaypointActionQueue& q) { return q.trooperId == onlyId; }),
                        allQueues.end());
                    for (const auto& q : loaded.multiActions) {
                        if (q.trooperId != selectedPlan->trooperId) continue;
                        WaypointActionQueue restored = q;
                        restored.trooperId = onlyId;
                        allQueues.push_back(std::move(restored));
                    }
                    multi_action::ReplaceAllQueues(allQueues);
                    BroadcastQueues();
                    SetStatusToast(St("toast_trooper_plan_loaded"));
                } else {
                    SetStatusToast(St("toast_plan_load_failed"));
                }
            } else {
                SetStatusToast(St("toast_plan_load_failed"));
            }
        }
    }
    UiSameLine();
    if (UiButton(St("plan_btn_delete"), "plan_delete")) {
        if (plan_staging::DeleteSlot(g_ui.selectedSlotId)) {
            SetStatusToast(St("toast_slot_deleted"));
            RefreshSlots(true);
        } else {
            SetStatusToast(St("toast_slot_delete_failed"));
        }
    }

    UiSeparator();
    UiText(St("plan_saved_slots"));
    if (g_ui.slotsCache.empty()) {
        UiTextColored(kColMuted, St("plan_no_saved_slots"));
    } else {
        std::string fmt = St("plan_slot_summary_fmt");
        for (const auto& slot : g_ui.slotsCache) {
            std::string name = slot.displayName.empty() ? slot.slotId : slot.displayName;
            std::string line = Fmt(fmt.c_str(), name.c_str(), static_cast<int>(slot.trooperCount),
                                   static_cast<int>(slot.multiActionCount), static_cast<int>(slot.syncRuleCount),
                                   static_cast<int>(slot.squadCount));
            std::string itemId = "plan_slot_" + slot.slotId;
            if (UiSelectable(line, itemId, slot.slotId == g_ui.selectedSlotId)) {
                g_ui.selectedSlotId = slot.slotId;
                g_ui.selectedSlotName = slot.displayName;
                int qi = QuickSlotFromId(slot.slotId);
                if (qi >= 0) {
                    g_ui.quickSlot = qi;
                    plan_staging::SetActiveQuickSlot(qi);
                }
            }
        }
    }
}

// ============================================================================
// Tab 2: Multi-Action Queue
// ============================================================================

void RenderMultiActionTab(const std::vector<TrooperSnapshot>& troopers) {
    if (troopers.empty()) {
        UiTextColored(kColWarn, St("ma_no_troopers"));
        return;
    }
    EnsureSelectedTrooper(troopers);
    UiText(St("ma_section_trooper"));
    for (const auto& t : troopers) {
        std::string name = TrooperName(t);
        std::string id = "ma_trooper_" + std::to_string(t.entityId);
        if (UiSelectable(name, id, t.entityId == g_ui.selectedTrooperId)) {
            if (g_ui.selectedTrooperId != t.entityId) {
                g_ui.selectedTrooperId = t.entityId;
                g_ui.selectedWpIndex = 0;
            }
        }
    }

    const TrooperSnapshot* trooper = FindTrooper(troopers, g_ui.selectedTrooperId);
    if (!trooper) return;
    int wpCount = static_cast<int>(trooper->pathPoints.size());
    UiSeparator();
    UiText(St("ma_section_waypoint"));
    if (wpCount <= 0) {
        UiTextColored(kColWarn, St("common_no_waypoints"));
        return;
    }
    ClampWp(g_ui.selectedWpIndex, wpCount);
    if (UiButton("<", "ma_wp_prev")) {
        if (g_ui.selectedWpIndex > 0) --g_ui.selectedWpIndex;
    }
    UiSameLine();
    {
        std::string fmt = St("common_wp_fmt");
        UiText(Fmt(fmt.c_str(), g_ui.selectedWpIndex + 1, wpCount));
    }
    UiSameLine();
    if (UiButton(">", "ma_wp_next")) {
        if (g_ui.selectedWpIndex + 1 < wpCount) ++g_ui.selectedWpIndex;
    }

    UiSeparator();
    UiText(St("ma_section_add_action"));
    std::vector<int32_t> choices = BuildActionChoices();
    if (choices.empty()) {
        UiTextColored(kColWarn, St("ma_no_actions_available"));
    } else {
        if (g_ui.selectedActionIdx < 0 || g_ui.selectedActionIdx >= static_cast<int>(choices.size())) {
            g_ui.selectedActionIdx = 0;
        }
        const int32_t chosenType = choices[static_cast<size_t>(g_ui.selectedActionIdx)];
        if (sym::ImGui_BeginCombo.Resolved() && sym::ImGui_EndCombo.Resolved()) {
            if (sym::ImGui_BeginCombo("##tps_ma_action_combo", i18n::ActionTypeLabel(chosenType), 0)) {
                for (size_t i = 0; i < choices.size(); ++i) {
                    std::string itemId = "ma_action_" + std::to_string(i);
                    if (UiSelectable(i18n::ActionTypeLabel(choices[i]), itemId,
                                     static_cast<int>(i) == g_ui.selectedActionIdx)) {
                        g_ui.selectedActionIdx = static_cast<int>(i);
                    }
                }
                sym::ImGui_EndCombo();
            }
        }
        UiSameLine();
        if (UiButton(St("ma_btn_add_action"), "ma_add")) {
            QueuedAction action;
            action.actionType = chosenType;
            if (chosenType == kActionWaitForGoCode) {
                action.goCode = kGoCodeA;
            }
            const Vec3 anchor = trooper->pathPoints[static_cast<size_t>(g_ui.selectedWpIndex)];
            uint32_t queueItemId =
                multi_action::AppendAction(trooper->entityId, g_ui.selectedWpIndex, anchor, action);
            if (queueItemId != 0) {
                BroadcastQueues();
                SetStatusToast(St("toast_action_queued"));
            } else {
                SetStatusToast(St("toast_action_queue_failed"));
            }
        }
    }

    UiSeparator();
    UiText(St("ma_section_queue"));
    WaypointActionQueue queueCopy;
    bool hasQueue = false;
    if (const WaypointActionQueue* q = multi_action::FindQueue(trooper->entityId, g_ui.selectedWpIndex)) {
        queueCopy = *q;
        hasQueue = true;
    }
    if (!hasQueue || queueCopy.items.empty()) {
        UiTextColored(kColMuted, St("ma_queue_empty"));
        return;
    }

    bool anyChanged = false;
    bool anyFailed = false;
    std::string itemFmt = St("ma_queue_item_fmt");
    for (size_t i = 0; i < queueCopy.items.size(); ++i) {
        const QueuedAction& item = queueCopy.items[i];
        UiText(Fmt(itemFmt.c_str(), static_cast<int>(i + 1), i18n::ActionTypeLabel(item.actionType)));
        UiSameLine();
        std::string suffix = std::to_string(item.queueItemId) + "_" + std::to_string(i);
        if (UiButton(St("ma_btn_move_up"), "ma_up_" + suffix)) {
            if (multi_action::MoveActionUp(trooper->entityId, g_ui.selectedWpIndex, item.queueItemId)) {
                anyChanged = true;
            } else {
                anyFailed = true;
            }
        }
        UiSameLine();
        if (UiButton(St("ma_btn_move_down"), "ma_down_" + suffix)) {
            if (multi_action::MoveActionDown(trooper->entityId, g_ui.selectedWpIndex, item.queueItemId)) {
                anyChanged = true;
            } else {
                anyFailed = true;
            }
        }
        UiSameLine();
        if (UiButton(St("ma_btn_remove"), "ma_remove_" + suffix)) {
            if (multi_action::RemoveAction(trooper->entityId, g_ui.selectedWpIndex, item.queueItemId)) {
                anyChanged = true;
            } else {
                anyFailed = true;
            }
        }
    }
    if (anyChanged) {
        BroadcastQueues();
        SetStatusToast(St("toast_action_order_updated"));
    } else if (anyFailed) {
        SetStatusToast(St("toast_action_update_failed"));
    }

    UiSeparator();
    if (UiButton(St("ma_btn_clear_queue"), "ma_clear")) {
        if (multi_action::ClearQueue(trooper->entityId, g_ui.selectedWpIndex)) {
            BroadcastQueues();
            SetStatusToast(St("toast_queue_cleared"));
        } else {
            SetStatusToast(St("toast_action_update_failed"));
        }
    }
}

// ============================================================================
// Tab 3: Squad & Formation
// ============================================================================

void GenerateFormationForSquad(const SquadGroup& squad, const std::vector<TrooperSnapshot>& troopers) {
    if (squad.memberIds.empty()) {
        SetStatusToast(St("toast_formation_generate_failed"));
        return;
    }
    const TrooperSnapshot* leader = FindTrooper(troopers, squad.memberIds[0]);
    if (!leader || leader->pathPoints.empty()) {
        SetStatusToast(St("squad_no_leader_path"));
        return;
    }
    std::unordered_map<uint32_t, std::vector<Vec3>> existingMemberPaths;
    existingMemberPaths.reserve(squad.memberIds.size());
    for (uint32_t memberId : squad.memberIds) {
        if (const TrooperSnapshot* member = FindTrooper(troopers, memberId)) {
            existingMemberPaths[memberId] = member->pathPoints;
        }
    }
    auto paths = squad_formation::GenerateFormationPaths(
        squad, leader->pathPoints,
        [](const Vec2& p) -> bool { return bridge::IsPointClear(p); },
        [](const Vec2& p, Vec2& outClear) -> bool { return bridge::FindClosestClearPoint(p, outClear); },
        &existingMemberPaths);
    int submitted = 0;
    for (const auto& memberPath : paths) {
        if (memberPath.points.empty()) continue;
        if (bridge::SubmitTrooperPath(memberPath.trooperId, memberPath.points, nullptr)) ++submitted;
    }
    SetStatusToast(St(submitted > 0 ? "toast_formation_generated" : "toast_formation_generate_failed"));
}

std::vector<SyncParticipant> BuildMergeBarrierParticipants(const SquadGroup& squad,
                                                           const std::vector<TrooperSnapshot>& troopers,
                                                           int32_t mergeWpIndex) {
    std::vector<SyncParticipant> participants;
    participants.reserve(squad.memberIds.size());
    Vec3 fallbackAnchor{};
    if (!squad.memberIds.empty()) {
        if (const TrooperSnapshot* leader = FindTrooper(troopers, squad.memberIds[0])) {
            if (mergeWpIndex >= 0 && mergeWpIndex < static_cast<int32_t>(leader->pathPoints.size())) {
                fallbackAnchor = leader->pathPoints[static_cast<size_t>(mergeWpIndex)];
            } else {
                fallbackAnchor = leader->origin;
            }
        }
    }
    for (uint32_t memberId : squad.memberIds) {
        SyncParticipant p;
        p.trooperId = memberId;
        p.wpIndex = mergeWpIndex;
        p.isTriggerOnly = false;
        p.arrived = false;
        const TrooperSnapshot* member = FindTrooper(troopers, memberId);
        if (member && mergeWpIndex >= 0 && mergeWpIndex < static_cast<int32_t>(member->pathPoints.size())) {
            p.anchorPos = member->pathPoints[static_cast<size_t>(mergeWpIndex)];
        } else if (member) {
            p.anchorPos = member->origin;
        } else {
            p.anchorPos = fallbackAnchor;
        }
        participants.push_back(p);
    }
    return participants;
}

void RenderSquadTab(const std::vector<TrooperSnapshot>& troopers) {
    const auto& cfg = config::Get();
    std::vector<SquadGroup> squads = squad_formation::GetAllSquads();
    uint32_t activeId = squad_formation::GetActiveSquadId();
    SquadGroup active;
    bool hasActive = false;
    for (const auto& sq : squads) {
        if (activeId != 0 && sq.squadId == activeId) {
            active = sq;
            hasActive = true;
            break;
        }
    }
    if (g_ui.activeSquadSeen != activeId) {
        g_ui.activeSquadSeen = activeId;
        g_ui.squadLeaderWp = 0;
        g_ui.singleOpActionIdx = 0;
        if (hasActive) {
            g_ui.formationChoice = active.formation;
            g_ui.formationSpacing = active.spacing;
            g_ui.manualOperatorId = active.memberIds.empty() ? 0 : active.memberIds[0];
        }
    }
    if (g_ui.formationSpacing < 0.6f) g_ui.formationSpacing = cfg.defaultFormationSpacing;

    UiTextWrapped(St("squad_hint_ctrl_click"));
    UiSeparator();
    UiText(St("squad_section_list"));
    if (squads.empty()) {
        UiTextColored(kColMuted, St("squad_none"));
    } else {
        std::string fmt = St("squad_line_fmt");
        for (const auto& sq : squads) {
            std::string name = SquadName(sq);
            std::string line = Fmt(fmt.c_str(), name.c_str(), static_cast<int>(sq.memberIds.size()),
                                   i18n::FormationLabel(sq.formation));
            std::string id = "squad_item_" + std::to_string(sq.squadId);
            if (UiSelectable(line, id, sq.squadId == activeId)) {
                if (squad_formation::SetActiveSquad(sq.squadId)) {
                    g_ui.activeSquadSeen = 0xFFFFFFFFu;
                } else {
                    SetStatusToast(St("toast_squad_select_first"));
                }
            }
        }
    }

    if (UiButton(St("squad_btn_create"), "squad_create")) {
        int n = static_cast<int>(squads.size()) + 1;
        std::string fmt = St("squad_default_name_fmt");
        std::string name = Fmt(fmt.c_str(), n);
        bool collision = true;
        while (collision) {
            collision = false;
            for (const auto& sq : squads) {
                if (sq.name == name) {
                    collision = true;
                    break;
                }
            }
            if (collision) {
                ++n;
                name = Fmt(fmt.c_str(), n);
            }
        }
        uint32_t newId = squad_formation::CreateSquad(name, {}, g_ui.formationChoice, g_ui.formationSpacing);
        if (newId != 0) {
            squad_formation::SetActiveSquad(newId);
            g_ui.activeSquadSeen = 0xFFFFFFFFu;
            BroadcastSquads();
            SetStatusToast(St("toast_squad_created"));
        } else {
            SetStatusToast(St("toast_squad_create_failed"));
        }
    }
    UiSameLine();
    if (UiButton(St("squad_btn_delete"), "squad_delete")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_delete_failed"));
        } else if (squad_formation::DeleteSquad(activeId)) {
            g_ui.activeSquadSeen = 0xFFFFFFFFu;
            BroadcastSquads();
            SetStatusToast(St("toast_squad_deleted"));
        } else {
            SetStatusToast(St("toast_squad_delete_failed"));
        }
    }

    if (hasActive) {
        std::string activeFmt = St("squad_active_fmt");
        UiTextColored(kColGold, Fmt(activeFmt.c_str(), SquadName(active).c_str()));
    } else {
        UiTextColored(kColMuted, St("squad_no_active"));
    }

    UiText(St("squad_section_members"));
    if (troopers.empty()) {
        UiTextColored(kColMuted, St("ma_no_troopers"));
    } else {
        for (const auto& t : troopers) {
            bool inSquad = hasActive && ContainsId(active.memberIds, t.entityId);
            bool leader = hasActive && !active.memberIds.empty() && active.memberIds[0] == t.entityId;
            std::string fmtKey = inSquad ? "squad_member_selected_fmt" : "squad_member_unselected_fmt";
            std::string label = Fmt(St(fmtKey.c_str()).c_str(), TrooperName(t).c_str());
            if (leader) label += St("squad_member_leader_suffix");
            std::string id = "squad_member_" + std::to_string(t.entityId);
            if (UiSelectable(label, id, inSquad)) {
                if (!hasActive) {
                    SetStatusToast(St("toast_squad_select_first"));
                } else if (squad_formation::ToggleMemberInActiveSquad(t.entityId)) {
                    g_ui.activeSquadSeen = 0xFFFFFFFFu;
                    BroadcastSquads();
                    SetStatusToast(St("toast_squad_member_updated"));
                } else {
                    SetStatusToast(St("toast_squad_member_update_failed"));
                }
            }
        }
    }

    UiSeparator();
    UiText(St("squad_section_formation"));
    for (int fi = 0; fi < 5; ++fi) {
        FormationType f = static_cast<FormationType>(fi);
        bool selected = g_ui.formationChoice == f;
        std::string visible = std::string(selected ? "[x] " : "[ ] ") + i18n::FormationLabel(f);
        if (UiSelectable(visible, "squad_formation_" + std::to_string(fi), selected)) {
            g_ui.formationChoice = f;
            if (hasActive) {
                if (squad_formation::SetSquadFormation(activeId, f, g_ui.formationSpacing)) {
                    BroadcastSquads();
                    SetStatusToast(St("toast_squad_formation_updated"));
                } else {
                    SetStatusToast(St("toast_squad_formation_failed"));
                }
            }
        }
    }
    {
        std::string fmt = St("squad_spacing_value_fmt");
        if (UiSliderFloat(St("squad_spacing_label"), "squad_spacing", &g_ui.formationSpacing, 0.6f, 3.0f, fmt.c_str())) {
            if (hasActive) {
                if (squad_formation::SetSquadFormation(activeId, g_ui.formationChoice, g_ui.formationSpacing)) {
                    BroadcastSquads();
                } else {
                    SetStatusToast(St("toast_squad_formation_failed"));
                }
            }
        }
    }
    if (UiButton(St("squad_btn_generate"), "squad_generate")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else {
            GenerateFormationForSquad(active, troopers);
        }
    }

    UiSeparator();
    UiText(St("squad_section_splits"));
    int leaderWpCount = 0;
    if (hasActive && !active.memberIds.empty()) {
        if (const TrooperSnapshot* leader = FindTrooper(troopers, active.memberIds[0])) {
            leaderWpCount = static_cast<int>(leader->pathPoints.size());
        }
    }
    int32_t maxLeaderWp = leaderWpCount > 0 ? leaderWpCount - 1 : 0;
    if (g_ui.squadLeaderWp < 0) g_ui.squadLeaderWp = 0;
    if (g_ui.squadLeaderWp > maxLeaderWp) g_ui.squadLeaderWp = maxLeaderWp;
    if (hasActive) {
        if (leaderWpCount > 0) {
            if (UiButton("<", "squad_wp_prev")) {
                if (g_ui.squadLeaderWp > 0) --g_ui.squadLeaderWp;
            }
            UiSameLine();
            std::string fmt = St("squad_leader_wp_fmt");
            UiText(Fmt(fmt.c_str(), g_ui.squadLeaderWp + 1, leaderWpCount));
            UiSameLine();
            if (UiButton(">", "squad_wp_next")) {
                if (g_ui.squadLeaderWp + 1 < leaderWpCount) ++g_ui.squadLeaderWp;
            }
        } else {
            UiTextColored(kColWarn, St("squad_no_leader_path"));
        }
    }
    if (UiButton(St("squad_btn_mark_split"), "squad_mark_split")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else if (leaderWpCount <= 0) {
            SetStatusToast(St("squad_no_leader_path"));
        } else if (squad_formation::MarkSplitPoint(activeId, g_ui.squadLeaderWp)) {
            BroadcastSquads();
            SetStatusToast(St("toast_split_marked"));
        } else {
            SetStatusToast(St("toast_split_failed"));
        }
    }
    UiSameLine();
    if (UiButton(St("squad_btn_mark_merge"), "squad_mark_merge")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else if (leaderWpCount <= 0) {
            SetStatusToast(St("squad_no_leader_path"));
        } else if (g_ui.autoSyncMerge) {
            const std::vector<SyncParticipant> participants =
                BuildMergeBarrierParticipants(active, troopers, g_ui.squadLeaderWp);
            std::string labelFmt = St("sync_merge_barrier_label_fmt");
            std::string label = Fmt(labelFmt.c_str(), g_ui.squadLeaderWp + 1);
            const uint32_t mergeSyncId = sync_points::CreateAllReachBarrierRule(label, participants, 0);
            if (mergeSyncId == 0) {
                SetStatusToast(St("toast_merge_barrier_failed"));
            } else if (squad_formation::MarkMergePoint(activeId, g_ui.squadLeaderWp, true, mergeSyncId)) {
                BroadcastSquads();
                BroadcastRules();
                SetStatusToast(St("toast_merge_barrier_created"));
            } else {
                sync_points::DeleteRule(mergeSyncId);
                SetStatusToast(St("toast_merge_failed"));
            }
        } else if (squad_formation::MarkMergePoint(activeId, g_ui.squadLeaderWp, false, 0)) {
            BroadcastSquads();
            SetStatusToast(St("toast_merge_marked"));
        } else {
            SetStatusToast(St("toast_merge_failed"));
        }
    }
    UiSameLine();
    UiCheckbox(St("squad_auto_sync_merge"), "squad_auto_sync_merge", &g_ui.autoSyncMerge);
    if (hasActive) {
        UiText(St("squad_splits_header"));
        if (active.splits.empty()) {
            UiTextColored(kColMuted, St("squad_split_none"));
        } else {
            for (const auto& seg : active.splits) {
                int splitIdx = seg.splitWpIndex >= 0 ? seg.splitWpIndex + 1 : 0;
                if (seg.mergeWpIndex >= 0) {
                    std::string fmt = St("squad_split_line_fmt");
                    UiText(Fmt(fmt.c_str(), splitIdx, seg.mergeWpIndex + 1));
                } else {
                    std::string fmt = St("squad_split_line_open_fmt");
                    UiText(Fmt(fmt.c_str(), splitIdx));
                }
            }
        }
    }

    UiSeparator();
    UiText(St("squad_section_singleop"));
    if (!hasActive) {
        UiTextColored(kColMuted, St("squad_no_active"));
        return;
    }
    std::vector<int32_t> singleActions = BuildSingleOpChoices();
    if (g_ui.singleOpActionIdx < 0 || g_ui.singleOpActionIdx >= static_cast<int>(singleActions.size())) {
        g_ui.singleOpActionIdx = 0;
    }
    UiText(St("squad_singleop_action"));
    if (!singleActions.empty() && sym::ImGui_BeginCombo.Resolved() && sym::ImGui_EndCombo.Resolved()) {
        int32_t chosenAction = singleActions[static_cast<size_t>(g_ui.singleOpActionIdx)];
        if (sym::ImGui_BeginCombo("##tps_singleop_action", i18n::ActionTypeLabel(chosenAction), 0)) {
            for (size_t i = 0; i < singleActions.size(); ++i) {
                if (UiSelectable(i18n::ActionTypeLabel(singleActions[i]), "singleop_action_" + std::to_string(i),
                                 static_cast<int>(i) == g_ui.singleOpActionIdx)) {
                    g_ui.singleOpActionIdx = static_cast<int>(i);
                }
            }
            sym::ImGui_EndCombo();
        }
    }
    bool autoMode = g_ui.singleOpAuto;
    if (UiCheckbox(St("squad_singleop_auto"), "singleop_auto", &autoMode)) g_ui.singleOpAuto = autoMode;
    if (g_ui.singleOpAuto) {
        UiTextColored(kColMuted, St("squad_singleop_auto_hint"));
    } else {
        UiText(St("squad_singleop_choose_operator"));
        if (active.memberIds.empty()) {
            UiTextColored(kColWarn, St("squad_no_active"));
        } else {
            if (!ContainsId(active.memberIds, g_ui.manualOperatorId)) g_ui.manualOperatorId = active.memberIds[0];
            for (uint32_t memberId : active.memberIds) {
                if (memberId == 0) continue;
                std::string id = "singleop_operator_" + std::to_string(memberId);
                if (UiSelectable(TrooperNameById(troopers, memberId), id, g_ui.manualOperatorId == memberId)) {
                    g_ui.manualOperatorId = memberId;
                }
            }
        }
    }
    if (UiButton(St("squad_singleop_btn_apply"), "singleop_apply")) {
        if (singleActions.empty() || active.memberIds.empty()) {
            SetStatusToast(St("toast_singleop_failed"));
        } else {
            const int32_t actionType = singleActions[static_cast<size_t>(g_ui.singleOpActionIdx)];
            Vec3 interactionPos{};
            if (const TrooperSnapshot* leader = FindTrooper(troopers, active.memberIds[0])) {
                if (g_ui.squadLeaderWp >= 0 && g_ui.squadLeaderWp < static_cast<int32_t>(leader->pathPoints.size())) {
                    interactionPos = leader->pathPoints[static_cast<size_t>(g_ui.squadLeaderWp)];
                } else {
                    interactionPos = leader->origin;
                }
            }
            SingleOpAssignment assign;
            assign.leaderWpIndex = g_ui.squadLeaderWp;
            assign.targetEntityId = 0;
            assign.actionType = actionType;
            bool feasible = true;
            if (g_ui.singleOpAuto) {
                assign.mode = SingleOpAssignMode::AutoBest;
                assign.assignedTrooperId =
                    squad_formation::SelectBestOperatorForAction(active, troopers, actionType, interactionPos);
                feasible = assign.assignedTrooperId != 0;
            } else {
                assign.mode = SingleOpAssignMode::Manual;
                uint32_t op = g_ui.manualOperatorId;
                if (!ContainsId(active.memberIds, op)) op = active.memberIds[0];
                assign.assignedTrooperId = op;
                feasible = op != 0;
            }
            if (!feasible || assign.assignedTrooperId == 0) {
                SetStatusToast(St("toast_singleop_failed"));
            } else {
                // Anchor the queued interaction to the assigned operator's own waypoint.
                Vec3 anchorPos = interactionPos;
                if (const TrooperSnapshot* assigned = FindTrooper(troopers, assign.assignedTrooperId)) {
                    if (assign.leaderWpIndex >= 0 &&
                        assign.leaderWpIndex < static_cast<int32_t>(assigned->pathPoints.size())) {
                        anchorPos = assigned->pathPoints[static_cast<size_t>(assign.leaderWpIndex)];
                    } else {
                        anchorPos = assigned->origin;
                    }
                }
                QueuedAction action;
                action.actionType = assign.actionType;
                action.targetEntityId = assign.targetEntityId;
                action.targetPos = interactionPos;
                const uint32_t queueItemId =
                    multi_action::AppendAction(assign.assignedTrooperId, assign.leaderWpIndex, anchorPos, action);
                if (queueItemId == 0 || !squad_formation::SetSingleOpAssignment(activeId, assign)) {
                    if (queueItemId != 0) {
                        multi_action::RemoveAction(assign.assignedTrooperId, assign.leaderWpIndex, queueItemId);
                    }
                    SetStatusToast(St("toast_singleop_failed"));
                } else {
                    BroadcastQueues();
                    BroadcastSquads();
                    SetStatusToast(St("toast_singleop_applied"));
                }
            }
        }
    }
    if (active.singleOps.empty()) {
        UiTextColored(kColMuted, St("squad_singleop_none"));
    } else {
        UiText(St("squad_singleop_current"));
        std::string fmt = St("squad_singleop_line_fmt");
        for (const auto& op : active.singleOps) {
            std::string modeLabel = op.mode == SingleOpAssignMode::AutoBest ? St("squad_singleop_mode_auto")
                                                                              : St("squad_singleop_mode_manual");
            std::string opName = TrooperNameById(troopers, op.assignedTrooperId);
            UiText(Fmt(fmt.c_str(), op.leaderWpIndex + 1, i18n::ActionTypeLabel(op.actionType), opName.c_str(),
                       modeLabel.c_str()));
        }
    }
}

// ============================================================================
// Tab 4: Sync Points
// ============================================================================

void CreateWaitRule(const std::vector<TrooperSnapshot>& troopers) {
    const TrooperSnapshot* waiter = FindTrooper(troopers, g_ui.syncWaiterId);
    const TrooperSnapshot* trigger = FindTrooper(troopers, g_ui.syncTriggerId);
    if (!waiter || !trigger || waiter->pathPoints.empty() || trigger->pathPoints.empty()) {
        SetStatusToast(St("toast_sync_incomplete"));
        return;
    }
    ClampWp(g_ui.syncWaiterWp, static_cast<int>(waiter->pathPoints.size()));
    ClampWp(g_ui.syncTriggerWp, static_cast<int>(trigger->pathPoints.size()));
    if (waiter->entityId == trigger->entityId && g_ui.syncWaiterWp <= g_ui.syncTriggerWp) {
        SetStatusToast(St("toast_sync_self_deadlock"));
        return;
    }
    const Vec3 waiterPos = waiter->pathPoints[static_cast<size_t>(g_ui.syncWaiterWp)];
    const Vec3 triggerPos = trigger->pathPoints[static_cast<size_t>(g_ui.syncTriggerWp)];
    float delaySec = std::clamp(g_ui.syncWaitDelaySec, 0.0f, 10.0f);
    int32_t delayMs = static_cast<int32_t>(std::lround(delaySec * 1000.0f));
    std::string waiterName = TrooperName(*waiter);
    std::string triggerName = TrooperName(*trigger);
    std::string label = Fmt("%s -> %s", waiterName.c_str(), triggerName.c_str());
    uint32_t id = sync_points::CreateWaitForTargetRule(label, waiter->entityId, g_ui.syncWaiterWp, waiterPos,
                                                       trigger->entityId, g_ui.syncTriggerWp, triggerPos, delayMs);
    if (id != 0) {
        BroadcastRules();
        SetStatusToast(St("toast_sync_created"));
    } else {
        SetStatusToast(St("toast_sync_create_failed"));
    }
}

void CreateBarrierRule(const std::vector<TrooperSnapshot>& troopers) {
    std::vector<SyncParticipant> participants;
    for (const auto& draft : g_ui.barrierDraft) {
        const TrooperSnapshot* t = FindTrooper(troopers, draft.trooperId);
        if (!t || t->pathPoints.empty()) continue;
        int32_t wp = draft.wpIndex;
        ClampWp(wp, static_cast<int>(t->pathPoints.size()));
        SyncParticipant p;
        p.trooperId = draft.trooperId;
        p.wpIndex = wp;
        p.anchorPos = t->pathPoints[static_cast<size_t>(wp)];
        p.isTriggerOnly = false;
        p.arrived = false;
        participants.push_back(p);
    }
    if (participants.empty()) {
        SetStatusToast(St("toast_sync_incomplete"));
        return;
    }
    float delaySec = std::clamp(g_ui.syncBarrierDelaySec, 0.0f, 10.0f);
    int32_t delayMs = static_cast<int32_t>(std::lround(delaySec * 1000.0f));
    std::string modeName = i18n::SyncModeLabel(SyncPointMode::AllReachBarrier);
    std::string label = Fmt("%s (%d)", modeName.c_str(), static_cast<int>(participants.size()));
    uint32_t id = sync_points::CreateAllReachBarrierRule(label, participants, delayMs);
    if (id != 0) {
        BroadcastRules();
        SetStatusToast(St("toast_sync_created"));
        g_ui.barrierDraft.clear();
    } else {
        SetStatusToast(St("toast_sync_create_failed"));
    }
}

void RenderSyncTab(const std::vector<TrooperSnapshot>& troopers) {
    UiText(St("sync_section_create"));
    bool waitMode = g_ui.syncCreateMode == SyncPointMode::WaitForTarget;
    {
        std::string waitText = i18n::SyncModeLabel(SyncPointMode::WaitForTarget);
        std::string waitLabel = waitMode ? ("[" + waitText + "]") : waitText;
        if (UiButton(waitLabel, "sync_mode_wait")) g_ui.syncCreateMode = SyncPointMode::WaitForTarget;
        UiSameLine();
        std::string barrierText = i18n::SyncModeLabel(SyncPointMode::AllReachBarrier);
        std::string barrierLabel = !waitMode ? ("[" + barrierText + "]") : barrierText;
        if (UiButton(barrierLabel, "sync_mode_barrier")) {
            g_ui.syncCreateMode = SyncPointMode::AllReachBarrier;
        }
    }

    if (troopers.empty()) {
        UiTextColored(kColWarn, St("ma_no_troopers"));
    } else if (waitMode) {
        if (!FindTrooper(troopers, g_ui.syncWaiterId)) {
            g_ui.syncWaiterId = troopers.front().entityId;
            g_ui.syncWaiterWp = 0;
        }
        if (!FindTrooper(troopers, g_ui.syncTriggerId)) {
            g_ui.syncTriggerId = troopers.size() > 1 ? troopers[1].entityId : troopers.front().entityId;
            g_ui.syncTriggerWp = 0;
        }
        UiText(St("sync_waiter"));
        if (TrooperCombo("sync_waiter_trooper", troopers, g_ui.syncWaiterId, "sync_select_trooper")) {
            g_ui.syncWaiterWp = 0;
        }
        DrawWpStepper("sync_waiter_wp", FindTrooper(troopers, g_ui.syncWaiterId), g_ui.syncWaiterWp);
        UiText(St("sync_trigger"));
        if (TrooperCombo("sync_trigger_trooper", troopers, g_ui.syncTriggerId, "sync_select_trooper")) {
            g_ui.syncTriggerWp = 0;
        }
        DrawWpStepper("sync_trigger_wp", FindTrooper(troopers, g_ui.syncTriggerId), g_ui.syncTriggerWp);
        std::string delayFmt = St("sync_delay_fmt");
        UiSliderFloat(St("sync_delay_label"), "sync_wait_delay", &g_ui.syncWaitDelaySec, 0.0f, 10.0f,
                      delayFmt.c_str());
        if (UiButton(St("sync_btn_create_wait"), "sync_create_wait")) CreateWaitRule(troopers);
    } else {
        for (auto it = g_ui.barrierDraft.begin(); it != g_ui.barrierDraft.end();) {
            if (!FindTrooper(troopers, it->trooperId)) {
                it = g_ui.barrierDraft.erase(it);
            } else {
                ++it;
            }
        }
        UiText(St("sync_barrier_participants"));
        std::string wpFmt = St("common_wp_fmt");
        for (const auto& t : troopers) {
            auto findDraft = [&t]() -> int {
                for (size_t i = 0; i < g_ui.barrierDraft.size(); ++i) {
                    if (g_ui.barrierDraft[i].trooperId == t.entityId) return static_cast<int>(i);
                }
                return -1;
            };
            int draftIndex = findDraft();
            bool checked = draftIndex >= 0;
            if (UiCheckbox(TrooperName(t), "sync_barrier_inc_" + std::to_string(t.entityId), &checked)) {
                if (checked) {
                    if (draftIndex < 0) {
                        DraftParticipant draft;
                        draft.trooperId = t.entityId;
                        draft.wpIndex = t.pathPoints.empty() ? 0 : static_cast<int32_t>(t.pathPoints.size() - 1);
                        g_ui.barrierDraft.push_back(draft);
                    }
                } else if (draftIndex >= 0) {
                    g_ui.barrierDraft.erase(g_ui.barrierDraft.begin() + draftIndex);
                }
                draftIndex = findDraft();
            }
            if (draftIndex < 0) continue;
            int count = static_cast<int>(t.pathPoints.size());
            if (count <= 0) {
                UiSameLine();
                UiTextColored(kColMuted, St("common_no_waypoints"));
                continue;
            }
            int32_t& wp = g_ui.barrierDraft[static_cast<size_t>(draftIndex)].wpIndex;
            ClampWp(wp, count);
            std::string suffix = std::to_string(t.entityId);
            UiSameLine();
            if (UiButton("<", "sync_barrier_wp_prev_" + suffix)) {
                if (wp > 0) --wp;
            }
            UiSameLine();
            UiText(Fmt(wpFmt.c_str(), wp + 1, count));
            UiSameLine();
            if (UiButton(">", "sync_barrier_wp_next_" + suffix)) {
                if (wp + 1 < count) ++wp;
            }
        }
        if (g_ui.barrierDraft.empty()) UiTextColored(kColMuted, St("sync_barrier_none"));
        std::string delayFmt = St("sync_delay_fmt");
        UiSliderFloat(St("sync_delay_label"), "sync_barrier_delay", &g_ui.syncBarrierDelaySec, 0.0f, 10.0f,
                      delayFmt.c_str());
        if (UiButton(St("sync_btn_create_barrier"), "sync_create_barrier")) CreateBarrierRule(troopers);
    }

    UiSeparator();
    UiText(St("sync_section_rules"));
    std::vector<SyncPointRule> rules = sync_points::GetAllRules();
    if (rules.empty()) {
        UiTextColored(kColMuted, St("sync_rules_none"));
        return;
    }
    bool deletedAny = false;
    std::string titleFmt = St("sync_rule_title_fmt");
    std::string detailFmt = St("sync_rule_detail_fmt");
    for (const auto& rule : rules) {
        int arrived = 0;
        int required = 0;
        sync_points::GetRuleProgress(rule, arrived, required);
        std::string modeName = i18n::SyncModeLabel(rule.mode);
        std::string name = rule.label.empty() ? modeName : rule.label;
        UiTextColored(kColGold, Fmt(titleFmt.c_str(), static_cast<int>(rule.syncId), name.c_str()));
        UiSameLine();
        if (UiButton(St("sync_btn_delete"), "sync_delete_" + std::to_string(rule.syncId))) {
            if (sync_points::DeleteRule(rule.syncId)) {
                deletedAny = true;
            } else {
                SetStatusToast(St("toast_sync_delete_failed"));
            }
        }
        std::string status = rule.released ? St("sync_status_released") : St("sync_status_waiting");
        UiText(Fmt(detailFmt.c_str(), modeName.c_str(), static_cast<double>(rule.delayMs) / 1000.0, arrived, required,
                   status.c_str()));
    }
    if (deletedAny) {
        BroadcastRules();
        SetStatusToast(St("toast_sync_deleted"));
    }
}

// ============================================================================
// Tab 5: Speed & Settings
// ============================================================================

void RenderSpeedSettingsTab(float currentSpeed, bool isCoop, bool isHost) {
    ModConfig& cfg = config::Get();

    std::string curText = SpeedText(currentSpeed);
    std::string curFmt = St("speed_current_fmt");
    UiTextColored(kColGold, Fmt(curFmt.c_str(), curText.c_str()));

    bool canSpeed = cfg.enableSpeedControl &&
                    speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm));
    UiText(St("speed_presets"));
    for (int i = 0; i < speed_control::kSpeedPresetCount; ++i) {
        if (i > 0) UiSameLine();
        float preset = speed_control::kSpeedPresets[i];
        std::string visible = SpeedText(preset);
        if (std::fabs(currentSpeed - preset) < 0.02f) visible = "[" + visible + "]";
        if (UiButton(visible, "speed_preset_" + std::to_string(i))) {
            if (canSpeed) {
                speed_control::SetTargetMultiplier(preset);
                BroadcastSpeed();
            } else {
                SetStatusToast(St("speed_perm_denied"));
            }
        }
    }
    if (!canSpeed) UiTextColored(kColWarn, St("speed_perm_denied"));

    UiSeparator();
    UiText(St("settings_language"));
    Language pref = i18n::GetLanguagePreference();
    {
        bool selAuto = pref == Language::Auto;
        std::string autoLabel = selAuto ? ("[" + St("lang_auto") + "]") : St("lang_auto");
        if (UiButton(autoLabel, "lang_auto")) {
            cfg.language = Language::Auto;
            i18n::SetLanguagePreference(Language::Auto);
        }
        UiSameLine();
        bool selZh = pref == Language::ZhCN;
        std::string zhLabel = selZh ? ("[" + St("lang_zh_cn") + "]") : St("lang_zh_cn");
        if (UiButton(zhLabel, "lang_zh_cn")) {
            cfg.language = Language::ZhCN;
            i18n::SetLanguagePreference(Language::ZhCN);
        }
        UiSameLine();
        bool selEn = pref == Language::EnUS;
        std::string enLabel = selEn ? ("[" + St("lang_en_us") + "]") : St("lang_en_us");
        if (UiButton(enLabel, "lang_en_us")) {
            cfg.language = Language::EnUS;
            i18n::SetLanguagePreference(Language::EnUS);
        }
    }
    {
        std::string activeName =
            i18n::GetActiveLanguage() == Language::ZhCN ? St("lang_zh_cn") : St("lang_en_us");
        std::string fmt = St("lang_active_fmt");
        UiTextColored(kColCyan, Fmt(fmt.c_str(), activeName.c_str()));
    }

    UiSeparator();
    UiText(St("settings_features"));
    UiCheckbox(St("set_toggle_plan_staging"), "toggle_plan_staging", &cfg.enablePlanStaging);
    UiCheckbox(St("set_toggle_multi_action"), "toggle_multi_action", &cfg.enableMultiAction);
    UiCheckbox(St("set_toggle_squad_formation"), "toggle_squad_formation", &cfg.enableSquadFormation);
    UiCheckbox(St("set_toggle_sync_points"), "toggle_sync_points", &cfg.enableSyncPoints);
    UiCheckbox(St("set_toggle_speed_control"), "toggle_speed_control", &cfg.enableSpeedControl);
    UiCheckbox(St("set_toggle_path_hover"), "toggle_path_hover", &cfg.enablePathHover);

    UiSeparator();
    UiText(St("settings_ui"));
    UiCheckbox(St("set_toggle_hud_bar"), "toggle_hud_bar", &cfg.showHudSpeedBar);
    UiCheckbox(St("set_toggle_overlay_badges"), "toggle_overlay_badges", &cfg.showOverlayBadges);

    UiSeparator();
    UiText(St("settings_coop"));
    {
        std::string mode = isCoop ? St("coop_mode_coop") : St("coop_mode_single");
        std::string role = isHost ? St("coop_role_host") : St("coop_role_client");
        std::string fmt = St("coop_status_fmt");
        UiText(Fmt(fmt.c_str(), mode.c_str(), role.c_str()));
    }
    int peers = net::CountModdedPeers();
    {
        std::string fmt = St("coop_modded_peers_fmt");
        UiText(Fmt(fmt.c_str(), peers));
    }
    if (isCoop && peers == 0) UiTextColored(kColWarn, St("coop_peer_warning"));

    UiSeparator();
    if (UiButton(St("settings_btn_save"), "save_settings")) {
        bool ok = false;
        const DK2ML_API* api = bridge::Api();
        if (api && api->GetConfigDir()) {
            std::wstring dir = api->GetConfigDir();
            if (!dir.empty()) ok = config::Save(dir);
        }
        SetStatusToast(St(ok ? "toast_settings_saved" : "toast_settings_save_failed"));
    }
}

// ============================================================================
// World-space 2D overlays (foreground draw list)
// ============================================================================

const uint32_t kSquadPalette[] = {
    Rgba(255, 200, 80), Rgba(82, 204, 255), Rgba(120, 232, 132),
    Rgba(255, 122, 172), Rgba(182, 152, 255), Rgba(255, 150, 82),
};

void DrawSquadOverlays(const Draw2D& d, const std::vector<TrooperSnapshot>& troopers, const ImVec2& display) {
    std::vector<SquadGroup> squads = squad_formation::GetAllSquads();
    size_t paletteIndex = 0;
    for (const auto& sq : squads) {
        if (!sq.active || sq.memberIds.empty()) continue;
        uint32_t base = kSquadPalette[paletteIndex % (sizeof(kSquadPalette) / sizeof(kSquadPalette[0]))];
        ++paletteIndex;
        std::vector<ImVec2> points;
        points.reserve(sq.memberIds.size());
        for (size_t mi = 0; mi < sq.memberIds.size(); ++mi) {
            const TrooperSnapshot* t = FindTrooper(troopers, sq.memberIds[mi]);
            if (!t) continue;
            ImVec2 sp{};
            if (!bridge::WorldToScreen(t->origin, sp)) continue;
            if (!OnScreen(sp, display, 48.0f)) continue;
            bool leader = mi == 0;
            d.Circle(sp, leader ? 22.0f : 18.0f, WithAlpha(base, 240), 28, leader ? 3.0f : 2.0f);
            d.Circle(sp, leader ? 26.0f : 21.0f, WithAlpha(base, 90), 28, leader ? 1.3f : 1.0f);
            if (leader) d.CircleFilled(sp, 3.5f, Rgba(255, 255, 255, 230), 12);
            points.push_back(sp);
        }
        for (size_t i = 1; i < points.size(); ++i) {
            d.Line(points[i - 1], points[i], WithAlpha(base, 150), 1.6f);
        }
    }
}

void DrawMultiActionBadges(const Draw2D& d, const std::vector<TrooperSnapshot>& troopers, const ImVec2& display) {
    std::vector<WaypointActionQueue> queues = multi_action::GetAllQueues();
    for (const auto& q : queues) {
        if (q.completed || q.items.empty()) continue;
        Vec3 world = q.anchorPos;
        bool anchorNonZero = (world.x != 0.0f || world.y != 0.0f || world.z != 0.0f);
        if (!anchorNonZero && q.wpIndex >= 0) {
            if (const TrooperSnapshot* t = FindTrooper(troopers, q.trooperId)) {
                if (q.wpIndex < static_cast<int32_t>(t->pathPoints.size())) {
                    world = t->pathPoints[static_cast<size_t>(q.wpIndex)];
                }
            }
        }
        ImVec2 sp{};
        if (!bridge::WorldToScreen(world, sp)) continue;
        if (!OnScreen(sp, display, 32.0f)) continue;
        d.CircleFilled(sp, 13.0f, Rgba(18, 22, 30, 225), 24);
        d.Circle(sp, 13.0f, kGoldU32, 24, 2.2f);
        d.CircleFilled(sp, 2.2f, Rgba(255, 255, 255, 220), 10);
        std::string countText = Fmt("x%d", static_cast<int>(q.items.size()));
        DrawFloatingText(d, countText, sp.x, sp.y, Rgba(255, 235, 170));
    }
}

struct ProjectedParticipant {
    ImVec2 screen{};
    bool arrived = false;
    bool triggerOnly = false;
};

void DrawSyncOverlays(const Draw2D& d, const std::vector<TrooperSnapshot>& troopers, const ImVec2& display) {
    std::vector<SyncPointRule> rules = sync_points::GetAllRules();
    for (const auto& rule : rules) {
        int arrived = 0;
        int required = 0;
        sync_points::GetRuleProgress(rule, arrived, required);
        if (required <= 0) required = static_cast<int>(rule.participants.size());
        float progress = rule.released ? 1.0f
                                       : (required > 0 ? std::clamp(static_cast<float>(arrived) /
                                                                        static_cast<float>(required),
                                                                    0.0f, 1.0f)
                                                       : 0.0f);
        uint32_t base = rule.mode == SyncPointMode::WaitForTarget ? kOrangeU32 : kCyanU32;
        if (rule.released) base = kGreenU32;

        std::vector<ProjectedParticipant> pts;
        for (const auto& part : rule.participants) {
            Vec3 world = part.anchorPos;
            bool anchorNonZero = (world.x != 0.0f || world.y != 0.0f || world.z != 0.0f);
            if (!anchorNonZero) {
                if (const TrooperSnapshot* t = FindTrooper(troopers, part.trooperId)) {
                    if (part.wpIndex >= 0 && part.wpIndex < static_cast<int32_t>(t->pathPoints.size())) {
                        world = t->pathPoints[static_cast<size_t>(part.wpIndex)];
                    } else {
                        world = t->origin;
                    }
                }
            }
            ImVec2 sp{};
            if (!bridge::WorldToScreen(world, sp)) continue;
            if (!OnScreen(sp, display, 48.0f)) continue;
            ProjectedParticipant pp;
            pp.screen = sp;
            pp.arrived = part.arrived;
            pp.triggerOnly = part.isTriggerOnly;
            pts.push_back(pp);
        }
        if (pts.empty()) continue;
        std::string progressText = Fmt("S%d %d/%d", static_cast<int>(rule.syncId), arrived, required);

        if (rule.mode == SyncPointMode::WaitForTarget) {
            std::vector<ProjectedParticipant> waiters;
            std::vector<ProjectedParticipant> triggers;
            for (const auto& p : pts) {
                if (p.triggerOnly) {
                    triggers.push_back(p);
                } else {
                    waiters.push_back(p);
                }
            }
            ImVec2 labelAnchor{};
            bool haveLabelAnchor = false;
            for (const auto& w : waiters) {
                for (const auto& tr : triggers) {
                    bool linkDone = tr.arrived || rule.released;
                    uint32_t linkCol = linkDone ? kGreenU32 : base;
                    d.Line(w.screen, tr.screen, WithAlpha(linkCol, 150), 2.0f);
                    if (linkDone) {
                        d.Line(w.screen, tr.screen, WithAlpha(linkCol, 235), 2.8f);
                    } else if (progress > 0.001f) {
                        ImVec2 end{w.screen.x + (tr.screen.x - w.screen.x) * progress,
                                   w.screen.y + (tr.screen.y - w.screen.y) * progress};
                        d.Line(w.screen, end, WithAlpha(base, 255), 3.0f);
                    }
                    d.CircleFilled(w.screen, 4.5f, WithAlpha(linkCol, 235), 12);
                    d.CircleFilled(tr.screen, 4.5f, WithAlpha(linkCol, 235), 12);
                    d.Circle(tr.screen, 8.0f, WithAlpha(linkCol, 190), 16, 1.5f);
                    if (!haveLabelAnchor) {
                        labelAnchor = ImVec2{(w.screen.x + tr.screen.x) * 0.5f, (w.screen.y + tr.screen.y) * 0.5f};
                        haveLabelAnchor = true;
                    }
                }
            }
            for (const auto& w : waiters) {
                if (triggers.empty()) d.CircleFilled(w.screen, 5.0f, WithAlpha(base, 235), 12);
            }
            if (haveLabelAnchor) {
                DrawFloatingText(d, progressText, labelAnchor.x, labelAnchor.y - 16.0f, Rgba(255, 255, 255));
            }
        } else {
            float cx = 0.0f;
            float cy = 0.0f;
            for (const auto& p : pts) {
                cx += p.screen.x;
                cy += p.screen.y;
            }
            cx /= static_cast<float>(pts.size());
            cy /= static_cast<float>(pts.size());
            ImVec2 centroid{cx, cy};
            for (const auto& p : pts) {
                bool reached = p.arrived || rule.released;
                uint32_t memberCol = reached ? kGreenU32 : base;
                d.Line(p.screen, centroid, WithAlpha(memberCol, reached ? 225 : 150), reached ? 3.0f : 1.8f);
                if (!reached && progress > 0.001f) {
                    ImVec2 end{p.screen.x + (centroid.x - p.screen.x) * progress,
                               p.screen.y + (centroid.y - p.screen.y) * progress};
                    d.Line(p.screen, end, WithAlpha(base, 220), 2.4f);
                }
                d.CircleFilled(p.screen, 4.5f, WithAlpha(memberCol, 235), 12);
                d.Circle(p.screen, 7.5f, WithAlpha(memberCol, 180), 16, 1.4f);
            }
            d.CircleFilled(centroid, 6.0f, WithAlpha(base, 240), 16);
            d.Circle(centroid, 10.0f, WithAlpha(base, 190), 20, 1.8f);
            DrawFloatingText(d, progressText, cx, cy - 20.0f, Rgba(255, 255, 255));
        }
    }
}

void RenderWorldOverlays(const std::vector<TrooperSnapshot>& troopers, const ImVec2& display) {
    Draw2D d = AcquireDraw2D();
    if (!d || !d.HasAny()) return;
    DrawSquadOverlays(d, troopers, display);
    DrawMultiActionBadges(d, troopers, display);
    DrawSyncOverlays(d, troopers, display);
}

// ============================================================================
// HUD speed bar
// ============================================================================

void RenderHudSpeedBar(float currentSpeed, bool isCoop, bool isHost, const ImVec2& display) {
    const ModConfig& cfg = config::Get();
    const int flags = Mask({&sym::ImGuiWinFlag_NoTitleBar, &sym::ImGuiWinFlag_NoResize,
                            &sym::ImGuiWinFlag_AlwaysAutoResize, &sym::ImGuiWinFlag_NoSavedSettings,
                            &sym::ImGuiWinFlag_NoFocusOnAppearing});
    sym::SetNextWindowPos(display.x * 0.5f, 10.0f, CondAlways(), 0.5f, 0.0f);
    if (WindowScope window("##tps_hud_speed_bar", nullptr, flags); window) {
        UiTextColored(kColGold, SpeedText(currentSpeed));
        UiSameLine();
        bool canSpeed = cfg.enableSpeedControl &&
                        speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm));
        if (canSpeed) {
            if (UiButton("-", "hud_speed_down")) {
                speed_control::StepDown();
                BroadcastSpeed();
            }
            UiSameLine();
            if (UiButton("1x", "hud_speed_reset")) {
                speed_control::SetTargetMultiplier(1.0f);
                BroadcastSpeed();
            }
            UiSameLine();
            if (UiButton("+", "hud_speed_up")) {
                speed_control::StepUp();
                BroadcastSpeed();
            }
            UiSameLine();
        }
        if (UiButton("TPS", "hud_toggle_panel")) ToggleMainPanel();
        if (isCoop) {
            UiSameLine();
            std::string fmt = St("hud_coop_badge_fmt");
            UiTextColored(kColCyan, Fmt(fmt.c_str(), net::CountModdedPeers()));
        }
    }
}

// ============================================================================
// Main tactical panel
// ============================================================================

void RenderMainPanel(const std::vector<TrooperSnapshot>& troopers, float currentSpeed, bool isCoop, bool isHost,
                     const ImVec2& display) {
    float initW = std::min(920.0f, std::max(540.0f, display.x * 0.45f));
    float initH = std::min(780.0f, std::max(520.0f, display.y * 0.80f));
    sym::SetNextWindowSize(initW, initH, CondFirstUseEver());
    sym::SetNextWindowPos(std::max(24.0f, (display.x - initW) * 0.5f), std::max(24.0f, (display.y - initH) * 0.30f),
                          CondFirstUseEver(), 0.0f, 0.0f);
    std::string title = St("panel_title") + "###tps_main_panel";
    if (WindowScope window(title, &g_ui.mainOpen, 0); window) {
        if (sym::ImGui_BeginTabBar.Resolved() && sym::ImGui_EndTabBar.Resolved()) {
            if (sym::ImGui_BeginTabBar("tps_main_tabs", 0)) {
                if (UiTabItemBegin(St("tab_plan"), "tab_plan")) {
                    RenderPlanTab(troopers);
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_multi_action"), "tab_multi_action")) {
                    RenderMultiActionTab(troopers);
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_squad"), "tab_squad")) {
                    RenderSquadTab(troopers);
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_sync"), "tab_sync")) {
                    RenderSyncTab(troopers);
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_speed"), "tab_speed")) {
                    RenderSpeedSettingsTab(currentSpeed, isCoop, isHost);
                    UiTabItemEnd();
                }
                sym::ImGui_EndTabBar();
            }
        }
    }
}

// ============================================================================
// Non-intrusive path hover tooltip
// ============================================================================

std::string GoCodeLabel(int32_t code) {
    switch (code) {
        case 0: return St("gocode_none");
        case 1: return St("gocode_a");
        case 2: return St("gocode_b");
        case 3: return St("gocode_c");
        case 4: return St("gocode_d");
        case 5: return St("gocode_wait_for_clear");
        case 6: return St("gocode_wait_in_place");
        default: {
            std::string fmt = St("gocode_unknown_fmt");
            return Fmt(fmt.c_str(), static_cast<int>(code));
        }
    }
}

std::string LookModeLabel(int32_t mode) {
    switch (mode) {
        case 0: return St("look_mode_free");
        case 1: return St("look_mode_dir");
        case 2: return St("look_mode_locked_dir");
        case 3: return St("look_mode_point");
        default: return St("look_mode_unknown");
    }
}

struct TooltipLine {
    std::string text;
    ImVec4 color;
};

void RenderHoverTooltip(const HoverPathInfo& info, const ImVec2& display) {
    if (!info.valid) return;
    std::string lineFmt = St("tooltip_line_fmt");
    auto makeLine = [&lineFmt](const std::string& label, const std::string& value) -> TooltipLine {
        return TooltipLine{Fmt(lineFmt.c_str(), label.c_str(), value.c_str()), kColNormal};
    };

    std::vector<TooltipLine> lines;

    // Title: trooper name plus squad tag if the trooper belongs to a squad.
    std::string trooperName = info.trooperName;
    if (trooperName.empty()) {
        std::string fmt = St("label_trooper_id_fmt");
        trooperName = Fmt(fmt.c_str(), static_cast<unsigned int>(info.trooperId));
    }
    std::string title = trooperName;
    if (info.squadId != 0) {
        const SquadGroup* squad = squad_formation::FindSquad(info.squadId);
        if (!squad) squad = squad_formation::FindSquadByMember(info.trooperId);
        if (squad) {
            std::string squadName = SquadName(*squad);
            std::string fmt = St("tooltip_squad_tag_fmt");
            title = Fmt(fmt.c_str(), trooperName.c_str(), St("tooltip_squad_word").c_str(), squadName.c_str());
        }
    } else if (const SquadGroup* squad = squad_formation::FindSquadByMember(info.trooperId)) {
        std::string squadName = SquadName(*squad);
        std::string fmt = St("tooltip_squad_tag_fmt");
        title = Fmt(fmt.c_str(), trooperName.c_str(), St("tooltip_squad_word").c_str(), squadName.c_str());
    }
    lines.push_back(TooltipLine{title, kColGold});

    // Stance
    lines.push_back(makeLine(St("tooltip_label_stance"), St(info.isCrouched ? "stance_crouched" : "stance_standing")));

    // Concealment
    const char* concealKey = info.isSpotted ? "conceal_spotted" : (info.isConcealed ? "conceal_hidden" : "conceal_exposed");
    lines.push_back(makeLine(St("tooltip_label_concealment"), St(concealKey)));

    // Movement (+ speed sync)
    std::string movement = St(info.isSprinting ? "move_sprinting" : "move_walking");
    if (info.isSpeedSync) movement += St("movement_speed_sync_suffix");
    lines.push_back(makeLine(St("tooltip_label_movement"), movement));

    // ROE
    std::string roe;
    if (info.isSilent) roe = St("roe_silent");
    if (info.isAlwaysWait) {
        if (!roe.empty()) roe += St("list_separator");
        roe += St("roe_always_wait");
    }
    if (roe.empty()) roe = St("roe_standard");
    lines.push_back(makeLine(St("tooltip_label_roe"), roe));

    // Look mode
    lines.push_back(makeLine(St("tooltip_label_look_mode"), LookModeLabel(info.lookMode)));

    // Pending GoCode
    lines.push_back(makeLine(St("tooltip_label_gocode"), GoCodeLabel(info.pendingGoCode)));

    // Queued multi-actions
    if (info.queuedActionTypes.empty()) {
        lines.push_back(makeLine(St("tooltip_label_queued_actions"), St("common_none")));
    } else {
        std::string headerFmt = St("tooltip_header_fmt");
        lines.push_back(TooltipLine{Fmt(headerFmt.c_str(), St("tooltip_label_queued_actions").c_str()), kColCyan});
        std::string itemFmt = St("tooltip_item_fmt");
        for (size_t i = 0; i < info.queuedActionTypes.size(); ++i) {
            std::string item = Fmt(itemFmt.c_str(), static_cast<int>(i + 1),
                                   i18n::ActionTypeLabel(info.queuedActionTypes[i]));
            lines.push_back(TooltipLine{item, kColNormal});
        }
    }

    // Sync point IDs
    if (info.activeSyncIds.empty()) {
        lines.push_back(makeLine(St("tooltip_label_sync_points"), St("common_none")));
    } else {
        std::string joined;
        for (size_t i = 0; i < info.activeSyncIds.size(); ++i) {
            if (i > 0) joined += St("list_separator");
            joined += Fmt("S%u", static_cast<unsigned int>(info.activeSyncIds[i]));
        }
        lines.push_back(makeLine(St("tooltip_label_sync_points"), joined));
    }

    // Distance & estimated ETA
    float distance = std::isfinite(info.distanceFromTrooperM) ? std::max(0.0f, info.distanceFromTrooperM) : 0.0f;
    float eta = std::isfinite(info.estimatedEtaSec) ? std::max(0.0f, info.estimatedEtaSec) : 0.0f;
    {
        std::string fmt = St("distance_value_fmt");
        lines.push_back(makeLine(St("tooltip_label_distance"), Fmt(fmt.c_str(), static_cast<double>(distance))));
    }
    {
        std::string fmt = St("eta_value_fmt");
        lines.push_back(makeLine(St("tooltip_label_eta"), Fmt(fmt.c_str(), static_cast<double>(eta))));
    }

    // Clamp estimated tooltip bounds inside the display so it never spills off-screen.
    float maxWidth = 0.0f;
    for (const auto& line : lines) maxWidth = std::max(maxWidth, EstimateTextWidthPx(line.text));
    float estWidth = maxWidth + 24.0f;
    float estHeight = static_cast<float>(lines.size()) * 18.0f + 22.0f;
    float x = info.screenPos.x + 18.0f;
    float y = info.screenPos.y + 18.0f;
    float maxX = std::max(8.0f, display.x - estWidth - 8.0f);
    float maxY = std::max(8.0f, display.y - estHeight - 8.0f);
    x = std::clamp(x, 8.0f, maxX);
    y = std::clamp(y, 8.0f, maxY);

    const int flags = Mask({&sym::ImGuiWinFlag_NoTitleBar, &sym::ImGuiWinFlag_NoResize, &sym::ImGuiWinFlag_NoMove,
                            &sym::ImGuiWinFlag_AlwaysAutoResize, &sym::ImGuiWinFlag_NoSavedSettings,
                            &sym::ImGuiWinFlag_NoFocusOnAppearing, &sym::ImGuiWinFlag_NoInputs});
    sym::SetNextWindowPos(x, y, CondAlways(), 0.0f, 0.0f);
    if (WindowScope window("##tps_hover_tooltip", nullptr, flags); window) {
        for (const auto& line : lines) UiTextColored(line.color, line.text);
    }
}

// ============================================================================
// Transient status toast
// ============================================================================

bool ToastActive() {
    if (g_ui.toastText.empty()) return false;
    if (Clock::now() >= g_ui.toastExpiry) {
        g_ui.toastText.clear();
        return false;
    }
    return true;
}

void RenderStatusToast(const ImVec2& display) {
    if (!ToastActive()) return;
    const int flags = Mask({&sym::ImGuiWinFlag_NoTitleBar, &sym::ImGuiWinFlag_NoResize, &sym::ImGuiWinFlag_NoMove,
                            &sym::ImGuiWinFlag_AlwaysAutoResize, &sym::ImGuiWinFlag_NoSavedSettings,
                            &sym::ImGuiWinFlag_NoFocusOnAppearing, &sym::ImGuiWinFlag_NoInputs});
    sym::SetNextWindowPos(display.x * 0.5f, std::max(80.0f, display.y - 72.0f), CondAlways(), 0.5f, 1.0f);
    if (WindowScope window("##tps_status_toast", nullptr, flags); window) {
        UiTextColored(kColGreen, g_ui.toastText);
    }
}

} // namespace

// ============================================================================
// Public API
// ============================================================================

void Init() {
    g_ui = UiRuntime{};
    s_namedSlotBuf[0] = '\0';
    g_ui.formationSpacing = config::Get().defaultFormationSpacing;
    g_ui.selectedSlotId = QuickSlotId(0);
}

void ToggleMainPanel() {
    g_ui.mainOpen = !g_ui.mainOpen;
}

bool IsMainPanelOpen() {
    return g_ui.mainOpen;
}

void SetStatusToast(const std::string& text, float durationSec) {
    if (text.empty() || durationSec <= 0.0f) {
        g_ui.toastText.clear();
        g_ui.toastExpiry = Clock::time_point{};
        return;
    }
    g_ui.toastText = text;
    g_ui.toastExpiry = Clock::now() + std::chrono::milliseconds(static_cast<int64_t>(durationSec * 1000.0f));
}

void RenderFrame(const std::vector<TrooperSnapshot>& troopers, const HoverPathInfo& hoverInfo, float currentSpeed,
                 bool isCoop, bool isHost) {
    const ModConfig& cfg = config::Get();
    EnsureSelectedTrooper(troopers);
    const ImVec2 display = DisplaySize();

    if (cfg.showOverlayBadges) RenderWorldOverlays(troopers, display);
    if (cfg.showHudSpeedBar) RenderHudSpeedBar(currentSpeed, isCoop, isHost, display);
    if (g_ui.mainOpen) RenderMainPanel(troopers, currentSpeed, isCoop, isHost, display);
    if (hoverInfo.valid && cfg.enablePathHover) RenderHoverTooltip(hoverInfo, display);
    RenderStatusToast(display);
}

} // namespace tps::ui
