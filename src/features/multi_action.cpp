#include "features/multi_action.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tps::multi_action {
namespace {

using QueueKey = std::pair<uint32_t, int32_t>;

struct QueueEntry {
    WaypointActionQueue queue;
    int32_t mountedActiveIndex = -1; // Active item already handed to the game's ActionWP.
    bool triggered = false;          // True once native #1 completed or trooper arrived and triggered queue.
};

std::map<QueueKey, QueueEntry> g_queues;
uint32_t g_nextQueueItemId = 1;

QueueKey MakeKey(uint32_t trooperId, int32_t wpIndex) {
    return {trooperId, wpIndex};
}

void BumpNextQueueItemId(uint32_t usedId) {
    if (usedId == 0) return;
    if (usedId == std::numeric_limits<uint32_t>::max()) {
        g_nextQueueItemId = 1;
        return;
    }
    if (g_nextQueueItemId <= usedId) g_nextQueueItemId = usedId + 1;
}

uint32_t AllocateQueueItemId() {
    if (g_nextQueueItemId == 0) g_nextQueueItemId = 1;
    const uint32_t id = g_nextQueueItemId;
    g_nextQueueItemId = (id == std::numeric_limits<uint32_t>::max()) ? 1u : id + 1;
    return id;
}

uint32_t AppendQueuedItem(WaypointActionQueue& queue, const QueuedAction& action) {
    QueuedAction item = action;
    if (item.queueItemId == 0) {
        item.queueItemId = AllocateQueueItemId();
    } else {
        BumpNextQueueItemId(item.queueItemId);
    }
    queue.items.push_back(item);
    return item.queueItemId;
}

RawActionWP BuildRawAction(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos,
                           const QueuedAction& item) {
    RawActionWP raw{};
    raw.type = item.actionType;
    raw.targetId = item.targetEntityId;
    raw.direction = item.direction;
    raw.v1 = item.targetPos;
    raw.v2 = item.extraVec;
    raw.inventoryItem = item.inventoryItem;
    raw.ownerId = trooperId;
    raw.flags = 0;
    raw.gocode = item.goCode;
    raw.origin = anchorPos;
    raw.wpIndex = wpIndex;
    raw.state = 0;
    raw.waitForClearTime = item.waitForClearTime;
    return raw;
}

double Distance2D(const Vec3& a, const Vec3& b) {
    // Door Kickers 2 ground plane is X-Z (Y is vertical elevation).
    const double dx = static_cast<double>(a.x) - static_cast<double>(b.x);
    const double dz = static_cast<double>(a.z) - static_cast<double>(b.z);
    return std::sqrt(dx * dx + dz * dz);
}

bool HasActiveItem(const WaypointActionQueue& queue) {
    return !queue.completed && queue.activeIndex >= 0 &&
           static_cast<size_t>(queue.activeIndex) < queue.items.size();
}

bool MoveQueuedAction(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId, int delta) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& items = entry.queue.items;
    size_t index = items.size();
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].queueItemId == queueItemId) {
            index = i;
            break;
        }
    }
    if (index == items.size()) return false;
    if (delta < 0) {
        if (index == 0) return false;
        std::swap(items[index], items[index - 1]);
    } else {
        if (index + 1 >= items.size()) return false;
        std::swap(items[index], items[index + 1]);
    }
    entry.mountedActiveIndex = -1;
    return true;
}

constexpr char kCodecMagicV1[] = "MAQ1";
constexpr char kCodecMagicV2[] = "MAQ2";
constexpr char kCodecTerminator[] = "END";
constexpr uint64_t kMaxSignedMagnitude = 2147483648ULL;

void AppendFloatHex(std::string& out, float value) {
    static_assert(sizeof(float) == sizeof(uint32_t), "float must be 32-bit");
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    static constexpr char kHex[] = "0123456789abcdef";
    char buffer[8];
    for (int i = 7; i >= 0; --i) {
        buffer[i] = kHex[bits & 0xFu];
        bits >>= 4;
    }
    out.append(buffer, sizeof(buffer));
}

void EncodeAction(std::string& out, const QueuedAction& item) {
    out.push_back(',');
    out += std::to_string(item.queueItemId);
    out.push_back(',');
    out += std::to_string(item.actionType);
    out.push_back(',');
    out += std::to_string(item.targetEntityId);
    out.push_back(',');
    out += std::to_string(item.inventoryItem);
    out.push_back(',');
    AppendFloatHex(out, item.direction.x);
    out.push_back(',');
    AppendFloatHex(out, item.direction.y);
    out.push_back(',');
    AppendFloatHex(out, item.direction.z);
    out.push_back(',');
    AppendFloatHex(out, item.targetPos.x);
    out.push_back(',');
    AppendFloatHex(out, item.targetPos.y);
    out.push_back(',');
    AppendFloatHex(out, item.targetPos.z);
    out.push_back(',');
    AppendFloatHex(out, item.extraVec.x);
    out.push_back(',');
    AppendFloatHex(out, item.extraVec.y);
    out.push_back(',');
    AppendFloatHex(out, item.extraVec.z);
    out.push_back(',');
    out += std::to_string(item.goCode);
    out.push_back(',');
    out += std::to_string(static_cast<int>(item.waitForClearTime));
}

void EncodeQueue(std::string& out, const WaypointActionQueue& queue) {
    out.push_back(',');
    out += std::to_string(queue.trooperId);
    out.push_back(',');
    out += std::to_string(queue.wpIndex);
    out.push_back(',');
    AppendFloatHex(out, queue.anchorPos.x);
    out.push_back(',');
    AppendFloatHex(out, queue.anchorPos.y);
    out.push_back(',');
    AppendFloatHex(out, queue.anchorPos.z);
    out.push_back(',');
    out += std::to_string(queue.activeIndex);
    out.push_back(',');
    out.push_back(queue.completed ? '1' : '0');
    out.push_back(',');
    out.push_back(queue.hasNativeFirst ? '1' : '0');
    out.push_back(',');
    out += std::to_string(queue.items.size());
    for (const auto& item : queue.items) EncodeAction(out, item);
}

class TokenReader {
public:
    explicit TokenReader(const std::string& text) : text_(text) {}

    bool Next(std::string_view& token) {
        if (ended_ || pos_ >= text_.size()) return false;
        const size_t comma = text_.find(',', pos_);
        if (comma == std::string::npos) {
            token = std::string_view(text_.data() + pos_, text_.size() - pos_);
            pos_ = text_.size();
            ended_ = true;
            return true;
        }
        token = std::string_view(text_.data() + pos_, comma - pos_);
        pos_ = comma + 1;
        return true;
    }

    bool AtEnd() const { return ended_; }

private:
    const std::string& text_;
    size_t pos_ = 0;
    bool ended_ = false;
};

bool ParseUnsigned(std::string_view token, uint32_t& outValue) {
    if (token.empty()) return false;
    if (token.size() > 1 && token.front() == '0') return false;
    uint32_t value = 0;
    const uint32_t limit = std::numeric_limits<uint32_t>::max();
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        const uint32_t digit = static_cast<uint32_t>(c - '0');
        if (value > (limit - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    outValue = value;
    return true;
}

bool ParseSigned(std::string_view token, int64_t minValue, int64_t maxValue, int64_t& outValue) {
    if (token.empty()) return false;
    bool negative = false;
    if (token.front() == '-') {
        negative = true;
        token.remove_prefix(1);
    }
    if (token.empty()) return false;
    if (token.size() > 1 && token.front() == '0') return false;
    uint64_t magnitude = 0;
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        magnitude = magnitude * 10u + static_cast<uint64_t>(c - '0');
        if (magnitude > kMaxSignedMagnitude) return false;
    }
    if (negative && magnitude == 0) return false;
    const int64_t value = negative ? -static_cast<int64_t>(magnitude)
                                   : static_cast<int64_t>(magnitude);
    if (value < minValue || value > maxValue) return false;
    outValue = value;
    return true;
}

bool ParseInt32(std::string_view token, int32_t& outValue) {
    int64_t value = 0;
    if (!ParseSigned(token, std::numeric_limits<int32_t>::min(),
                     std::numeric_limits<int32_t>::max(), value)) {
        return false;
    }
    outValue = static_cast<int32_t>(value);
    return true;
}

bool ParseInt16(std::string_view token, int16_t& outValue) {
    int64_t value = 0;
    if (!ParseSigned(token, std::numeric_limits<int16_t>::min(),
                     std::numeric_limits<int16_t>::max(), value)) {
        return false;
    }
    outValue = static_cast<int16_t>(value);
    return true;
}

bool ParseBool(std::string_view token, bool& outValue) {
    if (token == "0") {
        outValue = false;
        return true;
    }
    if (token == "1") {
        outValue = true;
        return true;
    }
    return false;
}

bool ParseFloatHex(std::string_view token, float& outValue) {
    if (token.size() != 8) return false;
    uint32_t bits = 0;
    for (char c : token) {
        uint32_t nibble = 0;
        if (c >= '0' && c <= '9') {
            nibble = static_cast<uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nibble = static_cast<uint32_t>(c - 'a' + 10);
        } else {
            return false;
        }
        bits = (bits << 4) | nibble;
    }
    std::memcpy(&outValue, &bits, sizeof(bits));
    return true;
}

bool NextUnsigned(TokenReader& reader, uint32_t& outValue) {
    std::string_view token;
    return reader.Next(token) && ParseUnsigned(token, outValue);
}

bool NextInt32(TokenReader& reader, int32_t& outValue) {
    std::string_view token;
    return reader.Next(token) && ParseInt32(token, outValue);
}

bool NextInt16(TokenReader& reader, int16_t& outValue) {
    std::string_view token;
    return reader.Next(token) && ParseInt16(token, outValue);
}

bool NextBool(TokenReader& reader, bool& outValue) {
    std::string_view token;
    return reader.Next(token) && ParseBool(token, outValue);
}

bool NextFloatHex(TokenReader& reader, float& outValue) {
    std::string_view token;
    return reader.Next(token) && ParseFloatHex(token, outValue);
}

bool DecodeAction(TokenReader& reader, QueuedAction& item) {
    return NextUnsigned(reader, item.queueItemId) &&
           NextInt32(reader, item.actionType) &&
           NextUnsigned(reader, item.targetEntityId) &&
           NextInt32(reader, item.inventoryItem) &&
           NextFloatHex(reader, item.direction.x) &&
           NextFloatHex(reader, item.direction.y) &&
           NextFloatHex(reader, item.direction.z) &&
           NextFloatHex(reader, item.targetPos.x) &&
           NextFloatHex(reader, item.targetPos.y) &&
           NextFloatHex(reader, item.targetPos.z) &&
           NextFloatHex(reader, item.extraVec.x) &&
           NextFloatHex(reader, item.extraVec.y) &&
           NextFloatHex(reader, item.extraVec.z) &&
           NextInt32(reader, item.goCode) &&
           NextInt16(reader, item.waitForClearTime);
}

} // namespace

void Reset() {
    g_queues.clear();
    g_nextQueueItemId = 1;
}

uint32_t AppendAction(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos,
                      const QueuedAction& action) {
    auto& entry = g_queues[MakeKey(trooperId, wpIndex)];
    auto& queue = entry.queue;
    queue.trooperId = trooperId;
    queue.wpIndex = wpIndex;
    queue.anchorPos = anchorPos;
    queue.completed = false;
    entry.mountedActiveIndex = -1;
    return AppendQueuedItem(queue, action);
}

uint32_t AppendFollowUpAfterNative(uint32_t trooperId, int32_t wpIndex, const Vec3& anchorPos,
                                   const QueuedAction& action) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) {
        QueueEntry entry;
        entry.queue.trooperId = trooperId;
        entry.queue.wpIndex = wpIndex;
        entry.queue.anchorPos = anchorPos;
        entry.queue.activeIndex = 0;
        entry.queue.completed = false;
        entry.queue.hasNativeFirst = true;
        entry.mountedActiveIndex = -1;
        const uint32_t id = AppendQueuedItem(entry.queue, action);
        g_queues.emplace(MakeKey(trooperId, wpIndex), std::move(entry));
        return id;
    }
    auto& entry = it->second;
    auto& queue = entry.queue;
    if (queue.completed) {
        queue.completed = false;
        entry.mountedActiveIndex = -1;
    }
    return AppendQueuedItem(queue, action);
}

bool PromoteNativeFirstToQueue(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    if (!entry.queue.hasNativeFirst) return false;
    entry.queue.hasNativeFirst = false;
    entry.mountedActiveIndex = -1;
    return true;
}

bool RemoveAction(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& queue = entry.queue;
    size_t index = queue.items.size();
    for (size_t i = 0; i < queue.items.size(); ++i) {
        if (queue.items[i].queueItemId == queueItemId) {
            index = i;
            break;
        }
    }
    if (index == queue.items.size()) return false;
    // Removing the mounted slot shifts the cursor back so completion still advances to the next item.
    if (static_cast<int64_t>(index) <= static_cast<int64_t>(queue.activeIndex)) {
        --queue.activeIndex;
    }
    queue.items.erase(queue.items.begin() + static_cast<std::ptrdiff_t>(index));
    if (queue.items.empty()) {
        g_queues.erase(it);
        return true;
    }
    const int32_t itemCount = static_cast<int32_t>(queue.items.size());
    if (queue.activeIndex < 0) queue.activeIndex = 0;
    if (queue.activeIndex > itemCount) queue.activeIndex = itemCount;
    entry.mountedActiveIndex = -1;
    return true;
}

bool MoveActionUp(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId) {
    return MoveQueuedAction(trooperId, wpIndex, queueItemId, -1);
}

bool MoveActionDown(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId) {
    return MoveQueuedAction(trooperId, wpIndex, queueItemId, 1);
}

void ClearTrooperQueues(uint32_t trooperId) {
    for (auto it = g_queues.begin(); it != g_queues.end();) {
        if (it->first.first == trooperId) {
            it = g_queues.erase(it);
        } else {
            ++it;
        }
    }
}

bool ClearQueue(uint32_t trooperId, int32_t wpIndex) {
    return g_queues.erase(MakeKey(trooperId, wpIndex)) > 0;
}

const WaypointActionQueue* FindQueue(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    return it == g_queues.end() ? nullptr : &it->second.queue;
}

std::vector<WaypointActionQueue> GetAllQueues() {
    std::vector<WaypointActionQueue> result;
    result.reserve(g_queues.size());
    for (const auto& entry : g_queues) result.push_back(entry.second.queue);
    return result;
}

void ReplaceAllQueues(const std::vector<WaypointActionQueue>& queues) {
    std::map<QueueKey, QueueEntry> replacement;
    for (const auto& queue : queues) {
        QueueEntry entry;
        entry.queue = queue;
        entry.mountedActiveIndex = -1;
        replacement[MakeKey(queue.trooperId, queue.wpIndex)] = std::move(entry);
    }
    uint32_t maxItemId = 0;
    for (const auto& entry : replacement) {
        for (const auto& item : entry.second.queue.items) {
            if (item.queueItemId > maxItemId) maxItemId = item.queueItemId;
        }
    }
    g_queues.swap(replacement);
    BumpNextQueueItemId(maxItemId);
}

bool IsAimedActionType(int32_t actionType) {
    return actionType == 15 || actionType == 16 || actionType == 17 || actionType == 23;
}

void ConfigureAimedActionTarget(QueuedAction& item, const Vec3& anchorPos, const Vec3& targetWorldPos) {
    // Verified via DoorKickers2.exe disassembly (ActionWP_Client::UpdateGrenadeTrajectory 0x1400a4585,
    // Task_Grenade 0x1402efcc8, Grenade::Update 0x14030ed34, GameServer::CreateProjectile 0x1403197f0,
    // Ballistics::GetInitialVelocity 0x14020f440) and PDB fields (Grenade::m_throwOrigin +0x40,
    // m_throwAngle +0x4c, m_target +0x50):
    // - ACTION_THROW_GRENADE (23):
    //     direction = m_throwOrigin = {anchor.x, anchor.y + 0.9f, anchor.z} (hand release point),
    //     v1 (targetPos) = m_target = {tx, landingY, tz} clamped to [0.35m, 20.0m] horizontal range,
    //     v2.x = 45.0f (throw arc elevation degrees), targetEntityId = 0.
    //   NOTE: Setting direction == targetPos caused horizontalDist == 0 in Ballistics::GetInitialVelocity,
    //   resulting in v0 = 0 / timeMs = INT_MIN so ammo decremented with no detonation!
    // - ACTION_GRENADE_LAUNCHER (15) / ROCKET (16) / SUPPRESS (17):
    //     v1 = target world pos (y=0.11f on ground), direction = normalized X-Z aim vector, v2 = {0,0,0}.
    const float landingY = (targetWorldPos.y > 0.05f) ? targetWorldPos.y : 0.11f;
    float dx = targetWorldPos.x - anchorPos.x;
    float dz = targetWorldPos.z - anchorPos.z;
    float horizDist = std::sqrt(dx * dx + dz * dz);

    if (item.actionType == 23) {
        constexpr float kMinThrowDistM = 0.35f;
        constexpr float kMaxThrowDistM = 20.0f;
        float tx = targetWorldPos.x;
        float tz = targetWorldPos.z;
        if (horizDist < kMinThrowDistM) {
            float nx = (horizDist > 1e-4f) ? (dx / horizDist) : 1.0f;
            float nz = (horizDist > 1e-4f) ? (dz / horizDist) : 0.0f;
            tx = anchorPos.x + nx * kMinThrowDistM;
            tz = anchorPos.z + nz * kMinThrowDistM;
        } else if (horizDist > kMaxThrowDistM) {
            float scale = kMaxThrowDistM / horizDist;
            tx = anchorPos.x + dx * scale;
            tz = anchorPos.z + dz * scale;
        }
        item.targetPos = Vec3{tx, landingY, tz};
        item.direction = Vec3{anchorPos.x, anchorPos.y + 0.9f, anchorPos.z};
        item.extraVec = Vec3{45.0f, 0.0f, 0.0f};
        item.targetEntityId = 0;
    } else {
        item.targetPos = Vec3{targetWorldPos.x, landingY, targetWorldPos.z};
        if (horizDist > 1e-4f) {
            item.direction = Vec3{dx / horizDist, 0.0f, dz / horizDist};
        } else {
            item.direction = Vec3{1.0f, 0.0f, 0.0f};
        }
        item.extraVec = Vec3{0.0f, 0.0f, 0.0f};
    }
}

bool UpdateQueuedActionTarget(uint32_t trooperId, int32_t wpIndex, uint32_t queueItemId,
                              const Vec3& targetWorldPos) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    for (auto& item : entry.queue.items) {
        if (item.queueItemId == queueItemId) {
            ConfigureAimedActionTarget(item, entry.queue.anchorPos, targetWorldPos);
            entry.mountedActiveIndex = -1;
            return true;
        }
    }
    return false;
}

bool ShouldHoldTrooperAtWaypoint(uint32_t trooperId, int32_t currentWpIndex,
                                 const Vec3& trooperOrigin, float arrivalRadiusM) {
    auto it = g_queues.find(MakeKey(trooperId, currentWpIndex));
    if (it == g_queues.end()) return false;
    const auto& entry = it->second;
    const auto& queue = entry.queue;
    // Native ActionWP #1 is driven by the game until OnNativeFirstActionCompleted.
    if (queue.hasNativeFirst) return false;
    if (!HasActiveItem(queue)) return false;
    // Movement-coupled continuous actions (ActionSprint = 8) only complete once the trooper
    // advances along the path (DoAction does not set STOP_MOVEMENT). Hold during the 1-tick
    // handoff gap before mount, then release movement as soon as Sprint is mounted.
    if (entry.mountedActiveIndex == queue.activeIndex &&
        queue.items[static_cast<size_t>(queue.activeIndex)].actionType == 8) {
        return false;
    }
    if (entry.triggered) return true;
    return Distance2D(trooperOrigin, queue.anchorPos) <= static_cast<double>(arrivalRadiusM);
}

bool ShouldHoldTrooper(uint32_t trooperId, int32_t currentWpIndex,
                       const Vec3& trooperOrigin, float arrivalRadiusM) {
    for (const auto& kv : g_queues) {
        if (kv.first.first != trooperId) continue;
        const auto& entry = kv.second;
        const auto& queue = entry.queue;
        if (queue.hasNativeFirst || !HasActiveItem(queue)) continue;
        if (entry.mountedActiveIndex == queue.activeIndex &&
            queue.items[static_cast<size_t>(queue.activeIndex)].actionType == 8) {
            continue;
        }
        if (entry.triggered) return true;
        const int32_t idxDiff = std::abs(currentWpIndex - queue.wpIndex);
        const double dist = Distance2D(trooperOrigin, queue.anchorPos);
        if ((idxDiff <= 3 && dist <= static_cast<double>(arrivalRadiusM)) ||
            (currentWpIndex >= queue.wpIndex && dist <= 1.0)) {
            return true;
        }
    }
    return false;
}

bool TryConsumePendingMount(uint32_t trooperId, int32_t currentWpIndex, const Vec3& trooperOrigin,
                            RawActionWP& outAction, float arrivalRadiusM) {
    auto it = g_queues.find(MakeKey(trooperId, currentWpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    const auto& queue = entry.queue;
    if (queue.hasNativeFirst) return false;
    if (!HasActiveItem(queue)) return false;
    if (entry.mountedActiveIndex == queue.activeIndex) return false;
    if (!entry.triggered &&
        !(Distance2D(trooperOrigin, queue.anchorPos) <= static_cast<double>(arrivalRadiusM))) {
        return false;
    }
    outAction = BuildRawAction(trooperId, currentWpIndex, queue.anchorPos,
                               queue.items[static_cast<size_t>(queue.activeIndex)]);
    entry.mountedActiveIndex = queue.activeIndex;
    entry.triggered = true;
    return true;
}

bool TryConsumeNextPendingMountForTrooper(uint32_t trooperId, int32_t currentWpIndex,
                                         const Vec3& trooperOrigin, int32_t& outQueueWpIndex,
                                         RawActionWP& outAction, float arrivalRadiusM) {
    // Priority 1: any already-triggered queue (e.g. native Action #1 just completed via Disable(),
    // even if curIdx != wpIndex or trooper stopped ~1m away from a door).
    for (auto& kv : g_queues) {
        if (kv.first.first != trooperId) continue;
        auto& entry = kv.second;
        const auto& queue = entry.queue;
        if (!entry.triggered || queue.hasNativeFirst || !HasActiveItem(queue)) continue;
        if (entry.mountedActiveIndex == queue.activeIndex) continue;
        outQueueWpIndex = queue.wpIndex;
        outAction = BuildRawAction(trooperId, queue.wpIndex, queue.anchorPos,
                                   queue.items[static_cast<size_t>(queue.activeIndex)]);
        entry.mountedActiveIndex = queue.activeIndex;
        return true;
    }
    // Priority 2: non-native queue reached along the path.
    for (auto& kv : g_queues) {
        if (kv.first.first != trooperId) continue;
        auto& entry = kv.second;
        const auto& queue = entry.queue;
        if (queue.hasNativeFirst || !HasActiveItem(queue)) continue;
        if (entry.mountedActiveIndex == queue.activeIndex) continue;
        const int32_t idxDiff = std::abs(currentWpIndex - queue.wpIndex);
        const double dist = Distance2D(trooperOrigin, queue.anchorPos);
        if ((idxDiff <= 3 && dist <= static_cast<double>(arrivalRadiusM)) ||
            (currentWpIndex >= queue.wpIndex && dist <= 1.0)) {
            outQueueWpIndex = queue.wpIndex;
            outAction = BuildRawAction(trooperId, queue.wpIndex, queue.anchorPos,
                                       queue.items[static_cast<size_t>(queue.activeIndex)]);
            entry.mountedActiveIndex = queue.activeIndex;
            entry.triggered = true;
            return true;
        }
    }
    return false;
}

bool OnNativeFirstActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outFirstFollowUp) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& queue = entry.queue;
    if (!queue.hasNativeFirst || queue.completed || queue.items.empty()) return false;
    queue.hasNativeFirst = false;
    queue.activeIndex = 0;
    entry.mountedActiveIndex = 0;
    outFirstFollowUp = BuildRawAction(trooperId, wpIndex, queue.anchorPos, queue.items[0]);
    return true;
}

bool OnMountedActionCompleted(uint32_t trooperId, int32_t wpIndex, RawActionWP& outNextAction) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& queue = entry.queue;
    if (queue.completed) return false;
    if (queue.activeIndex < 0) queue.activeIndex = 0;
    if (queue.activeIndex == std::numeric_limits<int32_t>::max()) {
        queue.completed = true;
        entry.mountedActiveIndex = -1;
        return false;
    }
    ++queue.activeIndex;
    if (queue.activeIndex >= static_cast<int32_t>(queue.items.size())) {
        queue.completed = true;
        queue.activeIndex = static_cast<int32_t>(queue.items.size());
        entry.mountedActiveIndex = -1;
        return false;
    }
    const QueuedAction& item = queue.items[static_cast<size_t>(queue.activeIndex)];
    outNextAction = BuildRawAction(trooperId, wpIndex, queue.anchorPos, item);
    entry.mountedActiveIndex = queue.activeIndex;
    return true;
}

bool MarkNativeFirstFinished(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& queue = entry.queue;
    if (!queue.hasNativeFirst || queue.completed || queue.items.empty()) return false;
    queue.hasNativeFirst = false;
    queue.activeIndex = 0;
    entry.mountedActiveIndex = -1;
    entry.triggered = true;
    return true;
}

int32_t MarkNearestNativeFirstFinished(uint32_t trooperId, int32_t hintWpIndex,
                                       const Vec3& actionOrigin, float maxDistM) {
    if (hintWpIndex >= 0 && MarkNativeFirstFinished(trooperId, hintWpIndex)) {
        return hintWpIndex;
    }
    int32_t bestWp = -1;
    double bestScore = 1e30;
    for (const auto& kv : g_queues) {
        if (kv.first.first != trooperId) continue;
        const auto& q = kv.second.queue;
        if (!q.hasNativeFirst || q.completed || q.items.empty()) continue;
        const int32_t idxDiff = (hintWpIndex >= 0 && q.wpIndex >= 0) ? std::abs(q.wpIndex - hintWpIndex) : 999;
        const double dist = Distance2D(actionOrigin, q.anchorPos);
        if (idxDiff <= 4 || dist <= static_cast<double>(maxDistM)) {
            const double score = dist + static_cast<double>(std::min(idxDiff, 10)) * 0.05;
            if (score < bestScore) {
                bestScore = score;
                bestWp = q.wpIndex;
            }
        }
    }
    if (bestWp >= 0 && MarkNativeFirstFinished(trooperId, bestWp)) {
        return bestWp;
    }
    return -1;
}

bool IsQueueTriggered(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    return it->second.triggered && !it->second.queue.completed;
}

bool MarkMountedActionFinished(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    auto& queue = entry.queue;
    if (queue.completed) return false;
    if (queue.activeIndex < 0) queue.activeIndex = 0;
    if (queue.activeIndex == std::numeric_limits<int32_t>::max()) {
        queue.completed = true;
        entry.mountedActiveIndex = -1;
        entry.triggered = false;
        return true;
    }
    ++queue.activeIndex;
    entry.mountedActiveIndex = -1;
    if (queue.activeIndex >= static_cast<int32_t>(queue.items.size())) {
        queue.completed = true;
        queue.activeIndex = static_cast<int32_t>(queue.items.size());
        entry.triggered = false;
    } else {
        entry.triggered = true;
    }
    return true;
}

bool MarkQueueCompleted(uint32_t trooperId, int32_t wpIndex) {
    auto it = g_queues.find(MakeKey(trooperId, wpIndex));
    if (it == g_queues.end()) return false;
    auto& entry = it->second;
    if (entry.queue.completed) return false;
    entry.queue.completed = true;
    entry.queue.hasNativeFirst = false;
    entry.queue.activeIndex = static_cast<int32_t>(entry.queue.items.size());
    entry.mountedActiveIndex = -1;
    entry.triggered = false;
    return true;
}

std::string EncodeAllQueues() {
    std::string payload;
    payload.reserve(64);
    payload += kCodecMagicV2;
    payload.push_back(',');
    payload += std::to_string(g_queues.size());
    for (const auto& entry : g_queues) EncodeQueue(payload, entry.second.queue);
    payload.push_back(',');
    payload += kCodecTerminator;
    return payload;
}

bool DecodeAllQueues(const std::string& payload, std::vector<WaypointActionQueue>& outQueues) {
    for (unsigned char ch : payload) {
        if (ch < 0x20 || ch > 0x7e) return false;
    }
    TokenReader reader(payload);
    std::string_view token;
    if (!reader.Next(token)) return false;
    const bool legacyV1 = token == std::string_view(kCodecMagicV1);
    const bool currentV2 = token == std::string_view(kCodecMagicV2);
    if (!legacyV1 && !currentV2) return false;
    uint32_t queueCount = 0;
    if (!NextUnsigned(reader, queueCount)) return false;
    if (queueCount > payload.size()) return false;

    std::vector<WaypointActionQueue> parsed;
    if (queueCount <= 4096u) parsed.reserve(queueCount);
    for (uint32_t q = 0; q < queueCount; ++q) {
        WaypointActionQueue queue;
        if (!NextUnsigned(reader, queue.trooperId) ||
            !NextInt32(reader, queue.wpIndex) ||
            !NextFloatHex(reader, queue.anchorPos.x) ||
            !NextFloatHex(reader, queue.anchorPos.y) ||
            !NextFloatHex(reader, queue.anchorPos.z) ||
            !NextInt32(reader, queue.activeIndex) ||
            !NextBool(reader, queue.completed)) {
            return false;
        }
        if (currentV2 && !NextBool(reader, queue.hasNativeFirst)) return false;
        uint32_t itemCount = 0;
        if (!NextUnsigned(reader, itemCount) || itemCount > payload.size()) return false;
        if (queue.activeIndex < 0 || static_cast<uint32_t>(queue.activeIndex) > itemCount) {
            return false;
        }
        if (itemCount <= 1024u) queue.items.reserve(itemCount);
        for (uint32_t i = 0; i < itemCount; ++i) {
            QueuedAction item;
            if (!DecodeAction(reader, item)) return false;
            queue.items.push_back(item);
        }
        parsed.push_back(std::move(queue));
    }
    if (!reader.Next(token) || token != std::string_view(kCodecTerminator) || !reader.AtEnd()) {
        return false;
    }
    outQueues = std::move(parsed);
    return true;
}

} // namespace tps::multi_action
