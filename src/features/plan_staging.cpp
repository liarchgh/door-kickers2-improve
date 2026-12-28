#include "features/plan_staging.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tps::plan_staging {
namespace {

namespace fs = std::filesystem;

constexpr uint32_t kPlanFormatVersion = 1;
constexpr int kQuickSlotCount = 5;
constexpr int kMaxJsonDepth = 64;

// ============================================================================
// UTF-8 helpers
// ============================================================================

void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

// Emits JSON string contents: valid UTF-8 is kept readable, invalid bytes become U+FFFD.
void AppendJsonEscaped(std::string& out, std::string_view text) {
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80u) {
            switch (c) {
                case '"': out.append("\\\""); break;
                case '\\': out.append("\\\\"); break;
                case '\b': out.append("\\b"); break;
                case '\f': out.append("\\f"); break;
                case '\n': out.append("\\n"); break;
                case '\r': out.append("\\r"); break;
                case '\t': out.append("\\t"); break;
                default:
                    if (c < 0x20u || c == 0x7Fu) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned>(c));
                        out.append(buf);
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
            ++i;
            continue;
        }

        size_t len = 0;
        uint32_t cp = 0;
        if (c >= 0xC2u && c <= 0xDFu) {
            len = 2;
            cp = c & 0x1Fu;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            len = 3;
            cp = c & 0x0Fu;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            len = 4;
            cp = c & 0x07u;
        } else {
            out.append("\\uFFFD");
            ++i;
            continue;
        }
        if (i + len > text.size()) {
            out.append("\\uFFFD");
            ++i;
            continue;
        }
        bool valid = true;
        for (size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(text[i + k]);
            if ((cc & 0xC0u) != 0x80u) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if (!valid || (len == 3 && cp < 0x800u) || (len == 4 && cp < 0x10000u) ||
            cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            out.append("\\uFFFD");
            ++i;
            continue;
        }
        if (cp >= 0x80u && cp <= 0x9Fu) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned>(cp));
            out.append(buf);
        } else {
            out.append(text.data() + i, len);
        }
        i += len;
    }
}

// ============================================================================
// Pretty-printing JSON writer
// ============================================================================

class JsonWriter {
public:
    explicit JsonWriter(std::string& out) : out_(out) {}

    void BeginObject() {
        BeforeValue();
        out_.push_back('{');
        stack_.push_back(Frame{true, true});
    }
    void EndObject() { CloseFrame(); }
    void BeginArray() {
        BeforeValue();
        out_.push_back('[');
        stack_.push_back(Frame{false, true});
    }
    void EndArray() { CloseFrame(); }

    void Key(std::string_view key) {
        Frame& frame = stack_.back();
        if (!frame.first) out_.push_back(',');
        frame.first = false;
        out_.push_back('\n');
        AppendIndent();
        out_.push_back('"');
        AppendJsonEscaped(out_, key);
        out_.append("\": ");
    }

    void String(std::string_view value) {
        BeforeValue();
        out_.push_back('"');
        AppendJsonEscaped(out_, value);
        out_.push_back('"');
    }
    void Bool(bool value) { Raw(value ? "true" : "false"); }
    void Int(int64_t value) {
        char buf[32];
        const auto res = std::to_chars(buf, buf + sizeof(buf), value);
        Raw(std::string_view(buf, static_cast<size_t>(res.ptr - buf)));
    }
    void UInt(uint64_t value) {
        char buf[32];
        const auto res = std::to_chars(buf, buf + sizeof(buf), value);
        Raw(std::string_view(buf, static_cast<size_t>(res.ptr - buf)));
    }
    void Float(float value) {
        if (!std::isfinite(value)) value = 0.0f;
        char buf[64];
        const auto res = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::general);
        if (res.ec == std::errc{}) {
            Raw(std::string_view(buf, static_cast<size_t>(res.ptr - buf)));
        } else {
            Raw("0");
        }
    }

private:
    struct Frame {
        bool isObject;
        bool first;
    };

    void AppendIndent() { out_.append(stack_.size() * 2, ' '); }

    void BeforeValue() {
        if (stack_.empty()) return;
        Frame& frame = stack_.back();
        if (frame.isObject) return; // Key() already emitted the separator.
        if (!frame.first) out_.push_back(',');
        frame.first = false;
        out_.push_back('\n');
        AppendIndent();
    }

    void Raw(std::string_view raw) {
        BeforeValue();
        out_.append(raw.data(), raw.size());
    }

    void CloseFrame() {
        const Frame frame = stack_.back();
        stack_.pop_back();
        if (!frame.first) {
            out_.push_back('\n');
            AppendIndent();
        }
        out_.push_back(frame.isObject ? '}' : ']');
    }

    std::string& out_;
    std::vector<Frame> stack_;
};

// ============================================================================
// Serialization
// ============================================================================

void WriteVec3(JsonWriter& w, const Vec3& v) {
    w.BeginObject();
    w.Key("x");
    w.Float(v.x);
    w.Key("y");
    w.Float(v.y);
    w.Key("z");
    w.Float(v.z);
    w.EndObject();
}

void WriteRawActionWP(JsonWriter& w, const RawActionWP& a) {
    w.BeginObject();
    w.Key("type");
    w.Int(a.type);
    w.Key("targetId");
    w.UInt(a.targetId);
    w.Key("direction");
    WriteVec3(w, a.direction);
    w.Key("v1");
    WriteVec3(w, a.v1);
    w.Key("v2");
    WriteVec3(w, a.v2);
    w.Key("inventoryItem");
    w.Int(a.inventoryItem);
    w.Key("ownerId");
    w.UInt(a.ownerId);
    w.Key("flags");
    w.UInt(a.flags);
    w.Key("gocode");
    w.Int(a.gocode);
    w.Key("origin");
    WriteVec3(w, a.origin);
    w.Key("wpIndex");
    w.Int(a.wpIndex);
    w.Key("state");
    w.Int(a.state);
    w.Key("waitForClearTime");
    w.Int(a.waitForClearTime);
    w.EndObject();
}

void WriteQueuedAction(JsonWriter& w, const QueuedAction& a) {
    w.BeginObject();
    w.Key("queueItemId");
    w.UInt(a.queueItemId);
    w.Key("actionType");
    w.Int(a.actionType);
    w.Key("targetEntityId");
    w.UInt(a.targetEntityId);
    w.Key("inventoryItem");
    w.Int(a.inventoryItem);
    w.Key("direction");
    WriteVec3(w, a.direction);
    w.Key("targetPos");
    WriteVec3(w, a.targetPos);
    w.Key("extraVec");
    WriteVec3(w, a.extraVec);
    w.Key("goCode");
    w.Int(a.goCode);
    w.Key("waitForClearTime");
    w.Int(a.waitForClearTime);
    w.EndObject();
}

void WriteWaypointActionQueue(JsonWriter& w, const WaypointActionQueue& q) {
    w.BeginObject();
    w.Key("trooperId");
    w.UInt(q.trooperId);
    w.Key("wpIndex");
    w.Int(q.wpIndex);
    w.Key("anchorPos");
    WriteVec3(w, q.anchorPos);
    w.Key("activeIndex");
    w.Int(q.activeIndex);
    w.Key("completed");
    w.Bool(q.completed);
    w.Key("hasNativeFirst");
    w.Bool(q.hasNativeFirst);
    w.Key("items");
    w.BeginArray();
    for (const auto& item : q.items) WriteQueuedAction(w, item);
    w.EndArray();
    w.EndObject();
}

void WriteSyncParticipant(JsonWriter& w, const SyncParticipant& p) {
    w.BeginObject();
    w.Key("trooperId");
    w.UInt(p.trooperId);
    w.Key("wpIndex");
    w.Int(p.wpIndex);
    w.Key("anchorPos");
    WriteVec3(w, p.anchorPos);
    w.Key("isTriggerOnly");
    w.Bool(p.isTriggerOnly);
    w.Key("arrived");
    w.Bool(p.arrived);
    w.EndObject();
}

void WriteSyncPointRule(JsonWriter& w, const SyncPointRule& r) {
    w.BeginObject();
    w.Key("syncId");
    w.UInt(r.syncId);
    w.Key("label");
    w.String(r.label);
    w.Key("mode");
    w.Int(static_cast<int>(r.mode));
    w.Key("delayMs");
    w.Int(r.delayMs);
    w.Key("satisfiedAtMs");
    w.Int(r.satisfiedAtMs);
    w.Key("released");
    w.Bool(r.released);
    w.Key("participants");
    w.BeginArray();
    for (const auto& p : r.participants) WriteSyncParticipant(w, p);
    w.EndArray();
    w.EndObject();
}

void WriteSquadSplitSegment(JsonWriter& w, const SquadSplitSegment& s) {
    w.BeginObject();
    w.Key("splitWpIndex");
    w.Int(s.splitWpIndex);
    w.Key("mergeWpIndex");
    w.Int(s.mergeWpIndex);
    w.Key("autoSyncAtMerge");
    w.Bool(s.autoSyncAtMerge);
    w.Key("mergeSyncId");
    w.UInt(s.mergeSyncId);
    w.EndObject();
}

void WriteSingleOpAssignment(JsonWriter& w, const SingleOpAssignment& a) {
    w.BeginObject();
    w.Key("leaderWpIndex");
    w.Int(a.leaderWpIndex);
    w.Key("targetEntityId");
    w.UInt(a.targetEntityId);
    w.Key("actionType");
    w.Int(a.actionType);
    w.Key("mode");
    w.Int(static_cast<int>(a.mode));
    w.Key("assignedTrooperId");
    w.UInt(a.assignedTrooperId);
    w.EndObject();
}

void WriteSquadGroup(JsonWriter& w, const SquadGroup& s) {
    w.BeginObject();
    w.Key("squadId");
    w.UInt(s.squadId);
    w.Key("name");
    w.String(s.name);
    w.Key("memberIds");
    w.BeginArray();
    for (uint32_t id : s.memberIds) w.UInt(id);
    w.EndArray();
    w.Key("formation");
    w.Int(static_cast<int>(s.formation));
    w.Key("spacing");
    w.Float(s.spacing);
    w.Key("active");
    w.Bool(s.active);
    w.Key("splits");
    w.BeginArray();
    for (const auto& split : s.splits) WriteSquadSplitSegment(w, split);
    w.EndArray();
    w.Key("singleOps");
    w.BeginArray();
    for (const auto& op : s.singleOps) WriteSingleOpAssignment(w, op);
    w.EndArray();
    w.EndObject();
}

void WriteStagedTrooperPlan(JsonWriter& w, const StagedTrooperPlan& t) {
    w.BeginObject();
    w.Key("trooperId");
    w.UInt(t.trooperId);
    w.Key("trooperName");
    w.String(t.trooperName);
    w.Key("waypoints");
    w.BeginArray();
    for (const auto& pt : t.waypoints) WriteVec3(w, pt);
    w.EndArray();
    w.Key("nativeActions");
    w.BeginArray();
    for (const auto& action : t.nativeActions) WriteRawActionWP(w, action);
    w.EndArray();
    w.EndObject();
}

void WriteStagedPlan(JsonWriter& w, const StagedPlan& plan) {
    w.BeginObject();
    w.Key("formatVersion");
    w.UInt(plan.formatVersion);
    w.Key("slotId");
    w.String(plan.slotId);
    w.Key("displayName");
    w.String(plan.displayName);
    w.Key("mapKey");
    w.String(plan.mapKey);
    w.Key("savedAtIso");
    w.String(plan.savedAtIso);
    w.Key("troopers");
    w.BeginArray();
    for (const auto& t : plan.troopers) WriteStagedTrooperPlan(w, t);
    w.EndArray();
    w.Key("multiActions");
    w.BeginArray();
    for (const auto& q : plan.multiActions) WriteWaypointActionQueue(w, q);
    w.EndArray();
    w.Key("syncRules");
    w.BeginArray();
    for (const auto& r : plan.syncRules) WriteSyncPointRule(w, r);
    w.EndArray();
    w.Key("squads");
    w.BeginArray();
    for (const auto& s : plan.squads) WriteSquadGroup(w, s);
    w.EndArray();
    w.EndObject();
}

// ============================================================================
// JSON DOM parser
// ============================================================================

struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Kind kind = Kind::Null;
    bool boolValue = false;
    std::string text; // String value or raw Number token.
    std::vector<JsonValue> items;
    std::vector<std::pair<std::string, JsonValue>> fields;
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : s_(text) {}

    bool Parse(JsonValue& out) {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEFu &&
            static_cast<unsigned char>(s_[1]) == 0xBBu && static_cast<unsigned char>(s_[2]) == 0xBFu) {
            pos_ = 3; // Accept an optional UTF-8 BOM.
        }
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
    int depth_ = 0;

    void SkipWs() {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Consume(char expected) {
        if (pos_ < s_.size() && s_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseLiteral(std::string_view literal) {
        if (pos_ + literal.size() > s_.size()) return false;
        if (s_.compare(pos_, literal.size(), literal.data(), literal.size()) != 0) return false;
        pos_ += literal.size();
        return true;
    }

    bool ParseValue(JsonValue& out) {
        if (pos_ >= s_.size()) return false;
        switch (s_[pos_]) {
            case '{': return ParseObject(out);
            case '[': return ParseArray(out);
            case '"':
                out.kind = JsonValue::Kind::String;
                return ParseString(out.text);
            case 't':
                if (!ParseLiteral("true")) return false;
                out.kind = JsonValue::Kind::Bool;
                out.boolValue = true;
                return true;
            case 'f':
                if (!ParseLiteral("false")) return false;
                out.kind = JsonValue::Kind::Bool;
                out.boolValue = false;
                return true;
            case 'n':
                if (!ParseLiteral("null")) return false;
                out.kind = JsonValue::Kind::Null;
                return true;
            default:
                if (s_[pos_] == '-' || (s_[pos_] >= '0' && s_[pos_] <= '9')) return ParseNumber(out);
                return false;
        }
    }

    static bool IsDigit(char c) { return c >= '0' && c <= '9'; }

    bool ParseNumber(JsonValue& out) {
        const size_t start = pos_;
        if (s_[pos_] == '-') {
            ++pos_;
            if (pos_ >= s_.size()) return false;
        }
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            ++pos_;
            while (pos_ < s_.size() && IsDigit(s_[pos_])) ++pos_;
        } else {
            return false;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !IsDigit(s_[pos_])) return false;
            while (pos_ < s_.size() && IsDigit(s_[pos_])) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !IsDigit(s_[pos_])) return false;
            while (pos_ < s_.size() && IsDigit(s_[pos_])) ++pos_;
        }
        out.kind = JsonValue::Kind::Number;
        out.text.assign(s_, start, pos_ - start);
        return true;
    }

    bool ParseArray(JsonValue& out) {
        if (!Consume('[')) return false;
        if (++depth_ > kMaxJsonDepth) return false;
        out.kind = JsonValue::Kind::Array;
        out.items.clear();
        SkipWs();
        if (Consume(']')) {
            --depth_;
            return true;
        }
        while (true) {
            SkipWs();
            JsonValue item;
            if (!ParseValue(item)) return false;
            out.items.push_back(std::move(item));
            SkipWs();
            if (Consume(']')) {
                --depth_;
                return true;
            }
            if (!Consume(',')) return false;
        }
    }

    bool ParseObject(JsonValue& out) {
        if (!Consume('{')) return false;
        if (++depth_ > kMaxJsonDepth) return false;
        out.kind = JsonValue::Kind::Object;
        out.fields.clear();
        SkipWs();
        if (Consume('}')) {
            --depth_;
            return true;
        }
        while (true) {
            SkipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') return false;
            std::string key;
            if (!ParseString(key)) return false;
            for (const auto& kv : out.fields) {
                if (kv.first == key) return false; // Duplicate keys are rejected.
            }
            SkipWs();
            if (!Consume(':')) return false;
            SkipWs();
            JsonValue value;
            if (!ParseValue(value)) return false;
            out.fields.emplace_back(std::move(key), std::move(value));
            SkipWs();
            if (Consume('}')) {
                --depth_;
                return true;
            }
            if (!Consume(',')) return false;
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) return false;
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_ + static_cast<size_t>(i)];
            uint32_t digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
            value = (value << 4) | digit;
        }
        pos_ += 4;
        out = value;
        return true;
    }

    bool AppendValidatedUtf8(std::string& out) {
        const unsigned char b0 = static_cast<unsigned char>(s_[pos_]);
        size_t len = 0;
        uint32_t cp = 0;
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            len = 2;
            cp = b0 & 0x1Fu;
        } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
            len = 3;
            cp = b0 & 0x0Fu;
        } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
            len = 4;
            cp = b0 & 0x07u;
        } else {
            return false;
        }
        if (pos_ + len > s_.size()) return false;
        for (size_t i = 1; i < len; ++i) {
            const unsigned char b = static_cast<unsigned char>(s_[pos_ + i]);
            if ((b & 0xC0u) != 0x80u) return false;
            cp = (cp << 6) | (b & 0x3Fu);
        }
        if ((len == 3 && cp < 0x800u) || (len == 4 && cp < 0x10000u) ||
            cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        out.append(s_, pos_, len);
        pos_ += len;
        return true;
    }

    bool ParseString(std::string& out) {
        if (!Consume('"')) return false;
        out.clear();
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c == '\\') {
                ++pos_;
                if (pos_ >= s_.size()) return false;
                const char esc = s_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            if (pos_ + 2 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') {
                                return false;
                            }
                            pos_ += 2;
                            uint32_t low = 0;
                            if (!ParseHex4(low)) return false;
                            if (low < 0xDC00u || low > 0xDFFFu) return false;
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                            return false;
                        }
                        AppendUtf8CodePoint(out, cp);
                        break;
                    }
                    default: return false;
                }
                continue;
            }
            if (c < 0x20u) return false; // Raw control characters are not allowed.
            if (c < 0x80u) {
                out.push_back(static_cast<char>(c));
                ++pos_;
                continue;
            }
            if (!AppendValidatedUtf8(out)) return false;
        }
        return false; // Unterminated string.
    }
};

// ============================================================================
// Typed readers
// ============================================================================

class ObjectReader {
public:
    explicit ObjectReader(const JsonValue& obj) : obj_(obj) {}

    const JsonValue* Take(std::string_view key) {
        for (const auto& kv : obj_.fields) {
            if (kv.first == key) {
                ++taken_;
                return &kv.second;
            }
        }
        return nullptr;
    }

    bool Done() const { return taken_ == obj_.fields.size(); }

private:
    const JsonValue& obj_;
    size_t taken_ = 0;
};

bool IsObject(const JsonValue* v) { return v != nullptr && v->kind == JsonValue::Kind::Object; }

bool ReadBool(const JsonValue* v, bool& out) {
    if (v == nullptr || v->kind != JsonValue::Kind::Bool) return false;
    out = v->boolValue;
    return true;
}

bool ReadString(const JsonValue* v, std::string& out) {
    if (v == nullptr || v->kind != JsonValue::Kind::String) return false;
    out = v->text;
    return true;
}

bool ReadFloat(const JsonValue* v, float& out) {
    if (v == nullptr || v->kind != JsonValue::Kind::Number) return false;
    float value = 0.0f;
    const char* first = v->text.data();
    const char* last = first + v->text.size();
    const auto res = std::from_chars(first, last, value, std::chars_format::general);
    if (res.ec != std::errc{} || res.ptr != last || !std::isfinite(value)) return false;
    out = value;
    return true;
}

template <typename T>
bool ReadInteger(const JsonValue* v, T& out) {
    static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>, "integer type required");
    if (v == nullptr || v->kind != JsonValue::Kind::Number) return false;
    const std::string& token = v->text;
    if (token.empty()) return false;
    if (token.find_first_of(".eE") != std::string::npos) return false;
    const char* first = token.data();
    const char* last = first + token.size();
    if constexpr (std::is_signed_v<T>) {
        int64_t value = 0;
        const auto res = std::from_chars(first, last, value, 10);
        if (res.ec != std::errc{} || res.ptr != last) return false;
        if (value < static_cast<int64_t>(std::numeric_limits<T>::min()) ||
            value > static_cast<int64_t>(std::numeric_limits<T>::max())) {
            return false;
        }
        out = static_cast<T>(value);
        return true;
    } else {
        if (token.front() == '-') return false;
        uint64_t value = 0;
        const auto res = std::from_chars(first, last, value, 10);
        if (res.ec != std::errc{} || res.ptr != last) return false;
        if (value > static_cast<uint64_t>(std::numeric_limits<T>::max())) return false;
        out = static_cast<T>(value);
        return true;
    }
}

template <typename T, typename Fn>
bool ReadArrayOf(const JsonValue* v, std::vector<T>& out, Fn&& readItem) {
    if (v == nullptr || v->kind != JsonValue::Kind::Array) return false;
    std::vector<T> parsed;
    parsed.reserve(v->items.size());
    for (const auto& item : v->items) {
        T value{};
        if (!readItem(&item, value)) return false;
        parsed.push_back(std::move(value));
    }
    out = std::move(parsed);
    return true;
}

bool ReadVec3(const JsonValue* v, Vec3& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    Vec3 value;
    if (!ReadFloat(r.Take("x"), value.x)) return false;
    if (!ReadFloat(r.Take("y"), value.y)) return false;
    if (!ReadFloat(r.Take("z"), value.z)) return false;
    if (!r.Done()) return false;
    out = value;
    return true;
}

bool ReadRawActionWP(const JsonValue* v, RawActionWP& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    RawActionWP a;
    if (!ReadInteger(r.Take("type"), a.type)) return false;
    if (!ReadInteger(r.Take("targetId"), a.targetId)) return false;
    if (!ReadVec3(r.Take("direction"), a.direction)) return false;
    if (!ReadVec3(r.Take("v1"), a.v1)) return false;
    if (!ReadVec3(r.Take("v2"), a.v2)) return false;
    if (!ReadInteger(r.Take("inventoryItem"), a.inventoryItem)) return false;
    if (!ReadInteger(r.Take("ownerId"), a.ownerId)) return false;
    if (!ReadInteger(r.Take("flags"), a.flags)) return false;
    if (!ReadInteger(r.Take("gocode"), a.gocode)) return false;
    if (!ReadVec3(r.Take("origin"), a.origin)) return false;
    if (!ReadInteger(r.Take("wpIndex"), a.wpIndex)) return false;
    if (!ReadInteger(r.Take("state"), a.state)) return false;
    if (!ReadInteger(r.Take("waitForClearTime"), a.waitForClearTime)) return false;
    if (!r.Done()) return false;
    a._pad = 0;
    out = a;
    return true;
}

bool ReadQueuedAction(const JsonValue* v, QueuedAction& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    QueuedAction a;
    if (!ReadInteger(r.Take("queueItemId"), a.queueItemId)) return false;
    if (!ReadInteger(r.Take("actionType"), a.actionType)) return false;
    if (!ReadInteger(r.Take("targetEntityId"), a.targetEntityId)) return false;
    if (!ReadInteger(r.Take("inventoryItem"), a.inventoryItem)) return false;
    if (!ReadVec3(r.Take("direction"), a.direction)) return false;
    if (!ReadVec3(r.Take("targetPos"), a.targetPos)) return false;
    if (!ReadVec3(r.Take("extraVec"), a.extraVec)) return false;
    if (!ReadInteger(r.Take("goCode"), a.goCode)) return false;
    if (!ReadInteger(r.Take("waitForClearTime"), a.waitForClearTime)) return false;
    if (!r.Done()) return false;
    out = a;
    return true;
}

bool ReadWaypointActionQueue(const JsonValue* v, WaypointActionQueue& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    WaypointActionQueue q;
    if (!ReadInteger(r.Take("trooperId"), q.trooperId)) return false;
    if (!ReadInteger(r.Take("wpIndex"), q.wpIndex)) return false;
    if (!ReadVec3(r.Take("anchorPos"), q.anchorPos)) return false;
    if (!ReadInteger(r.Take("activeIndex"), q.activeIndex)) return false;
    if (!ReadBool(r.Take("completed"), q.completed)) return false;
    if (const JsonValue* hnf = r.Take("hasNativeFirst")) {
        if (!ReadBool(hnf, q.hasNativeFirst)) return false;
    } else {
        q.hasNativeFirst = false;
    }
    if (!ReadArrayOf(r.Take("items"), q.items, ReadQueuedAction)) return false;
    if (!r.Done()) return false;
    out = std::move(q);
    return true;
}

bool ReadSyncParticipant(const JsonValue* v, SyncParticipant& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    SyncParticipant p;
    if (!ReadInteger(r.Take("trooperId"), p.trooperId)) return false;
    if (!ReadInteger(r.Take("wpIndex"), p.wpIndex)) return false;
    if (!ReadVec3(r.Take("anchorPos"), p.anchorPos)) return false;
    if (!ReadBool(r.Take("isTriggerOnly"), p.isTriggerOnly)) return false;
    if (!ReadBool(r.Take("arrived"), p.arrived)) return false;
    if (!r.Done()) return false;
    out = p;
    return true;
}

bool ReadSyncPointMode(const JsonValue* v, SyncPointMode& out) {
    int32_t raw = 0;
    if (!ReadInteger(v, raw)) return false;
    switch (raw) {
        case 0: out = SyncPointMode::WaitForTarget; return true;
        case 1: out = SyncPointMode::AllReachBarrier; return true;
        default: return false;
    }
}

bool ReadSyncPointRule(const JsonValue* v, SyncPointRule& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    SyncPointRule rule;
    if (!ReadInteger(r.Take("syncId"), rule.syncId)) return false;
    if (!ReadString(r.Take("label"), rule.label)) return false;
    if (!ReadSyncPointMode(r.Take("mode"), rule.mode)) return false;
    if (!ReadInteger(r.Take("delayMs"), rule.delayMs)) return false;
    if (!ReadInteger(r.Take("satisfiedAtMs"), rule.satisfiedAtMs)) return false;
    if (!ReadBool(r.Take("released"), rule.released)) return false;
    if (!ReadArrayOf(r.Take("participants"), rule.participants, ReadSyncParticipant)) return false;
    if (!r.Done()) return false;
    out = std::move(rule);
    return true;
}

bool ReadFormationType(const JsonValue* v, FormationType& out) {
    int32_t raw = 0;
    if (!ReadInteger(v, raw)) return false;
    switch (raw) {
        case 0: out = FormationType::Column; return true;
        case 1: out = FormationType::DoubleColumn; return true;
        case 2: out = FormationType::Line; return true;
        case 3: out = FormationType::Wedge; return true;
        case 4: out = FormationType::Staggered; return true;
        default: return false;
    }
}

bool ReadSingleOpAssignMode(const JsonValue* v, SingleOpAssignMode& out) {
    int32_t raw = 0;
    if (!ReadInteger(v, raw)) return false;
    switch (raw) {
        case 0: out = SingleOpAssignMode::AutoBest; return true;
        case 1: out = SingleOpAssignMode::Manual; return true;
        default: return false;
    }
}

bool ReadSquadSplitSegment(const JsonValue* v, SquadSplitSegment& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    SquadSplitSegment s;
    if (!ReadInteger(r.Take("splitWpIndex"), s.splitWpIndex)) return false;
    if (!ReadInteger(r.Take("mergeWpIndex"), s.mergeWpIndex)) return false;
    if (!ReadBool(r.Take("autoSyncAtMerge"), s.autoSyncAtMerge)) return false;
    if (!ReadInteger(r.Take("mergeSyncId"), s.mergeSyncId)) return false;
    if (!r.Done()) return false;
    out = s;
    return true;
}

bool ReadSingleOpAssignment(const JsonValue* v, SingleOpAssignment& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    SingleOpAssignment a;
    if (!ReadInteger(r.Take("leaderWpIndex"), a.leaderWpIndex)) return false;
    if (!ReadInteger(r.Take("targetEntityId"), a.targetEntityId)) return false;
    if (!ReadInteger(r.Take("actionType"), a.actionType)) return false;
    if (!ReadSingleOpAssignMode(r.Take("mode"), a.mode)) return false;
    if (!ReadInteger(r.Take("assignedTrooperId"), a.assignedTrooperId)) return false;
    if (!r.Done()) return false;
    out = a;
    return true;
}

bool ReadSquadGroup(const JsonValue* v, SquadGroup& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    SquadGroup s;
    if (!ReadInteger(r.Take("squadId"), s.squadId)) return false;
    if (!ReadString(r.Take("name"), s.name)) return false;
    if (!ReadArrayOf(r.Take("memberIds"), s.memberIds,
                     [](const JsonValue* j, uint32_t& id) { return ReadInteger(j, id); })) {
        return false;
    }
    if (!ReadFormationType(r.Take("formation"), s.formation)) return false;
    if (!ReadFloat(r.Take("spacing"), s.spacing)) return false;
    if (!ReadBool(r.Take("active"), s.active)) return false;
    if (!ReadArrayOf(r.Take("splits"), s.splits, ReadSquadSplitSegment)) return false;
    if (!ReadArrayOf(r.Take("singleOps"), s.singleOps, ReadSingleOpAssignment)) return false;
    if (!r.Done()) return false;
    out = std::move(s);
    return true;
}

bool ReadStagedTrooperPlan(const JsonValue* v, StagedTrooperPlan& out) {
    if (!IsObject(v)) return false;
    ObjectReader r(*v);
    StagedTrooperPlan t;
    if (!ReadInteger(r.Take("trooperId"), t.trooperId)) return false;
    if (!ReadString(r.Take("trooperName"), t.trooperName)) return false;
    if (!ReadArrayOf(r.Take("waypoints"), t.waypoints, ReadVec3)) return false;
    if (!ReadArrayOf(r.Take("nativeActions"), t.nativeActions, ReadRawActionWP)) return false;
    if (!r.Done()) return false;
    out = std::move(t);
    return true;
}

bool ReadStagedPlan(const JsonValue& root, StagedPlan& out) {
    if (root.kind != JsonValue::Kind::Object) return false;
    ObjectReader r(root);
    StagedPlan plan;
    if (!ReadInteger(r.Take("formatVersion"), plan.formatVersion)) return false;
    if (plan.formatVersion != kPlanFormatVersion) return false;
    if (!ReadString(r.Take("slotId"), plan.slotId)) return false;
    if (!ReadString(r.Take("displayName"), plan.displayName)) return false;
    if (!ReadString(r.Take("mapKey"), plan.mapKey)) return false;
    if (!ReadString(r.Take("savedAtIso"), plan.savedAtIso)) return false;
    if (!ReadArrayOf(r.Take("troopers"), plan.troopers, ReadStagedTrooperPlan)) return false;
    if (!ReadArrayOf(r.Take("multiActions"), plan.multiActions, ReadWaypointActionQueue)) return false;
    if (!ReadArrayOf(r.Take("syncRules"), plan.syncRules, ReadSyncPointRule)) return false;
    if (!ReadArrayOf(r.Take("squads"), plan.squads, ReadSquadGroup)) return false;
    if (!r.Done()) return false; // Unknown fields are rejected.
    out = std::move(plan);
    return true;
}

// ============================================================================
// Path sanitization and file helpers
// ============================================================================

fs::path g_plansBaseDir;
std::string g_currentMapKey;
int g_activeQuickSlot = 0;

bool IsSafeComponentChar(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool IsReservedDeviceName(const std::string& name) {
    std::string upper;
    upper.reserve(name.size());
    for (const char c : name) {
        upper.push_back((c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c);
    }
    static constexpr const char* kReserved[] = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (const char* dev : kReserved) {
        if (upper == dev) return true;
    }
    return false;
}

// Percent-encodes every byte outside [A-Za-z0-9_-], so the result is always one safe path component.
std::string SanitizePathComponent(std::string_view raw) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(raw.size() + 8);
    for (const char ch : raw) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (IsSafeComponentChar(c)) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    if (out.empty()) return out;
    if (IsReservedDeviceName(out)) {
        const unsigned char first = static_cast<unsigned char>(out[0]);
        std::string guarded;
        guarded.reserve(out.size() + 2);
        guarded.push_back('%');
        guarded.push_back(kHex[first >> 4]);
        guarded.push_back(kHex[first & 0x0Fu]);
        guarded.append(out.begin() + 1, out.end());
        out.swap(guarded);
    }
    return out;
}

int HexDigitValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool PercentDecodeComponent(const std::string& encoded, std::string& out) {
    std::string decoded;
    decoded.reserve(encoded.size());
    for (size_t i = 0; i < encoded.size();) {
        if (encoded[i] == '%') {
            if (i + 2 >= encoded.size()) return false;
            const int hi = HexDigitValue(encoded[i + 1]);
            const int lo = HexDigitValue(encoded[i + 2]);
            if (hi < 0 || lo < 0) return false;
            decoded.push_back(static_cast<char>((hi << 4) | lo));
            i += 3;
        } else {
            decoded.push_back(encoded[i]);
            ++i;
        }
    }
    out.swap(decoded);
    return true;
}

fs::path GetCurrentMapDir() {
    if (g_plansBaseDir.empty() || g_currentMapKey.empty()) return {};
    const std::string component = SanitizePathComponent(g_currentMapKey);
    if (component.empty()) return {};
    return g_plansBaseDir / fs::path(component);
}

bool BuildSlotFilePath(const std::string& slotId, fs::path& outPath) {
    if (slotId.empty()) return false;
    const fs::path mapDir = GetCurrentMapDir();
    if (mapDir.empty()) return false;
    const std::string component = SanitizePathComponent(slotId);
    if (component.empty()) return false;
    outPath = mapDir / fs::path(component + ".json");
    return true;
}

std::string CurrentUtcIso8601() {
    const int64_t totalSeconds = static_cast<int64_t>(std::time(nullptr));
    const int64_t days = totalSeconds / 86400;
    const int64_t secOfDay = totalSeconds % 86400;
    // Civil date from days since 1970-01-01 (proleptic Gregorian calendar, UTC).
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const uint64_t doe = static_cast<uint64_t>(z - era * 146097);
    const uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t year = static_cast<int64_t>(yoe) + era * 400;
    const uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const uint64_t mp = (5 * doy + 2) / 153;
    const uint64_t day = doy - (153 * mp + 2) / 5 + 1;
    const uint64_t month = mp < 10 ? mp + 3 : mp - 9;
    year += (month <= 2) ? 1 : 0;
    const unsigned hour = static_cast<unsigned>(secOfDay / 3600);
    const unsigned minute = static_cast<unsigned>((secOfDay % 3600) / 60);
    const unsigned second = static_cast<unsigned>(secOfDay % 60);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02uT%02u:%02u:%02uZ", static_cast<long long>(year),
                  static_cast<unsigned>(month), static_cast<unsigned>(day), hour, minute, second);
    return std::string(buf);
}

bool ReadWholeFile(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    std::string data;
    char buf[8192];
    while (in) {
        in.read(buf, static_cast<std::streamsize>(sizeof(buf)));
        const std::streamsize got = in.gcount();
        if (got > 0) data.append(buf, static_cast<size_t>(got));
    }
    if (in.bad()) return false;
    out.swap(data);
    return true;
}

bool WriteWholeFile(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    if (!out.good()) return false;
    out.close();
    return out.good();
}

bool AllParticipantsIn(const SyncPointRule& rule, const std::unordered_set<uint32_t>& trooperIds) {
    for (const auto& p : rule.participants) {
        if (trooperIds.find(p.trooperId) == trooperIds.end()) return false;
    }
    return true;
}

bool AllMembersIn(const SquadGroup& squad, const std::unordered_set<uint32_t>& trooperIds) {
    for (const uint32_t id : squad.memberIds) {
        if (trooperIds.find(id) == trooperIds.end()) return false;
    }
    return true;
}

} // namespace

// ============================================================================
// Public API
// ============================================================================

std::string SerializePlan(const StagedPlan& plan) {
    std::string out;
    out.reserve(1024);
    JsonWriter writer(out);
    WriteStagedPlan(writer, plan);
    out.push_back('\n');
    return out;
}

bool DeserializePlan(const std::string& text, StagedPlan& outPlan) {
    try {
        JsonParser parser(text);
        JsonValue root;
        if (!parser.Parse(root)) return false;
        StagedPlan parsed;
        if (!ReadStagedPlan(root, parsed)) return false;
        outPlan = std::move(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

void Init(const std::wstring& plansBaseDir) {
    g_plansBaseDir = fs::path(plansBaseDir);
    g_currentMapKey.clear();
    g_activeQuickSlot = 0;
}

void OnMapLoaded(const std::string& mapKey) { g_currentMapKey = mapKey; }

bool SavePlanToSlot(const std::string& slotId, const std::string& displayName, const StagedPlan& plan) {
    try {
        fs::path filePath;
        if (!BuildSlotFilePath(slotId, filePath)) return false;
        StagedPlan toSave = plan;
        toSave.formatVersion = kPlanFormatVersion;
        toSave.slotId = slotId;
        toSave.displayName = displayName;
        toSave.mapKey = g_currentMapKey;
        if (toSave.savedAtIso.empty()) toSave.savedAtIso = CurrentUtcIso8601();
        const std::string json = SerializePlan(toSave);
        if (json.empty()) return false;
        const fs::path dir = filePath.parent_path();
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (ec) return false;
        if (!fs::is_directory(dir, ec) || ec) return false;
        return WriteWholeFile(filePath, json);
    } catch (...) {
        return false;
    }
}

bool LoadPlanFromSlot(const std::string& slotId, StagedPlan& outPlan) {
    try {
        fs::path filePath;
        if (!BuildSlotFilePath(slotId, filePath)) return false;
        std::error_code ec;
        if (!fs::is_regular_file(filePath, ec) || ec) return false;
        std::string text;
        if (!ReadWholeFile(filePath, text)) return false;
        StagedPlan loaded;
        if (!DeserializePlan(text, loaded)) return false;
        outPlan = std::move(loaded);
        return true;
    } catch (...) {
        return false;
    }
}

bool DeleteSlot(const std::string& slotId) {
    try {
        fs::path filePath;
        if (!BuildSlotFilePath(slotId, filePath)) return false;
        std::error_code ec;
        if (!fs::is_regular_file(filePath, ec) || ec) return false;
        const bool removed = fs::remove(filePath, ec);
        return !ec && removed;
    } catch (...) {
        return false;
    }
}

std::vector<SlotSummary> ListSlotsForCurrentMap() {
    std::vector<SlotSummary> result;
    try {
        const fs::path mapDir = GetCurrentMapDir();
        if (mapDir.empty()) return result;
        std::error_code ec;
        if (!fs::is_directory(mapDir, ec) || ec) return result;
        fs::directory_iterator it(mapDir, fs::directory_options::skip_permission_denied, ec);
        if (ec) return result;
        const fs::directory_iterator end;
        for (; it != end; it.increment(ec)) {
            if (ec) break;
            std::error_code fileEc;
            if (!it->is_regular_file(fileEc) || fileEc) continue;
            const fs::path filePath = it->path();
            if (filePath.extension() != ".json") continue;
            std::string text;
            if (!ReadWholeFile(filePath, text)) continue;
            StagedPlan plan;
            if (!DeserializePlan(text, plan)) continue;
            SlotSummary summary;
            if (!plan.slotId.empty()) {
                summary.slotId = plan.slotId;
            } else {
                std::string decoded;
                const std::string stem = filePath.stem().string();
                summary.slotId = (PercentDecodeComponent(stem, decoded) && !decoded.empty()) ? decoded : stem;
            }
            summary.displayName = plan.displayName;
            summary.savedAtIso = plan.savedAtIso;
            summary.trooperCount = plan.troopers.size();
            if (!plan.multiActions.empty()) {
                summary.multiActionCount = plan.multiActions.size();
            } else {
                size_t nativeActionCount = 0;
                for (const auto& tp : plan.troopers) {
                    for (const auto& a : tp.nativeActions) {
                        if (a.type > 0 && a.type != 4 && a.type != 5 && a.type != 6 &&
                            a.type != 19 && a.type != 50 && a.type != 51 && (a.flags & 0x1u) == 0) {
                            ++nativeActionCount;
                        }
                    }
                }
                summary.multiActionCount = nativeActionCount;
            }
            summary.syncRuleCount = plan.syncRules.size();
            summary.squadCount = plan.squads.size();
            result.push_back(std::move(summary));
        }
    } catch (...) {
        return result;
    }

    auto quickSlotRank = [](const std::string& id) -> int {
        if (id.size() == 7 && id.compare(0, 6, "quick_") == 0 && id[6] >= '1' && id[6] <= '5') {
            return static_cast<int>(id[6] - '0');
        }
        return 0;
    };
    std::sort(result.begin(), result.end(), [&](const SlotSummary& a, const SlotSummary& b) {
        const int rankA = quickSlotRank(a.slotId);
        const int rankB = quickSlotRank(b.slotId);
        if (rankA != rankB) {
            if (rankA == 0) return false;
            if (rankB == 0) return true;
            return rankA < rankB;
        }
        return a.slotId < b.slotId;
    });
    return result;
}

bool CaptureAndSaveCurrentPlan(const std::string& slotId, const std::string& displayName,
                               const std::vector<TrooperSnapshot>& troopers,
                               const std::vector<WaypointActionQueue>& queues,
                               const std::vector<SyncPointRule>& syncRules,
                               const std::vector<SquadGroup>& squads) {
    try {
        StagedPlan plan;
        plan.formatVersion = kPlanFormatVersion;
        plan.slotId = slotId;
        plan.displayName = displayName;
        plan.mapKey = g_currentMapKey;
        plan.savedAtIso = CurrentUtcIso8601();

        std::unordered_set<uint32_t> localIds;
        for (const auto& trooper : troopers) {
            if (!trooper.localControlled) continue;
            StagedTrooperPlan tp;
            tp.trooperId = trooper.entityId;
            tp.trooperName = trooper.name;
            tp.waypoints = trooper.pathPoints;
            tp.nativeActions = trooper.actions;
            plan.troopers.push_back(std::move(tp));
            localIds.insert(trooper.entityId);
        }
        for (const auto& queue : queues) {
            if (localIds.find(queue.trooperId) != localIds.end()) plan.multiActions.push_back(queue);
        }
        for (const auto& rule : syncRules) {
            if (AllParticipantsIn(rule, localIds)) plan.syncRules.push_back(rule);
        }
        for (const auto& squad : squads) {
            if (AllMembersIn(squad, localIds)) plan.squads.push_back(squad);
        }
        return SavePlanToSlot(slotId, displayName, plan);
    } catch (...) {
        return false;
    }
}

bool LoadAndPreparePlan(const std::string& slotId, uint32_t filterOnlyTrooperId,
                        StagedPlan& outFilteredPlan) {
    try {
        StagedPlan loaded;
        if (!LoadPlanFromSlot(slotId, loaded)) return false;
        if (filterOnlyTrooperId != 0) {
            std::unordered_set<uint32_t> retainedIds;
            std::vector<StagedTrooperPlan> keptTroopers;
            for (auto& trooper : loaded.troopers) {
                if (trooper.trooperId == filterOnlyTrooperId) {
                    retainedIds.insert(trooper.trooperId);
                    keptTroopers.push_back(std::move(trooper));
                }
            }
            loaded.troopers = std::move(keptTroopers);

            std::vector<WaypointActionQueue> keptQueues;
            for (auto& queue : loaded.multiActions) {
                if (retainedIds.find(queue.trooperId) != retainedIds.end()) keptQueues.push_back(std::move(queue));
            }
            loaded.multiActions = std::move(keptQueues);

            std::vector<SyncPointRule> keptRules;
            for (auto& rule : loaded.syncRules) {
                if (AllParticipantsIn(rule, retainedIds)) keptRules.push_back(std::move(rule));
            }
            loaded.syncRules = std::move(keptRules);

            std::vector<SquadGroup> keptSquads;
            for (auto& squad : loaded.squads) {
                if (AllMembersIn(squad, retainedIds)) keptSquads.push_back(std::move(squad));
            }
            loaded.squads = std::move(keptSquads);
        }
        outFilteredPlan = std::move(loaded);
        return true;
    } catch (...) {
        return false;
    }
}

int GetActiveQuickSlot() { return g_activeQuickSlot; }

void SetActiveQuickSlot(int slotIndex) {
    if (slotIndex < 0) slotIndex = 0;
    if (slotIndex >= kQuickSlotCount) slotIndex = kQuickSlotCount - 1;
    g_activeQuickSlot = slotIndex;
}

} // namespace tps::plan_staging
