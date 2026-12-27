#include "features/sync_points.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

namespace tps::sync_points {

namespace {

constexpr int32_t kMinDelayMs = 0;
constexpr int32_t kMaxDelayMs = 10000;
constexpr char kMagic[] = "TPS-SYNC-1";
constexpr size_t kRuleHeaderTokens = 7;
constexpr size_t kParticipantTokens = 7;
constexpr char kHexLower[] = "0123456789abcdef";
constexpr char kHexUpper[] = "0123456789ABCDEF";

std::vector<SyncPointRule> g_rules;
uint32_t g_nextSyncId = 1;

int32_t ClampDelay(int32_t delayMs) {
    return std::max(kMinDelayMs, std::min(kMaxDelayMs, delayMs));
}

float Dist2D(const Vec3& a, const Vec3& b) {
    // Door Kickers 2 ground plane is X-Z (Y is vertical elevation).
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

SyncPointRule* FindMutableRule(uint32_t syncId) {
    for (auto& rule : g_rules) {
        if (rule.syncId == syncId) return &rule;
    }
    return nullptr;
}

uint32_t FloatToBits(float value) {
    static_assert(sizeof(float) == sizeof(uint32_t), "float must be 32-bit");
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

float BitsToFloat(uint32_t bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void AppendDecimal(std::string& out, uint64_t value) {
    char digits[24];
    size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + static_cast<char>(value % 10));
        value /= 10;
    } while (value != 0);
    while (count > 0) out.push_back(digits[--count]);
}

void AppendTokenUint(std::string& out, uint64_t value) {
    out.push_back('|');
    AppendDecimal(out, value);
}

void AppendTokenInt(std::string& out, int64_t value) {
    out.push_back('|');
    uint64_t magnitude = 0;
    if (value < 0) {
        out.push_back('-');
        magnitude = static_cast<uint64_t>(-(value + 1)) + 1;
    } else {
        magnitude = static_cast<uint64_t>(value);
    }
    AppendDecimal(out, magnitude);
}

void AppendFixedHex8(std::string& out, uint32_t value) {
    out.push_back('|');
    for (int shift = 28; shift >= 0; shift -= 4) {
        out.push_back(kHexLower[(value >> static_cast<unsigned>(shift)) & 0xFu]);
    }
}

void AppendEscapedLabel(std::string& out, const std::string& label) {
    out.push_back('|');
    for (char raw : label) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c >= 0x21u && c <= 0x7Eu && c != '%' && c != '|') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHexUpper[(c >> 4u) & 0x0Fu]);
            out.push_back(kHexUpper[c & 0x0Fu]);
        }
    }
}

void AppendChecksum(std::string& out, uint32_t checksum) {
    out.push_back('|');
    for (int shift = 28; shift >= 0; shift -= 4) {
        out.push_back(kHexLower[(checksum >> static_cast<unsigned>(shift)) & 0xFu]);
    }
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool ParseHex32(std::string_view token, uint32_t& out) {
    if (token.size() != 8) return false;
    uint32_t value = 0;
    for (char c : token) {
        const int digit = HexDigit(c);
        if (digit < 0) return false;
        value = (value << 4) | static_cast<uint32_t>(digit);
    }
    out = value;
    return true;
}

uint32_t Fnv1a32(std::string_view data) {
    uint32_t hash = 2166136261u;
    for (char raw : data) {
        const unsigned char c = static_cast<unsigned char>(raw);
        hash ^= static_cast<uint32_t>(c);
        hash *= 16777619u;
    }
    return hash;
}

bool ParseUint32(std::string_view token, uint32_t& out) {
    if (token.empty()) return false;
    const uint64_t limit = std::numeric_limits<uint32_t>::max();
    uint64_t value = 0;
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

bool ParseInt32(std::string_view token, int32_t& out) {
    if (token.empty()) return false;
    bool negative = false;
    size_t index = 0;
    if (token[0] == '-') {
        negative = true;
        index = 1;
        if (index == token.size()) return false;
    }
    const uint64_t limit = negative ? 2147483648ull : 2147483647ull;
    uint64_t value = 0;
    for (; index < token.size(); ++index) {
        const char c = token[index];
        if (c < '0' || c > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    if (negative) {
        if (value == 2147483648ull) {
            out = std::numeric_limits<int32_t>::min();
        } else {
            out = -static_cast<int32_t>(value);
        }
    } else {
        out = static_cast<int32_t>(value);
    }
    return true;
}

bool ParseBool(std::string_view token, bool& out) {
    if (token == "0") {
        out = false;
        return true;
    }
    if (token == "1") {
        out = true;
        return true;
    }
    return false;
}

bool ParseMode(std::string_view token, SyncPointMode& out) {
    if (token == "0") {
        out = SyncPointMode::WaitForTarget;
        return true;
    }
    if (token == "1") {
        out = SyncPointMode::AllReachBarrier;
        return true;
    }
    return false;
}

bool DecodeLabel(std::string_view token, std::string& out) {
    out.clear();
    out.reserve(token.size());
    for (size_t index = 0; index < token.size();) {
        const unsigned char c = static_cast<unsigned char>(token[index]);
        if (c == '%') {
            if (index + 2 >= token.size()) return false;
            const int high = HexDigit(token[index + 1]);
            const int low = HexDigit(token[index + 2]);
            if (high < 0 || low < 0) return false;
            out.push_back(static_cast<char>((high << 4) | low));
            index += 3;
        } else {
            if (c < 0x21u || c > 0x7Eu || c == '|') return false;
            out.push_back(static_cast<char>(c));
            ++index;
        }
    }
    return true;
}

std::vector<std::string_view> SplitTokens(std::string_view content) {
    std::vector<std::string_view> tokens;
    size_t start = 0;
    while (true) {
        const size_t separator = content.find('|', start);
        if (separator == std::string_view::npos) {
            tokens.push_back(content.substr(start));
            break;
        }
        tokens.push_back(content.substr(start, separator - start));
        start = separator + 1;
    }
    return tokens;
}

bool ParseAllRules(std::string_view payload, std::vector<SyncPointRule>& out) {
    if (payload.empty()) return false;
    const size_t checksumSeparator = payload.rfind('|');
    if (checksumSeparator == std::string_view::npos) return false;

    const std::string_view content = payload.substr(0, checksumSeparator);
    uint32_t expectedChecksum = 0;
    if (!ParseHex32(payload.substr(checksumSeparator + 1), expectedChecksum)) return false;
    if (Fnv1a32(content) != expectedChecksum) return false;

    const std::vector<std::string_view> tokens = SplitTokens(content);
    if (tokens.size() < 2 || tokens[0] != kMagic) return false;

    size_t index = 1;
    uint32_t ruleCount = 0;
    if (!ParseUint32(tokens[index++], ruleCount)) return false;
    const size_t remainingTokens = tokens.size() - index;
    if (ruleCount > remainingTokens / kRuleHeaderTokens) return false;

    std::vector<SyncPointRule> parsed;
    parsed.reserve(ruleCount);
    for (uint32_t ruleIndex = 0; ruleIndex < ruleCount; ++ruleIndex) {
        if (tokens.size() - index < kRuleHeaderTokens) return false;
        SyncPointRule rule;
        if (!ParseUint32(tokens[index++], rule.syncId)) return false;
        if (!DecodeLabel(tokens[index++], rule.label)) return false;
        if (!ParseMode(tokens[index++], rule.mode)) return false;
        if (!ParseInt32(tokens[index++], rule.delayMs)) return false;
        if (!ParseInt32(tokens[index++], rule.satisfiedAtMs)) return false;
        if (!ParseBool(tokens[index++], rule.released)) return false;

        uint32_t participantCount = 0;
        if (!ParseUint32(tokens[index++], participantCount)) return false;
        if (participantCount > (tokens.size() - index) / kParticipantTokens) return false;
        rule.participants.reserve(participantCount);
        for (uint32_t participantIndex = 0; participantIndex < participantCount; ++participantIndex) {
            if (tokens.size() - index < kParticipantTokens) return false;
            SyncParticipant participant;
            if (!ParseUint32(tokens[index++], participant.trooperId)) return false;
            if (!ParseInt32(tokens[index++], participant.wpIndex)) return false;
            uint32_t bits = 0;
            if (!ParseHex32(tokens[index++], bits)) return false;
            participant.anchorPos.x = BitsToFloat(bits);
            if (!ParseHex32(tokens[index++], bits)) return false;
            participant.anchorPos.y = BitsToFloat(bits);
            if (!ParseHex32(tokens[index++], bits)) return false;
            participant.anchorPos.z = BitsToFloat(bits);
            if (!ParseBool(tokens[index++], participant.isTriggerOnly)) return false;
            if (!ParseBool(tokens[index++], participant.arrived)) return false;
            rule.participants.push_back(participant);
        }
        parsed.push_back(std::move(rule));
    }
    if (index != tokens.size()) return false;
    out = std::move(parsed);
    return true;
}

} // namespace

void Reset() {
    g_rules.clear();
    g_nextSyncId = 1;
}

uint32_t CreateWaitForTargetRule(const std::string& label,
                                 uint32_t waiterTrooperId, int32_t waiterWpIndex, const Vec3& waiterPos,
                                 uint32_t triggerTrooperId, int32_t triggerWpIndex, const Vec3& triggerPos,
                                 int32_t delayMs) {
    if (g_nextSyncId == 0) return 0;
    if (waiterTrooperId == triggerTrooperId && waiterWpIndex <= triggerWpIndex) return 0;

    SyncPointRule rule;
    rule.syncId = g_nextSyncId++;
    rule.label = label;
    rule.mode = SyncPointMode::WaitForTarget;
    rule.delayMs = ClampDelay(delayMs);
    rule.satisfiedAtMs = -1;
    rule.released = false;

    SyncParticipant waiter;
    waiter.trooperId = waiterTrooperId;
    waiter.wpIndex = waiterWpIndex;
    waiter.anchorPos = waiterPos;
    waiter.isTriggerOnly = false;
    waiter.arrived = false;

    SyncParticipant trigger;
    trigger.trooperId = triggerTrooperId;
    trigger.wpIndex = triggerWpIndex;
    trigger.anchorPos = triggerPos;
    trigger.isTriggerOnly = true;
    trigger.arrived = false;

    rule.participants.push_back(waiter);
    rule.participants.push_back(trigger);
    const uint32_t syncId = rule.syncId;
    g_rules.push_back(std::move(rule));
    return syncId;
}

uint32_t CreateAllReachBarrierRule(const std::string& label,
                                   const std::vector<SyncParticipant>& participants,
                                   int32_t delayMs) {
    if (participants.empty() || g_nextSyncId == 0) return 0;

    SyncPointRule rule;
    rule.syncId = g_nextSyncId++;
    rule.label = label;
    rule.mode = SyncPointMode::AllReachBarrier;
    rule.delayMs = ClampDelay(delayMs);
    rule.satisfiedAtMs = -1;
    rule.released = false;
    rule.participants = participants;
    for (auto& participant : rule.participants) {
        participant.isTriggerOnly = false;
        participant.arrived = false;
    }
    const uint32_t syncId = rule.syncId;
    g_rules.push_back(std::move(rule));
    return syncId;
}

bool DeleteRule(uint32_t syncId) {
    for (auto it = g_rules.begin(); it != g_rules.end(); ++it) {
        if (it->syncId == syncId) {
            g_rules.erase(it);
            return true;
        }
    }
    return false;
}

const SyncPointRule* FindRule(uint32_t syncId) {
    for (const auto& rule : g_rules) {
        if (rule.syncId == syncId) return &rule;
    }
    return nullptr;
}

std::vector<SyncPointRule> GetAllRules() {
    return g_rules;
}

void ReplaceAllRules(const std::vector<SyncPointRule>& rules) {
    g_rules = rules;
    uint32_t maxSyncId = 0;
    for (const auto& rule : g_rules) {
        if (rule.syncId > maxSyncId) maxSyncId = rule.syncId;
    }
    // A saturated ID space cannot issue another unique monotonic ID.
    g_nextSyncId = (maxSyncId == std::numeric_limits<uint32_t>::max()) ? 0 : maxSyncId + 1;
}

std::vector<uint32_t> EvaluateTick(int32_t gameTimeMs,
                                   const std::unordered_map<uint32_t, TrooperProgress>& trooperProgress,
                                   float arrivalRadiusM) {
    std::vector<uint32_t> releasedSyncIds;
    for (auto& rule : g_rules) {
        if (rule.released) continue;

        for (auto& participant : rule.participants) {
            if (participant.arrived) continue;
            const auto it = trooperProgress.find(participant.trooperId);
            if (it == trooperProgress.end()) continue;
            const TrooperProgress& progress = it->second;
            const bool passedNode = progress.currentWpIndex > participant.wpIndex;
            const bool atNode = progress.currentWpIndex == participant.wpIndex &&
                                Dist2D(progress.origin, participant.anchorPos) <= arrivalRadiusM;
            if (passedNode || atNode) {
                participant.arrived = true;
            }
        }

        bool satisfied = false;
        if (rule.mode == SyncPointMode::WaitForTarget) {
            satisfied = true;
            for (const auto& participant : rule.participants) {
                if (participant.isTriggerOnly && !participant.arrived) {
                    satisfied = false;
                    break;
                }
            }
        } else if (rule.mode == SyncPointMode::AllReachBarrier) {
            satisfied = true;
            for (const auto& participant : rule.participants) {
                if (!participant.arrived) {
                    satisfied = false;
                    break;
                }
            }
        }
        if (!satisfied) continue;

        if (rule.satisfiedAtMs < 0) rule.satisfiedAtMs = gameTimeMs;
        const int64_t elapsedMs =
            static_cast<int64_t>(gameTimeMs) - static_cast<int64_t>(rule.satisfiedAtMs);
        if (elapsedMs >= static_cast<int64_t>(rule.delayMs)) {
            rule.released = true;
            releasedSyncIds.push_back(rule.syncId);
        }
    }
    return releasedSyncIds;
}

bool ShouldTrooperWaitAt(uint32_t trooperId, int32_t currentWpIndex,
                         const Vec3& trooperOrigin, float arrivalRadiusM) {
    for (const auto& rule : g_rules) {
        if (rule.released) continue;
        for (const auto& participant : rule.participants) {
            if (participant.trooperId == trooperId && !participant.isTriggerOnly &&
                participant.wpIndex == currentWpIndex &&
                Dist2D(trooperOrigin, participant.anchorPos) <= arrivalRadiusM) {
                return true;
            }
        }
    }
    return false;
}

void MarkRuleReleased(uint32_t syncId) {
    if (auto* rule = FindMutableRule(syncId)) {
        rule->released = true;
    }
}

void GetRuleProgress(const SyncPointRule& rule, int& outArrived, int& outRequired) {
    outArrived = 0;
    outRequired = 0;
    if (rule.mode == SyncPointMode::WaitForTarget) {
        for (const auto& participant : rule.participants) {
            if (!participant.isTriggerOnly) continue;
            ++outRequired;
            if (participant.arrived) ++outArrived;
        }
    } else if (rule.mode == SyncPointMode::AllReachBarrier) {
        for (const auto& participant : rule.participants) {
            ++outRequired;
            if (participant.arrived) ++outArrived;
        }
    }
}

std::string EncodeAllRules() {
    std::string out;
    out.reserve(64 + g_rules.size() * 64);
    out += kMagic;
    AppendTokenUint(out, static_cast<uint64_t>(g_rules.size()));
    for (const auto& rule : g_rules) {
        AppendTokenUint(out, rule.syncId);
        AppendEscapedLabel(out, rule.label);
        AppendTokenInt(out, static_cast<int64_t>(static_cast<int>(rule.mode)));
        AppendTokenInt(out, rule.delayMs);
        AppendTokenInt(out, rule.satisfiedAtMs);
        AppendTokenUint(out, rule.released ? 1ull : 0ull);
        AppendTokenUint(out, static_cast<uint64_t>(rule.participants.size()));
        for (const auto& participant : rule.participants) {
            AppendTokenUint(out, participant.trooperId);
            AppendTokenInt(out, participant.wpIndex);
            AppendFixedHex8(out, FloatToBits(participant.anchorPos.x));
            AppendFixedHex8(out, FloatToBits(participant.anchorPos.y));
            AppendFixedHex8(out, FloatToBits(participant.anchorPos.z));
            AppendTokenUint(out, participant.isTriggerOnly ? 1ull : 0ull);
            AppendTokenUint(out, participant.arrived ? 1ull : 0ull);
        }
    }
    const uint32_t checksum = Fnv1a32(std::string_view(out));
    AppendChecksum(out, checksum);
    return out;
}

bool DecodeAllRules(const std::string& payload, std::vector<SyncPointRule>& outRules) {
    std::vector<SyncPointRule> parsed;
    if (!ParseAllRules(std::string_view(payload), parsed)) return false;
    outRules = std::move(parsed);
    return true;
}

} // namespace tps::sync_points
