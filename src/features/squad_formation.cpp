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

Vec2 ComputeTravelTangent(const std::vector<Vec3>& path, size_t index) {
    // Door Kickers 2 ground plane is X-Z (Y is vertical elevation).
    float dx = 0.0f;
    float dz = 0.0f;
    if (path.size() >= 2) {
        if (index == 0) {
            dx = path[1].x - path[0].x;
            dz = path[1].z - path[0].z;
        } else if (index + 1 == path.size()) {
            dx = path[path.size() - 1].x - path[path.size() - 2].x;
            dz = path[path.size() - 1].z - path[path.size() - 2].z;
        } else {
            dx = path[index + 1].x - path[index - 1].x;
            dz = path[index + 1].z - path[index - 1].z;
        }
    }
    const float length = std::sqrt(dx * dx + dz * dz);
    if (!(length > 1e-6f) || !std::isfinite(length)) return Vec2{0.0f, 1.0f};
    return Vec2{dx / length, dz / length};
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

std::vector<MemberGeneratedPath> GenerateFormationPaths(
    const SquadGroup& squad,
    const std::vector<Vec3>& leaderPath,
    const ObstacleQueryFn& isClearFn,
    const ClosestClearFn& closestClearFn,
    const std::unordered_map<uint32_t, std::vector<Vec3>>* existingMemberPaths) {
    std::vector<MemberGeneratedPath> generated;
    generated.reserve(squad.memberIds.size());
    if (squad.memberIds.empty()) return generated;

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

        const Vec2 offset = ComputeFormationLocalOffset(squad.formation, slot, squad.memberIds.size(),
                                                        squad.spacing);
        const std::vector<Vec3>* existingPath = nullptr;
        if (existingMemberPaths) {
            const auto existing = existingMemberPaths->find(member.trooperId);
            if (existing != existingMemberPaths->end()) existingPath = &existing->second;
        }
        member.points.reserve(leaderPath.size());
        for (size_t i = 0; i < leaderPath.size(); ++i) {
            const Vec3& leader = leaderPath[i];
            // Inside splits keep independent member waypoints; boundaries keep formation slots.
            if (IsInsideSplit(squad, i)) {
                if (existingPath && i < existingPath->size()) {
                    member.points.push_back((*existingPath)[i]);
                } else {
                    member.points.push_back(leader);
                }
                continue;
            }

            const Vec2 tangent = ComputeTravelTangent(leaderPath, i);
            // Ground plane is (X, Z): tangent = (tx, tz), right = (tz, -tx)
            const float rightX = tangent.y;
            const float rightZ = -tangent.x;
            const float px = leader.x + rightX * offset.x + tangent.x * offset.y;
            const float pz = leader.z + rightZ * offset.x + tangent.y * offset.y;
            float resolvedX = px;
            float resolvedZ = pz;

            if (isClearFn && !isClearFn(Vec2{px, pz})) {
                bool resolved = false;
                for (float factor : {0.5f, 0.25f}) {
                    const float sx = leader.x + (px - leader.x) * factor;
                    const float sz = leader.z + (pz - leader.z) * factor;
                    if (isClearFn(Vec2{sx, sz})) {
                        resolvedX = sx;
                        resolvedZ = sz;
                        resolved = true;
                        break;
                    }
                }
                if (!resolved && closestClearFn) {
                    Vec2 snapped{};
                    if (closestClearFn(Vec2{px, pz}, snapped) &&
                        std::isfinite(snapped.x) && std::isfinite(snapped.y) &&
                        isClearFn(snapped)) {
                        resolvedX = snapped.x;
                        resolvedZ = snapped.y;
                        resolved = true;
                    }
                }
                if (!resolved) {
                    resolvedX = leader.x;
                    resolvedZ = leader.z;
                }
            }
            member.points.push_back(Vec3{resolvedX, leader.y, resolvedZ});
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
