#include "ui/overlay_ui.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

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
#include "features/plan_history.h"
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
constexpr float kMinPanelWidth = 460.0f;
constexpr float kMinPanelHeight = 400.0f;
constexpr float kSpacingRegenMinDeltaM = 0.05f;
constexpr int kSpacingRegenMinIntervalMs = 180;
constexpr float kTooltipIconSize = 16.0f;
constexpr float kTooltipIconGap = 4.0f;
constexpr float kTooltipRowSpacingY = 4.0f;
constexpr int kVkShift = 0x10;
constexpr int kVkControl = 0x11;
constexpr int kVkMenu = 0x12;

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

void UiSameLine(float spacing = -1.0f) {
    if (sym::ImGui_SameLine.Resolved()) sym::ImGui_SameLine(0.0f, spacing);
}

void UiSeparator() {
    if (sym::ImGui_Separator.Resolved()) sym::ImGui_Separator();
}

void UiDummy(float width, float height) {
    if (!sym::ImGui_Dummy.Resolved()) return;
    ImVec2 size{width, height};
    sym::ImGui_Dummy(&size);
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

float ContentWidth(float winW) {
    return std::max(160.0f, winW - 24.0f);
}

float EstimateButtonWidthPx(const std::string& visible) {
    return EstimateTextWidthPx(visible) + 22.0f;
}

// Width-aware button flow: emits SameLine only when the estimated button fits the current row.
class FlowRow {
  public:
    explicit FlowRow(float availableWidth, float spacing = 6.0f)
        : available_(std::max(availableWidth, 1.0f)), spacing_(spacing) {}

    bool Place(float estimatedWidth) {
        const float w = std::max(estimatedWidth, 0.0f);
        if (hasAny_ && used_ + spacing_ + w <= available_) {
            used_ += spacing_ + w;
            return true;
        }
        used_ = w;
        hasAny_ = true;
        return false;
    }

    bool Button(const std::string& visible, const std::string& id) {
        if (Place(EstimateButtonWidthPx(visible))) UiSameLine();
        return UiButton(visible, id);
    }

    float UsedWidth() const { return used_; }

  private:
    float available_ = 0.0f;
    float spacing_ = 6.0f;
    float used_ = 0.0f;
    bool hasAny_ = false;
};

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

// RAII style-color stack that always pops exactly as many colors as it pushed.
class StyleColorScope {
  public:
    void Push(const dk2ml::Enum& colorIdx, uint32_t rgba) {
        if (!sym::ImGui_PushStyleColorU32.Resolved() || !sym::ImGui_PopStyleColor.Resolved() || !colorIdx.Resolved()) {
            return;
        }
        sym::ImGui_PushStyleColorU32(static_cast<int>(colorIdx.Get()), rgba);
        ++count_;
    }
    ~StyleColorScope() {
        if (count_ > 0 && sym::ImGui_PopStyleColor.Resolved()) sym::ImGui_PopStyleColor(count_);
    }
    StyleColorScope() = default;
    StyleColorScope(const StyleColorScope&) = delete;
    StyleColorScope& operator=(const StyleColorScope&) = delete;

  private:
    int count_ = 0;
};

struct Draw2D {
    void* dl = nullptr;
    bool line = false;
    bool circle = false;
    bool circleFilled = false;
    bool rect = false;
    bool rectFilled = false;
    bool text = false;
    bool image = false;

    explicit operator bool() const { return dl != nullptr; }
    bool HasAny() const { return line || circle || circleFilled || rect || rectFilled || text || image; }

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
    void Image(void* texId, const ImVec2& pMin, const ImVec2& pMax, const ImVec2& uvMin, const ImVec2& uvMax,
               uint32_t col) const {
        if (image && dl && texId) {
            sym::ImDrawList_AddImage(dl, texId, &pMin, &pMax, &uvMin, &uvMax, col);
        }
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
    d.image = sym::ImDrawList_AddImage.Resolved();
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
// Vector tactical icons (fallback for native textures + inline tooltip icons)
// ============================================================================

const uint32_t kRedU32 = Rgba(255, 104, 112);
const uint32_t kPurpleU32 = Rgba(188, 152, 255);
const uint32_t kWhiteU32 = Rgba(236, 242, 255);

void DrawEyeOutline(const Draw2D& d, const ImVec2& c, float r, uint32_t col, float th) {
    const ImVec2 p0{c.x - r, c.y};
    const ImVec2 p1{c.x - r * 0.42f, c.y - r * 0.52f};
    const ImVec2 p2{c.x + r * 0.42f, c.y - r * 0.52f};
    const ImVec2 p3{c.x + r, c.y};
    const ImVec2 p4{c.x + r * 0.42f, c.y + r * 0.52f};
    const ImVec2 p5{c.x - r * 0.42f, c.y + r * 0.52f};
    d.Line(p0, p1, col, th);
    d.Line(p1, p2, col, th);
    d.Line(p2, p3, col, th);
    d.Line(p3, p4, col, th);
    d.Line(p4, p5, col, th);
    d.Line(p5, p0, col, th);
}

void DrawXMark(const Draw2D& d, const ImVec2& c, float s, uint32_t col, float th) {
    d.Line(ImVec2{c.x - s, c.y - s}, ImVec2{c.x + s, c.y + s}, col, th);
    d.Line(ImVec2{c.x + s, c.y - s}, ImVec2{c.x - s, c.y + s}, col, th);
}

uint32_t ActionGlyphColor(int32_t actionType) {
    switch (actionType) {
        case 3:
        case 10:
        case 36:
            return kGreenU32;
        case 4:
        case 5:
        case 6:
        case 8:
        case 9:
        case 12:
        case 13:
        case 14:
        case 26:
        case 32:
        case 33:
        case 42:
        case 43:
            return kCyanU32;
        case 18:
        case 37:
        case 41:
        case 46:
        case 48:
        case 49:
            return kPurpleU32;
        case 17:
        case 23:
        case 25:
        case 38:
        case 50:
            return kRedU32;
        case 19:
        case 20:
        case 24:
        case 27:
        case 28:
        case 29:
        case 34:
        case 35:
            return kOrangeU32;
        default:
            return kGoldU32;
    }
}

void DrawActionGlyph(const Draw2D& d, int32_t actionType, const ImVec2& c, float r, uint32_t col) {
    const float th = std::max(1.15f, r * 0.23f);
    auto point = [&](float x, float y) -> ImVec2 { return ImVec2{c.x + x * r, c.y + y * r}; };
    auto line = [&](float x1, float y1, float x2, float y2) { d.Line(point(x1, y1), point(x2, y2), col, th); };
    auto dot = [&](float x, float y, float rad) { d.CircleFilled(point(x, y), rad * r, col, 12); };
    auto ring = [&](float x, float y, float rad) { d.Circle(point(x, y), rad * r, col, 18, th); };
    auto rect = [&](float x1, float y1, float x2, float y2) { d.Rect(point(x1, y1), point(x2, y2), col, 2.0f, 0, th); };
    auto fillRect = [&](float x1, float y1, float x2, float y2, float rounding) {
        d.RectFilled(point(x1, y1), point(x2, y2), col, rounding, 0);
    };

    switch (actionType) {
        case 0:
            ring(0.0f, 0.0f, 0.55f);
            dot(0.0f, 0.0f, 0.18f);
            break;
        case 1:  // reload: circular magazine arrow
            ring(0.0f, 0.05f, 0.68f);
            line(0.38f, -0.74f, 0.72f, -0.34f);
            line(0.72f, -0.34f, 0.25f, -0.30f);
            line(0.0f, -0.28f, 0.0f, 0.40f);
            break;
        case 2:  // switch weapon: opposing arrows
            line(-0.80f, -0.34f, 0.78f, -0.34f);
            line(0.78f, -0.34f, 0.38f, -0.72f);
            line(0.78f, -0.34f, 0.38f, 0.04f);
            line(0.80f, 0.38f, -0.78f, 0.38f);
            line(-0.78f, 0.38f, -0.38f, 0.02f);
            line(-0.78f, 0.38f, -0.38f, 0.76f);
            break;
        case 3:  // hide: eye with slash
            DrawEyeOutline(d, c, r, col, th);
            dot(0.0f, 0.0f, 0.22f);
            line(-0.68f, 0.68f, 0.68f, -0.68f);
            break;
        case 4:  // look at direction
            DrawEyeOutline(d, c, r, col, th);
            dot(0.30f, -0.03f, 0.23f);
            break;
        case 5:  // locked look direction: padlock
            rect(-0.42f, -0.08f, 0.42f, 0.55f);
            line(-0.28f, -0.08f, -0.28f, -0.38f);
            line(-0.28f, -0.38f, -0.10f, -0.58f);
            line(-0.10f, -0.58f, 0.10f, -0.58f);
            line(0.10f, -0.58f, 0.28f, -0.38f);
            line(0.28f, -0.38f, 0.28f, -0.08f);
            dot(0.0f, 0.23f, 0.11f);
            break;
        case 6:  // look at point: reticle
            ring(0.0f, 0.0f, 0.62f);
            dot(0.0f, 0.0f, 0.16f);
            line(-0.90f, 0.0f, -0.44f, 0.0f);
            line(0.44f, 0.0f, 0.90f, 0.0f);
            line(0.0f, -0.90f, 0.0f, -0.44f);
            line(0.0f, 0.44f, 0.0f, 0.90f);
            break;
        case 7:  // wait for GoCode: signal flag
            line(-0.45f, -0.72f, -0.45f, 0.78f);
            line(-0.45f, -0.68f, 0.62f, -0.34f);
            line(0.62f, -0.34f, -0.45f, 0.02f);
            dot(-0.45f, 0.78f, 0.12f);
            break;
        case 8:  // sprint: double chevron
            line(-0.50f, -0.66f, 0.05f, 0.0f);
            line(0.05f, 0.0f, -0.50f, 0.66f);
            line(0.16f, -0.66f, 0.71f, 0.0f);
            line(0.71f, 0.0f, 0.16f, 0.66f);
            break;
        case 9:  // crouch: downward arrow to ground
            line(0.0f, -0.74f, 0.0f, 0.40f);
            line(0.0f, 0.40f, -0.48f, -0.02f);
            line(0.0f, 0.40f, 0.48f, -0.02f);
            line(-0.76f, 0.76f, 0.76f, 0.76f);
            break;
        case 10:  // go silent: muted speaker
            line(-0.76f, -0.22f, -0.38f, -0.22f);
            line(-0.38f, -0.22f, 0.06f, -0.62f);
            line(0.06f, -0.62f, 0.06f, 0.62f);
            line(0.06f, 0.62f, -0.38f, 0.22f);
            line(-0.38f, 0.22f, -0.76f, 0.22f);
            line(-0.76f, 0.22f, -0.76f, -0.22f);
            line(0.34f, -0.26f, 0.58f, 0.0f);
            line(0.58f, 0.0f, 0.34f, 0.26f);
            line(-0.72f, 0.72f, 0.72f, -0.72f);
            break;
        case 11:  // always wait: pause bars
            fillRect(-0.56f, -0.60f, -0.18f, 0.60f, 0.5f);
            fillRect(0.18f, -0.60f, 0.56f, 0.60f, 0.5f);
            break;
        case 12:  // speed sync: linked rings
            ring(-0.30f, 0.0f, 0.48f);
            ring(0.30f, 0.0f, 0.48f);
            break;
        case 13:  // vault obstacle
            rect(-0.56f, 0.28f, 0.56f, 0.76f);
            line(-0.82f, 0.12f, -0.46f, -0.40f);
            line(-0.46f, -0.40f, 0.08f, -0.66f);
            line(0.08f, -0.66f, 0.62f, -0.40f);
            line(0.62f, -0.40f, 0.24f, -0.42f);
            line(0.62f, -0.40f, 0.52f, 0.0f);
            break;
        case 14:  // jump through window
            rect(-0.56f, -0.72f, 0.56f, 0.72f);
            line(-0.74f, 0.56f, 0.70f, -0.36f);
            line(0.70f, -0.36f, 0.26f, -0.36f);
            line(0.70f, -0.36f, 0.70f, 0.08f);
            break;
        case 15:  // grenade launcher
            line(-0.76f, 0.64f, 0.38f, -0.34f);
            line(-0.42f, -0.02f, -0.10f, -0.50f);
            ring(0.52f, -0.46f, 0.28f);
            dot(0.52f, -0.46f, 0.15f);
            break;
        case 16:  // rocket launcher
            line(-0.80f, 0.64f, 0.44f, -0.36f);
            line(-0.34f, 0.12f, -0.06f, -0.42f);
            line(0.44f, -0.36f, 0.90f, -0.56f);
            line(0.90f, -0.56f, 0.68f, -0.10f);
            line(0.68f, -0.10f, 0.44f, -0.36f);
            break;
        case 17:  // suppress: fan of fire
            dot(-0.68f, 0.52f, 0.15f);
            line(-0.62f, 0.52f, 0.86f, -0.58f);
            line(-0.62f, 0.52f, 0.88f, -0.02f);
            line(-0.62f, 0.52f, 0.86f, 0.54f);
            line(-0.32f, 0.24f, -0.06f, -0.38f);
            break;
        case 18:  // wait for sync: hourglass
            line(-0.60f, -0.68f, 0.60f, -0.68f);
            line(-0.60f, 0.68f, 0.60f, 0.68f);
            line(-0.48f, -0.68f, 0.48f, 0.68f);
            line(0.48f, -0.68f, -0.48f, 0.68f);
            break;
        case 19:
            DrawXMark(d, c, r * 0.62f, col, th);
            break;
        case 20:  // kick door
            rect(0.14f, -0.76f, 0.74f, 0.76f);
            dot(0.54f, 0.10f, 0.09f);
            line(-0.82f, 0.0f, -0.08f, 0.0f);
            line(-0.08f, 0.0f, -0.40f, -0.30f);
            line(-0.08f, 0.0f, -0.40f, 0.30f);
            break;
        case 21:  // open door
            line(-0.72f, -0.72f, -0.18f, -0.72f);
            line(-0.72f, 0.72f, -0.18f, 0.72f);
            line(-0.72f, -0.72f, -0.72f, 0.72f);
            line(-0.18f, -0.72f, 0.04f, -0.40f);
            line(-0.18f, 0.72f, 0.04f, 0.40f);
            line(-0.18f, -0.30f, 0.06f, 0.30f);
            line(0.10f, 0.0f, 0.84f, 0.0f);
            line(0.84f, 0.0f, 0.46f, -0.34f);
            line(0.84f, 0.0f, 0.46f, 0.34f);
            break;
        case 22:  // close door
            rect(0.10f, -0.72f, 0.72f, 0.72f);
            line(0.86f, 0.0f, -0.62f, 0.0f);
            line(-0.62f, 0.0f, -0.22f, -0.34f);
            line(-0.62f, 0.0f, -0.22f, 0.34f);
            break;
        case 23:  // throw grenade
            ring(0.0f, 0.16f, 0.50f);
            dot(0.0f, 0.16f, 0.20f);
            line(-0.18f, -0.36f, 0.18f, -0.36f);
            line(0.18f, -0.46f, 0.52f, -0.62f);
            line(0.52f, -0.62f, 0.64f, -0.36f);
            ring(0.20f, -0.58f, 0.18f);
            break;
        case 24:  // plant explosives
            rect(-0.66f, -0.20f, 0.66f, 0.56f);
            line(-0.26f, -0.20f, -0.26f, -0.50f);
            line(-0.26f, -0.50f, 0.26f, -0.50f);
            line(0.26f, -0.50f, 0.26f, -0.20f);
            dot(0.34f, 0.18f, 0.11f);
            line(-0.38f, 0.18f, -0.04f, 0.18f);
            line(-0.04f, 0.18f, 0.18f, 0.18f);
            break;
        case 25:  // waiting for detonation
            ring(0.0f, 0.18f, 0.48f);
            line(0.18f, -0.30f, 0.48f, -0.62f);
            line(0.58f, -0.72f, 0.82f, -0.56f);
            line(0.58f, -0.72f, 0.42f, -0.86f);
            line(0.58f, -0.72f, 0.74f, -0.88f);
            break;
        case 26:  // spy camera
            rect(-0.76f, -0.26f, 0.60f, 0.48f);
            rect(-0.04f, -0.48f, 0.38f, -0.26f);
            ring(-0.06f, 0.11f, 0.28f);
            dot(-0.06f, 0.11f, 0.10f);
            line(0.42f, -0.08f, 0.70f, -0.08f);
            break;
        case 27:  // crowbar
            line(-0.58f, 0.82f, -0.32f, 0.24f);
            line(-0.32f, 0.24f, -0.22f, -0.36f);
            line(-0.22f, -0.36f, 0.04f, -0.70f);
            line(0.04f, -0.70f, 0.42f, -0.78f);
            line(0.42f, -0.78f, 0.70f, -0.52f);
            line(0.70f, -0.52f, 0.50f, -0.38f);
            break;
        case 28:  // feet of steel: boot outline
            line(-0.28f, -0.80f, 0.26f, -0.80f);
            line(0.26f, -0.80f, 0.30f, 0.02f);
            line(0.30f, 0.02f, 0.76f, 0.30f);
            line(0.76f, 0.30f, 0.82f, 0.66f);
            line(0.82f, 0.66f, -0.28f, 0.66f);
            line(-0.28f, 0.66f, -0.28f, -0.80f);
            line(-0.20f, 0.54f, 0.74f, 0.54f);
            break;
        case 29:  // dynamic hammer
            d.Line(point(-0.60f, 0.76f), point(0.22f, -0.22f), col, th);
            d.Line(point(-0.16f, -0.72f), point(0.72f, 0.08f), col, th * 2.5f);
            break;
        case 30:  // pick lock: key
            ring(-0.54f, -0.30f, 0.28f);
            line(-0.32f, -0.10f, 0.74f, 0.54f);
            line(0.30f, 0.28f, 0.08f, 0.64f);
            line(0.54f, 0.43f, 0.32f, 0.80f);
            break;
        case 31:  // lockpick machine: key + motor
            ring(-0.52f, -0.32f, 0.25f);
            line(-0.32f, -0.11f, 0.56f, 0.42f);
            rect(0.36f, 0.44f, 0.80f, 0.78f);
            line(0.28f, 0.66f, 0.36f, 0.66f);
            break;
        case 32:  // clear window
            rect(-0.70f, -0.68f, 0.70f, 0.68f);
            line(0.0f, -0.68f, 0.0f, 0.68f);
            line(-0.70f, 0.0f, 0.70f, 0.0f);
            line(-0.46f, -0.24f, -0.14f, -0.50f);
            line(0.20f, 0.24f, 0.48f, 0.48f);
            break;
        case 33:  // defuse bomb: pliers
            line(-0.56f, -0.68f, 0.50f, 0.66f);
            line(0.56f, -0.68f, -0.50f, 0.66f);
            ring(-0.52f, 0.70f, 0.22f);
            ring(0.52f, 0.70f, 0.22f);
            break;
        case 34:  // breacher shotgun
            line(-0.82f, -0.10f, 0.82f, -0.10f);
            line(-0.82f, 0.12f, 0.38f, 0.12f);
            line(-0.82f, -0.10f, -0.74f, 0.44f);
            line(-0.74f, 0.44f, -0.36f, 0.40f);
            line(-0.36f, 0.40f, -0.14f, 0.12f);
            line(-0.10f, 0.12f, -0.24f, 0.66f);
            break;
        case 35:  // bolt cutter
            line(-0.66f, -0.74f, 0.44f, 0.40f);
            line(0.66f, -0.74f, -0.44f, 0.40f);
            line(0.10f, 0.06f, 0.42f, 0.56f);
            line(-0.10f, 0.06f, -0.42f, 0.56f);
            ring(-0.48f, 0.70f, 0.22f);
            ring(0.48f, 0.70f, 0.22f);
            break;
        case 36:  // retrieve evidence: document
            rect(-0.55f, -0.72f, 0.45f, 0.72f);
            line(0.15f, -0.72f, 0.45f, -0.42f);
            line(0.15f, -0.72f, 0.15f, -0.42f);
            line(0.15f, -0.42f, 0.45f, -0.42f);
            line(-0.32f, -0.12f, 0.22f, -0.12f);
            line(-0.32f, 0.14f, 0.22f, 0.14f);
            line(-0.32f, 0.40f, 0.06f, 0.40f);
            break;
        case 37:  // thermal torch: flame
            line(-0.04f, -0.86f, 0.44f, -0.24f);
            line(0.44f, -0.24f, 0.40f, 0.24f);
            line(0.40f, 0.24f, 0.10f, 0.70f);
            line(0.10f, 0.70f, -0.34f, 0.66f);
            line(-0.34f, 0.66f, -0.56f, 0.24f);
            line(-0.56f, 0.24f, -0.34f, -0.10f);
            line(-0.34f, -0.10f, -0.18f, 0.12f);
            line(-0.18f, 0.12f, 0.02f, -0.36f);
            line(0.02f, -0.36f, -0.04f, -0.86f);
            dot(0.0f, 0.30f, 0.14f);
            break;
        case 38:  // sabotage: wrench
            d.Line(point(-0.64f, 0.74f), point(0.22f, -0.10f), col, th * 1.8f);
            line(0.02f, -0.48f, 0.14f, -0.78f);
            line(0.14f, -0.78f, 0.50f, -0.82f);
            line(0.50f, -0.82f, 0.80f, -0.56f);
            line(0.80f, -0.56f, 0.74f, -0.26f);
            line(0.74f, -0.26f, 0.56f, -0.46f);
            line(0.56f, -0.46f, 0.34f, -0.22f);
            line(0.34f, -0.22f, 0.22f, -0.10f);
            break;
        case 39:  // interact: gear/core
            ring(0.0f, 0.0f, 0.42f);
            dot(0.0f, 0.0f, 0.15f);
            line(0.0f, -0.86f, 0.0f, -0.58f);
            line(0.0f, 0.58f, 0.0f, 0.86f);
            line(-0.86f, 0.0f, -0.58f, 0.0f);
            line(0.58f, 0.0f, 0.86f, 0.0f);
            break;
        case 40:  // mount weapon: tripod turret
            line(-0.80f, 0.74f, 0.80f, 0.74f);
            line(0.0f, 0.74f, 0.0f, 0.02f);
            line(0.0f, 0.42f, -0.48f, 0.74f);
            line(0.0f, 0.42f, 0.48f, 0.74f);
            d.Line(point(-0.10f, -0.02f), point(0.76f, -0.52f), col, th * 1.6f);
            ring(0.0f, -0.04f, 0.16f);
            break;
        case 41:  // arrest: handcuffs
            ring(-0.34f, 0.0f, 0.34f);
            ring(0.34f, 0.0f, 0.34f);
            line(-0.10f, 0.0f, 0.10f, 0.0f);
            dot(-0.34f, 0.16f, 0.08f);
            dot(0.34f, 0.16f, 0.08f);
            break;
        case 42:  // follow
            line(-0.80f, 0.0f, 0.60f, 0.0f);
            line(0.60f, 0.0f, 0.12f, -0.48f);
            line(0.60f, 0.0f, 0.12f, 0.48f);
            break;
        case 43:  // stop follow
            line(-0.80f, 0.0f, 0.26f, 0.0f);
            line(0.26f, 0.0f, -0.10f, -0.36f);
            line(0.26f, 0.0f, -0.10f, 0.36f);
            line(0.78f, -0.64f, 0.78f, 0.64f);
            break;
        case 44:  // secure hostage: guarded person
            dot(0.0f, -0.42f, 0.24f);
            line(-0.58f, 0.66f, -0.42f, 0.12f);
            line(-0.42f, 0.12f, 0.42f, 0.12f);
            line(0.42f, 0.12f, 0.58f, 0.66f);
            line(0.0f, -0.16f, 0.0f, 0.66f);
            break;
        case 45:  // evacuate hostage: person moving right
            dot(-0.38f, -0.34f, 0.22f);
            line(-0.78f, 0.56f, -0.62f, 0.06f);
            line(-0.62f, 0.06f, -0.16f, 0.06f);
            line(-0.16f, 0.06f, 0.04f, 0.56f);
            line(0.16f, 0.24f, 0.84f, 0.24f);
            line(0.84f, 0.24f, 0.52f, -0.04f);
            line(0.84f, 0.24f, 0.52f, 0.52f);
            break;
        case 46:  // persuade to reveal: speech bubble
            rect(-0.76f, -0.66f, 0.76f, 0.34f);
            line(-0.32f, 0.34f, -0.46f, 0.74f);
            line(-0.46f, 0.74f, 0.02f, 0.34f);
            dot(-0.38f, -0.16f, 0.10f);
            dot(0.0f, -0.16f, 0.10f);
            dot(0.38f, -0.16f, 0.10f);
            break;
        case 47:  // scatter civilians
            dot(0.0f, 0.0f, 0.17f);
            line(0.28f, -0.26f, 0.76f, -0.70f);
            line(0.76f, -0.70f, 0.36f, -0.62f);
            line(0.76f, -0.70f, 0.66f, -0.30f);
            line(-0.28f, -0.26f, -0.76f, -0.70f);
            line(-0.76f, -0.70f, -0.36f, -0.62f);
            line(-0.76f, -0.70f, -0.66f, -0.30f);
            line(0.0f, 0.26f, 0.0f, 0.82f);
            line(0.0f, 0.82f, -0.30f, 0.46f);
            line(0.0f, 0.82f, 0.30f, 0.46f);
            break;
        case 48:  // AI stop follow: robot face halted
            rect(-0.54f, -0.48f, 0.54f, 0.44f);
            dot(-0.22f, -0.05f, 0.10f);
            dot(0.22f, -0.05f, 0.10f);
            line(0.0f, -0.48f, 0.0f, -0.76f);
            line(0.48f, 0.60f, 0.86f, 0.60f);
            break;
        case 49:  // AI evacuate: robot face + arrow
            rect(-0.62f, -0.52f, 0.24f, 0.30f);
            dot(-0.38f, -0.13f, 0.09f);
            dot(-0.04f, -0.13f, 0.09f);
            line(-0.30f, 0.48f, 0.82f, 0.48f);
            line(0.82f, 0.48f, 0.48f, 0.18f);
            line(0.82f, 0.48f, 0.48f, 0.78f);
            break;
        case 50:
            DrawXMark(d, c, r * 0.68f, col, th);
            break;
        default:
            ring(0.0f, 0.0f, 0.56f);
            dot(0.0f, 0.0f, 0.15f);
            break;
    }
}

void DrawStatusGlyph(const Draw2D& d, StatusIconKind kind, const ImVec2& c, float r, bool dim) {
    const float th = std::max(1.15f, r * 0.22f);
    const uint8_t a = dim ? static_cast<uint8_t>(145) : static_cast<uint8_t>(255);
    switch (kind) {
        case StatusIconKind::Concealed: {
            const uint32_t col = WithAlpha(kGreenU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x, c.y}, r * 0.22f, col, 12);
            d.Line(ImVec2{c.x - r * 0.70f, c.y + r * 0.70f}, ImVec2{c.x + r * 0.70f, c.y - r * 0.70f}, col, th);
            break;
        }
        case StatusIconKind::Suspicious: {
            const uint32_t col = WithAlpha(kGoldU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x + r * 0.22f, c.y}, r * 0.24f, col, 12);
            d.Line(ImVec2{c.x + r * 0.40f, c.y - r * 0.78f}, ImVec2{c.x + r * 0.74f, c.y - r * 0.94f}, col, th);
            break;
        }
        case StatusIconKind::Spotted: {
            const uint32_t col = WithAlpha(kRedU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x, c.y}, r * 0.30f, col, 12);
            d.Line(ImVec2{c.x, c.y - r * 0.86f}, ImVec2{c.x, c.y - r * 1.10f}, col, th);
            d.Line(ImVec2{c.x - r * 0.72f, c.y - r * 0.84f}, ImVec2{c.x - r * 0.90f, c.y - r * 1.06f}, col, th);
            d.Line(ImVec2{c.x + r * 0.72f, c.y - r * 0.84f}, ImVec2{c.x + r * 0.90f, c.y - r * 1.06f}, col, th);
            break;
        }
        case StatusIconKind::InShadow: {
            const uint32_t col = WithAlpha(kPurpleU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x - r * 0.12f, c.y + r * 0.10f}, r * 0.25f, col, 12);
            d.Line(ImVec2{c.x - r * 0.82f, c.y - r * 0.56f}, ImVec2{c.x - r * 0.30f, c.y - r * 0.94f}, col, th);
            break;
        }
        case StatusIconKind::Crouch:
            DrawActionGlyph(d, 9, c, r, WithAlpha(kCyanU32, a));
            break;
        case StatusIconKind::Standing: {
            const uint32_t col = WithAlpha(kWhiteU32, a);
            d.CircleFilled(ImVec2{c.x, c.y - r * 0.58f}, r * 0.22f, col, 12);
            d.Line(ImVec2{c.x, c.y - r * 0.26f}, ImVec2{c.x, c.y + r * 0.28f}, col, th);
            d.Line(ImVec2{c.x - r * 0.54f, c.y + r * 0.02f}, ImVec2{c.x, c.y - r * 0.10f}, col, th);
            d.Line(ImVec2{c.x, c.y - r * 0.10f}, ImVec2{c.x + r * 0.54f, c.y + r * 0.02f}, col, th);
            d.Line(ImVec2{c.x, c.y + r * 0.28f}, ImVec2{c.x - r * 0.38f, c.y + r * 0.86f}, col, th);
            d.Line(ImVec2{c.x, c.y + r * 0.28f}, ImVec2{c.x + r * 0.38f, c.y + r * 0.86f}, col, th);
            break;
        }
        case StatusIconKind::Sprint:
            DrawActionGlyph(d, 8, c, r, WithAlpha(kCyanU32, a));
            break;
        case StatusIconKind::Silent:
            DrawActionGlyph(d, 10, c, r, WithAlpha(kGreenU32, a));
            break;
        case StatusIconKind::AlwaysWait:
            DrawActionGlyph(d, 11, c, r, WithAlpha(kGoldU32, a));
            break;
        case StatusIconKind::SpeedSync:
            DrawActionGlyph(d, 12, c, r, WithAlpha(kCyanU32, a));
            break;
        case StatusIconKind::GoCode:
            DrawActionGlyph(d, 7, c, r, WithAlpha(kGoldU32, a));
            break;
        case StatusIconKind::MultiAction: {
            const uint32_t col = WithAlpha(kGoldU32, a);
            for (int i = -1; i <= 1; ++i) {
                const float y = c.y + static_cast<float>(i) * r * 0.48f;
                d.CircleFilled(ImVec2{c.x - r * 0.62f, y}, r * 0.15f, col, 10);
                d.Line(ImVec2{c.x - r * 0.26f, y}, ImVec2{c.x + r * 0.74f, y}, col, th);
            }
            break;
        }
        case StatusIconKind::SyncPoint:
            DrawActionGlyph(d, 18, c, r, WithAlpha(kCyanU32, a));
            break;
        default: {
            const uint32_t col = WithAlpha(kWhiteU32, a);
            d.Circle(c, r * 0.62f, col, 18, th);
            d.CircleFilled(c, r * 0.16f, col, 10);
            break;
        }
    }
}

enum ExtraGlyph : int32_t {
    kGlyphNone = 0,
    kGlyphExposed = 1,
    kGlyphWalking = 2,
    kGlyphStandardRoe = 3,
    kGlyphFreeLook = 4,
};

void DrawExtraGlyph(const Draw2D& d, int32_t extra, const ImVec2& c, float r, bool dim) {
    const float th = std::max(1.15f, r * 0.22f);
    const uint8_t a = dim ? static_cast<uint8_t>(145) : static_cast<uint8_t>(255);
    switch (extra) {
        case kGlyphExposed: {
            const uint32_t col = WithAlpha(kGoldU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x, c.y}, r * 0.26f, col, 12);
            break;
        }
        case kGlyphWalking: {
            const uint32_t col = WithAlpha(kCyanU32, a);
            d.CircleFilled(ImVec2{c.x + r * 0.18f, c.y - r * 0.58f}, r * 0.21f, col, 12);
            d.Line(ImVec2{c.x + r * 0.10f, c.y - r * 0.30f}, ImVec2{c.x - r * 0.08f, c.y + r * 0.20f}, col, th);
            d.Line(ImVec2{c.x - r * 0.08f, c.y + r * 0.20f}, ImVec2{c.x - r * 0.46f, c.y + r * 0.78f}, col, th);
            d.Line(ImVec2{c.x - r * 0.08f, c.y + r * 0.20f}, ImVec2{c.x + r * 0.34f, c.y + r * 0.72f}, col, th);
            d.Line(ImVec2{c.x + r * 0.08f, c.y - r * 0.12f}, ImVec2{c.x - r * 0.44f, c.y + r * 0.06f}, col, th);
            d.Line(ImVec2{c.x + r * 0.08f, c.y - r * 0.12f}, ImVec2{c.x + r * 0.54f, c.y - r * 0.28f}, col, th);
            break;
        }
        case kGlyphStandardRoe: {
            const uint32_t col = WithAlpha(kGoldU32, a);
            const ImVec2 p1{c.x - r * 0.58f, c.y - r * 0.56f};
            const ImVec2 p2{c.x + r * 0.58f, c.y - r * 0.56f};
            const ImVec2 p3{c.x + r * 0.54f, c.y + r * 0.08f};
            const ImVec2 p4{c.x, c.y + r * 0.76f};
            const ImVec2 p5{c.x - r * 0.54f, c.y + r * 0.08f};
            d.Line(p1, p2, col, th);
            d.Line(p2, p3, col, th);
            d.Line(p3, p4, col, th);
            d.Line(p4, p5, col, th);
            d.Line(p5, p1, col, th);
            d.Line(ImVec2{c.x - r * 0.24f, c.y + r * 0.02f}, ImVec2{c.x - r * 0.04f, c.y + r * 0.22f}, col, th);
            d.Line(ImVec2{c.x - r * 0.04f, c.y + r * 0.22f}, ImVec2{c.x + r * 0.32f, c.y - r * 0.20f}, col, th);
            break;
        }
        case kGlyphFreeLook:
        default: {
            const uint32_t col = WithAlpha(kCyanU32, a);
            DrawEyeOutline(d, c, r, col, th);
            d.CircleFilled(ImVec2{c.x, c.y}, r * 0.24f, col, 12);
            break;
        }
    }
}

struct TooltipIcon {
    bool isAction = false;
    int32_t actionType = 0;
    StatusIconKind status = StatusIconKind::None;
    int32_t extra = kGlyphNone;
};

TooltipIcon StatusTip(StatusIconKind kind) {
    TooltipIcon icon;
    icon.status = kind;
    return icon;
}

TooltipIcon ActionTip(int32_t actionType) {
    TooltipIcon icon;
    icon.isAction = true;
    icon.actionType = actionType;
    return icon;
}

TooltipIcon ExtraTip(int32_t extra) {
    TooltipIcon icon;
    icon.extra = extra;
    return icon;
}

GameIconInfo ResolveTooltipIconTexture(const TooltipIcon& icon) {
    if (icon.isAction) return bridge::GetActionIcon(icon.actionType);
    if (icon.extra == kGlyphNone && icon.status != StatusIconKind::None) return bridge::GetStatusIcon(icon.status);
    return GameIconInfo{};
}

void DrawTooltipVectorIcon(const Draw2D& d, const TooltipIcon& icon, const ImVec2& center, bool dim) {
    const float r = 5.6f;
    if (icon.isAction) {
        const uint32_t col = dim ? WithAlpha(ActionGlyphColor(icon.actionType), 145) : ActionGlyphColor(icon.actionType);
        DrawActionGlyph(d, icon.actionType, center, r, col);
    } else if (icon.status != StatusIconKind::None) {
        DrawStatusGlyph(d, icon.status, center, r, dim);
    } else {
        DrawExtraGlyph(d, icon.extra, center, r, dim);
    }
}

// ============================================================================
// Runtime UI state
// ============================================================================

struct DraftParticipant {
    uint32_t trooperId = 0;
    int32_t wpIndex = 0;
};

struct ClusterPopupState {
    bool open = false;
    bool addMode = false;
    uint32_t trooperId = 0;
    int32_t wpIndex = -1;
    int32_t actionType = 0;
    uint32_t targetId = 0;
    uint32_t clusterTargetId = 0;
    int32_t orderNum = 1;
    int32_t clusterSize = 1;
    int32_t prevWpIndex = -1;
    int32_t prevActionType = 0;
    int32_t nextWpIndex = -1;
    int32_t nextActionType = 0;
    ImVec2 anchorScreen{};
    float stripMinX = 0.0f;
    float stripMinY = 0.0f;
    float stripMaxX = 0.0f;
    float stripMaxY = 0.0f;
};

struct UiRuntime {
    bool panelOpen = false;
    bool capturingSplitMergeKey = false;
    int captureSwallowFrames = 0;
    bool capturePrevDown[256] = {};
    bool worldOverlayHovered = false;
    bool overlayLmbWasDown = false;
    ClusterPopupState clusterPopup;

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
    float spacingRegenLastValue = 1.25f;
    Clock::time_point spacingRegenLastAt{};
    Clock::time_point spacingRegenLastEdit{};
    bool spacingRegenPending = false;
    bool spacingUndoOpen = false;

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
UiCallbacks g_callbacks;
static char s_namedSlotBuf[64] = "";

// ============================================================================
// Domain helpers
// ============================================================================

int NormalizeSquadModifierVk(int vk) {
    if (vk == kVkControl || vk == kVkShift) return vk;
    return kVkMenu;
}

std::string SquadModifierLabel(int vk) {
    switch (NormalizeSquadModifierVk(vk)) {
        case kVkControl: return St("hotkey_mod_ctrl");
        case kVkShift: return St("hotkey_mod_shift");
        default: return St("hotkey_mod_alt");
    }
}

std::string VirtualKeyName(int vk) {
    if (vk >= 0x41 && vk <= 0x5A) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x30 && vk <= 0x39) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x60 && vk <= 0x69) return Fmt("Numpad %d", vk - 0x60);
    if (vk >= 0x70 && vk <= 0x87) return Fmt("F%d", vk - 0x70 + 1);
    switch (vk) {
        case 0x08: return "Backspace";
        case 0x2D: return "Insert";
        case 0x2E: return "Delete";
        case 0x24: return "Home";
        case 0x23: return "End";
        case 0x21: return "PageUp";
        case 0x22: return "PageDown";
        case 0x25: return "Left";
        case 0x26: return "Up";
        case 0x27: return "Right";
        case 0x28: return "Down";
        case 0x6B: return "Numpad +";
        case 0x6D: return "Numpad -";
        case 0x6A: return "Numpad *";
        case 0x6F: return "Numpad /";
        case 0x6E: return "Numpad .";
        case 0x0D: return "Enter";
        case 0x20: return "Space";
        case 0x09: return "Tab";
        case 0xC0: return "`";
        case 0xBD: return "-";
        case 0xBB: return "=";
        case 0xDB: return "[";
        case 0xDD: return "]";
        case 0xDC: return "\\";
        case 0xBA: return ";";
        case 0xDE: return "'";
        case 0xBC: return ",";
        case 0xBE: return ".";
        case 0xBF: return "/";
        default: return Fmt("VK_%02X", static_cast<unsigned int>(vk & 0xFF));
    }
}

std::string FormatHotkeyCombo(uint32_t mods, int vk) {
    std::string combo;
    if ((mods & ModConfig::kModCtrl) != 0) combo += "Ctrl+";
    if ((mods & ModConfig::kModShift) != 0) combo += "Shift+";
    if ((mods & ModConfig::kModAlt) != 0) combo += "Alt+";
    combo += VirtualKeyName(vk);
    return combo;
}

bool IsBindableHotkeyVk(int vk) {
    // Allowlist standard non-modifier keyboard VKs (excludes Esc, Shift/Ctrl/Alt, Win, Caps, IME 0xE5, media keys)
    if (vk >= 0x30 && vk <= 0x39) return true; // 0-9
    if (vk >= 0x41 && vk <= 0x5A) return true; // A-Z
    if (vk >= 0x60 && vk <= 0x6F) return vk != 0x6C; // Numpad 0-9, *, +, -, ., /
    if (vk >= 0x70 && vk <= 0x87) return true; // F1-F24
    if (vk >= 0x20 && vk <= 0x28) return true; // Space, PgUp/Dn, End/Home, Arrows
    if (vk >= 0xBA && vk <= 0xC0) return true; // ; = , - . / `
    if (vk >= 0xDB && vk <= 0xDE) return true; // [ \ ] '
    return vk == 0x08 || vk == 0x09 || vk == 0x0D || vk == 0x2D || vk == 0x2E;
}

void SnapshotHotkeyCaptureState() {
    for (int vk = 0; vk < 256; ++vk) {
        g_ui.capturePrevDown[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
}

void PersistHotkeyConfig() {
    if (g_callbacks.onSaveConfig) {
        g_callbacks.onSaveConfig();
        return;
    }
    const DK2ML_API* api = bridge::Api();
    if (!api || !api->GetConfigDir()) return;
    const std::wstring dir = api->GetConfigDir();
    if (!dir.empty()) config::Save(dir);
}

void PollSplitMergeHotkeyCapture() {
    const DK2ML_API* api = bridge::Api();
    if (!api || !api->IsGameFocused()) {
        SnapshotHotkeyCaptureState();
        return;
    }
    const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (escDown && !g_ui.capturePrevDown[VK_ESCAPE]) {
        g_ui.capturingSplitMergeKey = false;
        g_ui.captureSwallowFrames = 3;
        SnapshotHotkeyCaptureState();
        SetStatusToast(St("toast_hotkey_rebind_canceled"));
        return;
    }
    ModConfig& cfg = config::Get();
    for (int vk = 0x08; vk <= 0xFE; ++vk) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (IsBindableHotkeyVk(vk) && down && !g_ui.capturePrevDown[vk]) {
            uint32_t mods = 0;
            if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) mods |= ModConfig::kModCtrl;
            if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) mods |= ModConfig::kModShift;
            if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) mods |= ModConfig::kModAlt;
            cfg.splitMergeModifiers = mods;
            cfg.vkSquadSplitMerge = vk;
            g_ui.capturingSplitMergeKey = false;
            g_ui.captureSwallowFrames = 3;
            const std::string combo = FormatHotkeyCombo(mods, vk);
            PersistHotkeyConfig();
            const std::string toastFmt = St("toast_hotkey_rebound_fmt");
            SetStatusToast(Fmt(toastFmt.c_str(), combo.c_str()));
            SnapshotHotkeyCaptureState();
            return;
        }
        g_ui.capturePrevDown[vk] = down;
    }
}

template <typename Fn>
auto MutatePlan(const char* reason, Fn&& fn) -> decltype(std::forward<Fn>(fn)()) {
    if (g_callbacks.onBeforePlanMutate) g_callbacks.onBeforePlanMutate(reason ? reason : "");
    auto result = fn();
    if (g_callbacks.onAfterPlanMutate) g_callbacks.onAfterPlanMutate(reason ? reason : "");
    return result;
}

bool RequestUndo() {
    bool ok = false;
    if (g_callbacks.onRequestUndo) ok = g_callbacks.onRequestUndo();
    SetStatusToast(St(ok ? "toast_undo_done" : "toast_undo_unavailable"));
    return ok;
}

bool RequestRedo() {
    bool ok = false;
    if (g_callbacks.onRequestRedo) ok = g_callbacks.onRequestRedo();
    SetStatusToast(St(ok ? "toast_redo_done" : "toast_redo_unavailable"));
    return ok;
}

void ResetSpacingRegenTracking(float spacing, Clock::time_point now) {
    g_ui.spacingRegenLastValue = spacing;
    g_ui.spacingRegenLastAt = now;
    g_ui.spacingRegenLastEdit = now;
    g_ui.spacingRegenPending = false;
}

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

void BroadcastRules() {
    net::Broadcast(net::MsgType::SyncRuleSync, sync_points::EncodeAllRules());
}

void BroadcastSquads() {
    net::Broadcast(net::MsgType::SquadSync, squad_formation::EncodeAllSquads());
}

void BroadcastSpeed() {
    float mult = speed_control::GetTargetMultiplier();
    config::Get().savedSpeedMultiplier = mult;
    if (g_callbacks.onSaveConfig) g_callbacks.onSaveConfig();
    net::Broadcast(net::MsgType::SpeedSync, speed_control::EncodeSpeedSync(mult));
}

// Ordered list of eActionType ordinals offered by the action picker (queueable real actions only).
std::vector<int32_t> BuildActionChoices() {
    static constexpr int32_t kOrder[] = {
        kActionCrouchToggle,    kActionSprintToggle,    kActionGoSilentToggle,
        kActionAlwaysWaitToggle, kActionSpeedSyncToggle, kActionHide,
        kActionReloadWeapon,    kActionSwitchWeapon,    kActionWaitForGoCode,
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

void RenderPlanTab(const std::vector<TrooperSnapshot>& troopers, float winW) {
    if (!g_ui.quickSlotInit) {
        g_ui.quickSlot = std::clamp(plan_staging::GetActiveQuickSlot(), 0, kQuickSlotCount - 1);
        g_ui.quickSlotInit = true;
        g_ui.selectedSlotId = QuickSlotId(g_ui.quickSlot);
        g_ui.selectedSlotName.clear();
    }
    EnsureSelectedTrooper(troopers);
    RefreshSlots(false);

    {
        const std::string historyFmt = St("plan_history_status_fmt");
        const std::string historyText = Fmt(historyFmt.c_str(), static_cast<int>(plan_history::UndoDepth()),
                                           static_cast<int>(plan_history::RedoDepth()));
        UiTextColored(kColCyan, historyText);
        FlowRow historyRow(ContentWidth(winW), 6.0f);
        if (historyRow.Button(St("btn_undo"), "plan_history_undo")) RequestUndo();
        if (historyRow.Button(St("btn_redo"), "plan_history_redo")) RequestRedo();
    }

    const std::string quickLabel = St("plan_quick_slots");
    FlowRow quickRow(ContentWidth(winW), 5.0f);
    quickRow.Place(EstimateTextWidthPx(quickLabel));
    UiText(quickLabel);
    for (int i = 0; i < kQuickSlotCount; ++i) {
        std::string visible = std::to_string(i + 1);
        if (g_ui.quickSlot == i) visible = "[" + visible + "]";
        if (quickRow.Button(visible, "plan_quick_" + std::to_string(i))) {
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
    if (TrooperCombo("plan_trooper", troopers, g_ui.selectedTrooperId, "sync_select_trooper")) {
        g_ui.selectedWpIndex = 0;
    }

    const std::string namedLabel = St("plan_named_slot_label");
    const float inputWidth = std::clamp(winW - 240.0f, 120.0f, 460.0f);
    FlowRow namedRow(ContentWidth(winW), 6.0f);
    namedRow.Place(EstimateTextWidthPx(namedLabel));
    UiText(namedLabel);
    if (namedRow.Place(inputWidth)) UiSameLine();
    if (sym::ImGui_InputTextEx.Resolved()) {
        const std::string inputLabel = "##tps_plan_named_slot";
        const std::string hint = St("plan_named_slot_hint");
        const ImVec2 inputSize{inputWidth, 0.0f};
        sym::ImGui_InputTextEx(inputLabel.c_str(), hint.c_str(), s_namedSlotBuf,
                               static_cast<int>(sizeof(s_namedSlotBuf)), &inputSize, 0, nullptr, nullptr);
    } else {
        UiTextColored(kColMuted, St("plan_named_slot_hint"));
    }
    if (namedRow.Button(St("plan_btn_save_named"), "plan_save_named")) {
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

    FlowRow planActions(ContentWidth(winW), 6.0f);
    if (planActions.Button(St("plan_btn_save"), "plan_save")) {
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
    if (planActions.Button(St("plan_btn_load_full"), "plan_load_full")) {
        StagedPlan loaded;
        if (plan_staging::LoadAndPreparePlan(g_ui.selectedSlotId, 0, loaded)) {
            MutatePlan("ui_plan_load_full", [&]() -> bool {
                std::unordered_map<uint32_t, uint32_t> resolvedIds;
                for (const auto& tp : loaded.troopers) {
                    const uint32_t resolvedId = ResolveStagedTrooperId(tp, troopers);
                    if (resolvedId == 0) continue;
                    bridge::SubmitTrooperPlanWithActions(resolvedId, tp.waypoints, tp.nativeActions);
                    if (tp.trooperId != 0 && resolvedId != tp.trooperId) resolvedIds[tp.trooperId] = resolvedId;
                }
                RemapPlanTrooperIds(loaded, resolvedIds);
                if (g_callbacks.onAddNativeSequentialAction) {
                    for (const auto& q : loaded.multiActions) {
                        for (const auto& item : q.items) {
                            int32_t invSlot = item.inventoryItem != 0
                                ? item.inventoryItem
                                : bridge::FindTrooperInventorySlotForAction(q.trooperId, item.actionType);
                            g_callbacks.onAddNativeSequentialAction(q.trooperId, q.wpIndex, item.actionType,
                                                                    invSlot, item.targetEntityId);
                        }
                    }
                }
                multi_action::Reset();
                sync_points::ReplaceAllRules(loaded.syncRules);
                squad_formation::ReplaceAllSquads(loaded.squads);
                BroadcastRules();
                BroadcastSquads();
                return true;
            });
            SetStatusToast(St("toast_plan_loaded"));
        } else {
            SetStatusToast(St("toast_plan_load_failed"));
        }
    }

    if (planActions.Button(St("plan_btn_load_selected"), "plan_load_selected")) {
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
                    MutatePlan("ui_plan_load_selected", [&]() -> bool {
                        bridge::SubmitTrooperPlanWithActions(onlyId, selectedPlan->waypoints,
                                                             selectedPlan->nativeActions);
                        if (g_callbacks.onAddNativeSequentialAction) {
                            for (const auto& q : loaded.multiActions) {
                                if (q.trooperId != selectedPlan->trooperId) continue;
                                for (const auto& item : q.items) {
                                    int32_t invSlot = item.inventoryItem != 0
                                        ? item.inventoryItem
                                        : bridge::FindTrooperInventorySlotForAction(onlyId, item.actionType);
                                    g_callbacks.onAddNativeSequentialAction(onlyId, q.wpIndex, item.actionType,
                                                                            invSlot, item.targetEntityId);
                                }
                            }
                        }
                        return true;
                    });
                    SetStatusToast(St("toast_trooper_plan_loaded"));
                } else {
                    SetStatusToast(St("toast_plan_load_failed"));
                }
            } else {
                SetStatusToast(St("toast_plan_load_failed"));
            }
        }
    }
    if (planActions.Button(St("plan_btn_delete"), "plan_delete")) {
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

void RenderMultiActionTab(const std::vector<TrooperSnapshot>& troopers, float winW) {
    UiTextWrapped(St("ma_fusion_hint"));
    if (troopers.empty()) {
        UiTextColored(kColWarn, St("ma_no_troopers"));
        return;
    }
    EnsureSelectedTrooper(troopers);
    UiText(St("ma_section_trooper"));
    bool anyLocal = false;
    for (const auto& t : troopers) {
        if (!t.localControlled) continue;
        anyLocal = true;
        std::string name = TrooperName(t);
        std::string id = "ma_trooper_" + std::to_string(t.entityId);
        if (UiSelectable(name, id, t.entityId == g_ui.selectedTrooperId)) {
            if (g_ui.selectedTrooperId != t.entityId) {
                g_ui.selectedTrooperId = t.entityId;
                g_ui.selectedWpIndex = 0;
            }
        }
    }
    if (!anyLocal) {
        UiTextColored(kColWarn, St("ma_no_troopers"));
        return;
    }

    const TrooperSnapshot* trooper = FindTrooper(troopers, g_ui.selectedTrooperId);
    if (!trooper || !trooper->localControlled) {
        for (const auto& t : troopers) {
            if (t.localControlled) {
                g_ui.selectedTrooperId = t.entityId;
                trooper = &t;
                break;
            }
        }
    }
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
        FlowRow addRow(ContentWidth(winW), 8.0f);
        (void)addRow.Place(std::min(ContentWidth(winW) * 0.55f, 320.0f));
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
        if (addRow.Button(St("ma_btn_add_action"), "ma_add")) {
            int32_t invSlot = multi_action::IsAimedActionType(chosenType)
                ? bridge::FindTrooperInventorySlotForAction(trooper->entityId, chosenType)
                : 0;
            uint32_t reuseTargetId = 0;
            for (const auto& a : trooper->actions) {
                if ((a.flags & 0x1u) == 0 && a.targetId != 0 && std::abs(a.wpIndex - g_ui.selectedWpIndex) <= 6) {
                    reuseTargetId = a.targetId;
                    break;
                }
            }
            bool ok = g_callbacks.onAddNativeSequentialAction &&
                      g_callbacks.onAddNativeSequentialAction(trooper->entityId, g_ui.selectedWpIndex, chosenType,
                                                              invSlot, reuseTargetId);
            if (ok) {
                if (multi_action::IsAimedActionType(chosenType)) {
                    // Close F9 panel so the player immediately sees & drags DK2's native grenade radius ring!
                    g_ui.panelOpen = false;
                    g_ui.capturingSplitMergeKey = false;
                }
                SetStatusToast(St("toast_action_queued"));
            } else {
                SetStatusToast(St("toast_action_queue_failed"));
            }
        }
    }

    UiSeparator();
    UiText(St("ma_section_native_list"));
    std::vector<RawActionWP> nativeRealActions;
    for (const auto& a : trooper->actions) {
        const bool realAct = a.type > 0 && a.type != 4 && a.type != 5 &&
                             a.type != 6 && a.type != 19 && a.type != 50 && a.type != 51;
        if (realAct && (a.flags & 0x1u) == 0) {
            nativeRealActions.push_back(a);
        }
    }
    std::sort(nativeRealActions.begin(), nativeRealActions.end(),
              [](const RawActionWP& a, const RawActionWP& b) { return a.wpIndex < b.wpIndex; });

    if (nativeRealActions.empty()) {
        UiTextColored(kColMuted, St("ma_native_list_empty"));
        return;
    }

    const std::string itemFmt = St("ma_native_item_fmt");
    for (size_t i = 0; i < nativeRealActions.size(); ++i) {
        const RawActionWP& act = nativeRealActions[i];
        const std::string itemText = Fmt(itemFmt.c_str(), act.wpIndex + 1, i18n::ActionTypeLabel(act.type));
        FlowRow itemRow(ContentWidth(winW), 5.0f);
        itemRow.Place(EstimateTextWidthPx(itemText));
        UiText(itemText);
        std::string suffix = std::to_string(act.wpIndex) + "_" + std::to_string(act.type) + "_" + std::to_string(i);
        if (itemRow.Button(St("ma_btn_remove"), "ma_native_remove_" + suffix)) {
            if (g_callbacks.onDeleteNativeAction &&
                g_callbacks.onDeleteNativeAction(trooper->entityId, act.wpIndex, act.type)) {
                SetStatusToast(St("toast_action_removed"));
            } else {
                SetStatusToast(St("toast_action_update_failed"));
            }
        }
    }
}

// ============================================================================
// Tab 3: Squad & Formation
// ============================================================================

bool GenerateFormationLegacy(const SquadGroup& squad, const std::vector<TrooperSnapshot>& troopers) {
    if (squad.memberIds.empty()) return false;
    const TrooperSnapshot* leader = FindTrooper(troopers, squad.memberIds[0]);
    if (!leader || leader->pathPoints.empty()) return false;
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
    return submitted > 0;
}

bool RunSquadRegeneration(uint32_t squadId, const std::vector<TrooperSnapshot>& troopers, bool allowLegacyFallback,
                          bool manageUndo = false) {
    if (g_callbacks.onRegenerateSquadPaths) return g_callbacks.onRegenerateSquadPaths(squadId, troopers, manageUndo);
    if (!allowLegacyFallback) return false;
    const SquadGroup* squad = squad_formation::FindSquad(squadId);
    if (!squad) return false;
    return GenerateFormationLegacy(*squad, troopers);
}

int32_t FindClosestWaypointIndexXZ(const std::vector<Vec3>& points, const Vec3& target) {
    if (points.empty()) return -1;
    size_t bestIdx = 0;
    float bestDistSq = 1e30f;
    for (size_t i = 0; i < points.size(); ++i) {
        const float dx = points[i].x - target.x;
        const float dz = points[i].z - target.z;
        const float d2 = dx * dx + dz * dz;
        if (d2 < bestDistSq) {
            bestDistSq = d2;
            bestIdx = i;
        }
    }
    return static_cast<int32_t>(bestIdx);
}

void RefreshSpacingRegenReference() {
    ResetSpacingRegenTracking(g_ui.formationSpacing, Clock::now());
}

void TickPendingSpacingRegen(const std::vector<TrooperSnapshot>& troopers) {
    if (!g_ui.spacingRegenPending && !g_ui.spacingUndoOpen) return;
    const Clock::time_point now = Clock::now();
    const auto sinceUpdateMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - g_ui.spacingRegenLastAt).count();
    const auto sinceEditMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - g_ui.spacingRegenLastEdit).count();
    const float delta = std::fabs(g_ui.formationSpacing - g_ui.spacingRegenLastValue);
    const bool throttledStep = g_ui.spacingRegenPending && sinceUpdateMs >= kSpacingRegenMinIntervalMs &&
                               delta >= kSpacingRegenMinDeltaM;
    const bool settledEdit = sinceEditMs >= kSpacingRegenMinIntervalMs;
    if (!throttledStep && !settledEdit) return;
    const uint32_t activeId = squad_formation::GetActiveSquadId();
    if (g_ui.spacingRegenPending && delta > 0.0005f && activeId != 0 && squad_formation::FindSquad(activeId)) {
        RunSquadRegeneration(activeId, troopers, true, false);
        g_ui.spacingRegenLastValue = g_ui.formationSpacing;
        g_ui.spacingRegenLastAt = now;
        g_ui.spacingRegenPending = false;
    } else if (settledEdit) {
        g_ui.spacingRegenPending = false;
    }
    if (settledEdit && !g_ui.spacingRegenPending && g_ui.spacingUndoOpen) {
        g_ui.spacingUndoOpen = false;
        if (g_callbacks.onAfterPlanMutate) g_callbacks.onAfterPlanMutate("ui_squad_spacing");
    }
}

std::vector<SyncParticipant> BuildMergeBarrierParticipants(const SquadGroup& squad,
                                                           const std::vector<TrooperSnapshot>& troopers,
                                                           int32_t mergeWpIndex) {
    std::vector<SyncParticipant> participants;
    participants.reserve(squad.memberIds.size());
    Vec3 targetWorld{};
    if (!squad.memberIds.empty()) {
        if (const TrooperSnapshot* leader = FindTrooper(troopers, squad.memberIds[0])) {
            if (mergeWpIndex >= 0 && mergeWpIndex < static_cast<int32_t>(leader->pathPoints.size())) {
                targetWorld = leader->pathPoints[static_cast<size_t>(mergeWpIndex)];
            } else {
                targetWorld = leader->origin;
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
        if (member && !member->pathPoints.empty()) {
            const bool isLeader = !squad.memberIds.empty() && memberId == squad.memberIds[0];
            int32_t resolvedWp = (isLeader && mergeWpIndex >= 0 &&
                                  mergeWpIndex < static_cast<int32_t>(member->pathPoints.size()))
                                     ? mergeWpIndex
                                     : FindClosestWaypointIndexXZ(member->pathPoints, targetWorld);
            if (resolvedWp < 0) resolvedWp = 0;
            p.wpIndex = resolvedWp;
            p.anchorPos = member->pathPoints[static_cast<size_t>(resolvedWp)];
        } else if (member) {
            p.wpIndex = 0;
            p.anchorPos = member->origin;
        } else {
            p.anchorPos = targetWorld;
        }
        participants.push_back(p);
    }
    return participants;
}

void RenderSquadTab(const std::vector<TrooperSnapshot>& troopers, float winW) {
    ModConfig& cfg = config::Get();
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
        ResetSpacingRegenTracking(g_ui.formationSpacing, Clock::now());
        g_ui.spacingRegenLastAt = Clock::now() - std::chrono::milliseconds(kSpacingRegenMinIntervalMs);
    } else if (hasActive) {
        g_ui.formationChoice = active.formation;
        if (!g_ui.spacingRegenPending) {
            g_ui.formationSpacing = active.spacing;
            g_ui.spacingRegenLastValue = active.spacing;
        }
    }
    if (g_ui.formationSpacing < 0.6f) g_ui.formationSpacing = cfg.defaultFormationSpacing;

    {
        const std::string hintFmt = St("squad_hint_ctrl_click");
        UiTextWrapped(Fmt(hintFmt.c_str(), SquadModifierLabel(cfg.vkSquadModifier).c_str()));
    }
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

    FlowRow squadListActions(ContentWidth(winW), 6.0f);
    if (squadListActions.Button(St("squad_btn_create"), "squad_create")) {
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
        uint32_t newId = MutatePlan("ui_squad_create", [&]() -> uint32_t {
            return squad_formation::CreateSquad(name, {}, g_ui.formationChoice, g_ui.formationSpacing);
        });
        if (newId != 0) {
            squad_formation::SetActiveSquad(newId);
            g_ui.activeSquadSeen = 0xFFFFFFFFu;
            BroadcastSquads();
            SetStatusToast(St("toast_squad_created"));
        } else {
            SetStatusToast(St("toast_squad_create_failed"));
        }
    }
    if (squadListActions.Button(St("squad_btn_delete"), "squad_delete")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_delete_failed"));
        } else if (MutatePlan("ui_squad_delete", [&]() -> bool { return squad_formation::DeleteSquad(activeId); })) {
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
                } else {
                    const bool toggled = MutatePlan("ui_squad_toggle_member", [&]() -> bool {
                        if (!squad_formation::ToggleMemberInActiveSquad(t.entityId)) return false;
                        RunSquadRegeneration(activeId, troopers, true, false);
                        return true;
                    });
                    if (toggled) {
                        g_ui.activeSquadSeen = 0xFFFFFFFFu;
                        BroadcastSquads();
                        RefreshSpacingRegenReference();
                        SetStatusToast(St("toast_squad_member_updated"));
                    } else {
                        SetStatusToast(St("toast_squad_member_update_failed"));
                    }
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
                const bool updated = MutatePlan("ui_squad_formation", [&]() -> bool {
                    if (!squad_formation::SetSquadFormation(activeId, f, g_ui.formationSpacing)) return false;
                    RunSquadRegeneration(activeId, troopers, true, false);
                    return true;
                });
                if (updated) {
                    BroadcastSquads();
                    RefreshSpacingRegenReference();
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
                if (!g_ui.spacingUndoOpen) {
                    if (g_callbacks.onBeforePlanMutate) g_callbacks.onBeforePlanMutate("ui_squad_spacing");
                    g_ui.spacingUndoOpen = true;
                }
                if (squad_formation::SetSquadFormation(activeId, g_ui.formationChoice, g_ui.formationSpacing)) {
                    BroadcastSquads();
                    const Clock::time_point now = Clock::now();
                    g_ui.spacingRegenPending = true;
                    g_ui.spacingRegenLastEdit = now;
                } else {
                    g_ui.spacingRegenPending = false;
                    SetStatusToast(St("toast_squad_formation_failed"));
                }
            }
        }
    }
    if (UiButton(St("squad_btn_generate"), "squad_generate")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else if (active.memberIds.empty()) {
            SetStatusToast(St("toast_formation_generate_failed"));
        } else if (const TrooperSnapshot* leader = FindTrooper(troopers, active.memberIds[0]);
                   !leader || leader->pathPoints.empty()) {
            SetStatusToast(St("squad_no_leader_path"));
        } else {
            const bool ok = RunSquadRegeneration(activeId, troopers, true, true);
            RefreshSpacingRegenReference();
            SetStatusToast(St(ok ? "toast_formation_generated" : "toast_formation_generate_failed"));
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
    FlowRow splitRow(ContentWidth(winW), 6.0f);
    if (splitRow.Button(St("squad_btn_mark_split"), "squad_mark_split")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else if (leaderWpCount <= 0) {
            SetStatusToast(St("squad_no_leader_path"));
        } else {
            const bool ok = MutatePlan("ui_squad_mark_split", [&]() -> bool {
                if (!squad_formation::MarkSplitPoint(activeId, g_ui.squadLeaderWp)) return false;
                RunSquadRegeneration(activeId, troopers, true, false);
                return true;
            });
            if (ok) {
                BroadcastSquads();
                RefreshSpacingRegenReference();
                SetStatusToast(St("toast_split_marked"));
            } else {
                SetStatusToast(St("toast_split_failed"));
            }
        }
    }
    if (splitRow.Button(St("squad_btn_mark_merge"), "squad_mark_merge")) {
        if (!hasActive) {
            SetStatusToast(St("toast_squad_select_first"));
        } else if (leaderWpCount <= 0) {
            SetStatusToast(St("squad_no_leader_path"));
        } else if (g_ui.autoSyncMerge) {
            const std::vector<SyncParticipant> participants =
                BuildMergeBarrierParticipants(active, troopers, g_ui.squadLeaderWp);
            std::string labelFmt = St("sync_merge_barrier_label_fmt");
            std::string label = Fmt(labelFmt.c_str(), g_ui.squadLeaderWp + 1);
            int mergeStatus = 0; // 0=barrier failed, 1=ok, 2=merge failed
            MutatePlan("ui_squad_mark_merge", [&]() -> bool {
                const uint32_t mergeSyncId = sync_points::CreateAllReachBarrierRule(label, participants, 0);
                if (mergeSyncId == 0) {
                    mergeStatus = 0;
                    return false;
                }
                if (!squad_formation::MarkMergePoint(activeId, g_ui.squadLeaderWp, true, mergeSyncId)) {
                    sync_points::DeleteRule(mergeSyncId);
                    mergeStatus = 2;
                    return false;
                }
                RunSquadRegeneration(activeId, troopers, true, false);
                mergeStatus = 1;
                return true;
            });
            if (mergeStatus == 1) {
                BroadcastSquads();
                BroadcastRules();
                RefreshSpacingRegenReference();
                SetStatusToast(St("toast_merge_barrier_created"));
            } else if (mergeStatus == 0) {
                SetStatusToast(St("toast_merge_barrier_failed"));
            } else {
                SetStatusToast(St("toast_merge_failed"));
            }
        } else {
            const bool ok = MutatePlan("ui_squad_mark_merge", [&]() -> bool {
                if (!squad_formation::MarkMergePoint(activeId, g_ui.squadLeaderWp, false, 0)) return false;
                RunSquadRegeneration(activeId, troopers, true, false);
                return true;
            });
            if (ok) {
                BroadcastSquads();
                RefreshSpacingRegenReference();
                SetStatusToast(St("toast_merge_marked"));
            } else {
                SetStatusToast(St("toast_merge_failed"));
            }
        }
    }
    {
        const std::string autoSyncLabel = St("squad_auto_sync_merge");
        if (splitRow.Place(EstimateTextWidthPx(autoSyncLabel) + 28.0f)) UiSameLine();
        UiCheckbox(autoSyncLabel, "squad_auto_sync_merge", &g_ui.autoSyncMerge);
    }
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
                // Anchor the queued interaction to the assigned operator's closest waypoint to interactionPos.
                const TrooperSnapshot* assigned = FindTrooper(troopers, assign.assignedTrooperId);
                if (!assigned || !assigned->localControlled || assigned->pathPoints.empty()) {
                    SetStatusToast(St("toast_singleop_failed"));
                } else {
                    int32_t assignedWpIdx = assign.leaderWpIndex;
                    const bool isLeader = !active.memberIds.empty() && assign.assignedTrooperId == active.memberIds[0];
                    if (!(isLeader && assign.leaderWpIndex >= 0 &&
                          assign.leaderWpIndex < static_cast<int32_t>(assigned->pathPoints.size()))) {
                        assignedWpIdx = FindClosestWaypointIndexXZ(assigned->pathPoints, interactionPos);
                    }
                    if (assignedWpIdx < 0) assignedWpIdx = 0;
                    uint32_t reusedTargetId = 0;
                    for (const auto& a : assigned->actions) {
                        if ((a.flags & 0x1u) == 0 && a.targetId != 0 && std::abs(a.wpIndex - assignedWpIdx) <= 8) {
                            reusedTargetId = a.targetId;
                            break;
                        }
                    }
                    assign.targetEntityId = reusedTargetId;
                    int32_t invSlot = multi_action::IsAimedActionType(assign.actionType)
                        ? bridge::FindTrooperInventorySlotForAction(assign.assignedTrooperId, assign.actionType)
                        : 0;
                    const bool applied = MutatePlan("ui_squad_singleop_apply", [&]() -> bool {
                        if (!squad_formation::SetSingleOpAssignment(activeId, assign)) return false;
                        if (g_callbacks.onAddNativeSequentialAction) {
                            g_callbacks.onAddNativeSequentialAction(assign.assignedTrooperId, assignedWpIdx,
                                                                    assign.actionType, invSlot, reusedTargetId);
                        }
                        return true;
                    });
                    if (!applied) {
                        SetStatusToast(St("toast_singleop_failed"));
                    } else {
                        BroadcastSquads();
                        SetStatusToast(St("toast_singleop_applied"));
                    }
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
    uint32_t id = MutatePlan("ui_sync_create_wait", [&]() -> uint32_t {
        return sync_points::CreateWaitForTargetRule(label, waiter->entityId, g_ui.syncWaiterWp, waiterPos,
                                                    trigger->entityId, g_ui.syncTriggerWp, triggerPos, delayMs);
    });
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
    uint32_t id = MutatePlan("ui_sync_create_barrier", [&]() -> uint32_t {
        return sync_points::CreateAllReachBarrierRule(label, participants, delayMs);
    });
    if (id != 0) {
        BroadcastRules();
        SetStatusToast(St("toast_sync_created"));
        g_ui.barrierDraft.clear();
    } else {
        SetStatusToast(St("toast_sync_create_failed"));
    }
}

void RenderSyncTab(const std::vector<TrooperSnapshot>& troopers, float winW) {
    UiText(St("sync_section_create"));
    bool waitMode = g_ui.syncCreateMode == SyncPointMode::WaitForTarget;
    {
        FlowRow modeRow(ContentWidth(winW), 6.0f);
        std::string waitText = i18n::SyncModeLabel(SyncPointMode::WaitForTarget);
        std::string waitLabel = waitMode ? ("[" + waitText + "]") : waitText;
        if (modeRow.Button(waitLabel, "sync_mode_wait")) g_ui.syncCreateMode = SyncPointMode::WaitForTarget;
        std::string barrierText = i18n::SyncModeLabel(SyncPointMode::AllReachBarrier);
        std::string barrierLabel = !waitMode ? ("[" + barrierText + "]") : barrierText;
        if (modeRow.Button(barrierLabel, "sync_mode_barrier")) {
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
        const std::string titleText = Fmt(titleFmt.c_str(), static_cast<int>(rule.syncId), name.c_str());
        FlowRow ruleRow(ContentWidth(winW), 6.0f);
        ruleRow.Place(EstimateTextWidthPx(titleText));
        UiTextColored(kColGold, titleText);
        if (ruleRow.Button(St("sync_btn_delete"), "sync_delete_" + std::to_string(rule.syncId))) {
            const uint32_t syncId = rule.syncId;
            if (MutatePlan("ui_sync_delete", [&]() -> bool { return sync_points::DeleteRule(syncId); })) {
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

void RenderSpeedSettingsTab(float currentSpeed, bool isCoop, bool isHost, float winW, bool isReplaying) {
    ModConfig& cfg = config::Get();
    if (g_ui.capturingSplitMergeKey) PollSplitMergeHotkeyCapture();

    std::string curText = SpeedText(currentSpeed);
    std::string curFmt = St("speed_current_fmt");
    UiTextColored(kColGold, Fmt(curFmt.c_str(), curText.c_str()));

    bool canSpeed = !isReplaying && cfg.enableSpeedControl &&
                    speed_control::CanLocalChangeSpeed(isCoop, isHost, static_cast<int>(cfg.coopSpeedPerm));
    UiText(St("speed_presets"));
    FlowRow presetRow(ContentWidth(winW), 5.0f);
    for (int i = 0; i < speed_control::kSpeedPresetCount; ++i) {
        float preset = speed_control::kSpeedPresets[i];
        std::string visible = SpeedText(preset);
        if (std::fabs(currentSpeed - preset) < 0.02f) visible = "[" + visible + "]";
        if (presetRow.Button(visible, "speed_preset_" + std::to_string(i))) {
            if (isReplaying) {
                SetStatusToast(St("speed_replay_native_notice"));
            } else if (canSpeed) {
                speed_control::SetTargetMultiplier(preset);
                BroadcastSpeed();
            } else {
                SetStatusToast(St("speed_perm_denied"));
            }
        }
    }
    if (isReplaying) {
        UiTextColored(kColCyan, St("speed_replay_native_notice"));
    } else if (!canSpeed) {
        UiTextColored(kColWarn, St("speed_perm_denied"));
    }

    UiSeparator();
    UiText(St("settings_language"));
    Language pref = i18n::GetLanguagePreference();
    {
        FlowRow langRow(ContentWidth(winW), 6.0f);
        bool selAuto = pref == Language::Auto;
        std::string autoLabel = selAuto ? ("[" + St("lang_auto") + "]") : St("lang_auto");
        if (langRow.Button(autoLabel, "lang_auto")) {
            cfg.language = Language::Auto;
            i18n::SetLanguagePreference(Language::Auto);
        }
        bool selZh = pref == Language::ZhCN;
        std::string zhLabel = selZh ? ("[" + St("lang_zh_cn") + "]") : St("lang_zh_cn");
        if (langRow.Button(zhLabel, "lang_zh_cn")) {
            cfg.language = Language::ZhCN;
            i18n::SetLanguagePreference(Language::ZhCN);
        }
        bool selEn = pref == Language::EnUS;
        std::string enLabel = selEn ? ("[" + St("lang_en_us") + "]") : St("lang_en_us");
        if (langRow.Button(enLabel, "lang_en_us")) {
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
    UiCheckbox(St("set_toggle_extended_zoom"), "toggle_extended_zoom", &cfg.enableExtendedZoom);
    if (cfg.enableExtendedZoom) {
        UiText(St("settings_max_zoom_factor"));
        UiSliderFloat("", "settings_max_zoom_slider", &cfg.maxZoomInFactor, 1.0f, 5.0f, "%.1fx");
        UiTextWrapped(St("settings_extended_zoom_hint"));
    }

    UiSeparator();
    UiText(St("settings_ui"));
    UiCheckbox(St("set_toggle_hud_bar"), "toggle_hud_bar", &cfg.showHudSpeedBar);
    UiCheckbox(St("set_toggle_overlay_badges"), "toggle_overlay_badges", &cfg.showOverlayBadges);
    UiText(St("settings_panel_opacity"));
    UiSliderFloat("", "settings_panel_opacity_slider", &cfg.panelBgAlpha, 0.25f, 1.0f, "%.2f");
    UiTextWrapped(St("settings_resize_hint"));

    UiSeparator();
    UiText(St("settings_hotkeys"));
    UiText(St("settings_squad_modifier"));
    int currentMod = NormalizeSquadModifierVk(cfg.vkSquadModifier);
    if (cfg.vkSquadModifier != currentMod) cfg.vkSquadModifier = currentMod;
    {
        struct ModOption {
            int vk;
            const char* labelKey;
            const char* id;
        };
        const ModOption options[] = {
            {kVkMenu, "hotkey_mod_alt", "squad_mod_alt"},
            {kVkControl, "hotkey_mod_ctrl", "squad_mod_ctrl"},
            {kVkShift, "hotkey_mod_shift", "squad_mod_shift"},
        };
        FlowRow modRow(ContentWidth(winW), 6.0f);
        for (const auto& opt : options) {
            const std::string name = St(opt.labelKey);
            const std::string label = currentMod == opt.vk ? ("[" + name + "]") : name;
            if (modRow.Button(label, opt.id)) {
                cfg.vkSquadModifier = opt.vk;
                currentMod = opt.vk;
            }
        }
    }
    UiTextWrapped(St("settings_squad_modifier_hint"));
    UiText(St("settings_split_merge_hotkey"));
    {
        const std::string splitMergeCombo = FormatHotkeyCombo(cfg.splitMergeModifiers, cfg.vkSquadSplitMerge);
        const std::string rebindFmt = St("settings_btn_rebind_hotkey_fmt");
        const std::string rebindLabel = g_ui.capturingSplitMergeKey
            ? St("settings_btn_rebind_listening")
            : Fmt(rebindFmt.c_str(), splitMergeCombo.c_str());
        FlowRow hotkeyRow(ContentWidth(winW), 6.0f);
        if (hotkeyRow.Button(rebindLabel, "rebind_split_merge_hotkey")) {
            if (g_ui.capturingSplitMergeKey) {
                g_ui.capturingSplitMergeKey = false;
                SetStatusToast(St("toast_hotkey_rebind_canceled"));
            } else {
                SnapshotHotkeyCaptureState();
                g_ui.capturingSplitMergeKey = true;
            }
        }
        if (hotkeyRow.Button(St("settings_btn_reset_hotkey"), "reset_split_merge_hotkey")) {
            cfg.splitMergeModifiers = ModConfig::kModCtrl;
            cfg.vkSquadSplitMerge = 0x47;
            g_ui.capturingSplitMergeKey = false;
            PersistHotkeyConfig();
            SetStatusToast(St("toast_hotkey_reset_default"));
        }
    }
    UiTextWrapped(St("settings_split_merge_rebind_hint"));
    if (cfg.vkSquadSplitMerge == 0x4D && (cfg.splitMergeModifiers & ModConfig::kModCtrl) != 0) {
        UiTextColored(kColWarn, St("settings_split_merge_ctrl_m_warn"));
    }
    {
        auto hotkeyLine = [&](const char* fmtKey, const std::string& value, const ImVec4& color) {
            const std::string fmt = St(fmtKey);
            UiTextColored(color, Fmt(fmt.c_str(), value.c_str()));
        };
        const std::string ctrlPrefix = "Ctrl+";
        hotkeyLine("hotkey_line_toggle_panel_fmt", VirtualKeyName(cfg.vkTogglePanel), kColNormal);
        hotkeyLine("hotkey_line_speed_up_fmt", VirtualKeyName(cfg.vkSpeedUp), kColNormal);
        hotkeyLine("hotkey_line_speed_down_fmt", VirtualKeyName(cfg.vkSpeedDown), kColNormal);
        hotkeyLine("hotkey_line_speed_toggle_fmt", VirtualKeyName(cfg.vkSpeedToggle), kColNormal);
        hotkeyLine("hotkey_line_quick_save_fmt", VirtualKeyName(cfg.vkQuickSavePlan), kColNormal);
        hotkeyLine("hotkey_line_quick_load_fmt", VirtualKeyName(cfg.vkQuickLoadPlan), kColNormal);
        hotkeyLine("hotkey_line_squad_split_merge_fmt",
                   FormatHotkeyCombo(cfg.splitMergeModifiers, cfg.vkSquadSplitMerge), kColNormal);
        hotkeyLine("hotkey_line_squad_toggle_fmt", SquadModifierLabel(currentMod), kColNormal);
        hotkeyLine("hotkey_line_undo_fmt", ctrlPrefix + VirtualKeyName(cfg.vkUndo), kColCyan);
        hotkeyLine("hotkey_line_redo_fmt", ctrlPrefix + VirtualKeyName(cfg.vkRedo), kColCyan);
    }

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
        if (g_callbacks.onSaveConfig) {
            g_callbacks.onSaveConfig();
            ok = true;
        } else {
            const DK2ML_API* api = bridge::Api();
            if (api && api->GetConfigDir()) {
                std::wstring dir = api->GetConfigDir();
                if (!dir.empty()) ok = config::Save(dir);
            }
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

void DrawDashedLine(const Draw2D& d, const ImVec2& a, const ImVec2& b, uint32_t col, float thickness,
                    float dashLen = 10.0f, float gapLen = 6.0f) {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float total = std::sqrt(dx * dx + dy * dy);
    if (total < 1.0f) return;
    const float ux = dx / total;
    const float uy = dy / total;
    const float step = std::max(4.0f, dashLen + gapLen);
    for (float s = 0.0f; s < total; s += step) {
        const float e = std::min(total, s + dashLen);
        d.Line(ImVec2{a.x + ux * s, a.y + uy * s}, ImVec2{a.x + ux * e, a.y + uy * e}, col, thickness);
    }
}

bool IsRealNativeActionType(int32_t actionType) {
    return actionType > 0 && actionType != 4 && actionType != 5 &&
           actionType != 6 && actionType != 19 && actionType != 50 && actionType != 51;
}

void DrawSequentialClusterStrips(const Draw2D& d, const std::vector<TrooperSnapshot>& troopers,
                                 const ImVec2& display, bool lmbEdge) {
    const ModConfig& cfg = config::Get();
    if (!cfg.enableMultiAction) {
        g_ui.worldOverlayHovered = false;
        return;
    }

    const int32_t gameTimeMs = bridge::GetGameTimeMs();
    const bool imguiWantsMouse = sym::WantImGuiMouseCapture();
    const bool editable = (gameTimeMs == 0 || bridge::IsGamePaused()) && !g_ui.panelOpen;
    const bool allowHit = editable && !imguiWantsMouse;
    ImVec2 mousePos{}, disp{};
    const bool hasMouse = sym::GetImGuiMousePos(mousePos, disp);
    const bool clickTriggered = allowHit && lmbEdge;

    bool anyHovered = false;
    std::string hoverHint;
    ImVec2 hoverHintPos{};
    bool pendingDelete = false;
    uint32_t delTrooperId = 0;
    int32_t delWpIndex = -1;
    int32_t delActionType = 0;
    ClusterPopupState pendingPopup{};
    bool openPopup = false;

    const float uiScale = std::clamp(display.y / 1080.0f, 1.0f, 1.85f);
    const float badgeSize = 30.0f * uiScale;
    const float badgeHalf = badgeSize * 0.5f;
    const float gap = 8.0f * uiScale;
    const float padX = 8.0f * uiScale;
    const float padY = 6.0f * uiScale;
    const float addSize = 26.0f * uiScale;
    const float xHitR = 8.5f * uiScale;
    const float xHitR2 = xHitR * xHitR;

    auto hitCircle = [&](const ImVec2& c) -> bool {
        if (!allowHit || !hasMouse) return false;
        float dx = mousePos.x - c.x;
        float dy = mousePos.y - c.y;
        return (dx * dx + dy * dy) <= xHitR2;
    };
    auto hitBox = [&](float minX, float minY, float maxX, float maxY) -> bool {
        if (!allowHit || !hasMouse) return false;
        return mousePos.x >= minX && mousePos.x <= maxX && mousePos.y >= minY && mousePos.y <= maxY;
    };

    for (const auto& t : troopers) {
        if (!t.localControlled) continue;
        std::vector<RawActionWP> reals;
        for (const auto& a : t.actions) {
            if (IsRealNativeActionType(a.type) && (a.flags & 0x1u) == 0) {
                reals.push_back(a);
            }
        }
        if (reals.size() < 2) continue;
        std::sort(reals.begin(), reals.end(),
                  [](const RawActionWP& a, const RawActionWP& b) { return a.wpIndex < b.wpIndex; });

        size_t i = 0;
        while (i < reals.size()) {
            size_t j = i + 1;
            while (j < reals.size()) {
                float dx = reals[j].origin.x - reals[j - 1].origin.x;
                float dz = reals[j].origin.z - reals[j - 1].origin.z;
                const int32_t wpDiff = reals[j].wpIndex - reals[j - 1].wpIndex;
                bool closePos = (dx * dx + dz * dz) <= (0.65f * 0.65f) && wpDiff <= 20;
                bool closeWp = wpDiff <= 6;
                if (closePos || closeWp) ++j;
                else break;
            }
            const size_t count = j - i;
            if (count >= 2) {
                const int32_t lastWp = reals[j - 1].wpIndex;
                uint32_t clusterTargetId = 0;
                for (size_t k = i; k < j; ++k) {
                    if (reals[k].targetId != 0) {
                        clusterTargetId = reals[k].targetId;
                        break;
                    }
                }
                // Hide strip once trooper has already passed the entire cluster during execution
                if (!(gameTimeMs > 0 && lastWp >= 0 && t.currentWpIndex > lastWp + 1)) {
                    Vec3 centroid{};
                    for (size_t k = i; k < j; ++k) {
                        centroid.x += reals[k].origin.x;
                        centroid.y += reals[k].origin.y;
                        centroid.z += reals[k].origin.z;
                    }
                    centroid.x /= static_cast<float>(count);
                    centroid.y /= static_cast<float>(count);
                    centroid.z /= static_cast<float>(count);

                    ImVec2 anchorSp{};
                    if (bridge::WorldToScreen(centroid, anchorSp) && OnScreen(anchorSp, display, 100.0f)) {
                        const float totalW = padX * 2.0f +
                                             static_cast<float>(count) * badgeSize +
                                             static_cast<float>(count - 1) * gap +
                                             (editable ? (gap + addSize) : 0.0f);
                        const float totalH = padY * 2.0f + badgeSize;
                        const bool placeBelow = anchorSp.y < (totalH + 56.0f * uiScale);
                        const float stripCx = std::clamp(anchorSp.x, totalW * 0.5f + 10.0f,
                                                         std::max(totalW * 0.5f + 10.0f, display.x - totalW * 0.5f - 10.0f));
                        const float stripMinX = stripCx - totalW * 0.5f;
                        const float stripMinY = placeBelow
                            ? (anchorSp.y + 34.0f * uiScale)
                            : (anchorSp.y - 34.0f * uiScale - totalH);
                        const float stripMaxX = stripMinX + totalW;
                        const float stripMaxY = stripMinY + totalH;

                        // Connector stem from strip to cluster center on the path
                        const ImVec2 stemFrom{
                            std::clamp(anchorSp.x, stripMinX + 10.0f, stripMaxX - 10.0f),
                            placeBelow ? stripMinY : stripMaxY
                        };
                        d.Line(stemFrom, anchorSp, Rgba(255, 206, 100, 200), 1.8f * std::min(uiScale, 1.4f));
                        d.CircleFilled(anchorSp, 3.2f * uiScale, Rgba(255, 218, 120, 230), 12);

                        // Sleek dark dock container
                        d.RectFilled(ImVec2{stripMinX, stripMinY}, ImVec2{stripMaxX, stripMaxY},
                                     Rgba(10, 15, 25, 228), 7.0f * uiScale, 0);
                        d.Rect(ImVec2{stripMinX, stripMinY}, ImVec2{stripMaxX, stripMaxY},
                               Rgba(255, 204, 92, 220), 7.0f * uiScale, 0, 1.5f * std::min(uiScale, 1.4f));

                        if (hitBox(stripMinX, stripMinY, stripMaxX, stripMaxY)) {
                            anyHovered = true;
                        }

                        const float badgeCy = stripMinY + padY + badgeHalf;
                        for (size_t k = 0; k < count; ++k) {
                            const RawActionWP& act = reals[i + k];
                            const float bx = stripMinX + padX + static_cast<float>(k) * (badgeSize + gap) + badgeHalf;
                            const ImVec2 bMin{bx - badgeHalf, badgeCy - badgeHalf};
                            const ImVec2 bMax{bx + badgeHalf, badgeCy + badgeHalf};
                            const ImVec2 xc{bMax.x - 1.0f, bMin.y + 1.0f};

                            const bool hitX = hitCircle(xc);
                            const bool hitBadge = !hitX && hitBox(bMin.x, bMin.y, bMax.x, bMax.y);
                            const bool isEditingThis = g_ui.clusterPopup.open && !g_ui.clusterPopup.addMode &&
                                                       g_ui.clusterPopup.trooperId == t.entityId &&
                                                       g_ui.clusterPopup.wpIndex == act.wpIndex;

                            if (hitX || hitBadge) {
                                anyHovered = true;
                                // Highlight this exact native ActionWP on the map + throw trajectory if applicable!
                                ImVec2 actSp{};
                                if (bridge::WorldToScreen(act.origin, actSp)) {
                                    d.Circle(actSp, 17.0f * uiScale, Rgba(82, 220, 255, 245), 28, 2.5f * std::min(uiScale, 1.4f));
                                    if (multi_action::IsAimedActionType(act.type) &&
                                        (act.v1.x != 0.0f || act.v1.z != 0.0f)) {
                                        ImVec2 tgtSp{};
                                        if (bridge::WorldToScreen(act.v1, tgtSp)) {
                                            DrawDashedLine(d, actSp, tgtSp, Rgba(255, 168, 60, 235), 2.4f * std::min(uiScale, 1.4f));
                                            d.Circle(tgtSp, 16.0f * uiScale, Rgba(255, 168, 60, 235), 24, 2.0f);
                                        }
                                    }
                                }
                                if (hitX) {
                                    hoverHint = St("ma_tip_remove_item");
                                    hoverHintPos = ImVec2{xc.x, stripMinY - 14.0f * uiScale};
                                    if (clickTriggered && !pendingDelete && !openPopup) {
                                        pendingDelete = true;
                                        delTrooperId = t.entityId;
                                        delWpIndex = act.wpIndex;
                                        delActionType = act.type;
                                    }
                                } else {
                                    std::string tipFmt = St("cluster_tip_edit_fmt");
                                    hoverHint = Fmt(tipFmt.c_str(), static_cast<int>(k + 1), i18n::ActionTypeLabel(act.type));
                                    hoverHintPos = ImVec2{bx, stripMinY - 14.0f * uiScale};
                                    if (clickTriggered && !pendingDelete && !openPopup) {
                                        openPopup = true;
                                        pendingPopup = ClusterPopupState{};
                                        pendingPopup.open = true;
                                        pendingPopup.addMode = false;
                                        pendingPopup.trooperId = t.entityId;
                                        pendingPopup.wpIndex = act.wpIndex;
                                        pendingPopup.actionType = act.type;
                                        pendingPopup.targetId = act.targetId;
                                        pendingPopup.clusterTargetId = act.targetId != 0 ? act.targetId : clusterTargetId;
                                        pendingPopup.orderNum = static_cast<int32_t>(k + 1);
                                        pendingPopup.clusterSize = static_cast<int32_t>(count);
                                        if (k > 0) {
                                            pendingPopup.prevWpIndex = reals[i + k - 1].wpIndex;
                                            pendingPopup.prevActionType = reals[i + k - 1].type;
                                        }
                                        if (k + 1 < count) {
                                            pendingPopup.nextWpIndex = reals[i + k + 1].wpIndex;
                                            pendingPopup.nextActionType = reals[i + k + 1].type;
                                        }
                                        pendingPopup.anchorScreen = ImVec2{bx, placeBelow ? stripMaxY + 8.0f : stripMinY - 8.0f};
                                        pendingPopup.stripMinX = stripMinX;
                                        pendingPopup.stripMinY = stripMinY;
                                        pendingPopup.stripMaxX = stripMaxX;
                                        pendingPopup.stripMaxY = stripMaxY;
                                    }
                                }
                            }

                            // Badge box
                            uint32_t bgCol = (hitBadge || isEditingThis) ? Rgba(30, 48, 76, 248) : Rgba(18, 26, 40, 240);
                            uint32_t brCol = isEditingThis ? Rgba(82, 224, 255, 255)
                                                           : (hitBadge ? Rgba(255, 232, 130, 255) : Rgba(255, 196, 88, 210));
                            d.RectFilled(bMin, bMax, bgCol, 5.0f * uiScale, 0);
                            d.Rect(bMin, bMax, brCol, 5.0f * uiScale, 0,
                                   ((hitBadge || isEditingThis) ? 2.0f : 1.3f) * std::min(uiScale, 1.4f));

                            // Native icon texture or vector glyph
                            const GameIconInfo icon = bridge::GetActionIcon(act.type);
                            bool drewNative = false;
                            if (icon.valid && icon.texId && sym::ImDrawList_AddImage.Resolved()) {
                                const float inset = 4.5f * uiScale;
                                d.Image(icon.texId, ImVec2{bMin.x + inset, bMin.y + inset},
                                        ImVec2{bMax.x - inset, bMax.y - inset},
                                        icon.uv0, icon.uv1, Rgba(255, 255, 255, 255));
                                drewNative = true;
                            }
                            if (!drewNative) {
                                DrawActionGlyph(d, act.type, ImVec2{bx, badgeCy}, 8.5f * uiScale, ActionGlyphColor(act.type));
                            }

                            // Crisp unclipped order number pill at top-left
                            if (d.text && sym::ImDrawList_AddText.Resolved()) {
                                std::string numStr = std::to_string(k + 1);
                                const float pillW = std::max(16.0f, 11.0f * uiScale);
                                const float pillH = std::max(17.0f, 11.5f * uiScale);
                                const ImVec2 pillMin{bMin.x + 1.0f, bMin.y + 1.0f};
                                const ImVec2 pillMax{bMin.x + 1.0f + pillW, bMin.y + 1.0f + pillH};
                                d.RectFilled(pillMin, pillMax, Rgba(8, 12, 20, 238), 3.0f, 0);
                                const ImVec2 txtPos{pillMin.x + 4.0f, pillMin.y + 1.0f};
                                sym::ImDrawList_AddText(d.dl, &txtPos, Rgba(255, 236, 150, 255), numStr.c_str(), nullptr);
                            }

                            // Top-right red-X delete button
                            if (editable) {
                                const float xr = (hitX ? 7.0f : 5.8f) * uiScale;
                                d.CircleFilled(xc, xr, hitX ? Rgba(255, 68, 68, 255) : Rgba(212, 42, 42, 240), 16);
                                d.Circle(xc, xr, hitX ? Rgba(255, 255, 255, 255) : Rgba(28, 8, 8, 220), 16, 1.1f);
                                DrawXMark(d, xc, xr * 0.48f, Rgba(255, 255, 255, 255), std::max(1.4f, 1.4f * uiScale));
                            }
                        }

                        // Rightmost '+' Add button
                        if (editable) {
                            const float addCx = stripMinX + padX +
                                                static_cast<float>(count) * (badgeSize + gap) + addSize * 0.5f;
                            const float addHalf = addSize * 0.5f;
                            const ImVec2 aMin{addCx - addHalf, badgeCy - addHalf};
                            const ImVec2 aMax{addCx + addHalf, badgeCy + addHalf};
                            const bool hitAdd = hitBox(aMin.x, aMin.y, aMax.x, aMax.y);
                            if (hitAdd) {
                                anyHovered = true;
                                hoverHint = St("cluster_tip_add");
                                hoverHintPos = ImVec2{addCx, stripMinY - 14.0f * uiScale};
                                if (clickTriggered && !pendingDelete && !openPopup) {
                                    openPopup = true;
                                    pendingPopup = ClusterPopupState{};
                                    pendingPopup.open = true;
                                    pendingPopup.addMode = true;
                                    pendingPopup.trooperId = t.entityId;
                                    pendingPopup.wpIndex = lastWp;
                                    pendingPopup.clusterTargetId = clusterTargetId;
                                    pendingPopup.anchorScreen = ImVec2{addCx, placeBelow ? stripMaxY + 8.0f : stripMinY - 8.0f};
                                    pendingPopup.stripMinX = stripMinX;
                                    pendingPopup.stripMinY = stripMinY;
                                    pendingPopup.stripMaxX = stripMaxX;
                                    pendingPopup.stripMaxY = stripMaxY;
                                }
                            }
                            d.RectFilled(aMin, aMax, hitAdd ? Rgba(36, 94, 62, 245) : Rgba(22, 54, 38, 232), 5.0f * uiScale, 0);
                            d.Rect(aMin, aMax, hitAdd ? Rgba(140, 255, 178, 255) : Rgba(92, 220, 140, 225),
                                   5.0f * uiScale, 0, (hitAdd ? 1.9f : 1.3f) * std::min(uiScale, 1.4f));
                            const float arm = 6.0f * uiScale;
                            const float th = std::max(1.8f, 1.8f * uiScale);
                            d.Line(ImVec2{addCx - arm, badgeCy}, ImVec2{addCx + arm, badgeCy}, Rgba(225, 255, 235, 255), th);
                            d.Line(ImVec2{addCx, badgeCy - arm}, ImVec2{addCx, badgeCy + arm}, Rgba(225, 255, 235, 255), th);
                        }
                    }
                }
            }
            i = j;
        }
    }

    g_ui.worldOverlayHovered = anyHovered;
    if (!hoverHint.empty() && !g_ui.clusterPopup.open) {
        DrawFloatingText(d, hoverHint, hoverHintPos.x, hoverHintPos.y, Rgba(255, 244, 210, 255));
    }

    if (pendingDelete) {
        g_ui.clusterPopup.open = false;
        if (g_callbacks.onDeleteNativeAction &&
            g_callbacks.onDeleteNativeAction(delTrooperId, delWpIndex, delActionType)) {
            SetStatusToast(St("toast_action_removed"));
        }
    } else if (openPopup) {
        g_ui.clusterPopup = pendingPopup;
    } else if (g_ui.clusterPopup.open && clickTriggered && !anyHovered) {
        // Clicking empty map space outside both popup (WantCaptureMouse == false) and strips closes popup
        g_ui.clusterPopup.open = false;
    }
}

void RenderClusterEditorPopup(const std::vector<TrooperSnapshot>& troopers, const ImVec2& display) {
    if (!g_ui.clusterPopup.open) return;
    const auto& pop = g_ui.clusterPopup;
    const TrooperSnapshot* trooper = FindTrooper(troopers, pop.trooperId);
    if (!trooper || !trooper->localControlled) {
        g_ui.clusterPopup.open = false;
        return;
    }

    constexpr float kPopupW = 390.0f;
    constexpr float kPopupH = 310.0f;
    constexpr float kGap = 14.0f;
    float px = 0.0f;
    float py = 0.0f;
    // Place cleanly to the RIGHT of the Cluster Strip (zero overlap with the foreground strip!),
    // falling back to LEFT, ABOVE, or BELOW if near screen edge.
    if (pop.stripMaxX + kGap + kPopupW <= display.x - 12.0f) {
        px = pop.stripMaxX + kGap;
        py = std::clamp(pop.stripMinY, 12.0f, std::max(12.0f, display.y - kPopupH - 12.0f));
    } else if (pop.stripMinX - kGap - kPopupW >= 12.0f) {
        px = pop.stripMinX - kGap - kPopupW;
        py = std::clamp(pop.stripMinY, 12.0f, std::max(12.0f, display.y - kPopupH - 12.0f));
    } else if (pop.stripMinY - kGap - kPopupH >= 12.0f) {
        px = std::clamp(pop.anchorScreen.x - kPopupW * 0.5f, 12.0f, std::max(12.0f, display.x - kPopupW - 12.0f));
        py = pop.stripMinY - kGap - kPopupH;
    } else {
        px = std::clamp(pop.anchorScreen.x - kPopupW * 0.5f, 12.0f, std::max(12.0f, display.x - kPopupW - 12.0f));
        py = std::clamp(pop.stripMaxY + kGap, 12.0f, std::max(12.0f, display.y - kPopupH - 12.0f));
    }
    sym::SetNextWindowPos(px, py, CondAlways(), 0.0f, 0.0f);
    sym::SetNextWindowSize(kPopupW, 0.0f, CondAlways());

    const int flags = Mask({&sym::ImGuiWinFlag_NoTitleBar, &sym::ImGuiWinFlag_NoResize,
                            &sym::ImGuiWinFlag_AlwaysAutoResize, &sym::ImGuiWinFlag_NoSavedSettings});
    StyleColorScope style;
    style.Push(sym::ImGuiCol_WindowBg, Rgba(14, 20, 32, 242));

    bool keepOpen = true;
    if (WindowScope window("##tps_cluster_editor", &keepOpen, flags); window) {
        if (pop.addMode) {
            std::string fmt = St("cluster_popup_add_fmt");
            UiTextColored(kColGreen, Fmt(fmt.c_str(), pop.wpIndex + 1));
        } else {
            std::string fmt = St("cluster_popup_edit_fmt");
            UiTextColored(kColGold, Fmt(fmt.c_str(), pop.orderNum, pop.clusterSize,
                                        i18n::ActionTypeLabel(pop.actionType), pop.wpIndex + 1));
        }

        // Control bar: Reorder / Delete / Close
        FlowRow ctrlRow(kPopupW - 24.0f, 6.0f);
        if (!pop.addMode) {
            if (pop.prevWpIndex >= 0 && ctrlRow.Button(St("cluster_btn_move_earlier"), "cl_prev")) {
                if (g_callbacks.onSwapNativeActionOrder &&
                    g_callbacks.onSwapNativeActionOrder(pop.trooperId, pop.wpIndex, pop.actionType,
                                                        pop.prevWpIndex, pop.prevActionType)) {
                    SetStatusToast(St("toast_action_reordered"));
                    g_ui.clusterPopup.open = false;
                }
            }
            if (pop.nextWpIndex >= 0 && ctrlRow.Button(St("cluster_btn_move_later"), "cl_next")) {
                if (g_callbacks.onSwapNativeActionOrder &&
                    g_callbacks.onSwapNativeActionOrder(pop.trooperId, pop.wpIndex, pop.actionType,
                                                        pop.nextWpIndex, pop.nextActionType)) {
                    SetStatusToast(St("toast_action_reordered"));
                    g_ui.clusterPopup.open = false;
                }
            }
            if (ctrlRow.Button(St("ma_btn_remove"), "cl_del")) {
                if (g_callbacks.onDeleteNativeAction &&
                    g_callbacks.onDeleteNativeAction(pop.trooperId, pop.wpIndex, pop.actionType)) {
                    SetStatusToast(St("toast_action_removed"));
                    g_ui.clusterPopup.open = false;
                }
            }
        }
        if (ctrlRow.Button(St("cluster_btn_close"), "cl_close")) {
            g_ui.clusterPopup.open = false;
        }

        if (!g_ui.clusterPopup.open) return;

        auto isDoorSceneAction = [](int32_t at) -> bool {
            return at == kActionDoorOpen || at == kActionDoorKick || at == kActionDoorClose ||
                   at == kActionPlantExplosives || at == kActionPickLock || at == kActionSpyCamera ||
                   at == kActionInteract;
        };

        auto applyActionChoice = [&](int32_t newType, int32_t invItem) {
            bool ok = false;
            const uint32_t tgt = isDoorSceneAction(newType)
                ? (pop.targetId != 0 ? pop.targetId : pop.clusterTargetId)
                : 0u;
            if (pop.addMode) {
                ok = g_callbacks.onAddNativeSequentialAction &&
                     g_callbacks.onAddNativeSequentialAction(pop.trooperId, pop.wpIndex, newType, invItem, tgt);
                if (ok) SetStatusToast(St("toast_action_queued"));
            } else {
                ok = g_callbacks.onModifyNativeAction &&
                     g_callbacks.onModifyNativeAction(pop.trooperId, pop.wpIndex, pop.actionType, newType, invItem, tgt);
                if (ok) SetStatusToast(St("toast_action_modified"));
            }
            g_ui.clusterPopup.open = false;
        };

        // Equipped Throwables / Launchers (triggers native GrenadeTarget_Client with full blast ring!)
        const auto throwables = bridge::GetTrooperThrowableSlots(pop.trooperId);
        if (!throwables.empty()) {
            UiSeparator();
            UiTextColored(kColCyan, St("cluster_section_throwables"));
            FlowRow throwRow(kPopupW - 24.0f, 6.0f);
            for (size_t ti = 0; ti < throwables.size(); ++ti) {
                const auto& eq = throwables[ti];
                if (throwRow.Button(eq.displayName, "cl_eq_" + std::to_string(eq.slotIndex) + "_" + std::to_string(ti))) {
                    applyActionChoice(eq.actionType, eq.slotIndex);
                    return;
                }
            }
        }

        // Common Tactical Actions (show door/scene interactions only when cluster has a valid target entity)
        UiSeparator();
        UiText(St(pop.addMode ? "cluster_section_add_action" : "cluster_section_modify_to"));
        static constexpr int32_t kQuickActions[] = {
            kActionCrouchToggle, kActionSprintToggle, kActionReloadWeapon, kActionSwitchWeapon,
            kActionGoSilentToggle, kActionAlwaysWaitToggle, kActionSpeedSyncToggle, kActionHide,
            kActionWaitForGoCode, kActionDoorOpen, kActionDoorKick, kActionDoorClose,
            kActionPlantExplosives, kActionPickLock, kActionSpyCamera, kActionInteract
        };
        FlowRow actRow(kPopupW - 24.0f, 5.0f);
        for (int32_t at : kQuickActions) {
            if (isDoorSceneAction(at) && pop.clusterTargetId == 0 && pop.targetId == 0) continue;
            std::string label = i18n::ActionTypeLabel(at);
            if (!pop.addMode && at == pop.actionType) label = "[" + label + "]";
            if (actRow.Button(label, "cl_act_" + std::to_string(at))) {
                applyActionChoice(at, 0);
                return;
            }
        }
    }
    if (!keepOpen) g_ui.clusterPopup.open = false;
}

void RenderWorldOverlays(const std::vector<TrooperSnapshot>& troopers, const ImVec2& display, bool lmbEdge) {
    Draw2D d = AcquireDraw2D();
    if (!d || !d.HasAny()) {
        g_ui.worldOverlayHovered = false;
        return;
    }
    DrawSquadOverlays(d, troopers, display);
    DrawSequentialClusterStrips(d, troopers, display, lmbEdge);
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
        UiSameLine();
        if (UiButton(St("btn_undo"), "hud_undo")) RequestUndo();
        UiSameLine();
        if (UiButton(St("btn_redo"), "hud_redo")) RequestRedo();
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

void ApplyPanelBackgroundStyle(StyleColorScope& style, float alpha) {
    const uint8_t a = static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.25f, 1.0f) * 255.0f));
    // Only background roles are translucent; text keeps the default fully opaque style color.
    style.Push(sym::ImGuiCol_WindowBg, Rgba(14, 19, 29, a));
    style.Push(sym::ImGuiCol_ChildBg, Rgba(18, 24, 36, a));
    style.Push(sym::ImGuiCol_PopupBg, Rgba(21, 28, 42, a));
    style.Push(sym::ImGuiCol_TitleBg, Rgba(22, 30, 45, a));
    style.Push(sym::ImGuiCol_TitleBgActive, Rgba(30, 44, 66, a));
}

void RenderMainPanel(const std::vector<TrooperSnapshot>& troopers, float currentSpeed, bool isCoop, bool isHost,
                     const ImVec2& display, bool isReplaying) {
    ModConfig& cfg = config::Get();
    const float panelAlpha = std::clamp(cfg.panelBgAlpha, 0.25f, 1.0f);
    if (cfg.panelBgAlpha != panelAlpha) cfg.panelBgAlpha = panelAlpha;
    const float maxInitW = std::max(kMinPanelWidth, display.x - 48.0f);
    const float maxInitH = std::max(kMinPanelHeight, display.y - 48.0f);
    const float initW = std::clamp(cfg.panelWidth, kMinPanelWidth, maxInitW);
    const float initH = std::clamp(cfg.panelHeight, kMinPanelHeight, maxInitH);
    sym::SetNextWindowSize(initW, initH, CondFirstUseEver());
    sym::SetNextWindowPos(std::max(24.0f, (display.x - initW) * 0.5f), std::max(24.0f, (display.y - initH) * 0.30f),
                          CondFirstUseEver(), 0.0f, 0.0f);
    std::string title = St("panel_title") + "###tps_main_panel";
    StyleColorScope styleColors;
    ApplyPanelBackgroundStyle(styleColors, panelAlpha);
    WindowScope window(title, &g_ui.panelOpen, 0);
    bool speedTabActive = false;
    if (window) {
        float winW = initW;
        ImVec2 measured{};
        if (sym::GetCurrentImGuiWindowSize(measured)) {
            const ImVec2 clampedSize{std::max(measured.x, kMinPanelWidth), std::max(measured.y, kMinPanelHeight)};
            if ((measured.x < kMinPanelWidth || measured.y < kMinPanelHeight) && sym::ImGui_SetWindowSize.Resolved()) {
                sym::ImGui_SetWindowSize(&clampedSize, CondAlways());
            }
            winW = clampedSize.x;
            if (cfg.panelWidth != clampedSize.x) cfg.panelWidth = clampedSize.x;
            if (cfg.panelHeight != clampedSize.y) cfg.panelHeight = clampedSize.y;
        } else {
            winW = cfg.panelWidth;
        }
        UiText(St("settings_panel_opacity_short"));
        UiSameLine();
        UiSliderFloat("", "top_panel_alpha", &cfg.panelBgAlpha, 0.25f, 1.0f, "%.2f");
        UiSeparator();
        if (sym::ImGui_BeginTabBar.Resolved() && sym::ImGui_EndTabBar.Resolved()) {
            if (sym::ImGui_BeginTabBar("tps_main_tabs", 0)) {
                if (UiTabItemBegin(St("tab_plan"), "tab_plan")) {
                    if (isReplaying) {
                        UiTextColored(kColCyan, St("speed_replay_native_notice"));
                    } else {
                        RenderPlanTab(troopers, winW);
                    }
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_multi_action"), "tab_multi_action")) {
                    if (isReplaying) {
                        UiTextColored(kColCyan, St("speed_replay_native_notice"));
                    } else {
                        RenderMultiActionTab(troopers, winW);
                    }
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_squad"), "tab_squad")) {
                    if (isReplaying) {
                        UiTextColored(kColCyan, St("speed_replay_native_notice"));
                    } else {
                        RenderSquadTab(troopers, winW);
                    }
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_sync"), "tab_sync")) {
                    if (isReplaying) {
                        UiTextColored(kColCyan, St("speed_replay_native_notice"));
                    } else {
                        RenderSyncTab(troopers, winW);
                    }
                    UiTabItemEnd();
                }
                if (UiTabItemBegin(St("tab_speed"), "tab_speed")) {
                    speedTabActive = true;
                    RenderSpeedSettingsTab(currentSpeed, isCoop, isHost, winW, isReplaying);
                    UiTabItemEnd();
                }
                sym::ImGui_EndTabBar();
            }
        }
    }
    if (!speedTabActive) {
        g_ui.capturingSplitMergeKey = false;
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
    std::vector<TooltipIcon> icons;
    bool dimIcons = false;
};

void RenderHoverTooltip(const HoverPathInfo& info, const ImVec2& display) {
    if (!info.valid) return;
    std::string lineFmt = St("tooltip_line_fmt");
    auto makeLine = [&lineFmt](const std::string& label, const std::string& value, std::vector<TooltipIcon> icons,
                               bool dimIcons = false) -> TooltipLine {
        TooltipLine line;
        line.text = Fmt(lineFmt.c_str(), label.c_str(), value.c_str());
        line.color = kColNormal;
        line.icons = std::move(icons);
        line.dimIcons = dimIcons;
        return line;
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
    lines.push_back(TooltipLine{title, kColGold, {}, false});

    // Stance
    lines.push_back(makeLine(St("tooltip_label_stance"), St(info.isCrouched ? "stance_crouched" : "stance_standing"),
                             {StatusTip(info.isCrouched ? StatusIconKind::Crouch : StatusIconKind::Standing)}));

    // Concealment
    const char* concealKey = info.isSpotted ? "conceal_spotted" : (info.isConcealed ? "conceal_hidden" : "conceal_exposed");
    std::vector<TooltipIcon> concealIcons;
    if (info.isSpotted) {
        concealIcons.push_back(StatusTip(StatusIconKind::Spotted));
    } else if (info.isConcealed) {
        concealIcons.push_back(StatusTip(StatusIconKind::Concealed));
    } else {
        concealIcons.push_back(ExtraTip(kGlyphExposed));
    }
    lines.push_back(makeLine(St("tooltip_label_concealment"), St(concealKey), std::move(concealIcons)));

    // Movement (+ speed sync)
    std::string movement = St(info.isSprinting ? "move_sprinting" : "move_walking");
    if (info.isSpeedSync) movement += St("movement_speed_sync_suffix");
    std::vector<TooltipIcon> movementIcons;
    movementIcons.push_back(info.isSprinting ? StatusTip(StatusIconKind::Sprint) : ExtraTip(kGlyphWalking));
    if (info.isSpeedSync) movementIcons.push_back(StatusTip(StatusIconKind::SpeedSync));
    lines.push_back(makeLine(St("tooltip_label_movement"), movement, std::move(movementIcons)));

    // ROE
    std::string roe;
    std::vector<TooltipIcon> roeIcons;
    if (info.isSilent) {
        roe = St("roe_silent");
        roeIcons.push_back(StatusTip(StatusIconKind::Silent));
    }
    if (info.isAlwaysWait) {
        if (!roe.empty()) roe += St("list_separator");
        roe += St("roe_always_wait");
        roeIcons.push_back(StatusTip(StatusIconKind::AlwaysWait));
    }
    if (roe.empty()) {
        roe = St("roe_standard");
        roeIcons.push_back(ExtraTip(kGlyphStandardRoe));
    }
    lines.push_back(makeLine(St("tooltip_label_roe"), roe, std::move(roeIcons)));

    // Look mode
    std::vector<TooltipIcon> lookIcons;
    switch (info.lookMode) {
        case 1: lookIcons.push_back(ActionTip(kActionLookAtDir)); break;
        case 2: lookIcons.push_back(ActionTip(kActionLookAtDirLocked)); break;
        case 3: lookIcons.push_back(ActionTip(kActionLookAtPoint)); break;
        default: lookIcons.push_back(ExtraTip(kGlyphFreeLook)); break;
    }
    lines.push_back(makeLine(St("tooltip_label_look_mode"), LookModeLabel(info.lookMode), std::move(lookIcons)));

    // Pending GoCode
    lines.push_back(makeLine(St("tooltip_label_gocode"), GoCodeLabel(info.pendingGoCode),
                             {StatusTip(StatusIconKind::GoCode)}, info.pendingGoCode == 0));

    // Queued multi-actions
    if (info.queuedActionTypes.empty()) {
        lines.push_back(makeLine(St("tooltip_label_queued_actions"), St("common_none"),
                                 {StatusTip(StatusIconKind::MultiAction)}, true));
    } else {
        std::string headerFmt = St("tooltip_header_fmt");
        lines.push_back(TooltipLine{Fmt(headerFmt.c_str(), St("tooltip_label_queued_actions").c_str()), kColCyan,
                                    {StatusTip(StatusIconKind::MultiAction)}, false});
        std::string itemFmt = St("tooltip_item_fmt");
        for (size_t i = 0; i < info.queuedActionTypes.size(); ++i) {
            std::string item = Fmt(itemFmt.c_str(), static_cast<int>(i + 1),
                                   i18n::ActionTypeLabel(info.queuedActionTypes[i]));
            lines.push_back(TooltipLine{item, kColNormal, {ActionTip(info.queuedActionTypes[i])}, false});
        }
    }

    // Sync point IDs
    if (info.activeSyncIds.empty()) {
        lines.push_back(makeLine(St("tooltip_label_sync_points"), St("common_none"),
                                 {StatusTip(StatusIconKind::SyncPoint)}, true));
    } else {
        std::string joined;
        for (size_t i = 0; i < info.activeSyncIds.size(); ++i) {
            if (i > 0) joined += St("list_separator");
            joined += Fmt("S%u", static_cast<unsigned int>(info.activeSyncIds[i]));
        }
        lines.push_back(makeLine(St("tooltip_label_sync_points"), joined, {StatusTip(StatusIconKind::SyncPoint)}));
    }

    // Distance & estimated ETA
    float distance = std::isfinite(info.distanceFromTrooperM) ? std::max(0.0f, info.distanceFromTrooperM) : 0.0f;
    float eta = std::isfinite(info.estimatedEtaSec) ? std::max(0.0f, info.estimatedEtaSec) : 0.0f;
    {
        std::string fmt = St("distance_value_fmt");
        lines.push_back(makeLine(St("tooltip_label_distance"), Fmt(fmt.c_str(), static_cast<double>(distance)), {}));
    }
    {
        std::string fmt = St("eta_value_fmt");
        lines.push_back(makeLine(St("tooltip_label_eta"), Fmt(fmt.c_str(), static_cast<double>(eta)), {}));
    }

    // Clamp estimated tooltip bounds inside the display so it never spills off-screen.
    float maxWidth = 0.0f;
    float estContentHeight = 0.0f;
    for (const auto& line : lines) {
        float lineWidth = EstimateTextWidthPx(line.text);
        if (line.icons.empty()) {
            estContentHeight += 13.0f + kTooltipRowSpacingY;
        } else {
            lineWidth += static_cast<float>(line.icons.size()) * (kTooltipIconSize + kTooltipIconGap);
            estContentHeight += kTooltipIconSize + kTooltipRowSpacingY;
        }
        maxWidth = std::max(maxWidth, lineWidth);
    }
    float estWidth = maxWidth + 28.0f;
    float estHeight = estContentHeight + 20.0f;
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
    Draw2D tooltipDraw = AcquireDraw2D();
    if (WindowScope window("##tps_hover_tooltip", nullptr, flags); window) {
        const float iconDim = std::round(kTooltipIconSize * std::clamp(display.y / 1080.0f, 1.0f, 1.35f));
        constexpr float kTooltipWindowPadding = 8.0f;
        const float contentX = x + kTooltipWindowPadding;
        float rowTop = y + kTooltipWindowPadding;
        for (const auto& line : lines) {
            const float textWidth = EstimateTextWidthPx(line.text);
            UiTextColored(line.color, line.text);
            size_t iconSlot = 0;
            for (const auto& icon : line.icons) {
                const GameIconInfo tex = ResolveTooltipIconTexture(icon);
                if (tex.valid && tex.texId && sym::ImGui_Image.Resolved()) {
                    UiSameLine(kTooltipIconGap);
                    const ImVec2 iconSize{iconDim, iconDim};
                    ImVec2 uv0 = tex.uv0;
                    ImVec2 uv1 = tex.uv1;
                    const ImVec4 tint{1.0f, 1.0f, 1.0f, line.dimIcons ? 0.55f : 1.0f};
                    const ImVec4 border{0.0f, 0.0f, 0.0f, 0.0f};
                    sym::ImGui_Image(tex.texId, &iconSize, &uv0, &uv1, &tint, &border);
                } else if (tooltipDraw.dl && tooltipDraw.HasAny()) {
                    UiSameLine(kTooltipIconGap);
                    ImVec2 cursorPos{};
                    const bool gotCursor = sym::GetCurrentImGuiCursorScreenPos(cursorPos);
                    UiDummy(iconDim, iconDim);
                    ImVec2 center{};
                    if (gotCursor) {
                        center = ImVec2{cursorPos.x + iconDim * 0.5f, cursorPos.y + iconDim * 0.5f};
                    } else {
                        const float slotX = contentX + textWidth + kTooltipIconGap +
                                            static_cast<float>(iconSlot) * (iconDim + kTooltipIconGap);
                        center = ImVec2{slotX + iconDim * 0.5f, rowTop + iconDim * 0.5f};
                    }
                    DrawTooltipVectorIcon(tooltipDraw, icon, center, line.dimIcons);
                }
                ++iconSlot;
            }
            rowTop += (line.icons.empty() ? 13.0f : iconDim) + kTooltipRowSpacingY;
        }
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

void OnMapLoaded() {
    g_ui.capturingSplitMergeKey = false;
    g_ui.captureSwallowFrames = 0;
    g_ui.worldOverlayHovered = false;
    g_ui.clusterPopup = ClusterPopupState{};
    g_ui.barrierDraft.clear();
    g_ui.spacingRegenPending = false;
    g_ui.spacingUndoOpen = false;
    g_ui.activeSquadSeen = 0xFFFFFFFFu;
    g_ui.slotsCache.clear();
    g_ui.slotsNextRefresh = Clock::time_point{};
}

void SetCallbacks(UiCallbacks callbacks) {
    g_callbacks = std::move(callbacks);
}

void ToggleMainPanel() {
    g_ui.panelOpen = !g_ui.panelOpen;
    if (!g_ui.panelOpen) g_ui.capturingSplitMergeKey = false;
}

void SetMainPanelOpen(bool open) {
    g_ui.panelOpen = open;
    if (!open) g_ui.capturingSplitMergeKey = false;
}

bool IsMainPanelOpen() {
    return g_ui.panelOpen;
}

bool IsCapturingHotkey() {
    return g_ui.panelOpen && g_ui.capturingSplitMergeKey;
}

bool ShouldSwallowGameKeyboard() {
    return IsCapturingHotkey() || g_ui.captureSwallowFrames > 0;
}

void CloseClusterPopup() {
    g_ui.clusterPopup.open = false;
}

bool IsClusterPopupOpen() {
    return g_ui.clusterPopup.open;
}

bool IsInteractingWithWorldOverlay() {
    return g_ui.worldOverlayHovered || g_ui.clusterPopup.open;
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
                 bool isCoop, bool isHost, bool gameMenuOpen, bool isReplaying) {
    const ModConfig& cfg = config::Get();
    EnsureSelectedTrooper(troopers);
    const ImVec2 display = DisplaySize();
    const bool hideGameplayUi = gameMenuOpen || isReplaying;
    if (g_ui.captureSwallowFrames > 0) --g_ui.captureSwallowFrames;

    // Always synchronize LMB edge tracker every frame (including menu/replay)
    // so returning from the Esc menu or replay never triggers a phantom click edge on the first frame.
    const bool focused = bridge::Api() && bridge::Api()->IsGameFocused();
    const bool lmbDown = focused && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    const bool lmbEdge = !hideGameplayUi && lmbDown && !g_ui.overlayLmbWasDown;
    g_ui.overlayLmbWasDown = lmbDown;

    if (hideGameplayUi) {
        g_ui.worldOverlayHovered = false;
        g_ui.clusterPopup.open = false;
    }

    // Hide gameplay-only world overlays, HUD speed bar, and cluster popup during Esc menu or replay.
    if (!hideGameplayUi) {
        if (cfg.showOverlayBadges) RenderWorldOverlays(troopers, display, lmbEdge);
        if (cfg.showHudSpeedBar) RenderHudSpeedBar(currentSpeed, isCoop, isHost, display);
        if (g_ui.clusterPopup.open) RenderClusterEditorPopup(troopers, display);
    }
    if (g_ui.panelOpen) RenderMainPanel(troopers, currentSpeed, isCoop, isHost, display, isReplaying);
    if (!g_ui.panelOpen) g_ui.capturingSplitMergeKey = false;
    if (!gameMenuOpen) {
        if (!hideGameplayUi) {
            TickPendingSpacingRegen(troopers);
            if (hoverInfo.valid && cfg.enablePathHover && !g_ui.worldOverlayHovered && !g_ui.clusterPopup.open) {
                RenderHoverTooltip(hoverInfo, display);
            }
        }
        RenderStatusToast(display);
    }
}

} // namespace tps::ui
