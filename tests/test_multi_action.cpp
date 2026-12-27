#include "features/multi_action.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                                    \
    do {                                                                                    \
        ++g_checks;                                                                         \
        if (!(condition)) {                                                                 \
            ++g_failures;                                                                   \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #condition << '\n'; \
        }                                                                                   \
    } while (false)

using tps::QueuedAction;
using tps::RawActionWP;
using tps::Vec3;
using tps::WaypointActionQueue;

float FloatFromBits(uint32_t bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool SameVec3(const Vec3& a, const Vec3& b) {
    return FloatBits(a.x) == FloatBits(b.x) && FloatBits(a.y) == FloatBits(b.y) &&
           FloatBits(a.z) == FloatBits(b.z);
}

bool SameQueuedAction(const QueuedAction& a, const QueuedAction& b) {
    return a.queueItemId == b.queueItemId && a.actionType == b.actionType &&
           a.targetEntityId == b.targetEntityId && a.inventoryItem == b.inventoryItem &&
           SameVec3(a.direction, b.direction) && SameVec3(a.targetPos, b.targetPos) &&
           SameVec3(a.extraVec, b.extraVec) && a.goCode == b.goCode &&
           a.waitForClearTime == b.waitForClearTime;
}

bool SameQueue(const WaypointActionQueue& a, const WaypointActionQueue& b) {
    if (a.trooperId != b.trooperId || a.wpIndex != b.wpIndex ||
        !SameVec3(a.anchorPos, b.anchorPos) || a.activeIndex != b.activeIndex ||
        a.completed != b.completed || a.items.size() != b.items.size()) {
        return false;
    }
    for (size_t i = 0; i < a.items.size(); ++i) {
        if (!SameQueuedAction(a.items[i], b.items[i])) return false;
    }
    return true;
}

bool SameQueueList(const std::vector<WaypointActionQueue>& a,
                   const std::vector<WaypointActionQueue>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!SameQueue(a[i], b[i])) return false;
    }
    return true;
}

bool SameRawAction(const RawActionWP& a, const RawActionWP& b) {
    return a.type == b.type && a.targetId == b.targetId && SameVec3(a.direction, b.direction) &&
           SameVec3(a.v1, b.v1) && SameVec3(a.v2, b.v2) &&
           a.inventoryItem == b.inventoryItem && a.ownerId == b.ownerId && a.flags == b.flags &&
           a.gocode == b.gocode && SameVec3(a.origin, b.origin) && a.wpIndex == b.wpIndex &&
           a.state == b.state && a.waitForClearTime == b.waitForClearTime;
}

QueuedAction MakeAction(int32_t type) {
    QueuedAction action;
    const float f = static_cast<float>(type);
    action.actionType = type;
    action.targetEntityId = static_cast<uint32_t>(type * 100 + 7);
    action.inventoryItem = type * 3 + 1;
    action.direction = Vec3{f + 0.25f, -f - 0.5f, f * 0.5f};
    action.targetPos = Vec3{f * 10.0f + 0.125f, -f * 2.0f + 0.75f, f + 3.5f};
    action.extraVec = Vec3{-f * 0.25f, f + 11.0f, f * 3.0f - 0.5f};
    action.goCode = type + 40;
    action.waitForClearTime = static_cast<int16_t>(type * 5 + 2);
    return action;
}

std::vector<uint32_t> ItemIds(const WaypointActionQueue& queue) {
    std::vector<uint32_t> ids;
    for (const auto& item : queue.items) ids.push_back(item.queueItemId);
    return ids;
}

std::vector<int32_t> ActionTypes(const WaypointActionQueue& queue) {
    std::vector<int32_t> types;
    for (const auto& item : queue.items) types.push_back(item.actionType);
    return types;
}

void CheckMappedRaw(const RawActionWP& raw, const QueuedAction& item, uint32_t trooperId,
                    int32_t wpIndex, const Vec3& anchor) {
    CHECK(raw.type == item.actionType);
    CHECK(raw.targetId == item.targetEntityId);
    CHECK(SameVec3(raw.direction, item.direction));
    CHECK(SameVec3(raw.v1, item.targetPos));
    CHECK(SameVec3(raw.v2, item.extraVec));
    CHECK(raw.inventoryItem == item.inventoryItem);
    CHECK(raw.ownerId == trooperId);
    CHECK(raw.flags == 0);
    CHECK(raw.gocode == item.goCode);
    CHECK(SameVec3(raw.origin, anchor));
    CHECK(raw.wpIndex == wpIndex);
    CHECK(raw.state == 0);
    CHECK(raw.waitForClearTime == item.waitForClearTime);
    CHECK(raw._pad == 0);
}

void TestEmptyAndReset() {
    tps::multi_action::Reset();
    CHECK(tps::multi_action::GetAllQueues().empty());
    CHECK(tps::multi_action::FindQueue(1, 0) == nullptr);
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{}));
    RawActionWP out{};
    out.type = 777;
    CHECK(!tps::multi_action::OnMountedActionCompleted(1, 0, out));
    CHECK(out.type == 777);
    CHECK(tps::multi_action::EncodeAllQueues() == "MAQ1,0,END");
    std::vector<WaypointActionQueue> decoded;
    WaypointActionQueue sentinel;
    sentinel.trooperId = 5;
    decoded.push_back(sentinel);
    CHECK(tps::multi_action::DecodeAllQueues(tps::multi_action::EncodeAllQueues(), decoded));
    CHECK(decoded.empty());

    const Vec3 anchor{1.0f, 2.0f, 3.0f};
    tps::multi_action::AppendAction(1, 0, anchor, MakeAction(1));
    CHECK(tps::multi_action::FindQueue(1, 0) != nullptr);
    tps::multi_action::Reset();
    CHECK(tps::multi_action::FindQueue(1, 0) == nullptr);
    CHECK(tps::multi_action::GetAllQueues().empty());
    const uint32_t id = tps::multi_action::AppendAction(1, 0, anchor, MakeAction(2));
    CHECK(id == 1);
}

void TestAppendSequence() {
    tps::multi_action::Reset();
    const Vec3 anchor{12.5f, -7.25f, 0.75f};
    const int32_t types[4] = {1, 2, 3, 4}; // Crouch -> Reload -> Flashbang -> Kick Door
    uint32_t ids[4] = {};
    for (int i = 0; i < 4; ++i) {
        QueuedAction action = MakeAction(types[i]);
        CHECK(action.queueItemId == 0);
        ids[i] = tps::multi_action::AppendAction(900, 5, anchor, action);
        CHECK(ids[i] != 0);
        CHECK(i == 0 || ids[i] > ids[i - 1]);
    }
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(900, 5);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->trooperId == 900);
    CHECK(queue->wpIndex == 5);
    CHECK(SameVec3(queue->anchorPos, anchor));
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK(queue->items.size() == 4);
    for (int i = 0; i < 4 && static_cast<size_t>(i) < queue->items.size(); ++i) {
        QueuedAction expected = MakeAction(types[i]);
        expected.queueItemId = ids[i];
        CHECK(SameQueuedAction(queue->items[static_cast<size_t>(i)], expected));
    }
    CHECK(tps::multi_action::FindQueue(900, 4) == nullptr);
    CHECK(tps::multi_action::FindQueue(901, 5) == nullptr);
    const auto all = tps::multi_action::GetAllQueues();
    CHECK(all.size() == 1);
    if (all.size() == 1) CHECK(SameQueue(all[0], *queue));
}

void TestQueueOrdering() {
    tps::multi_action::Reset();
    struct Entry {
        uint32_t trooper;
        int32_t wp;
        int32_t type;
    };
    const Entry appended[6] = {{7, 2, 10}, {2, 3, 11}, {2, -1, 12},
                               {2, 1, 13}, {1, 0, 14},  {7, 0, 15}};
    for (const auto& entry : appended) {
        const Vec3 anchor{static_cast<float>(entry.trooper), static_cast<float>(entry.wp),
                          static_cast<float>(entry.type)};
        tps::multi_action::AppendAction(entry.trooper, entry.wp, anchor, MakeAction(entry.type));
    }
    const Entry expected[6] = {{1, 0, 14}, {2, -1, 12}, {2, 1, 13},
                               {2, 3, 11}, {7, 0, 15},  {7, 2, 10}};
    const auto all = tps::multi_action::GetAllQueues();
    CHECK(all.size() == 6);
    for (size_t i = 0; i < all.size() && i < 6; ++i) {
        CHECK(all[i].trooperId == expected[i].trooper);
        CHECK(all[i].wpIndex == expected[i].wp);
        CHECK(all[i].items.size() == 1);
        if (all[i].items.size() == 1) {
            CHECK(all[i].items[0].actionType == expected[i].type);
        }
        const Vec3 anchor{static_cast<float>(all[i].trooperId),
                          static_cast<float>(all[i].wpIndex),
                          static_cast<float>(expected[i].type)};
        CHECK(SameVec3(all[i].anchorPos, anchor));
    }
    // A second pass must stay deterministic.
    const auto again = tps::multi_action::GetAllQueues();
    CHECK(SameQueueList(all, again));
}

void TestExplicitItemIdsAndMonotonicAllocator() {
    tps::multi_action::Reset();
    const Vec3 anchor{0.0f, 0.0f, 0.0f};
    QueuedAction explicitHigh = MakeAction(1);
    explicitHigh.queueItemId = 500;
    CHECK(tps::multi_action::AppendAction(10, 0, anchor, explicitHigh) == 500);

    const uint32_t afterHigh = tps::multi_action::AppendAction(10, 0, anchor, MakeAction(2));
    CHECK(afterHigh == 501);

    QueuedAction explicitLow = MakeAction(3);
    explicitLow.queueItemId = 7;
    CHECK(tps::multi_action::AppendAction(10, 0, anchor, explicitLow) == 7);

    const uint32_t nextAcrossKeys = tps::multi_action::AppendAction(10, 1, anchor, MakeAction(4));
    CHECK(nextAcrossKeys == 502);
    CHECK(nextAcrossKeys > afterHigh);

    const WaypointActionQueue* queue = tps::multi_action::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (queue) {
        const std::vector<uint32_t> expected{500, 501, 7};
        CHECK(ItemIds(*queue) == expected);
    }
    const WaypointActionQueue* other = tps::multi_action::FindQueue(10, 1);
    CHECK(other != nullptr);
    if (other && other->items.size() == 1) CHECK(other->items[0].queueItemId == 502);
}

void TestAppendResetsCompleted() {
    tps::multi_action::Reset();
    const Vec3 anchor{4.0f, 5.0f, 6.0f};
    const uint32_t first = tps::multi_action::AppendAction(5, 0, anchor, MakeAction(1));
    const uint32_t second = tps::multi_action::AppendAction(5, 0, anchor, MakeAction(2));
    CHECK(first != second);
    RawActionWP out{};
    CHECK(tps::multi_action::OnMountedActionCompleted(5, 0, out));
    CHECK(!tps::multi_action::OnMountedActionCompleted(5, 0, out));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(5, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->completed);
    CHECK(queue->activeIndex == 2);
    const uint32_t third = tps::multi_action::AppendAction(5, 0, anchor, MakeAction(3));
    CHECK(third > second);
    queue = tps::multi_action::FindQueue(5, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->completed);
    CHECK(queue->items.size() == 3);
    CHECK(queue->items.back().queueItemId == third);
    CHECK(queue->items.back().actionType == 3);
    CHECK(queue->activeIndex == 2);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(5, 0, anchor));

    // A completed flag restored from another snapshot is cleared on append too.
    WaypointActionQueue snapshot;
    snapshot.trooperId = 6;
    snapshot.wpIndex = 9;
    snapshot.completed = true;
    snapshot.activeIndex = 0;
    snapshot.items.push_back(MakeAction(10));
    snapshot.items[0].queueItemId = 800;
    tps::multi_action::ReplaceAllQueues({snapshot});
    const uint32_t appended = tps::multi_action::AppendAction(6, 9, anchor, MakeAction(11));
    CHECK(appended == 801);
    const WaypointActionQueue* revived = tps::multi_action::FindQueue(6, 9);
    CHECK(revived != nullptr);
    if (revived) {
        CHECK(!revived->completed);
        CHECK(revived->activeIndex == 0);
        CHECK(revived->items.size() == 2);
        CHECK(revived->items[1].queueItemId == appended);
    }
}

void TestRemoveAndActiveIndex() {
    tps::multi_action::Reset();
    const Vec3 anchor{1.0f, 1.0f, 1.0f};
    RawActionWP out{};

    // Removing pending and already-mounted items keeps the cursor on the mounted action.
    uint32_t ids[4] = {};
    for (int i = 0; i < 4; ++i) {
        ids[i] = tps::multi_action::AppendAction(7, 2, anchor, MakeAction(i + 1));
    }
    CHECK(tps::multi_action::OnMountedActionCompleted(7, 2, out));
    CHECK(out.type == 2);
    CHECK(!tps::multi_action::RemoveAction(7, 2, 99999u));
    CHECK(!tps::multi_action::RemoveAction(8, 2, ids[0]));
    CHECK(!tps::multi_action::RemoveAction(7, 3, ids[0]));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr && queue->activeIndex == 1);
    if (!queue) return;
    CHECK(!tps::multi_action::RemoveAction(7, 2, ids[0] + 1000));
    CHECK(tps::multi_action::RemoveAction(7, 2, ids[3]));
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 1);
    CHECK(queue->items.size() == 3);
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 2, 3}));
    CHECK(tps::multi_action::RemoveAction(7, 2, ids[0]));
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 0);
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{2, 3}));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(7, 2, anchor));
    CHECK(tps::multi_action::OnMountedActionCompleted(7, 2, out));
    CHECK(out.type == 3);
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr && queue->activeIndex == 1 && !queue->completed);

    // Removing the mounted action must not skip the following pending action.
    uint32_t activeIds[4] = {};
    for (int i = 0; i < 4; ++i) {
        activeIds[i] = tps::multi_action::AppendAction(8, 0, anchor, MakeAction(10 + i));
    }
    CHECK(tps::multi_action::OnMountedActionCompleted(8, 0, out));
    CHECK(out.type == 11);
    CHECK(tps::multi_action::OnMountedActionCompleted(8, 0, out));
    CHECK(out.type == 12);
    CHECK(tps::multi_action::RemoveAction(8, 0, activeIds[2]));
    queue = tps::multi_action::FindQueue(8, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 1);
    CHECK(queue->items.size() == 3);
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{10, 11, 13}));
    CHECK(!queue->completed);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(8, 0, anchor));
    CHECK(tps::multi_action::OnMountedActionCompleted(8, 0, out));
    CHECK(out.type == 13);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(8, 0, anchor));
    CHECK(!tps::multi_action::OnMountedActionCompleted(8, 0, out));
    queue = tps::multi_action::FindQueue(8, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 3);
        CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(8, 0, anchor));
    }

    // Removing the mounted tail releases after its external completion without replaying.
    uint32_t tailIds[2] = {};
    tailIds[0] = tps::multi_action::AppendAction(9, 0, anchor, MakeAction(20));
    tailIds[1] = tps::multi_action::AppendAction(9, 0, anchor, MakeAction(21));
    CHECK(tps::multi_action::OnMountedActionCompleted(9, 0, out));
    CHECK(out.type == 21);
    CHECK(tps::multi_action::RemoveAction(9, 0, tailIds[1]));
    queue = tps::multi_action::FindQueue(9, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 0);
    CHECK(queue->items.size() == 1);
    CHECK(!queue->completed);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(9, 0, anchor));
    const RawActionWP beforeTail = out;
    CHECK(!tps::multi_action::OnMountedActionCompleted(9, 0, out));
    CHECK(SameRawAction(out, beforeTail));
    queue = tps::multi_action::FindQueue(9, 0);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 1);

    // Removing the front item during planning leaves the following actions in order.
    uint32_t frontIds[3] = {};
    for (int i = 0; i < 3; ++i) {
        frontIds[i] = tps::multi_action::AppendAction(10, 0, anchor, MakeAction(30 + i));
    }
    CHECK(tps::multi_action::RemoveAction(10, 0, frontIds[0]));
    queue = tps::multi_action::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 0);
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{31, 32}));
    CHECK(tps::multi_action::OnMountedActionCompleted(10, 0, out));
    CHECK(out.type == 32);
    CHECK(!tps::multi_action::OnMountedActionCompleted(10, 0, out));

    // Removing entries from a completed queue keeps the cursor at the new end.
    QueuedAction qa = MakeAction(50);
    qa.queueItemId = 950;
    QueuedAction qb = MakeAction(51);
    qb.queueItemId = 951;
    WaypointActionQueue done;
    done.trooperId = 11;
    done.wpIndex = 0;
    done.anchorPos = anchor;
    done.activeIndex = 2;
    done.completed = true;
    done.items = {qa, qb};
    tps::multi_action::ReplaceAllQueues({done});
    CHECK(tps::multi_action::RemoveAction(11, 0, 950));
    queue = tps::multi_action::FindQueue(11, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 1);
        CHECK(queue->items.size() == 1);
        CHECK(queue->items[0].queueItemId == 951);
        CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(11, 0, anchor));
    }
    CHECK(tps::multi_action::RemoveAction(11, 0, 951));
    CHECK(tps::multi_action::FindQueue(11, 0) == nullptr);
}

void TestRemoveErasesEmptyQueue() {
    tps::multi_action::Reset();
    const Vec3 anchor{2.0f, 3.0f, 4.0f};
    const uint32_t a = tps::multi_action::AppendAction(7, 0, anchor, MakeAction(1));
    const uint32_t b = tps::multi_action::AppendAction(7, 0, anchor, MakeAction(2));
    const uint32_t other = tps::multi_action::AppendAction(8, 0, anchor, MakeAction(3));
    CHECK(other != a && other != b);
    CHECK(!tps::multi_action::RemoveAction(7, 0, 123456u));
    CHECK(tps::multi_action::FindQueue(7, 0) != nullptr);
    CHECK(tps::multi_action::RemoveAction(7, 0, a));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(7, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->items.size() == 1);
        CHECK(queue->items[0].queueItemId == b);
        CHECK(queue->items[0].actionType == 2);
    }
    CHECK(!tps::multi_action::RemoveAction(7, 0, a));
    CHECK(tps::multi_action::RemoveAction(7, 0, b));
    CHECK(tps::multi_action::FindQueue(7, 0) == nullptr);
    CHECK(!tps::multi_action::RemoveAction(7, 0, b));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(7, 0, anchor));
    RawActionWP out{};
    out.type = 321;
    CHECK(!tps::multi_action::OnMountedActionCompleted(7, 0, out));
    CHECK(out.type == 321);
    const auto all = tps::multi_action::GetAllQueues();
    CHECK(all.size() == 1);
    if (all.size() == 1) {
        CHECK(all[0].trooperId == 8);
        CHECK(all[0].wpIndex == 0);
    }
}

void TestMoveUpDownAndBoundaries() {
    tps::multi_action::Reset();
    const Vec3 anchor{7.0f, 8.0f, 9.0f};
    const int32_t types[4] = {1, 2, 3, 4};
    uint32_t ids[4] = {};
    for (int i = 0; i < 4; ++i) {
        ids[i] = tps::multi_action::AppendAction(7, 2, anchor, MakeAction(types[i]));
    }
    CHECK(!tps::multi_action::MoveActionUp(7, 2, ids[0]));
    CHECK(!tps::multi_action::MoveActionDown(7, 2, ids[3]));
    CHECK(!tps::multi_action::MoveActionUp(7, 2, 99999u));
    CHECK(!tps::multi_action::MoveActionDown(7, 2, 99999u));
    CHECK(!tps::multi_action::MoveActionUp(8, 2, ids[1]));
    CHECK(!tps::multi_action::MoveActionDown(7, 3, ids[1]));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{ids[0], ids[1], ids[2], ids[3]}));

    CHECK(tps::multi_action::MoveActionDown(7, 2, ids[0])); // B A C D
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{2, 1, 3, 4}));
    CHECK(queue->activeIndex == 0);

    CHECK(tps::multi_action::MoveActionUp(7, 2, ids[3])); // B A D C
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{2, 1, 4, 3}));
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{ids[1], ids[0], ids[3], ids[2]}));

    CHECK(tps::multi_action::MoveActionUp(7, 2, ids[0])); // A B D C
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 2, 4, 3}));

    CHECK(tps::multi_action::MoveActionDown(7, 2, ids[1])); // A D B C
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 4, 2, 3}));
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{ids[0], ids[3], ids[1], ids[2]}));
    CHECK(!tps::multi_action::MoveActionUp(7, 2, ids[0]));
    CHECK(!tps::multi_action::MoveActionDown(7, 2, ids[2]));
    queue = tps::multi_action::FindQueue(7, 2);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK((ItemIds(*queue) == std::vector<uint32_t>{ids[0], ids[3], ids[1], ids[2]}));
        CHECK(queue->items.size() == 4);
    }

    // Reordering still-pending items during execution changes the follow-up order.
    tps::multi_action::Reset();
    uint32_t runIds[4] = {};
    for (int i = 0; i < 4; ++i) {
        runIds[i] = tps::multi_action::AppendAction(5, 0, anchor, MakeAction(10 + i));
    }
    RawActionWP out{};
    CHECK(tps::multi_action::OnMountedActionCompleted(5, 0, out));
    CHECK(out.type == 11);
    CHECK(tps::multi_action::MoveActionDown(5, 0, runIds[2])); // A B D C
    queue = tps::multi_action::FindQueue(5, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{10, 11, 13, 12}));
    CHECK(queue->activeIndex == 1);
    CHECK(tps::multi_action::MoveActionUp(5, 0, runIds[2])); // A B C D
    CHECK(tps::multi_action::MoveActionDown(5, 0, runIds[2])); // A B D C again
    queue = tps::multi_action::FindQueue(5, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{10, 11, 13, 12}));
    CHECK(queue->activeIndex == 1);
    CHECK(tps::multi_action::OnMountedActionCompleted(5, 0, out));
    CHECK(out.type == 13);
    CHECK(tps::multi_action::OnMountedActionCompleted(5, 0, out));
    CHECK(out.type == 12);
    CHECK(!tps::multi_action::OnMountedActionCompleted(5, 0, out));
}

void TestClearTrooperQueues() {
    tps::multi_action::Reset();
    const Vec3 anchor{3.0f, 4.0f, 5.0f};
    uint32_t lastIssued = 0;
    lastIssued = tps::multi_action::AppendAction(1, 0, anchor, MakeAction(1));
    lastIssued = tps::multi_action::AppendAction(1, 0, anchor, MakeAction(2));
    lastIssued = tps::multi_action::AppendAction(1, 5, anchor, MakeAction(3));
    lastIssued = tps::multi_action::AppendAction(2, 0, anchor, MakeAction(4));
    lastIssued = tps::multi_action::AppendAction(2, 1, anchor, MakeAction(5));
    RawActionWP out{};
    CHECK(tps::multi_action::OnMountedActionCompleted(1, 0, out));
    CHECK(!tps::multi_action::OnMountedActionCompleted(1, 5, out));
    CHECK(tps::multi_action::FindQueue(1, 0) != nullptr);
    CHECK(tps::multi_action::FindQueue(1, 5) != nullptr);
    const WaypointActionQueue* completed = tps::multi_action::FindQueue(1, 5);
    CHECK(completed != nullptr && completed->completed);

    tps::multi_action::ClearTrooperQueues(1);
    CHECK(tps::multi_action::FindQueue(1, 0) == nullptr);
    CHECK(tps::multi_action::FindQueue(1, 5) == nullptr);
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchor));
    CHECK(!tps::multi_action::OnMountedActionCompleted(1, 5, out));
    auto all = tps::multi_action::GetAllQueues();
    CHECK(all.size() == 2);
    if (all.size() == 2) {
        CHECK(all[0].trooperId == 2 && all[0].wpIndex == 0);
        CHECK(all[1].trooperId == 2 && all[1].wpIndex == 1);
    }
    const uint32_t afterClear = tps::multi_action::AppendAction(2, 0, anchor, MakeAction(6));
    CHECK(afterClear > lastIssued);
    CHECK(afterClear != 0);
    tps::multi_action::ClearTrooperQueues(999);
    CHECK(tps::multi_action::GetAllQueues().size() == 2);
    tps::multi_action::ClearTrooperQueues(2);
    CHECK(tps::multi_action::GetAllQueues().empty());
    CHECK(tps::multi_action::FindQueue(2, 0) == nullptr);
    CHECK(tps::multi_action::FindQueue(2, 1) == nullptr);
    std::vector<WaypointActionQueue> decoded;
    CHECK(tps::multi_action::DecodeAllQueues(tps::multi_action::EncodeAllQueues(), decoded));
    CHECK(decoded.empty());
}

void TestClearQueueIsolation() {
    tps::multi_action::Reset();
    const Vec3 anchorA{3.0f, 4.0f, 5.0f};
    const Vec3 anchorB{-2.0f, 1.5f, 0.25f};
    const uint32_t first = tps::multi_action::AppendAction(1, 0, anchorA, MakeAction(1));
    const uint32_t second = tps::multi_action::AppendAction(1, 0, anchorA, MakeAction(2));
    const uint32_t third = tps::multi_action::AppendAction(1, 2, anchorB, MakeAction(3));
    const uint32_t fourth = tps::multi_action::AppendAction(2, 0, anchorB, MakeAction(4));
    CHECK(first == 1 && second == 2 && third == 3 && fourth == 4);

    RawActionWP consumed{};
    CHECK(tps::multi_action::TryConsumePendingMount(1, 0, anchorA, consumed));
    CHECK(consumed.type == 1);
    CHECK(!tps::multi_action::TryConsumePendingMount(1, 0, anchorA, consumed));

    CHECK(!tps::multi_action::ClearQueue(1, 1));
    CHECK(!tps::multi_action::ClearQueue(99, 0));
    CHECK(!tps::multi_action::ClearQueue(1, -1));
    CHECK(tps::multi_action::ClearQueue(1, 2));
    CHECK(!tps::multi_action::ClearQueue(1, 2));
    CHECK(tps::multi_action::FindQueue(1, 2) == nullptr);

    const WaypointActionQueue* kept = tps::multi_action::FindQueue(1, 0);
    CHECK(kept != nullptr);
    if (kept) {
        CHECK(kept->activeIndex == 0);
        CHECK(!kept->completed);
        CHECK((ItemIds(*kept) == std::vector<uint32_t>{first, second}));
    }
    CHECK(!tps::multi_action::TryConsumePendingMount(1, 0, anchorA, consumed));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchorA));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 2, anchorB));

    RawActionWP probe{};
    probe.type = 987;
    CHECK(!tps::multi_action::TryConsumePendingMount(1, 2, anchorB, probe));
    CHECK(!tps::multi_action::OnMountedActionCompleted(1, 2, probe));
    CHECK(probe.type == 987);

    const WaypointActionQueue* other = tps::multi_action::FindQueue(2, 0);
    CHECK(other != nullptr);
    if (other) {
        CHECK(other->items.size() == 1);
        if (other->items.size() == 1) CHECK(other->items[0].queueItemId == fourth);
    }
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(2, 0, anchorB));
    CHECK(tps::multi_action::TryConsumePendingMount(2, 0, anchorB, probe));
    CHECK(probe.type == 4);

    CHECK(tps::multi_action::ClearQueue(1, 0));
    CHECK(!tps::multi_action::ClearQueue(1, 0));
    CHECK(tps::multi_action::FindQueue(1, 0) == nullptr);
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchorA));

    auto remaining = tps::multi_action::GetAllQueues();
    CHECK(remaining.size() == 1);
    if (remaining.size() == 1) {
        CHECK(remaining[0].trooperId == 2);
        CHECK(remaining[0].wpIndex == 0);
    }
    CHECK(!tps::multi_action::OnMountedActionCompleted(2, 0, probe));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(2, 0, anchorB));
    CHECK(tps::multi_action::ClearQueue(2, 0));
    CHECK(tps::multi_action::GetAllQueues().empty());

    const uint32_t fifth = tps::multi_action::AppendAction(3, 4, anchorA, MakeAction(5));
    CHECK(fifth == 5);
}

void TestReplaceAllQueuesAndResync() {
    tps::multi_action::Reset();
    const Vec3 anchor{1.5f, -2.5f, 3.5f};
    QueuedAction a = MakeAction(21);
    a.queueItemId = 5;
    QueuedAction b = MakeAction(22);
    b.queueItemId = 900;
    QueuedAction c = MakeAction(23);
    c.queueItemId = 7;
    WaypointActionQueue later;
    later.trooperId = 9;
    later.wpIndex = 4;
    later.anchorPos = anchor;
    later.activeIndex = 0;
    later.items = {a, b, c};
    WaypointActionQueue earlier;
    earlier.trooperId = 2;
    earlier.wpIndex = -3;
    earlier.anchorPos = Vec3{-1.0f, 0.0f, 1.0f};
    const uint32_t earlierId = tps::multi_action::AppendAction(77, 0, anchor, MakeAction(24));
    tps::multi_action::Reset();
    QueuedAction only = MakeAction(25);
    only.queueItemId = earlierId;
    earlier.items = {only};
    tps::multi_action::ReplaceAllQueues({later, earlier});
    const auto all = tps::multi_action::GetAllQueues();
    CHECK(all.size() == 2);
    if (all.size() == 2) {
        CHECK(SameQueue(all[0], earlier));
        CHECK(SameQueue(all[1], later));
    }
    CHECK(tps::multi_action::FindQueue(77, 0) == nullptr);
    const WaypointActionQueue* found = tps::multi_action::FindQueue(9, 4);
    CHECK(found != nullptr);
    if (found) CHECK(SameQueue(*found, later));
    const uint32_t afterResync = tps::multi_action::AppendAction(50, 1, anchor, MakeAction(26));
    CHECK(afterResync == 901);

    // The allocator never reuses an ID already issued in this session.
    tps::multi_action::Reset();
    for (int i = 0; i < 10; ++i) {
        tps::multi_action::AppendAction(1, 0, anchor, MakeAction(30 + i));
    }
    tps::multi_action::ReplaceAllQueues({earlier});
    const uint32_t continued = tps::multi_action::AppendAction(1, 0, anchor, MakeAction(40));
    CHECK(continued == 11);
    CHECK(continued > earlierId);

    // Duplicate keys are collapsed deterministically; the last supplied snapshot wins.
    tps::multi_action::Reset();
    WaypointActionQueue firstDup;
    firstDup.trooperId = 3;
    firstDup.wpIndex = 1;
    QueuedAction dupA = MakeAction(61);
    dupA.queueItemId = 1000;
    firstDup.items = {dupA};
    WaypointActionQueue secondDup;
    secondDup.trooperId = 3;
    secondDup.wpIndex = 1;
    QueuedAction dupB = MakeAction(62);
    dupB.queueItemId = 200;
    secondDup.items = {dupB};
    tps::multi_action::ReplaceAllQueues({firstDup, secondDup});
    const auto collapsed = tps::multi_action::GetAllQueues();
    CHECK(collapsed.size() == 1);
    if (collapsed.size() == 1) {
        CHECK(collapsed[0].items.size() == 1);
        if (collapsed[0].items.size() == 1) {
            CHECK(collapsed[0].items[0].actionType == 62);
            CHECK(collapsed[0].items[0].queueItemId == 200);
        }
    }
    CHECK(tps::multi_action::AppendAction(3, 1, anchor, MakeAction(63)) == 201);
}

void TestShouldHoldConditions() {
    tps::multi_action::Reset();
    const Vec3 anchor{2.0f, 4.0f, 6.0f};
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchor));
    tps::multi_action::AppendAction(1, 0, anchor, MakeAction(1));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchor));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.2f, 4.0f, 6.2f}));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.0f, 4.0f, 6.36f}));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.0f, 104.0f, 6.0f}));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.25f, 4.0f, 6.0f}, 0.25f));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.26f, 4.0f, 6.0f}, 0.25f));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, anchor, -1.0f));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 1, anchor));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(2, 0, anchor));

    WaypointActionQueue completedEarly;
    completedEarly.trooperId = 3;
    completedEarly.wpIndex = 5;
    completedEarly.completed = true;
    completedEarly.activeIndex = 0;
    completedEarly.items = {MakeAction(2)};
    WaypointActionQueue atEnd;
    atEnd.trooperId = 3;
    atEnd.wpIndex = 6;
    atEnd.completed = false;
    atEnd.activeIndex = 2;
    atEnd.items = {MakeAction(3), MakeAction(4)};
    WaypointActionQueue pastEnd;
    pastEnd.trooperId = 3;
    pastEnd.wpIndex = 7;
    pastEnd.completed = false;
    pastEnd.activeIndex = 2;
    pastEnd.items = {MakeAction(5)};
    WaypointActionQueue emptyQueue;
    emptyQueue.trooperId = 3;
    emptyQueue.wpIndex = 8;
    emptyQueue.completed = false;
    emptyQueue.activeIndex = 0;
    tps::multi_action::ReplaceAllQueues({completedEarly, atEnd, pastEnd, emptyQueue});
    const Vec3 origin{};
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 5, origin));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 6, origin));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 7, origin));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 8, origin));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 9, origin));
    RawActionWP out{};
    CHECK(!tps::multi_action::OnMountedActionCompleted(3, 5, out));
    const WaypointActionQueue* done = tps::multi_action::FindQueue(3, 5);
    CHECK(done != nullptr && done->activeIndex == 0);
    CHECK(!tps::multi_action::OnMountedActionCompleted(3, 6, out));
    const WaypointActionQueue* ended = tps::multi_action::FindQueue(3, 6);
    CHECK(ended != nullptr && ended->completed && ended->activeIndex == 2);
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(3, 6, origin));
}

void TestPendingMountLifecycle() {
    tps::multi_action::Reset();
    const Vec3 anchor{10.5f, -20.25f, 3.0f};
    const uint32_t first = tps::multi_action::AppendAction(500, 3, anchor, MakeAction(1));
    const uint32_t second = tps::multi_action::AppendAction(500, 3, anchor, MakeAction(2));
    const uint32_t third = tps::multi_action::AppendAction(500, 3, anchor, MakeAction(3));
    CHECK(first == 1 && second == 2 && third == 3);

    RawActionWP out{};
    out.type = 777;
    out.targetId = 0xBADu;
    out.flags = 0xDEADBEEFu;
    out.state = 42;
    out.ownerId = 999;
    out.wpIndex = -7;
    out.origin = Vec3{9.0f, 8.0f, 7.0f};
    out.gocode = -99;
    out.inventoryItem = -4;
    out.waitForClearTime = 111;
    out._pad = 9;
    const RawActionWP untouched = out;
    const Vec3 outsideDefault{anchor.x + 0.46f, anchor.y, anchor.z};
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 3, outsideDefault, out));
    CHECK(SameRawAction(out, untouched));
    CHECK(!tps::multi_action::TryConsumePendingMount(499, 3, anchor, out));
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 2, anchor, out));
    CHECK(SameRawAction(out, untouched));

    // Arrival uses 2D X-Z ground-plane distance (Y elevation ignored); the first active item is mounted exactly once.
    CHECK(tps::multi_action::TryConsumePendingMount(
        500, 3, Vec3{anchor.x, anchor.y + 500.0f, anchor.z}, out));
    QueuedAction expectedFirst = MakeAction(1);
    expectedFirst.queueItemId = first;
    CheckMappedRaw(out, expectedFirst, 500, 3, anchor);
    const RawActionWP firstMapped = out;
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 3, anchor, out));
    CHECK(SameRawAction(out, firstMapped));

    // Completion hands off the second item and records it as mounted.
    RawActionWP next{};
    next.type = -55;
    next.flags = 0xDEADBEEFu;
    CHECK(tps::multi_action::OnMountedActionCompleted(500, 3, next));
    QueuedAction expectedSecond = MakeAction(2);
    expectedSecond.queueItemId = second;
    CheckMappedRaw(next, expectedSecond, 500, 3, anchor);
    RawActionWP probe = next;
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 3, anchor, probe));
    CHECK(SameRawAction(probe, next));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));

    // Completion hands off the third item without a duplicate pending mount either.
    CHECK(tps::multi_action::OnMountedActionCompleted(500, 3, next));
    QueuedAction expectedThird = MakeAction(3);
    expectedThird.queueItemId = third;
    CheckMappedRaw(next, expectedThird, 500, 3, anchor);
    probe = next;
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 3, anchor, probe));
    CHECK(SameRawAction(probe, next));
    const RawActionWP lastMapped = next;

    CHECK(!tps::multi_action::OnMountedActionCompleted(500, 3, next));
    CHECK(SameRawAction(next, lastMapped));
    CHECK(!tps::multi_action::TryConsumePendingMount(500, 3, anchor, out));
    CHECK(SameRawAction(out, firstMapped));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 3);
        CHECK(queue->items.size() == 3);
    }

    // Custom radius gates mounting; non-positive radius never consumes.
    tps::multi_action::Reset();
    const Vec3 otherAnchor{-4.0f, 7.5f, 2.0f};
    tps::multi_action::AppendAction(7, 0, otherAnchor, MakeAction(40));
    RawActionWP a{};
    a.type = 888;
    const RawActionWP aSentinel = a;
    CHECK(!tps::multi_action::TryConsumePendingMount(
        7, 0, Vec3{otherAnchor.x + 0.45f, otherAnchor.y, otherAnchor.z}, a, 0.2f));
    CHECK(SameRawAction(a, aSentinel));
    CHECK(!tps::multi_action::TryConsumePendingMount(7, 0, otherAnchor, a, -1.0f));
    CHECK(SameRawAction(a, aSentinel));
    CHECK(tps::multi_action::TryConsumePendingMount(
        7, 0, Vec3{otherAnchor.x + 0.1f, otherAnchor.y, otherAnchor.z}, a, 0.2f));
    CHECK(a.type == 40);
    CHECK(!tps::multi_action::TryConsumePendingMount(7, 0, otherAnchor, a, 0.2f));
    RawActionWP none{};
    CHECK(!tps::multi_action::OnMountedActionCompleted(7, 0, none));
    CHECK(none.type == 0);
    CHECK(!tps::multi_action::TryConsumePendingMount(7, 0, otherAnchor, a, 0.2f));
}

void TestPendingMountInvalidation() {
    tps::multi_action::Reset();
    const Vec3 anchor{1.0f, 2.0f, 3.0f};
    const uint32_t idA = tps::multi_action::AppendAction(42, 1, anchor, MakeAction(10));
    const uint32_t idB = tps::multi_action::AppendAction(42, 1, anchor, MakeAction(11));
    tps::multi_action::AppendAction(42, 1, anchor, MakeAction(12));
    RawActionWP out{};
    CHECK(tps::multi_action::TryConsumePendingMount(42, 1, anchor, out));
    CHECK(out.type == 10);
    CHECK(!tps::multi_action::TryConsumePendingMount(42, 1, anchor, out));

    // Moving the active item changes the active queue slot and clears mounted state.
    CHECK(tps::multi_action::MoveActionDown(42, 1, idA)); // B, A, C
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(42, 1);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->activeIndex == 0);
        CHECK(queue->items.size() == 3);
        if (queue->items.size() == 3) CHECK(queue->items[0].queueItemId == idB);
    }
    CHECK(tps::multi_action::TryConsumePendingMount(42, 1, anchor, out));
    CHECK(out.type == 11);
    CHECK(!tps::multi_action::TryConsumePendingMount(42, 1, anchor, out));

    // Restoring a snapshot initializes mounted state to -1.
    const std::vector<WaypointActionQueue> snapshot = tps::multi_action::GetAllQueues();
    CHECK(snapshot.size() == 1);
    tps::multi_action::ReplaceAllQueues(snapshot);
    RawActionWP restored{};
    CHECK(tps::multi_action::TryConsumePendingMount(42, 1, anchor, restored));
    CHECK(restored.type == 11);
    CHECK(!tps::multi_action::TryConsumePendingMount(42, 1, anchor, restored));

    // Appending or removing items invalidates the previously mounted marker.
    tps::multi_action::Reset();
    tps::multi_action::AppendAction(8, 0, anchor, MakeAction(20));
    RawActionWP item{};
    CHECK(tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    CHECK(item.type == 20);
    CHECK(!tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    const uint32_t pendingId =
        tps::multi_action::AppendAction(8, 0, anchor, MakeAction(21));
    CHECK(pendingId != 0);
    CHECK(tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    CHECK(item.type == 20);
    CHECK(!tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    CHECK(tps::multi_action::RemoveAction(8, 0, pendingId));
    CHECK(tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    CHECK(item.type == 20);
    CHECK(!tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));

    // Appending to a completed queue revives the appended tail as pending.
    CHECK(!tps::multi_action::OnMountedActionCompleted(8, 0, item));
    CHECK(!tps::multi_action::TryConsumePendingMount(8, 0, anchor, item));
    tps::multi_action::AppendAction(8, 0, anchor, MakeAction(22));
    RawActionWP revived{};
    CHECK(tps::multi_action::TryConsumePendingMount(8, 0, anchor, revived));
    CHECK(revived.type == 22);
    CHECK(!tps::multi_action::TryConsumePendingMount(8, 0, anchor, revived));

    // A next item returned by completion is already mounted for pending-mount purposes.
    tps::multi_action::Reset();
    tps::multi_action::AppendAction(60, 0, anchor, MakeAction(30));
    tps::multi_action::AppendAction(60, 0, anchor, MakeAction(31));
    RawActionWP next{};
    CHECK(tps::multi_action::OnMountedActionCompleted(60, 0, next));
    CHECK(next.type == 31);
    RawActionWP probe = next;
    CHECK(!tps::multi_action::TryConsumePendingMount(60, 0, anchor, probe));
    CHECK(SameRawAction(probe, next));
    CHECK(!tps::multi_action::OnMountedActionCompleted(60, 0, next));
    CHECK(!tps::multi_action::TryConsumePendingMount(60, 0, anchor, probe));

    // Clearing and recreating a queue starts fresh with pending mount available.
    tps::multi_action::Reset();
    tps::multi_action::AppendAction(70, 0, anchor, MakeAction(40));
    RawActionWP consumed{};
    CHECK(tps::multi_action::TryConsumePendingMount(70, 0, anchor, consumed));
    CHECK(!tps::multi_action::TryConsumePendingMount(70, 0, anchor, consumed));
    CHECK(tps::multi_action::ClearQueue(70, 0));
    tps::multi_action::AppendAction(70, 0, anchor, MakeAction(41));
    RawActionWP fresh{};
    CHECK(tps::multi_action::TryConsumePendingMount(70, 0, anchor, fresh));
    CHECK(fresh.type == 41);
    CHECK(!tps::multi_action::TryConsumePendingMount(70, 0, anchor, fresh));
}

void TestExecutionLifecycle() {
    tps::multi_action::Reset();
    const Vec3 anchor{10.5f, -20.25f, 3.0f};
    const int32_t types[4] = {1, 2, 3, 4}; // Crouch -> Reload -> Flashbang -> Kick Door
    uint32_t ids[4] = {};
    for (int i = 0; i < 4; ++i) {
        ids[i] = tps::multi_action::AppendAction(500, 3, anchor, MakeAction(types[i]));
        CHECK(ids[i] != 0);
    }
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);

    RawActionWP out{};
    out.type = -1;
    out.targetId = 0xFFFFFFFFu;
    out.flags = 0xDEADBEEFu;
    out.state = 77;
    out._pad = 9;
    out.ownerId = 12345;
    out.origin = Vec3{9.0f, 9.0f, 9.0f};
    out.wpIndex = -5;
    out.gocode = -99;
    out.inventoryItem = -4;
    out.waitForClearTime = 111;
    out.direction = Vec3{-8.0f, -8.0f, -8.0f};
    out.v1 = Vec3{-7.0f, -7.0f, -7.0f};
    out.v2 = Vec3{-6.0f, -6.0f, -6.0f};

    for (int i = 1; i < 4; ++i) {
        CHECK(tps::multi_action::OnMountedActionCompleted(500, 3, out));
        queue = tps::multi_action::FindQueue(500, 3);
        CHECK(queue != nullptr);
        if (!queue) return;
        CHECK(queue->activeIndex == i);
        CHECK(!queue->completed);
        CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
        QueuedAction expected = MakeAction(types[i]);
        expected.queueItemId = ids[i];
        CheckMappedRaw(out, expected, 500, 3, anchor);
    }

    const RawActionWP lastMapped = out;
    CHECK(!tps::multi_action::OnMountedActionCompleted(500, 3, out));
    CHECK(SameRawAction(out, lastMapped));
    queue = tps::multi_action::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->completed);
    CHECK(queue->activeIndex == 4);
    CHECK(queue->items.size() == 4);
    CHECK(queue->trooperId == 500);
    CHECK(queue->wpIndex == 3);
    CHECK(SameVec3(queue->anchorPos, anchor));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    CHECK(!tps::multi_action::OnMountedActionCompleted(500, 3, out));
    CHECK(SameRawAction(out, lastMapped));
    queue = tps::multi_action::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->activeIndex == 4);
        CHECK(queue->completed);
    }
}

void TestExecutionIsolation() {
    tps::multi_action::Reset();
    const Vec3 anchorA{1.0f, 2.0f, 3.0f};
    const Vec3 anchorB{4.0f, 5.0f, 6.0f};
    tps::multi_action::AppendAction(10, 0, anchorA, MakeAction(1));
    tps::multi_action::AppendAction(10, 0, anchorA, MakeAction(2));
    tps::multi_action::AppendAction(10, 1, anchorB, MakeAction(3));
    tps::multi_action::AppendAction(10, 1, anchorB, MakeAction(4));
    tps::multi_action::AppendAction(20, 0, anchorA, MakeAction(5));
    tps::multi_action::AppendAction(20, 0, anchorA, MakeAction(6));
    RawActionWP out{};
    CHECK(tps::multi_action::OnMountedActionCompleted(10, 1, out));
    CHECK(out.type == 4);
    CHECK(out.ownerId == 10 && out.wpIndex == 1);
    CHECK(SameVec3(out.origin, anchorB));
    const WaypointActionQueue* untouched = tps::multi_action::FindQueue(10, 0);
    CHECK(untouched != nullptr && untouched->activeIndex == 0 && !untouched->completed);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(10, 0, anchorA));
    CHECK(tps::multi_action::OnMountedActionCompleted(20, 0, out));
    CHECK(out.type == 6);
    CHECK(!tps::multi_action::OnMountedActionCompleted(20, 0, out));
    const WaypointActionQueue* other = tps::multi_action::FindQueue(20, 0);
    CHECK(other != nullptr && other->completed && other->activeIndex == 2);
    untouched = tps::multi_action::FindQueue(10, 0);
    CHECK(untouched != nullptr && untouched->activeIndex == 0 && !untouched->completed);
    CHECK(tps::multi_action::OnMountedActionCompleted(10, 0, out));
    CHECK(out.type == 2);
    CHECK(out.ownerId == 10 && out.wpIndex == 0);
    CHECK(SameVec3(out.origin, anchorA));
    CHECK(!tps::multi_action::OnMountedActionCompleted(10, 0, out));
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(10, 1, anchorB));
    CHECK(!tps::multi_action::OnMountedActionCompleted(10, 1, out));
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(10, 1, anchorB));
    CHECK(!tps::multi_action::OnMountedActionCompleted(99, 0, out));
}

std::vector<std::string> SplitTokens(const std::string& payload) {
    std::vector<std::string> tokens;
    size_t start = 0;
    while (true) {
        const size_t comma = payload.find(',', start);
        if (comma == std::string::npos) {
            tokens.push_back(payload.substr(start));
            break;
        }
        tokens.push_back(payload.substr(start, comma - start));
        start = comma + 1;
    }
    return tokens;
}

std::string JoinTokens(const std::vector<std::string>& tokens) {
    std::string result;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (i != 0) result.push_back(',');
        result += tokens[i];
    }
    return result;
}

std::string ReplaceToken(const std::string& payload, size_t index, const std::string& value) {
    auto tokens = SplitTokens(payload);
    if (index < tokens.size()) tokens[index] = value;
    return JoinTokens(tokens);
}

std::string RemoveToken(const std::string& payload, size_t index) {
    auto tokens = SplitTokens(payload);
    if (index < tokens.size()) tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(index));
    return JoinTokens(tokens);
}

void ExpectRejected(const std::string& payload, const std::string& label) {
    WaypointActionQueue sentinel;
    sentinel.trooperId = 77;
    sentinel.wpIndex = 3;
    sentinel.completed = true;
    sentinel.activeIndex = 1;
    sentinel.items = {MakeAction(9)};
    sentinel.items[0].queueItemId = 4242;
    std::vector<WaypointActionQueue> out{sentinel};
    const bool accepted = tps::multi_action::DecodeAllQueues(payload, out);
    ++g_checks;
    if (accepted || out.size() != 1 || !SameQueue(out[0], sentinel)) {
        ++g_failures;
        std::cerr << "FAIL malformed payload accepted or output modified: " << label << '\n';
    }
}

void TestCodecRoundTripAllFields() {
    tps::multi_action::Reset();
    const float qnan = FloatFromBits(0x7fc12345u);
    const float negQnan = FloatFromBits(0xffc00001u);
    const float negZero = FloatFromBits(0x80000000u);
    const float denormal = FloatFromBits(0x00000001u);
    const float posInf = FloatFromBits(0x7f800000u);
    const float negInf = FloatFromBits(0xff800000u);
    const float maxFloat = FloatFromBits(0x7f7fffffu);
    const float minFloat = FloatFromBits(0xff7fffffu);

    WaypointActionQueue defaults;
    CHECK(defaults.trooperId == 0);
    CHECK(defaults.wpIndex == -1);
    CHECK(defaults.activeIndex == 0);
    CHECK(!defaults.completed);
    CHECK(defaults.items.empty());

    WaypointActionQueue rich;
    rich.trooperId = 42;
    rich.wpIndex = 7;
    rich.anchorPos = Vec3{1.25f, -2.5f, 3.75f};
    rich.activeIndex = 1;
    rich.completed = false;

    QueuedAction a0;
    a0.queueItemId = 4000000000u;
    a0.actionType = std::numeric_limits<int32_t>::min();
    a0.targetEntityId = std::numeric_limits<uint32_t>::max();
    a0.inventoryItem = std::numeric_limits<int32_t>::max();
    a0.direction = Vec3{qnan, negZero, denormal};
    a0.targetPos = Vec3{posInf, negInf, maxFloat};
    a0.extraVec = Vec3{minFloat, negQnan, -0.0f};
    a0.goCode = -123456789;
    a0.waitForClearTime = std::numeric_limits<int16_t>::min();

    QueuedAction a1;
    a1.queueItemId = 3999999999u;
    a1.actionType = std::numeric_limits<int32_t>::max();
    a1.targetEntityId = 0u;
    a1.inventoryItem = std::numeric_limits<int32_t>::min();
    a1.direction = Vec3{0.1f, -0.2f, 3.1415927f};
    a1.targetPos = Vec3{-12345.678f, 1.0e-30f, 6.02e23f};
    a1.extraVec = Vec3{-1.0f, 2.5f, 0.33333334f};
    a1.goCode = 2147483647;
    a1.waitForClearTime = std::numeric_limits<int16_t>::max();
    rich.items = {a0, a1};

    WaypointActionQueue extreme;
    extreme.trooperId = std::numeric_limits<uint32_t>::max();
    extreme.wpIndex = std::numeric_limits<int32_t>::min();
    extreme.anchorPos = Vec3{denormal, posInf, negInf};
    extreme.activeIndex = 2;
    extreme.completed = true;
    QueuedAction b0 = MakeAction(77);
    b0.queueItemId = 0;
    b0.actionType = -77;
    QueuedAction b1 = MakeAction(78);
    b1.queueItemId = 3000000000u;
    extreme.items = {b0, b1};

    const std::vector<WaypointActionQueue> input{rich, extreme, defaults};
    tps::multi_action::ReplaceAllQueues(input);
    const std::vector<WaypointActionQueue> expected{defaults, rich, extreme};
    const auto before = tps::multi_action::GetAllQueues();
    CHECK(SameQueueList(before, expected));

    const std::string payload = tps::multi_action::EncodeAllQueues();
    CHECK(payload == tps::multi_action::EncodeAllQueues());
    CHECK(payload.rfind("MAQ1,", 0) == 0);
    CHECK(payload.size() > 5 && payload.compare(payload.size() - 4, 4, ",END") == 0);
    for (unsigned char c : payload) {
        CHECK(c >= 0x20 && c <= 0x7e);
        CHECK(c != '\r' && c != '\n' && c != '\0');
    }
    CHECK(payload.find(' ') == std::string::npos);

    std::vector<WaypointActionQueue> decoded(1, defaults);
    CHECK(tps::multi_action::DecodeAllQueues(payload, decoded));
    CHECK(SameQueueList(decoded, expected));
    const std::string reencoded = tps::multi_action::EncodeAllQueues();
    CHECK(reencoded == payload);

    // Round-trip through a fresh state and verify every stored item field bit-for-bit.
    tps::multi_action::Reset();
    tps::multi_action::AppendAction(1, 1, Vec3{9.0f, 9.0f, 9.0f}, MakeAction(123));
    std::vector<WaypointActionQueue> secondDecode;
    CHECK(tps::multi_action::DecodeAllQueues(payload, secondDecode));
    CHECK(SameQueueList(secondDecode, expected));
    CHECK(secondDecode.size() == 3);
    if (secondDecode.size() == 3 && secondDecode[1].items.size() == 2) {
        CHECK(FloatBits(secondDecode[1].items[0].direction.x) == 0x7fc12345u);
        CHECK(FloatBits(secondDecode[1].items[0].direction.y) == 0x80000000u);
        CHECK(FloatBits(secondDecode[1].items[0].direction.z) == 0x00000001u);
        CHECK(FloatBits(secondDecode[1].items[0].targetPos.x) == 0x7f800000u);
        CHECK(FloatBits(secondDecode[1].items[0].targetPos.y) == 0xff800000u);
        CHECK(FloatBits(secondDecode[1].items[0].extraVec.y) == 0xffc00001u);
    }
    tps::multi_action::ReplaceAllQueues(secondDecode);
    CHECK(SameQueueList(tps::multi_action::GetAllQueues(), expected));
    CHECK(tps::multi_action::EncodeAllQueues() == payload);
    const uint32_t nextId = tps::multi_action::AppendAction(55, 1, Vec3{}, MakeAction(90));
    CHECK(nextId == 4000000001u);
}

void TestCodecRuntimeContinuation() {
    tps::multi_action::Reset();
    const Vec3 anchor{3.25f, -4.5f, 6.75f};
    const uint32_t a = tps::multi_action::AppendAction(70, 2, anchor, MakeAction(11));
    const uint32_t b = tps::multi_action::AppendAction(70, 2, anchor, MakeAction(12));
    const uint32_t c = tps::multi_action::AppendAction(70, 2, anchor, MakeAction(13));
    CHECK(a < b && b < c);
    RawActionWP out{};
    CHECK(tps::multi_action::OnMountedActionCompleted(70, 2, out));
    CHECK(out.type == 12);
    const std::string midPayload = tps::multi_action::EncodeAllQueues();
    CHECK(midPayload != "MAQ1,0,END");
    std::vector<WaypointActionQueue> decoded;
    CHECK(tps::multi_action::DecodeAllQueues(midPayload, decoded));
    CHECK(decoded.size() == 1);
    if (decoded.size() == 1) {
        CHECK(decoded[0].activeIndex == 1);
        CHECK(!decoded[0].completed);
        CHECK(decoded[0].items.size() == 3);
        if (decoded[0].items.size() == 3) {
            CHECK(decoded[0].items[0].queueItemId == a);
            CHECK(decoded[0].items[1].queueItemId == b);
            CHECK(decoded[0].items[2].queueItemId == c);
        }
    }
    tps::multi_action::ReplaceAllQueues(decoded);
    CHECK(tps::multi_action::ShouldHoldTrooperAtWaypoint(70, 2, anchor));
    RawActionWP next{};
    CHECK(tps::multi_action::OnMountedActionCompleted(70, 2, next));
    CHECK(next.type == 13);
    QueuedAction expected = MakeAction(13);
    expected.queueItemId = c;
    CheckMappedRaw(next, expected, 70, 2, anchor);
    CHECK(!tps::multi_action::OnMountedActionCompleted(70, 2, next));
    const WaypointActionQueue* queue = tps::multi_action::FindQueue(70, 2);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 3);
    const std::string finalPayload = tps::multi_action::EncodeAllQueues();
    std::vector<WaypointActionQueue> finalDecoded;
    CHECK(tps::multi_action::DecodeAllQueues(finalPayload, finalDecoded));
    CHECK(finalDecoded.size() == 1);
    if (finalDecoded.size() == 1) {
        CHECK(finalDecoded[0].completed);
        CHECK(finalDecoded[0].activeIndex == 3);
    }
    CHECK(tps::multi_action::AppendAction(70, 2, anchor, MakeAction(14)) == c + 1);
}

void TestCodecMalformedPayloads() {
    tps::multi_action::Reset();
    const Vec3 anchor{1.0f, 2.0f, 3.0f};
    const uint32_t id = tps::multi_action::AppendAction(8, 1, anchor, MakeAction(55));
    CHECK(id == 1);
    const std::string valid = tps::multi_action::EncodeAllQueues();
    const auto tokens = SplitTokens(valid);
    CHECK(tokens.size() == 26);
    if (tokens.size() != 26) return;
    CHECK(tokens[0] == "MAQ1");
    CHECK(tokens[1] == "1");
    CHECK(tokens[25] == "END");
    // Token index map: 0 magic, 1 queueCount, 2..9 queue header, 10..24 item, 25 terminator.
    CHECK(tokens[2] == "8");
    CHECK(tokens[3] == "1");
    CHECK(tokens[7] == "0");
    CHECK(tokens[8] == "0");
    CHECK(tokens[9] == "1");
    CHECK(tokens[24] == "277");

    const std::string nulTerminated = valid + std::string(1, '\0');
    ExpectRejected("", "empty");
    const char* structural[] = {
        "MAQ1",         "MAQ1,",          "MAQ1,0",          "MAQ1,0,",          "MAQ1,0,END,",
        "MAQ1,0,END,1", "MAQ1,0,END,END", "MAQ1,0,END ",     " MAQ1,0,END",      "MAQ1,0,END\r\n",
        "MAQ1,0,END\n", "MAQ1,0,END\t",    "MAQ1;0;END",      "MAQ1 0 END",       "MAQ1,0,end",
        "maq1,0,END",   "MAQ2,0,END",      ",MAQ1,0,END",     "MAQ1,,END",        "MAQ1,0,END,,",
        "MAQ1,-1,END",  "MAQ1,+0,END",     "MAQ1,00,END",     "MAQ1,0.0,END",     "MAQ1,0 ",
        "MAQ1,4294967296,END", "MAQ1,999999999999999999999,END", "MAQ1,1,END", "MAQ1,2,END",
        "MAQ1,4294967295,END",
    };
    for (const char* payload : structural) ExpectRejected(payload, payload);
    ExpectRejected(nulTerminated, "embedded/trailing NUL");
    ExpectRejected(valid + ",0", "extra token after terminator");
    ExpectRejected(valid + ",END", "duplicate terminator");
    ExpectRejected(valid + " ", "trailing space");
    ExpectRejected(valid + ",", "trailing comma");
    ExpectRejected(valid + "\n", "trailing newline");
    ExpectRejected("x" + valid, "leading garbage");
    ExpectRejected(valid.substr(0, valid.size() - 1), "missing terminator character");

    // Every proper prefix of a canonical payload is incomplete.
    for (size_t length = 0; length < valid.size(); ++length) {
        ExpectRejected(valid.substr(0, length), "proper prefix of length " + std::to_string(length));
    }
    // Every token is mandatory, and no token may be empty.
    for (size_t i = 0; i < tokens.size(); ++i) {
        ExpectRejected(RemoveToken(valid, i), "missing token " + std::to_string(i));
        ExpectRejected(ReplaceToken(valid, i, ""), "empty token " + std::to_string(i));
        ExpectRejected(ReplaceToken(valid, i, "x"), "non-numeric token " + std::to_string(i));
    }

    const std::vector<std::pair<size_t, std::string>> badTokens = {
        {0, "MAQ2"}, {0, "MAQ10"}, {0, "maq1"}, {0, "MAQ1 "},
        {1, "-1"}, {1, "+1"}, {1, "01"}, {1, "abc"}, {1, "4294967296"}, {1, "99999999999999999999"},
        {1, " 1"}, {1, "1 "}, {1, "0x1"}, {1, "1.0"},
        {2, "-1"}, {2, "+1"}, {2, "01"}, {2, "abc"}, {2, "4294967296"},
        {3, "2147483648"}, {3, "-2147483649"}, {3, "--1"}, {3, "-0"}, {3, "-01"}, {3, "abc"},
        {3, "+1"}, {3, "1.5"},
        {4, "0000000"}, {4, "000000000"}, {4, "gggggggg"}, {4, "0000000G"}, {4, "ABCDEF12"},
        {4, "0000000 "}, {4, "+0000000"}, {4, "0000000\n"},
        {7, "-1"}, {7, "2"}, {7, "01"}, {7, "+0"}, {7, "abc"}, {7, "2147483648"},
        {8, "2"}, {8, "true"}, {8, "-1"}, {8, "01"}, {8, "False"},
        {9, "-1"}, {9, "+1"}, {9, "02"}, {9, "abc"}, {9, "4294967296"}, {9, "2"}, {9, "0"},
        {10, "-1"}, {10, "+1"}, {10, "01"}, {10, "abc"}, {10, "4294967296"},
        {11, "2147483648"}, {11, "-2147483649"}, {11, "1.5"}, {11, "+1"}, {11, "abc"},
        {12, "-1"}, {12, "+1"}, {12, "01"}, {12, "abc"}, {12, "4294967296"},
        {13, "2147483648"}, {13, "+1"}, {13, "01"}, {13, "abc"}, {13, "1.5"},
        {23, "2147483648"}, {23, "-2147483649"}, {23, "+1"}, {23, "-0"}, {23, "abc"},
        {24, "32768"}, {24, "-32769"}, {24, "+1"}, {24, "-0"}, {24, "abc"}, {24, "1.0"},
    };
    for (const auto& mutation : badTokens) {
        ExpectRejected(ReplaceToken(valid, mutation.first, mutation.second),
                       "token " + std::to_string(mutation.first) + " -> " + mutation.second);
    }
    for (size_t index = 14; index <= 22; ++index) {
        for (const char* bad : {"0000000", "000000000", "abcdefg", "ABCDEF12", "0000000g",
                                "0000000 ", "+0000000", "-0000000"}) {
            ExpectRejected(ReplaceToken(valid, index, bad),
                           "float token " + std::to_string(index) + " -> " + bad);
        }
    }
    // Commas are the only accepted delimiters.
    ExpectRejected(ReplaceToken(valid, 5, "00000000;"), "wrong inner delimiter");
    ExpectRejected(valid.substr(0, valid.find(',')) + ";" + valid.substr(valid.find(',') + 1),
                   "wrong header delimiter");

    // Neither failed decodes nor random garbage may touch the output vector or crash.
    uint32_t state = 0x12345678u;
    for (int i = 0; i < 128; ++i) {
        state = state * 1664525u + 1013904223u;
        const size_t length = static_cast<size_t>(state % 64u);
        std::string garbage = "BAD";
        for (size_t j = 0; j < length; ++j) {
            state = state * 1664525u + 1013904223u;
            garbage.push_back(static_cast<char>(state >> 24));
        }
        ExpectRejected(garbage, "deterministic garbage " + std::to_string(i));
    }

    // Sanity: the untouched canonical payload still decodes.
    std::vector<WaypointActionQueue> decoded;
    CHECK(tps::multi_action::DecodeAllQueues(valid, decoded));
    CHECK(decoded.size() == 1);
    if (decoded.size() == 1) {
        CHECK(decoded[0].trooperId == 8);
        CHECK(decoded[0].wpIndex == 1);
        CHECK(decoded[0].items.size() == 1);
        if (decoded[0].items.size() == 1) {
            CHECK(decoded[0].items[0].queueItemId == id);
            CHECK(decoded[0].items[0].actionType == 55);
        }
    }
}

void Run(const char* name, void (*test)()) {
    const int before = g_failures;
    test();
    if (g_failures == before) {
        std::cout << "[PASS] " << name << '\n';
    } else {
        std::cout << "[FAIL] " << name << '\n';
    }
}

} // namespace

int main() {
    Run("empty_and_reset", TestEmptyAndReset);
    Run("append_sequence", TestAppendSequence);
    Run("queue_ordering", TestQueueOrdering);
    Run("explicit_ids_and_monotonic_allocator", TestExplicitItemIdsAndMonotonicAllocator);
    Run("append_resets_completed", TestAppendResetsCompleted);
    Run("remove_and_active_index", TestRemoveAndActiveIndex);
    Run("remove_erases_empty_queue", TestRemoveErasesEmptyQueue);
    Run("move_up_down_and_boundaries", TestMoveUpDownAndBoundaries);
    Run("clear_trooper_queues", TestClearTrooperQueues);
    Run("clear_queue_isolation", TestClearQueueIsolation);
    Run("replace_all_and_resync", TestReplaceAllQueuesAndResync);
    Run("should_hold_conditions", TestShouldHoldConditions);
    Run("pending_mount_lifecycle", TestPendingMountLifecycle);
    Run("pending_mount_invalidation", TestPendingMountInvalidation);
    Run("execution_lifecycle", TestExecutionLifecycle);
    Run("execution_isolation", TestExecutionIsolation);
    Run("codec_round_trip_all_fields", TestCodecRoundTripAllFields);
    Run("codec_runtime_continuation", TestCodecRuntimeContinuation);
    Run("codec_malformed_payloads", TestCodecMalformedPayloads);
    std::cout << (g_failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED") << ": " << g_checks
              << " checks, " << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
