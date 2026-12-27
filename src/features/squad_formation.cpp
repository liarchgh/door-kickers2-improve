#include "features/squad_formation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace tps::squad_formation {
namespace {

constexpr float kMinSpacing = 0.5f;
constexpr float kMaxSpacing = 4.0f;
constexpr float kDefaultSpacing = 1.25f;

struct SquadState {
    std::vector<SquadGroup> squads;
    uint32_t activeSquadId = 0;
    uint32_t nextSquadId = 1;
};

SquadState& GetState() {
    static SquadState state;
    return state;
}

bool IsValidFormation(FormationType formation) {
    switch (formation) {
        case FormationType::Column:
        case FormationType::DoubleColumn:
        case FormationType::Line:
        case FormationType::Wedge:
        case FormationType::Staggered:
            return true;
        default:
            return false;
    }
}

float NormalizeSpacing(float spacing) {
    if (std::isnan(spacing)) return kDefaultSpacing;
    if (spacing < kMinSpacing) return kMinSpacing;
    if (spacing > kMaxSpacing) return kMaxSpacing;
    return spacing;
}

SquadGroup* FindMutableIn(SquadState& state, uint32_t squadId) {
    for (auto& squad : state.squads) {
        if (squad.squadId == squadId) return &squad;
    }
    return nullptr;
}

uint32_t AllocateSquadId(SquadState& state) {
    uint32_t id = state.nextSquadId == 0 ? 1u : state.nextSquadId;
    state.nextSquadId = (id == std::numeric_limits<uint32_t>::max()) ? 0u : id + 1u;
    return id;
}

std::vector<uint32_t> CleanMemberIds(const std::vector<uint32_t>& memberIds) {
    std::vector<uint32_t> cleaned;
    cleaned.reserve(memberIds.size());
    for (uint32_t id : memberIds) {
        if (id == 0) continue;
        if (std::find(cleaned.begin(), cleaned.end(), id) == cleaned.end()) {
            cleaned.push_back(id);
        }
    }
    return cleaned;
}

void EraseMember(SquadGroup& squad, uint32_t trooperId) {
    squad.memberIds.erase(
        std::remove(squad.memberIds.begin(), squad.memberIds.end(), trooperId),
        squad.memberIds.end());
}

bool IsInsideSplit(const SquadGroup& squad, size_t wpIndex) {
    const int64_t index = static_cast<int64_t>(wpIndex);
    for (const auto& segment : squad.splits) {
        if (segment.splitWpIndex < 0) continue;
        if (index <= static_cast<int64_t>(segment.splitWpIndex)) continue;
        if (segment.mergeWpIndex >= 0 && index >= static_cast<int64_t>(segment.mergeWpIndex)) continue;
        return true;
    }
    return false;
}

std::string NormalizeEquipmentName(const std::string& name) {
    std::string normalized;
    normalized.reserve(name.size());
    for (unsigned char ch : name) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch >= 0x80) {
            normalized.push_back(static_cast<char>(ch));
        }
    }
    return normalized;
}

bool EquipmentMatchesAction(int32_t actionType, const std::string& equipment) {
    const auto containsAny = [&equipment](std::initializer_list<const char*> keywords) {
        for (const char* keyword : keywords) {
            if (equipment.find(keyword) != std::string::npos) return true;
        }
        return false;
    };
    switch (actionType) {
        case 23: // Throw grenade: flash, frag, smoke and generic grenade items
            return containsAny({"flash", "frag", "smoke", "grenade", "stun", "concussion"});
        case 24: // Plant explosives
            return containsAny({"explosive", "c4", "satchel", "demolition", "breachcharge",
                                "breachingcharge", "charge", "thermite"});
        case 26:
            return containsAny({"spycam", "camera"});
        case 27:
            return containsAny({"crowbar", "prybar", "wreckingbar"});
        case 29:
            return containsAny({"hammer", "sledge", "maul"});
        case 30:
            return containsAny({"lockpick", "picklock"});
        case 31:
            return containsAny({"lockpick", "picklock", "drill"});
        case 33:
            return containsAny({"defuse", "defuser", "eod", "toolkit", "multitool", "pliers"});
        case 34:
            return containsAny({"shotgun", "breacher"});
        case 35:
            return containsAny({"boltcutter"});
        case 37:
            return containsAny({"torch", "thermite", "thermic", "plasma"});
        case 38:
            return containsAny({"explosive", "c4", "charge", "torch", "thermite"});
        default:
            return false;
    }
}

uint32_t FloatToBits(float value) {
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "IEEE-754 float expected");
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

float BitsToFloat(uint32_t bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

char HexDigit(uint32_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    return kDigits[value & 0xFu];
}

std::string HexU32(uint32_t value) {
    std::string text(8, '0');
    for (int i = 7; i >= 0; --i) {
        text[static_cast<size_t>(i)] = HexDigit(value);
        value >>= 4;
    }
    return text;
}

int HexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool ParseHexU32(const std::string& text, uint32_t& out) {
    if (text.size() != 8) return false;
    uint32_t value = 0;
    for (char ch : text) {
        const int nibble = HexValue(ch);
        if (nibble < 0) return false;
        value = (value << 4) | static_cast<uint32_t>(nibble);
    }
    out = value;
    return true;
}

std::string HexEncodeName(const std::string& name) {
    std::string text;
    text.resize(name.size() * 2);
    for (size_t i = 0; i < name.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(name[i]);
        text[i * 2] = HexDigit(byte >> 4);
        text[i * 2 + 1] = HexDigit(byte);
    }
    return text;
}

bool HexDecodeName(const std::string& text, std::string& out) {
    if (text.size() % 2 != 0) return false;
    std::string decoded;
    decoded.resize(text.size() / 2);
    for (size_t i = 0; i < decoded.size(); ++i) {
        const int high = HexValue(text[i * 2]);
        const int low = HexValue(text[i * 2 + 1]);
        if (high < 0 || low < 0) return false;
        decoded[i] = static_cast<char>((high << 4) | low);
    }
    out = std::move(decoded);
    return true;
}

bool ParseU32(const std::string& text, uint32_t& out) {
    if (text.empty()) return false;
    uint64_t value = 0;
    for (char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + static_cast<uint64_t>(ch - '0');
        if (value > std::numeric_limits<uint32_t>::max()) return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

bool ParseI32(const std::string& text, int32_t& out) {
    if (text.empty()) return false;
    bool negative = false;
    size_t pos = 0;
    if (text[0] == '-') {
        negative = true;
        pos = 1;
        if (pos == text.size()) return false;
    }
    int64_t value = 0;
    for (; pos < text.size(); ++pos) {
        const char ch = text[pos];
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + static_cast<int64_t>(ch - '0');
        if (value > 2147483648LL) return false;
    }
    if (negative) {
        if (value > 2147483648LL) return false;
        out = static_cast<int32_t>(-value);
    } else {
        if (value > 2147483647LL) return false;
        out = static_cast<int32_t>(value);
    }
    return true;
}

bool ParseBoolToken(const std::string& text, bool& out) {
    if (text == "0") {
        out = false;
        return true;
    }
    if (text == "1") {
        out = true;
        return true;
    }
    return false;
}

std::vector<std::string> SplitBy(const std::string& text, char delimiter) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find(delimiter, start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

uint32_t Fnv1a(const std::string& text) {
    uint32_t hash = 2166136261u;
    for (unsigned char byte : text) {
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

} // namespace

void Reset() {
    SquadState& state = GetState();
    state.squads.clear();
    state.activeSquadId = 0;
    state.nextSquadId = 1;
}

uint32_t CreateSquad(const std::string& name, const std::vector<uint32_t>& memberIds,
                     FormationType formation, float spacing) {
    SquadState& state = GetState();
    const std::vector<uint32_t> cleaned = CleanMemberIds(memberIds);

    // A trooper can belong to only one squad; creating a new squad moves members out of older ones.
    for (auto& existing : state.squads) {
        for (uint32_t id : cleaned) EraseMember(existing, id);
    }

    SquadGroup squad;
    squad.squadId = AllocateSquadId(state);
    squad.name = name;
    squad.memberIds = cleaned;
    squad.formation = IsValidFormation(formation) ? formation : FormationType::Column;
    squad.spacing = NormalizeSpacing(spacing);
    squad.active = true;
    state.squads.push_back(std::move(squad));
    state.activeSquadId = state.squads.back().squadId;
    return state.activeSquadId;
}

bool ToggleMemberInActiveSquad(uint32_t trooperId) {
    if (trooperId == 0) return false;
    SquadState& state = GetState();
    SquadGroup* activeSquad = FindMutableIn(state, state.activeSquadId);
    if (!activeSquad) {
        const uint32_t nextId = state.nextSquadId == 0 ? 1u : state.nextSquadId;
        CreateSquad("Team " + std::to_string(nextId), {trooperId});
        return true;
    }

    if (std::find(activeSquad->memberIds.begin(), activeSquad->memberIds.end(), trooperId) !=
        activeSquad->memberIds.end()) {
        EraseMember(*activeSquad, trooperId);
        return true;
    }

    for (auto& other : state.squads) {
        if (other.squadId != activeSquad->squadId) EraseMember(other, trooperId);
    }
    activeSquad->memberIds.push_back(trooperId);
    return true;
}

bool SetActiveSquad(uint32_t squadId) {
    SquadState& state = GetState();
    if (!FindMutableIn(state, squadId)) return false;
    state.activeSquadId = squadId;
    return true;
}

uint32_t GetActiveSquadId() {
    return GetState().activeSquadId;
}

bool DeleteSquad(uint32_t squadId) {
    SquadState& state = GetState();
    const auto it = std::find_if(state.squads.begin(), state.squads.end(),
                                 [squadId](const SquadGroup& squad) { return squad.squadId == squadId; });
    if (it == state.squads.end()) return false;
    if (state.activeSquadId == squadId) state.activeSquadId = 0;
    state.squads.erase(it);
    return true;
}

bool SetSquadFormation(uint32_t squadId, FormationType formation, float spacing) {
    if (!IsValidFormation(formation)) return false;
    SquadGroup* squad = FindMutableIn(GetState(), squadId);
    if (!squad) return false;
    squad->formation = formation;
    squad->spacing = NormalizeSpacing(spacing);
    return true;
}

const SquadGroup* FindSquad(uint32_t squadId) {
    return FindMutableIn(GetState(), squadId);
}

const SquadGroup* FindSquadByMember(uint32_t trooperId) {
    if (trooperId == 0) return nullptr;
    const SquadState& state = GetState();
    for (const auto& squad : state.squads) {
        if (std::find(squad.memberIds.begin(), squad.memberIds.end(), trooperId) != squad.memberIds.end()) {
            return &squad;
        }
    }
    return nullptr;
}

std::vector<SquadGroup> GetAllSquads() {
    return GetState().squads;
}

void ReplaceAllSquads(const std::vector<SquadGroup>& squads) {
    SquadState& state = GetState();
    std::vector<SquadGroup> cleaned;
    cleaned.reserve(squads.size());
    std::unordered_set<uint32_t> seenMembers;
    uint32_t maxId = 0;

    for (const auto& input : squads) {
        SquadGroup squad = input;
        if (!IsValidFormation(squad.formation)) squad.formation = FormationType::Column;
        if (!std::isfinite(squad.spacing)) squad.spacing = kDefaultSpacing;
        for (auto& op : squad.singleOps) {
            if (op.mode != SingleOpAssignMode::AutoBest && op.mode != SingleOpAssignMode::Manual) {
                op.mode = SingleOpAssignMode::AutoBest;
            }
        }
        squad.memberIds = CleanMemberIds(squad.memberIds);
        squad.memberIds.erase(
            std::remove_if(squad.memberIds.begin(), squad.memberIds.end(),
                           [&seenMembers](uint32_t id) { return !seenMembers.insert(id).second; }),
            squad.memberIds.end());
        maxId = std::max(maxId, squad.squadId);
        cleaned.push_back(std::move(squad));
    }

    state.squads = std::move(cleaned);
    if (!FindMutableIn(state, state.activeSquadId)) {
        state.activeSquadId = state.squads.empty() ? 0 : state.squads.front().squadId;
    }
    if (maxId >= state.nextSquadId) {
        state.nextSquadId = (maxId == std::numeric_limits<uint32_t>::max()) ? 0u : maxId + 1u;
    }
}

bool MarkSplitPoint(uint32_t squadId, int32_t leaderWpIndex) {
    if (leaderWpIndex < 0) return false;
    SquadGroup* squad = FindMutableIn(GetState(), squadId);
    if (!squad) return false;
    for (const auto& segment : squad->splits) {
        if (segment.mergeWpIndex < 0) return false;
    }
    SquadSplitSegment segment;
    segment.splitWpIndex = leaderWpIndex;
    segment.mergeWpIndex = -1;
    segment.autoSyncAtMerge = true;
    squad->splits.push_back(segment);
    return true;
}

bool MarkMergePoint(uint32_t squadId, int32_t leaderWpIndex, bool autoSync, uint32_t mergeSyncId) {
    if (leaderWpIndex < 0) return false;
    SquadGroup* squad = FindMutableIn(GetState(), squadId);
    if (!squad) return false;
    for (auto it = squad->splits.rbegin(); it != squad->splits.rend(); ++it) {
        if (it->mergeWpIndex < 0 && leaderWpIndex > it->splitWpIndex) {
            it->mergeWpIndex = leaderWpIndex;
            it->autoSyncAtMerge = autoSync;
            it->mergeSyncId = mergeSyncId;
            return true;
        }
    }
    return false;
}

bool IsSingleOperatorAction(int32_t actionType) {
    switch (actionType) {
        case 20:
        case 21:
        case 22:
        case 23:
        case 24:
        case 26:
        case 27:
        case 28:
        case 29:
        case 30:
        case 31:
        case 32:
        case 33:
        case 34:
        case 35:
        case 36:
        case 37:
        case 38:
        case 39:
            return true;
        default:
            return false;
    }
}

uint32_t SelectBestOperatorForAction(const SquadGroup& squad,
                                     const std::vector<TrooperSnapshot>& troopers,
                                     int32_t actionType,
                                     const Vec3& interactionPos) {
    uint32_t bestId = 0;
    float bestScore = 0.0f;
    bool hasCandidate = false;
    for (size_t slot = 0; slot < squad.memberIds.size(); ++slot) {
        const uint32_t trooperId = squad.memberIds[slot];
        if (trooperId == 0) continue;
        const TrooperSnapshot* trooper = nullptr;
        for (const auto& snapshot : troopers) {
            if (snapshot.entityId == trooperId) {
                trooper = &snapshot;
                break;
            }
        }
        if (!trooper || !(trooper->health > 0.0f)) continue;

        const float dx = trooper->origin.x - interactionPos.x;
        const float dy = trooper->origin.y - interactionPos.y;
        const float dz = trooper->origin.z - interactionPos.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        float score = -distance * 5.0f + trooper->health * 0.2f;
        if (!std::isfinite(score)) continue;

        for (const auto& equipment : trooper->equipmentNames) {
            if (EquipmentMatchesAction(actionType, NormalizeEquipmentName(equipment))) {
                score += 100.0f;
                break;
            }
        }
        score -= static_cast<float>(slot) * 0.0001f;

        if (!hasCandidate || score > bestScore) {
            hasCandidate = true;
            bestScore = score;
            bestId = trooperId;
        }
    }
    return bestId;
}

bool SetSingleOpAssignment(uint32_t squadId, const SingleOpAssignment& assign) {
    SquadGroup* squad = FindMutableIn(GetState(), squadId);
    if (!squad) return false;
    SingleOpAssignment value = assign;
    if (value.mode != SingleOpAssignMode::AutoBest && value.mode != SingleOpAssignMode::Manual) {
        value.mode = SingleOpAssignMode::AutoBest;
    }
    for (auto& existing : squad->singleOps) {
        if (existing.leaderWpIndex == value.leaderWpIndex &&
            existing.actionType == value.actionType &&
            existing.targetEntityId == value.targetEntityId) {
            existing = value;
            return true;
        }
    }
    squad->singleOps.push_back(value);
    return true;
}

Vec2 ComputeFormationLocalOffset(FormationType formation, size_t memberSlotIndex,
                                 size_t totalMembers, float spacing) {
    (void)totalMembers;
    const float step = NormalizeSpacing(spacing);
    if (memberSlotIndex == 0) return Vec2{0.0f, 0.0f};
    const float slot = static_cast<float>(memberSlotIndex);
    const bool rightSide = (memberSlotIndex % 2) == 1;
    const float side = rightSide ? 1.0f : -1.0f;

    switch (formation) {
        case FormationType::DoubleColumn: {
            const float row = static_cast<float>(memberSlotIndex / 2);
            return Vec2{side * step * 0.5f, -row * step};
        }
        case FormationType::Line: {
            const float rank = static_cast<float>((memberSlotIndex + 1) / 2);
            return Vec2{side * rank * step, 0.0f};
        }
        case FormationType::Wedge: {
            const float rank = static_cast<float>((memberSlotIndex + 1) / 2);
            return Vec2{side * rank * step * 0.75f, -rank * step * 0.85f};
        }
        case FormationType::Staggered:
            return Vec2{side * step * 0.45f, -slot * step * 0.8f};
        case FormationType::Column:
        default:
            return Vec2{0.0f, -slot * step};
    }
}

namespace {

constexpr float kSmoothTangentWindow = 0.75f;
constexpr float kSpineStep = 0.35f;
constexpr float kOriginBlendStep = 0.30f;
constexpr float kRdpEpsilon = 0.08f;
constexpr float kMinPointSpacing = 0.12f;
constexpr float kFoldbackDotLimit = -0.05f;
constexpr float kDirectionContinuityDot = -0.10f;
constexpr float kBridgeResumeTangentDot = 0.5f;
constexpr float kBridgeHandleFactor = 0.22f;
constexpr float kBridgeSampleStep = 0.18f;
constexpr float kBridgeAnchorDot = 0.0f;
constexpr float kFinalDirectionFloor = -0.12f;
constexpr float kShortPathLength = 1e-4f;
constexpr float kOriginEntryTolerance = 0.15f;
constexpr float kColumnLosMaxDeviation = 0.20f;
constexpr int kMicroJitterSmoothPasses = 2;
constexpr int kScaleSmoothRadius = 2;
constexpr int kLosWindow = 6;
constexpr float kLosMaxSpan = 2.8f;
constexpr float kSignificantTurnCos = 0.9063078f;
constexpr float kClearProbeSpacing = 0.08f;

float DotXZ(const Vec2& a, const Vec2& b) {
    return a.x * b.x + a.y * b.y;
}

float LengthXZ(const Vec2& v) {
    return std::sqrt(DotXZ(v, v));
}

Vec2 GroundDelta(const Vec3& from, const Vec3& to) {
    return Vec2{to.x - from.x, to.z - from.z};
}

float DistanceXZ(const Vec3& a, const Vec3& b) {
    return LengthXZ(GroundDelta(a, b));
}

Vec2 NormalizeOr(const Vec2& v, const Vec2& fallback) {
    const float length = LengthXZ(v);
    if (!(length > 1e-6f) || !std::isfinite(length)) return fallback;
    return Vec2{v.x / length, v.y / length};
}

Vec3 LerpPoint(const Vec3& a, const Vec3& b, float t) {
    return Vec3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

float SmoothStep(float t) {
    const float x = std::clamp(t, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

float DistancePointToSegmentXZ(const Vec3& point, const Vec3& a, const Vec3& b) {
    const Vec2 ab = GroundDelta(a, b);
    const float lengthSq = DotXZ(ab, ab);
    if (!(lengthSq > 1e-12f)) return DistanceXZ(point, a);
    const Vec2 ap = GroundDelta(a, point);
    const float t = std::clamp(DotXZ(ap, ab) / lengthSq, 0.0f, 1.0f);
    return DistanceXZ(point, Vec3{a.x + ab.x * t, 0.0f, a.z + ab.y * t});
}

class ArcPath {
public:
    explicit ArcPath(const std::vector<Vec3>& points) : points_(points) {
        arc_.resize(points_.size(), 0.0f);
        for (size_t i = 1; i < points_.size(); ++i) {
            arc_[i] = arc_[i - 1] + DistanceXZ(points_[i - 1], points_[i]);
        }
    }

    const std::vector<Vec3>& Points() const { return points_; }
    size_t Size() const { return points_.size(); }
    float TotalLength() const { return arc_.empty() ? 0.0f : arc_.back(); }
    float ArcAt(size_t index) const { return arc_[index]; }

    Vec3 Sample(float distance) const {
        if (points_.empty()) return Vec3{};
        if (points_.size() == 1 || !(distance > 0.0f)) return points_.front();
        const float total = TotalLength();
        if (distance >= total) return points_.back();
        const auto upper = std::upper_bound(arc_.begin(), arc_.end(), distance);
        const size_t high = static_cast<size_t>(upper - arc_.begin());
        const size_t low = high - 1;
        const float segmentLength = arc_[high] - arc_[low];
        if (!(segmentLength > 1e-8f)) return points_[high];
        return LerpPoint(points_[low], points_[high], (distance - arc_[low]) / segmentLength);
    }

    Vec2 SmoothTangentAt(float distance) const {
        if (TotalLength() < kShortPathLength) return Vec2{0.0f, 1.0f};
        const float begin = std::max(0.0f, distance - kSmoothTangentWindow);
        const float end = std::min(TotalLength(), distance + kSmoothTangentWindow);
        const Vec3 a = Sample(begin);
        const Vec3 b = Sample(end);
        Vec2 direction = GroundDelta(a, b);
        if (LengthXZ(direction) > 1e-6f) return NormalizeOr(direction, Vec2{0.0f, 1.0f});
        const float probe = std::min(0.05f, TotalLength() * 0.25f);
        direction = GroundDelta(Sample(std::max(0.0f, distance - probe)),
                                Sample(std::min(TotalLength(), distance + probe)));
        return NormalizeOr(direction, Vec2{0.0f, 1.0f});
    }

private:
    std::vector<Vec3> points_;
    std::vector<float> arc_;
};

class RouteSafety {
public:
    RouteSafety(const ObstacleQueryFn& isClear, const ClosestClearFn& closestClear,
                const LineHitsFn& lineHits)
        : isClear_(&isClear), closestClear_(&closestClear), lineHits_(&lineHits) {}

    bool HasLineHits() const { return lineHits_ && *lineHits_; }

    bool IsPointClear(const Vec3& point) const {
        return !isClear_ || !*isClear_ || (*isClear_)(Vec2{point.x, point.z});
    }

    bool HitsLine(const Vec3& a, const Vec3& b) const {
        if (!HasLineHits()) return false;
        return (*lineHits_)(Vec2{a.x, a.z}, Vec2{b.x, b.z});
    }

    bool IsLeaderReachSafe(const Vec3& leader, const Vec3& candidate) const {
        if (!IsPointClear(candidate)) return false;
        if (HasLineHits() && (*lineHits_)(Vec2{leader.x, leader.z}, Vec2{candidate.x, candidate.z})) {
            return false;
        }
        return true;
    }

    bool IsSegmentSafe(const Vec3& a, const Vec3& b) const {
        const float length = DistanceXZ(a, b);
        if (!(length > 1e-6f)) return IsPointClear(b);
        if (HitsLine(a, b)) return false;
        if (isClear_ && *isClear_) {
            const int steps = std::max(1, static_cast<int>(std::ceil(length / kClearProbeSpacing)));
            for (int k = 1; k < steps; ++k) {
                const Vec3 probe = LerpPoint(a, b, static_cast<float>(k) / static_cast<float>(steps));
                if (!(*isClear_)(Vec2{probe.x, probe.z})) return false;
            }
        }
        return true;
    }

    bool TrySnap(const Vec3& requested, const Vec3* segmentStart, Vec3& out) const {
        if (!closestClear_ || !*closestClear_) return false;
        Vec2 snapped{};
        if (!(*closestClear_)(Vec2{requested.x, requested.z}, snapped)) return false;
        if (!std::isfinite(snapped.x) || !std::isfinite(snapped.y)) return false;
        const Vec3 candidate{snapped.x, requested.y, snapped.y};
        if (!IsPointClear(candidate)) return false;
        if (segmentStart && DistanceXZ(*segmentStart, candidate) > 1e-5f &&
            HitsLine(*segmentStart, candidate)) {
            return false;
        }
        out = candidate;
        return true;
    }

private:
    const ObstacleQueryFn* isClear_;
    const ClosestClearFn* closestClear_;
    const LineHitsFn* lineHits_;
};

Vec3 OffsetPoint(const Vec3& leader, const Vec2& tangent, const Vec2& offset, float scale) {
    // Ground plane is (X, Z): forward = tangent, right = (tangent.y, -tangent.x).
    const float rightX = tangent.y;
    const float rightZ = -tangent.x;
    const float lateral = offset.x * scale;
    const float forward = offset.y * scale;
    return Vec3{leader.x + rightX * lateral + tangent.x * forward, leader.y,
                leader.z + rightZ * lateral + tangent.y * forward};
}

std::vector<float> BuildWorkSpine(const ArcPath& path, const std::vector<float>& forcedArcs) {
    const float total = path.TotalLength();
    if (total < kShortPathLength) return {0.0f};

    std::vector<float> marks;
    marks.reserve(forcedArcs.size() + path.Size() + 2);
    marks.push_back(0.0f);
    marks.push_back(total);
    for (float arc : forcedArcs) {
        if (std::isfinite(arc)) marks.push_back(std::clamp(arc, 0.0f, total));
    }
    // Preserve significant turns using short chord directions, not per-point jitter deltas.
    for (size_t i = 1; i + 1 < path.Size(); ++i) {
        const float s = path.ArcAt(i);
        if (s < 1e-3f || total - s < 1e-3f) continue;
        const Vec3 before = path.Sample(std::max(0.0f, s - 0.5f));
        const Vec3 after = path.Sample(std::min(total, s + 0.5f));
        const Vec2 incoming = GroundDelta(before, path.Points()[i]);
        const Vec2 outgoing = GroundDelta(path.Points()[i], after);
        const float incomingLength = LengthXZ(incoming);
        const float outgoingLength = LengthXZ(outgoing);
        if (incomingLength < 0.05f || outgoingLength < 0.05f) continue;
        const float cosTurn = DotXZ(incoming, outgoing) / (incomingLength * outgoingLength);
        if (cosTurn < kSignificantTurnCos) marks.push_back(s);
    }
    std::sort(marks.begin(), marks.end());
    std::vector<float> uniqueMarks;
    uniqueMarks.reserve(marks.size());
    for (float mark : marks) {
        if (uniqueMarks.empty() || mark - uniqueMarks.back() > 1e-4f) uniqueMarks.push_back(mark);
    }

    std::vector<float> arcs;
    arcs.push_back(uniqueMarks.front());
    for (size_t i = 1; i < uniqueMarks.size(); ++i) {
        const float begin = uniqueMarks[i - 1];
        const float end = uniqueMarks[i];
        const float span = end - begin;
        if (!(span > 1e-5f)) continue;
        const int parts = std::max(1, static_cast<int>(std::ceil(span / kSpineStep - 1e-4f)));
        for (int step = 1; step <= parts; ++step) {
            const float value = begin + span * static_cast<float>(step) / static_cast<float>(parts);
            if (value - arcs.back() > 1e-5f) arcs.push_back(value);
        }
    }
    return arcs;
}

struct SpineTarget {
    float arc = 0.0f;
    Vec2 tangent{0.0f, 1.0f};
    Vec3 point{};
};

std::vector<SpineTarget> BuildOffsetTargets(const ArcPath& leader, const std::vector<float>& arcs,
                                            const Vec2& offset, const RouteSafety& safety) {
    const size_t count = arcs.size();
    std::vector<SpineTarget> targets(count);
    if (count == 0) return targets;
    std::vector<Vec3> leaderPoints(count);
    std::vector<Vec2> tangents(count);
    for (size_t i = 0; i < count; ++i) {
        leaderPoints[i] = leader.Sample(arcs[i]);
        tangents[i] = leader.SmoothTangentAt(arcs[i]);
        targets[i].arc = arcs[i];
        targets[i].tangent = tangents[i];
    }

    std::vector<float> rawScale(count, 0.0f);
    const float scaleCandidates[] = {1.0f, 0.75f, 0.5f, 0.25f, 0.0f};
    for (size_t i = 0; i < count; ++i) {
        for (float scale : scaleCandidates) {
            const Vec3 candidate = OffsetPoint(leaderPoints[i], tangents[i], offset, scale);
            if (safety.IsLeaderReachSafe(leaderPoints[i], candidate)) {
                rawScale[i] = scale;
                break;
            }
        }
    }

    std::vector<float> minFiltered(count, 0.0f);
    for (int i = 0; i < static_cast<int>(count); ++i) {
        float minimum = rawScale[static_cast<size_t>(i)];
        for (int j = std::max(0, i - kScaleSmoothRadius);
             j <= std::min(static_cast<int>(count) - 1, i + kScaleSmoothRadius); ++j) {
            minimum = std::min(minimum, rawScale[static_cast<size_t>(j)]);
        }
        minFiltered[static_cast<size_t>(i)] = minimum;
    }
    std::vector<float> smoothScale(count, 0.0f);
    for (int i = 0; i < static_cast<int>(count); ++i) {
        float sum = 0.0f;
        int samples = 0;
        for (int j = std::max(0, i - kScaleSmoothRadius);
             j <= std::min(static_cast<int>(count) - 1, i + kScaleSmoothRadius); ++j) {
            sum += minFiltered[static_cast<size_t>(j)];
            ++samples;
        }
        smoothScale[static_cast<size_t>(i)] = samples > 0 ? sum / static_cast<float>(samples) : 0.0f;
    }

    for (size_t i = 0; i < count; ++i) {
        const Vec3 requested = OffsetPoint(leaderPoints[i], tangents[i], offset, smoothScale[i]);
        if (safety.IsLeaderReachSafe(leaderPoints[i], requested)) {
            targets[i].point = requested;
            continue;
        }
        bool resolved = false;
        for (float scale : {0.5f, 0.25f}) {
            const Vec3 candidate = OffsetPoint(leaderPoints[i], tangents[i], offset, scale);
            if (safety.IsLeaderReachSafe(leaderPoints[i], candidate)) {
                targets[i].point = candidate;
                resolved = true;
                break;
            }
        }
        if (!resolved) {
            Vec3 snapped{};
            if (safety.TrySnap(requested, &leaderPoints[i], snapped)) {
                targets[i].point = snapped;
                resolved = true;
            }
        }
        if (!resolved) targets[i].point = leaderPoints[i];
    }
    return targets;
}

Vec3 ResolveSoftPoint(const Vec3& requested, const Vec3& previous, const RouteSafety& safety) {
    if (safety.IsPointClear(requested) && safety.IsSegmentSafe(previous, requested)) return requested;
    Vec3 snapped{};
    if (safety.TrySnap(requested, &previous, snapped)) return snapped;
    return previous;
}

void ApplyOriginBlend(std::vector<SpineTarget>& targets, const Vec3& origin,
                      const RouteSafety& safety) {
    if (targets.empty()) return;
    const float distance = DistanceXZ(origin, targets.front().point);
    const float blendDist = std::clamp(distance * 1.2f, 0.8f, 2.0f);
    Vec3 previous = origin;
    targets.front().point = origin;
    for (size_t i = 1; i < targets.size(); ++i) {
        if (targets[i].arc > blendDist + 1e-5f) continue;
        const float weight = SmoothStep(targets[i].arc / blendDist);
        const Vec3 requested = LerpPoint(origin, targets[i].point, weight);
        const Vec3 resolved = ResolveSoftPoint(requested, previous, safety);
        targets[i].point = resolved;
        previous = resolved;
    }
}

bool AppendBridge(std::vector<SpineTarget>& accepted, std::vector<Vec2>& arrivalDirs,
                  const SpineTarget& resume, const Vec2& startDir, const Vec2& endDir,
                  const RouteSafety& safety, Vec2& lastDir) {
    const Vec3 a = accepted.back().point;
    const Vec3 b = resume.point;
    const float length = DistanceXZ(a, b);
    if (!(length > 1e-5f)) return false;
    const Vec2 d1 = NormalizeOr(endDir, NormalizeOr(GroundDelta(a, b), Vec2{0.0f, 1.0f}));
    const Vec2 d0 = NormalizeOr(startDir, d1);
    const float handle = length * kBridgeHandleFactor;
    const Vec3 p1{a.x + d0.x * handle, a.y, a.z + d0.y * handle};
    const Vec3 p2{b.x - d1.x * handle, b.y, b.z - d1.y * handle};
    const int steps = std::max(2, static_cast<int>(std::ceil(length / kBridgeSampleStep)));

    std::vector<Vec3> samples;
    samples.reserve(static_cast<size_t>(steps));
    bool curveSafe = true;
    Vec3 previous = a;
    for (int k = 1; k < steps; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(steps);
        const float inverse = 1.0f - t;
        const float w0 = inverse * inverse * inverse;
        const float w1 = 3.0f * inverse * inverse * t;
        const float w2 = 3.0f * inverse * t * t;
        const float w3 = t * t * t;
        const Vec3 point{a.x * w0 + p1.x * w1 + p2.x * w2 + b.x * w3,
                         a.y * w0 + p1.y * w1 + p2.y * w2 + b.y * w3,
                         a.z * w0 + p1.z * w1 + p2.z * w2 + b.z * w3};
        if (!safety.IsPointClear(point) || !safety.IsSegmentSafe(previous, point)) {
            curveSafe = false;
            break;
        }
        samples.push_back(point);
        previous = point;
    }
    if (curveSafe && !safety.IsSegmentSafe(previous, b)) curveSafe = false;
    if (!curveSafe) {
        samples.clear();
        previous = a;
        for (int k = 1; k < steps; ++k) {
            const Vec3 point = LerpPoint(a, b, static_cast<float>(k) / static_cast<float>(steps));
            if (!safety.IsPointClear(point) || !safety.IsSegmentSafe(previous, point)) return false;
            samples.push_back(point);
            previous = point;
        }
        if (!safety.IsSegmentSafe(previous, b)) return false;
    }
    previous = a;
    for (const Vec3& point : samples) {
        const Vec2 segmentDirection = NormalizeOr(GroundDelta(previous, point), d1);
        accepted.push_back(SpineTarget{resume.arc, resume.tangent, point});
        arrivalDirs.push_back(segmentDirection);
        previous = point;
    }
    lastDir = NormalizeOr(GroundDelta(previous, b), d1);
    return true;
}

std::vector<SpineTarget> ClipBackwardCandidates(const std::vector<SpineTarget>& candidates,
                                                const RouteSafety& safety) {
    std::vector<SpineTarget> accepted;
    accepted.reserve(candidates.size());
    if (candidates.empty()) return accepted;
    std::vector<Vec2> arrivalDirs;
    arrivalDirs.reserve(candidates.size());
    accepted.push_back(candidates.front());
    arrivalDirs.push_back(NormalizeOr(candidates.front().tangent, Vec2{0.0f, 1.0f}));
    Vec2 previousDirection{0.0f, 0.0f};
    bool hasDirection = false;
    size_t i = 1;
    while (i < candidates.size()) {
        const SpineTarget& candidate = candidates[i];
        ++i;
        const Vec2 delta = GroundDelta(accepted.back().point, candidate.point);
        if (DotXZ(delta, candidate.tangent) < kFoldbackDotLimit) continue;
        if (LengthXZ(delta) < kMinPointSpacing) continue;
        const Vec2 direction = NormalizeOr(delta, Vec2{0.0f, 0.0f});
        if (!hasDirection || DotXZ(direction, previousDirection) >= kDirectionContinuityDot) {
            accepted.push_back(candidate);
            arrivalDirs.push_back(direction);
            previousDirection = direction;
            hasDirection = true;
            continue;
        }

        // A cusp may temporarily move sideways against the last accepted heading; bridge to forward progress.
        size_t resumeIndex = candidates.size();
        SpineTarget resume;
        for (size_t j = i; j < candidates.size(); ++j) {
            const SpineTarget& next = candidates[j];
            const Vec2 gap = GroundDelta(accepted.back().point, next.point);
            const float gapLength = LengthXZ(gap);
            if (gapLength < kMinPointSpacing) continue;
            if (DotXZ(gap, next.tangent) < kFoldbackDotLimit) continue;
            const Vec2 nextDirection = NormalizeOr(gap, Vec2{0.0f, 0.0f});
            const bool continues = DotXZ(nextDirection, previousDirection) >= kDirectionContinuityDot;
            const bool alignsTangent = DotXZ(nextDirection, next.tangent) >= kBridgeResumeTangentDot;
            if (continues || alignsTangent) {
                resumeIndex = j;
                resume = next;
                break;
            }
        }
        if (resumeIndex >= candidates.size()) break;
        size_t anchor = accepted.size();
        for (size_t back = accepted.size(); back-- > 0;) {
            const Vec2 chord = NormalizeOr(GroundDelta(accepted[back].point, resume.point),
                                           previousDirection);
            const Vec2 outgoing =
                back > 0 ? arrivalDirs[back] : NormalizeOr(accepted[back].tangent, previousDirection);
            if (DotXZ(chord, outgoing) >= kBridgeAnchorDot) {
                anchor = back;
                break;
            }
        }
        bool bridged = false;
        Vec2 bridgedDirection{};
        if (anchor < accepted.size()) {
            std::vector<SpineTarget> trialAccepted = accepted;
            std::vector<Vec2> trialDirs = arrivalDirs;
            trialAccepted.resize(anchor + 1);
            trialDirs.resize(anchor + 1);
            const Vec2 startDir = anchor > 0 ? trialDirs[anchor]
                                             : NormalizeOr(trialAccepted[anchor].tangent, previousDirection);
            if (AppendBridge(trialAccepted, trialDirs, resume, startDir, resume.tangent, safety,
                             bridgedDirection)) {
                trialAccepted.push_back(resume);
                trialDirs.push_back(bridgedDirection);
                accepted.swap(trialAccepted);
                arrivalDirs.swap(trialDirs);
                bridged = true;
            }
        }
        if (bridged) {
            previousDirection = bridgedDirection;
            hasDirection = true;
        } else {
            const Vec2 resumeDirection = NormalizeOr(GroundDelta(accepted.back().point, resume.point),
                                                     previousDirection);
            if (DotXZ(resumeDirection, previousDirection) < kDirectionContinuityDot) continue;
            accepted.push_back(resume);
            arrivalDirs.push_back(resumeDirection);
            previousDirection = resumeDirection;
            hasDirection = true;
        }
        i = resumeIndex + 1;
    }
    return accepted;
}

void MarkRdpSplits(const std::vector<Vec3>& points, size_t left, size_t right, float epsilon,
                   const RouteSafety& safety, std::vector<char>& keep) {
    if (right <= left + 1) return;
    size_t split = left + 1;
    float maxDistance = -1.0f;
    for (size_t i = left + 1; i < right; ++i) {
        const float distance = DistancePointToSegmentXZ(points[i], points[left], points[right]);
        if (distance > maxDistance) {
            maxDistance = distance;
            split = i;
        }
    }
    if (maxDistance > epsilon) {
        keep[split] = 1;
        MarkRdpSplits(points, left, split, epsilon, safety, keep);
        MarkRdpSplits(points, split, right, epsilon, safety, keep);
        return;
    }
    if (!safety.IsSegmentSafe(points[left], points[right])) {
        const size_t midSplit = (maxDistance > 1e-5f) ? split : (left + right) / 2;
        keep[midSplit] = 1;
        MarkRdpSplits(points, left, midSplit, epsilon, safety, keep);
        MarkRdpSplits(points, midSplit, right, epsilon, safety, keep);
    }
}

std::vector<Vec3> SimplifyRdpSafe(const std::vector<Vec3>& points, float epsilon,
                                  const RouteSafety& safety) {
    if (points.size() <= 2) return points;
    std::vector<char> keep(points.size(), 0);
    keep.front() = 1;
    keep.back() = 1;
    MarkRdpSplits(points, 0, points.size() - 1, epsilon, safety, keep);
    std::vector<Vec3> simplified;
    simplified.reserve(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        if (keep[i]) simplified.push_back(points[i]);
    }
    return simplified;
}

float DistanceToLeaderXZ(const Vec3& point, const ArcPath& leader) {
    if (leader.Size() == 0) return 0.0f;
    if (leader.Size() == 1) return DistanceXZ(point, leader.Points().front());
    float best = std::numeric_limits<float>::max();
    for (size_t i = 1; i < leader.Size(); ++i) {
        best = std::min(best, DistancePointToSegmentXZ(point, leader.Points()[i - 1],
                                                       leader.Points()[i]));
    }
    return best;
}

bool ChordWithinLeaderBound(const Vec3& a, const Vec3& b, const ArcPath& leader, float bound) {
    const float length = DistanceXZ(a, b);
    const int samples = std::max(1, static_cast<int>(std::ceil(length / 0.18f)));
    for (int k = 0; k <= samples; ++k) {
        const Vec3 point = LerpPoint(a, b, static_cast<float>(k) / static_cast<float>(samples));
        if (DistanceToLeaderXZ(point, leader) > bound + 1e-4f) return false;
    }
    return true;
}

std::vector<Vec3> LosStraighten(const std::vector<Vec3>& points, const ArcPath& leader,
                                float maxDeviation, const RouteSafety& safety) {
    if (!safety.HasLineHits() || points.size() < 3) return points;
    std::vector<Vec3> straightened;
    straightened.reserve(points.size());
    size_t i = 0;
    while (i < points.size()) {
        straightened.push_back(points[i]);
        if (i + 1 >= points.size()) break;
        size_t best = i + 1;
        const size_t limit = std::min(points.size() - 1, i + static_cast<size_t>(kLosWindow));
        for (size_t j = limit; j >= i + 2; --j) {
            if (DistanceXZ(points[i], points[j]) > kLosMaxSpan) continue;
            if (!safety.IsSegmentSafe(points[i], points[j])) continue;
            if (!ChordWithinLeaderBound(points[i], points[j], leader, maxDeviation)) continue;
            best = j;
            break;
        }
        i = best;
    }
    return straightened;
}

std::vector<Vec3> RefineUniformSafe(const std::vector<Vec3>& points, float step,
                                    const RouteSafety& safety) {
    std::vector<Vec3> refined;
    if (points.empty()) return refined;
    refined.reserve(points.size() * 2);
    refined.push_back(points.front());
    for (size_t i = 1; i < points.size(); ++i) {
        const Vec3& a = points[i - 1];
        const Vec3& b = points[i];
        const float length = DistanceXZ(a, b);
        if (!(length > 1e-6f)) {
            if (std::fabs(a.y - b.y) > 1e-5f) refined.push_back(b);
            continue;
        }
        const int parts = std::max(1, static_cast<int>(std::ceil(length / step - 1e-4f)));
        for (int k = 1; k < parts; ++k) {
            const Vec3 point = LerpPoint(a, b, static_cast<float>(k) / static_cast<float>(parts));
            if (safety.IsPointClear(point)) refined.push_back(point);
        }
        refined.push_back(b);
    }
    return refined;
}

bool FindSafeDetour(const Vec3& a, const Vec3& b, const RouteSafety& safety, float minLeg,
                    Vec3& out) {
    const float fractions[] = {0.5f, 0.4f, 0.6f, 0.3f, 0.7f};
    const float radii[] = {0.04f,  0.08f,  0.12f,  0.16f,  0.20f,  0.26f,  0.32f,
                           0.40f,  0.50f,  0.62f,  0.76f,  0.92f,  1.10f,  1.30f};
    constexpr float kTwoPi = 6.2831853f;
    bool found = false;
    float bestLength = std::numeric_limits<float>::max();
    Vec3 best{};
    for (float fraction : fractions) {
        const Vec3 base = LerpPoint(a, b, fraction);
        for (float radius : radii) {
            for (int direction = 0; direction < 16; ++direction) {
                const float angle = kTwoPi * static_cast<float>(direction) / 16.0f;
                const Vec3 candidate{base.x + std::cos(angle) * radius, base.y,
                                     base.z + std::sin(angle) * radius};
                if (!safety.IsPointClear(candidate)) continue;
                const float firstLeg = DistanceXZ(a, candidate);
                const float secondLeg = DistanceXZ(candidate, b);
                if (firstLeg < minLeg || secondLeg < minLeg) continue;
                const float totalLength = firstLeg + secondLeg;
                if (totalLength >= bestLength) continue;
                if (!safety.IsSegmentSafe(a, candidate) || !safety.IsSegmentSafe(candidate, b)) {
                    continue;
                }
                found = true;
                bestLength = totalLength;
                best = candidate;
            }
        }
    }
    if (found) out = best;
    return found;
}

std::vector<Vec3> EnsurePathSegmentsSafe(const std::vector<Vec3>& points,
                                         const RouteSafety& safety) {
    if (points.size() < 2) return points;
    std::vector<Vec3> result;
    result.reserve(points.size() + 4);
    result.push_back(points.front());
    for (size_t i = 1; i < points.size(); ++i) {
        const Vec3& a = points[i - 1];
        const Vec3& b = points[i];
        if (!(DistanceXZ(a, b) > 1e-6f) || safety.IsSegmentSafe(a, b)) {
            result.push_back(b);
            continue;
        }
        Vec3 detour{};
        bool found = false;
        if (safety.TrySnap(LerpPoint(a, b, 0.5f), nullptr, detour) &&
            DistanceXZ(a, detour) >= 0.08f && DistanceXZ(detour, b) >= 0.08f &&
            safety.IsSegmentSafe(a, detour) && safety.IsSegmentSafe(detour, b)) {
            found = true;
        } else {
            found = FindSafeDetour(a, b, safety, kMinPointSpacing, detour) ||
                    FindSafeDetour(a, b, safety, 0.04f, detour);
        }
        if (found) result.push_back(detour);
        result.push_back(b);
    }
    return result;
}

std::vector<Vec3> RemoveFinalFoldbacks(std::vector<Vec3> points, const RouteSafety& safety) {
    if (points.size() < 3) return points;
    bool changed = true;
    while (changed && points.size() >= 3) {
        changed = false;
        for (size_t i = 1; i + 1 < points.size(); ++i) {
            const Vec2 incoming = GroundDelta(points[i - 1], points[i]);
            const Vec2 outgoing = GroundDelta(points[i], points[i + 1]);
            const float incomingLength = LengthXZ(incoming);
            const float outgoingLength = LengthXZ(outgoing);
            if (incomingLength <= 1e-6f && i > 1) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
                break;
            }
            if (outgoingLength <= 1e-6f && i + 2 < points.size()) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i + 1));
                changed = true;
                break;
            }
            if (incomingLength <= 1e-6f || outgoingLength <= 1e-6f) continue;
            const float dot = DotXZ(incoming, outgoing) / (incomingLength * outgoingLength);
            if (dot >= kFinalDirectionFloor) continue;
            if (safety.IsSegmentSafe(points[i - 1], points[i + 1])) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
                break;
            }
            if (i > 1 && safety.IsSegmentSafe(points[i - 2], points[i])) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i - 1));
                changed = true;
                break;
            }
            if (i + 2 < points.size() && safety.IsSegmentSafe(points[i], points[i + 2])) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i + 1));
                changed = true;
                break;
            }
        }
    }
    return points;
}

std::vector<Vec3> FinishSmoothPath(std::vector<Vec3> points, const ArcPath& leader,
                                   float maxDeviation, const RouteSafety& safety) {
    points = EnsurePathSegmentsSafe(points, safety);
    if (points.size() >= 3) {
        std::vector<Vec3> current = std::move(points);
        for (int pass = 0; pass < kMicroJitterSmoothPasses; ++pass) {
            std::vector<Vec3> next = current;
            for (size_t i = 1; i + 1 < current.size(); ++i) {
                const Vec3& a = current[i - 1];
                const Vec3& b = current[i];
                const Vec3& c = current[i + 1];
                const Vec3 smoothed{(a.x + 2.0f * b.x + c.x) * 0.25f,
                                    (a.y + 2.0f * b.y + c.y) * 0.25f,
                                    (a.z + 2.0f * b.z + c.z) * 0.25f};
                if (safety.IsPointClear(smoothed)) next[i] = smoothed;
            }
            bool safe = true;
            for (size_t i = 1; i < next.size(); ++i) {
                if (!safety.IsSegmentSafe(next[i - 1], next[i])) {
                    safe = false;
                    break;
                }
            }
            if (!safe) break;
            current.swap(next);
        }
        points = std::move(current);
    }
    points = SimplifyRdpSafe(points, kRdpEpsilon, safety);
    points = LosStraighten(points, leader, maxDeviation, safety);
    points = RefineUniformSafe(points, kSpineStep, safety);
    points = EnsurePathSegmentsSafe(points, safety);
    return RemoveFinalFoldbacks(std::move(points), safety);
}

std::vector<Vec3> GenerateOffsetRoute(const ArcPath& leader, const std::vector<float>& arcs,
                                      const Vec2& offset, const Vec3* origin, float maxDeviation,
                                      const RouteSafety& safety) {
    if (arcs.empty()) return {};
    std::vector<SpineTarget> targets = BuildOffsetTargets(leader, arcs, offset, safety);
    if (origin) ApplyOriginBlend(targets, *origin, safety);
    const std::vector<SpineTarget> accepted = ClipBackwardCandidates(targets, safety);
    std::vector<Vec3> points;
    points.reserve(accepted.size());
    for (const SpineTarget& target : accepted) points.push_back(target.point);
    return FinishSmoothPath(std::move(points), leader, maxDeviation, safety);
}

std::vector<Vec3> BuildArcTrail(const ArcPath& leader, float fromArc, float toArc) {
    std::vector<Vec3> trail;
    if (leader.Size() == 0) return trail;
    if (!(toArc > fromArc + 1e-5f)) {
        trail.push_back(leader.Sample(fromArc));
        return trail;
    }
    trail.push_back(leader.Sample(fromArc));
    for (size_t i = 1; i < leader.Size(); ++i) {
        const float arc = leader.ArcAt(i);
        if (arc > fromArc + 1e-5f && arc < toArc - 1e-5f) trail.push_back(leader.Points()[i]);
    }
    trail.push_back(leader.Sample(toArc));
    return trail;
}

float FindColumnEntryArc(const ArcPath& leader, const Vec3& origin, float trailDist, float endArc,
                         const RouteSafety& safety) {
    const float total = leader.TotalLength();
    const float searchMax = std::min({total, trailDist + 2.5f, endArc});
    if (!(searchMax > 0.0f)) return 0.0f;

    std::vector<float> candidates;
    candidates.push_back(0.0f);
    candidates.push_back(searchMax);
    for (float arc = 0.1f; arc < searchMax; arc += 0.1f) candidates.push_back(arc);
    for (size_t i = 0; i < leader.Size(); ++i) {
        const float arc = leader.ArcAt(i);
        if (arc >= 0.0f && arc <= searchMax) candidates.push_back(arc);
    }
    for (size_t i = 1; i < leader.Size(); ++i) {
        const Vec3& a = leader.Points()[i - 1];
        const Vec3& b = leader.Points()[i];
        const float segmentLength = leader.ArcAt(i) - leader.ArcAt(i - 1);
        if (!(segmentLength > 1e-6f)) continue;
        const Vec2 ab = GroundDelta(a, b);
        const Vec2 ao = GroundDelta(a, origin);
        const float t = std::clamp(DotXZ(ao, ab) / (segmentLength * segmentLength), 0.0f, 1.0f);
        const float arc = leader.ArcAt(i - 1) + t * segmentLength;
        if (arc >= 0.0f && arc <= searchMax) candidates.push_back(arc);
    }
    std::sort(candidates.begin(), candidates.end());
    std::vector<float> uniqueCandidates;
    uniqueCandidates.reserve(candidates.size());
    for (float arc : candidates) {
        if (uniqueCandidates.empty() || arc - uniqueCandidates.back() > 1e-4f) {
            uniqueCandidates.push_back(arc);
        }
    }

    bool foundForward = false;
    bool foundAny = false;
    float bestForwardDistance = std::numeric_limits<float>::max();
    float bestAnyDistance = std::numeric_limits<float>::max();
    float bestForwardArc = 0.0f;
    float bestAnyArc = 0.0f;
    for (float arc : uniqueCandidates) {
        const Vec3 point = leader.Sample(arc);
        if (!safety.IsPointClear(point)) continue;
        const Vec2 delta = GroundDelta(origin, point);
        const float distance = LengthXZ(delta);
        if (safety.HasLineHits() && distance > 1e-4f && safety.HitsLine(origin, point)) continue;
        if (distance < bestAnyDistance - 1e-6f) {
            bestAnyDistance = distance;
            bestAnyArc = arc;
            foundAny = true;
        }
        const Vec2 tangent = leader.SmoothTangentAt(arc);
        if (DotXZ(delta, tangent) >= kFoldbackDotLimit && distance < bestForwardDistance - 1e-6f) {
            bestForwardDistance = distance;
            bestForwardArc = arc;
            foundForward = true;
        }
    }
    if (foundForward) return bestForwardArc;
    if (foundAny) return bestAnyArc;
    return 0.0f;
}

std::vector<Vec3> GenerateShortColumnApproach(const ArcPath& leader, const Vec3& origin,
                                              float trailDist, const RouteSafety& safety) {
    const Vec3 target = leader.Points().back();
    const float distance = DistanceXZ(origin, target);
    if (!(distance > trailDist + 1e-3f)) return {origin};
    const Vec2 direction = NormalizeOr(GroundDelta(origin, target), Vec2{0.0f, 1.0f});
    const float travel = distance - trailDist;
    const Vec3 stop{origin.x + direction.x * travel,
                    origin.y + (target.y - origin.y) * (travel / distance),
                    origin.z + direction.y * travel};
    const int parts = std::max(1, static_cast<int>(std::ceil(travel / kOriginBlendStep - 1e-4f)));
    std::vector<Vec3> route;
    route.push_back(origin);
    Vec3 previous = origin;
    for (int k = 1; k <= parts; ++k) {
        const Vec3 requested = LerpPoint(origin, stop, static_cast<float>(k) / static_cast<float>(parts));
        Vec3 resolved = ResolveSoftPoint(requested, previous, safety);
        if (DotXZ(GroundDelta(previous, resolved), direction) < -1e-3f) continue;
        if (DistanceXZ(previous, resolved) < 1e-5f) continue;
        route.push_back(resolved);
        previous = resolved;
    }
    return route;
}

std::vector<Vec3> GenerateColumnMember(const ArcPath& leader, const SquadGroup& squad, size_t slot,
                                       const Vec3* origin, const RouteSafety& safety) {
    const float trailDist = static_cast<float>(slot) * NormalizeSpacing(squad.spacing);
    const float total = leader.TotalLength();
    if (origin) {
        if (total <= trailDist + kShortPathLength) {
            return GenerateShortColumnApproach(leader, *origin, trailDist, safety);
        }
        const float endArc = total - trailDist;
        const float entryArc = FindColumnEntryArc(leader, *origin, trailDist, endArc, safety);
        const Vec3 entry = leader.Sample(entryArc);
        const float entryDistance = DistanceXZ(*origin, entry);
        std::vector<Vec3> route;
        if (entryDistance > kOriginEntryTolerance) {
            const int parts = std::max(
                1, static_cast<int>(std::ceil(entryDistance / kOriginBlendStep - 1e-4f)));
            Vec3 previous = *origin;
            route.push_back(previous);
            for (int k = 1; k <= parts; ++k) {
                const Vec3 requested =
                    LerpPoint(*origin, entry, static_cast<float>(k) / static_cast<float>(parts));
                const Vec3 resolved = ResolveSoftPoint(requested, previous, safety);
                if (DistanceXZ(previous, resolved) > 1e-5f || std::fabs(previous.y - resolved.y) > 1e-5f) {
                    route.push_back(resolved);
                    previous = resolved;
                }
            }
            const std::vector<Vec3> follow = BuildArcTrail(leader, entryArc, endArc);
            for (const Vec3& point : follow) {
                if (!route.empty() && DistanceXZ(route.back(), point) <= 1e-5f &&
                    std::fabs(route.back().y - point.y) <= 1e-5f) {
                    continue;
                }
                route.push_back(point);
            }
        } else {
            route = BuildArcTrail(leader, entryArc, endArc);
        }
        return FinishSmoothPath(std::move(route), leader, kColumnLosMaxDeviation, safety);
    }

    if (leader.Size() == 1) {
        const std::vector<SpineTarget> targets =
            BuildOffsetTargets(leader, {0.0f}, Vec2{0.0f, -trailDist}, safety);
        return {targets.front().point};
    }
    const float endArc = std::max(0.0f, total - trailDist);
    return FinishSmoothPath(BuildArcTrail(leader, 0.0f, endArc), leader, kColumnLosMaxDeviation,
                            safety);
}

bool HasSplitInterior(const SquadGroup& squad, size_t leaderCount) {
    for (size_t i = 0; i < leaderCount; ++i) {
        if (IsInsideSplit(squad, i)) return true;
    }
    return false;
}

std::vector<float> CollectSplitAnchorArcs(const SquadGroup& squad, const ArcPath& leader) {
    std::vector<float> arcs;
    for (const auto& segment : squad.splits) {
        if (segment.splitWpIndex >= 0 &&
            static_cast<size_t>(segment.splitWpIndex) < leader.Size()) {
            arcs.push_back(leader.ArcAt(static_cast<size_t>(segment.splitWpIndex)));
        }
        if (segment.mergeWpIndex >= 0 &&
            static_cast<size_t>(segment.mergeWpIndex) < leader.Size()) {
            arcs.push_back(leader.ArcAt(static_cast<size_t>(segment.mergeWpIndex)));
        }
    }
    return arcs;
}

std::vector<Vec3> GenerateSplitOffsetMember(const ArcPath& leader, const SquadGroup& squad,
                                            const Vec2& offset, const Vec3* origin,
                                            const std::vector<Vec3>* existingPath, float maxDeviation,
                                            const RouteSafety& safety) {
    auto findClosestIndexXZ = [](const std::vector<Vec3>& pts, const Vec3& target) -> size_t {
        size_t bestIdx = 0;
        float bestDistSq = std::numeric_limits<float>::max();
        for (size_t k = 0; k < pts.size(); ++k) {
            const float dx = pts[k].x - target.x;
            const float dz = pts[k].z - target.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 < bestDistSq) {
                bestDistSq = d2;
                bestIdx = k;
            }
        }
        return bestIdx;
    };

    std::vector<Vec3> points;
    const size_t count = leader.Size();
    size_t i = 0;
    while (i < count) {
        if (IsInsideSplit(squad, i)) {
            size_t splitEnd = i;
            while (splitEnd < count && IsInsideSplit(squad, splitEnd)) ++splitEnd;
            if (existingPath && !existingPath->empty()) {
                if (existingPath->size() <= count) {
                    for (size_t k = i; k < splitEnd; ++k) {
                        points.push_back(k < existingPath->size() ? (*existingPath)[k] : leader.Points()[k]);
                    }
                } else {
                    const size_t startAnchorIdx = (i > 0) ? (i - 1) : i;
                    const size_t endAnchorIdx = (splitEnd < count) ? splitEnd : (splitEnd - 1);
                    size_t exStart = findClosestIndexXZ(*existingPath, leader.Points()[startAnchorIdx]);
                    size_t exEnd = findClosestIndexXZ(*existingPath, leader.Points()[endAnchorIdx]);
                    if (exStart < exEnd && exEnd < existingPath->size()) {
                        const size_t from = (i > 0 && exStart + 1 <= exEnd) ? (exStart + 1) : exStart;
                        const size_t to = (splitEnd < count && exEnd > from) ? exEnd : (exEnd + 1);
                        for (size_t k = from; k < to && k < existingPath->size(); ++k) {
                            points.push_back((*existingPath)[k]);
                        }
                    } else {
                        for (size_t k = i; k < splitEnd; ++k) points.push_back(leader.Points()[k]);
                    }
                }
            } else {
                for (size_t k = i; k < splitEnd; ++k) points.push_back(leader.Points()[k]);
            }
            i = splitEnd;
            continue;
        }
        size_t end = i;
        while (end < count && !IsInsideSplit(squad, end)) ++end;
        std::vector<float> gapArcs;
        gapArcs.reserve(end - i);
        for (size_t k = i; k < end; ++k) gapArcs.push_back(leader.ArcAt(k));
        const Vec3* gapOrigin = (origin && i == 0) ? origin : nullptr;
        const std::vector<Vec3> gap =
            GenerateOffsetRoute(leader, gapArcs, offset, gapOrigin, maxDeviation, safety);
        points.insert(points.end(), gap.begin(), gap.end());
        i = end;
    }
    return points;
}

} // namespace

std::vector<MemberGeneratedPath> GenerateFormationPaths(
    const SquadGroup& squad,
    const std::vector<Vec3>& leaderPath,
    const ObstacleQueryFn& isClearFn,
    const ClosestClearFn& closestClearFn,
    const std::unordered_map<uint32_t, std::vector<Vec3>>* existingMemberPaths,
    const std::unordered_map<uint32_t, Vec3>* memberOrigins,
    const LineHitsFn& lineHitsFn) {
    std::vector<MemberGeneratedPath> generated;
    generated.reserve(squad.memberIds.size());
    if (squad.memberIds.empty()) return generated;

    const ArcPath leader(leaderPath);
    const RouteSafety safety(isClearFn, closestClearFn, lineHitsFn);
    const bool hasSplitInterior = HasSplitInterior(squad, leaderPath.size());
    const std::vector<float> workSpine =
        leaderPath.empty() ? std::vector<float>{}
                           : BuildWorkSpine(leader, CollectSplitAnchorArcs(squad, leader));

    for (size_t slot = 0; slot < squad.memberIds.size(); ++slot) {
        MemberGeneratedPath member;
        member.trooperId = squad.memberIds[slot];
        if (slot == 0) {
            member.points = leaderPath;
            generated.push_back(std::move(member));
            continue;
        }
        if (leaderPath.empty()) {
            generated.push_back(std::move(member));
            continue;
        }

        const Vec3* origin = nullptr;
        if (memberOrigins) {
            const auto found = memberOrigins->find(member.trooperId);
            if (found != memberOrigins->end()) origin = &found->second;
        }
        const std::vector<Vec3>* existingPath = nullptr;
        if (existingMemberPaths) {
            const auto existing = existingMemberPaths->find(member.trooperId);
            if (existing != existingMemberPaths->end()) existingPath = &existing->second;
        }

        if (squad.formation == FormationType::Column && !hasSplitInterior) {
            member.points = GenerateColumnMember(leader, squad, slot, origin, safety);
        } else {
            const Vec2 offset = ComputeFormationLocalOffset(squad.formation, slot,
                                                            squad.memberIds.size(), squad.spacing);
            const float maxDeviation = LengthXZ(offset) + 0.75f;
            if (hasSplitInterior) {
                member.points = GenerateSplitOffsetMember(leader, squad, offset, origin, existingPath,
                                                          maxDeviation, safety);
            } else {
                member.points =
                    GenerateOffsetRoute(leader, workSpine, offset, origin, maxDeviation, safety);
            }
        }
        generated.push_back(std::move(member));
    }
    return generated;
}

std::string EncodeAllSquads() {
    const SquadState& state = GetState();
    std::string body;
    body.reserve(64 + state.squads.size() * 96);
    body += "SQF1|";
    body += std::to_string(state.squads.size());
    for (const auto& squad : state.squads) {
        body += "|S|";
        body += std::to_string(squad.squadId);
        body += '|';
        body += HexEncodeName(squad.name);
        body += '|';
        body += std::to_string(static_cast<int>(squad.formation));
        body += '|';
        body += HexU32(FloatToBits(squad.spacing));
        body += '|';
        body += squad.active ? '1' : '0';
        body += '|';
        body += std::to_string(squad.memberIds.size());
        for (uint32_t id : squad.memberIds) {
            body += '|';
            body += std::to_string(id);
        }
        body += '|';
        body += std::to_string(squad.splits.size());
        for (const auto& segment : squad.splits) {
            body += '|';
            body += std::to_string(segment.splitWpIndex);
            body += ',';
            body += std::to_string(segment.mergeWpIndex);
            body += ',';
            body += segment.autoSyncAtMerge ? '1' : '0';
            body += ',';
            body += std::to_string(segment.mergeSyncId);
        }
        body += '|';
        body += std::to_string(squad.singleOps.size());
        for (const auto& op : squad.singleOps) {
            body += '|';
            body += std::to_string(op.leaderWpIndex);
            body += ',';
            body += std::to_string(op.targetEntityId);
            body += ',';
            body += std::to_string(op.actionType);
            body += ',';
            body += std::to_string(static_cast<int>(op.mode));
            body += ',';
            body += std::to_string(op.assignedTrooperId);
        }
    }
    return body + '|' + HexU32(Fnv1a(body));
}

bool DecodeAllSquads(const std::string& payload, std::vector<SquadGroup>& outSquads) {
    const size_t lastPipe = payload.rfind('|');
    if (lastPipe == std::string::npos) return false;
    std::string body = payload.substr(0, lastPipe);
    uint32_t checksum = 0;
    if (!ParseHexU32(payload.substr(lastPipe + 1), checksum)) return false;
    if (checksum != Fnv1a(body)) return false;

    const std::vector<std::string> tokens = SplitBy(body, '|');
    if (tokens.size() < 2 || tokens[0] != "SQF1") return false;
    uint32_t squadCount = 0;
    if (!ParseU32(tokens[1], squadCount)) return false;
    size_t pos = 2;
    if (static_cast<size_t>(squadCount) > tokens.size() - pos) return false;

    std::vector<SquadGroup> decoded;
    decoded.reserve(squadCount);
    std::unordered_set<uint32_t> seenMembers;
    for (uint32_t s = 0; s < squadCount; ++s) {
        if (pos >= tokens.size() || tokens[pos++] != "S") return false;
        SquadGroup squad;

        if (pos >= tokens.size() || !ParseU32(tokens[pos++], squad.squadId)) return false;
        if (pos >= tokens.size() || !HexDecodeName(tokens[pos++], squad.name)) return false;

        int32_t formationValue = -1;
        if (pos >= tokens.size() || !ParseI32(tokens[pos++], formationValue)) return false;
        if (formationValue < 0 || formationValue > static_cast<int32_t>(FormationType::Staggered)) {
            return false;
        }
        squad.formation = static_cast<FormationType>(formationValue);

        uint32_t spacingBits = 0;
        if (pos >= tokens.size() || !ParseHexU32(tokens[pos++], spacingBits)) return false;
        squad.spacing = BitsToFloat(spacingBits);
        if (!std::isfinite(squad.spacing)) return false;

        if (pos >= tokens.size() || !ParseBoolToken(tokens[pos++], squad.active)) return false;

        uint32_t memberCount = 0;
        if (pos >= tokens.size() || !ParseU32(tokens[pos++], memberCount)) return false;
        if (static_cast<size_t>(memberCount) > tokens.size() - pos) return false;
        squad.memberIds.reserve(memberCount);
        for (uint32_t i = 0; i < memberCount; ++i) {
            uint32_t id = 0;
            if (!ParseU32(tokens[pos++], id) || id == 0 || !seenMembers.insert(id).second) {
                return false;
            }
            squad.memberIds.push_back(id);
        }

        uint32_t splitCount = 0;
        if (pos >= tokens.size() || !ParseU32(tokens[pos++], splitCount)) return false;
        if (static_cast<size_t>(splitCount) > tokens.size() - pos) return false;
        squad.splits.reserve(splitCount);
        for (uint32_t i = 0; i < splitCount; ++i) {
            const std::vector<std::string> fields = SplitBy(tokens[pos++], ',');
            SquadSplitSegment segment;
            if (fields.size() != 4 || !ParseI32(fields[0], segment.splitWpIndex) ||
                !ParseI32(fields[1], segment.mergeWpIndex) ||
                !ParseBoolToken(fields[2], segment.autoSyncAtMerge) ||
                !ParseU32(fields[3], segment.mergeSyncId)) {
                return false;
            }
            squad.splits.push_back(segment);
        }

        uint32_t singleOpCount = 0;
        if (pos >= tokens.size() || !ParseU32(tokens[pos++], singleOpCount)) return false;
        if (static_cast<size_t>(singleOpCount) > tokens.size() - pos) return false;
        squad.singleOps.reserve(singleOpCount);
        for (uint32_t i = 0; i < singleOpCount; ++i) {
            const std::vector<std::string> fields = SplitBy(tokens[pos++], ',');
            SingleOpAssignment op;
            int32_t modeValue = -1;
            if (fields.size() != 5 || !ParseI32(fields[0], op.leaderWpIndex) ||
                !ParseU32(fields[1], op.targetEntityId) || !ParseI32(fields[2], op.actionType) ||
                !ParseI32(fields[3], modeValue) || !ParseU32(fields[4], op.assignedTrooperId)) {
                return false;
            }
            if (modeValue < static_cast<int32_t>(SingleOpAssignMode::AutoBest) ||
                modeValue > static_cast<int32_t>(SingleOpAssignMode::Manual)) {
                return false;
            }
            op.mode = static_cast<SingleOpAssignMode>(modeValue);
            squad.singleOps.push_back(op);
        }

        decoded.push_back(std::move(squad));
    }
    if (pos != tokens.size()) return false;
    outSquads = std::move(decoded);
    return true;
}

} // namespace tps::squad_formation
