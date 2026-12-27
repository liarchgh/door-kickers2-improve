#include "features/multi_action.h"

#include <cstddef>
#include <cmath>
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
namespace ma = tps::multi_action;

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
        a.completed != b.completed || a.hasNativeFirst != b.hasNativeFirst ||
        a.items.size() != b.items.size()) {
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
    CHECK(tps::multi_action::EncodeAllQueues() == "MAQ2,0,END");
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
    CHECK(!tps::multi_action::ShouldHoldTrooperAtWaypoint(1, 0, Vec3{2.0f, 4.0f, 6.56f}));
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
    sentinel.hasNativeFirst = true;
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
    CHECK(!defaults.hasNativeFirst);
    CHECK(defaults.items.empty());

    WaypointActionQueue rich;
    rich.trooperId = 42;
    rich.wpIndex = 7;
    rich.anchorPos = Vec3{1.25f, -2.5f, 3.75f};
    rich.activeIndex = 1;
    rich.completed = false;
    rich.hasNativeFirst = true;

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
    extreme.hasNativeFirst = true;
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
    CHECK(payload.rfind("MAQ2,", 0) == 0);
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
    CHECK(midPayload != "MAQ2,0,END");
    std::vector<WaypointActionQueue> decoded;
    CHECK(tps::multi_action::DecodeAllQueues(midPayload, decoded));
    CHECK(decoded.size() == 1);
    if (decoded.size() == 1) {
        CHECK(decoded[0].activeIndex == 1);
        CHECK(!decoded[0].completed);
        CHECK(!decoded[0].hasNativeFirst);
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
        CHECK(!finalDecoded[0].hasNativeFirst);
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
    CHECK(tokens.size() == 27);
    if (tokens.size() != 27) return;
    CHECK(tokens[0] == "MAQ2");
    CHECK(tokens[1] == "1");
    CHECK(tokens[26] == "END");
    // Token index map: 0 magic, 1 queueCount, 2..10 queue header, 11..25 item, 26 terminator.
    CHECK(tokens[2] == "8");
    CHECK(tokens[3] == "1");
    CHECK(tokens[7] == "0");
    CHECK(tokens[8] == "0");
    CHECK(tokens[9] == "0");
    CHECK(tokens[10] == "1");
    CHECK(tokens[25] == "277");

    const std::string nulTerminated = valid + std::string(1, '\0');
    ExpectRejected("", "empty");
    const char* structural[] = {
        "MAQ1",         "MAQ1,",          "MAQ1,0",          "MAQ1,0,",          "MAQ1,0,END,",
        "MAQ1,0,END,1", "MAQ1,0,END,END", "MAQ1,0,END ",     " MAQ1,0,END",      "MAQ1,0,END\r\n",
        "MAQ1,0,END\n", "MAQ1,0,END\t",    "MAQ1;0;END",      "MAQ1 0 END",       "MAQ1,0,end",
        "maq1,0,END",   "MAQ3,0,END",      ",MAQ1,0,END",     "MAQ1,,END",        "MAQ1,0,END,,",
        "MAQ1,-1,END",  "MAQ1,+0,END",     "MAQ1,00,END",     "MAQ1,0.0,END",     "MAQ1,0 ",
        "MAQ1,4294967296,END", "MAQ1,999999999999999999999,END", "MAQ1,1,END", "MAQ1,2,END",
        "MAQ1,4294967295,END", "MAQ0,0,END", "MAQ10,0,END", "MAQ20,0,END", "MAQ2,1,END",
        "MAQ2,0,END,0",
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
        {0, "MAQ1"}, {0, "MAQ0"}, {0, "MAQ3"}, {0, "MAQ10"}, {0, "MAQ20"}, {0, "maq2"},
        {0, "MAQ2 "}, {0, "MAQ1 "},
        {1, "-1"}, {1, "+1"}, {1, "01"}, {1, "abc"}, {1, "4294967296"}, {1, "99999999999999999999"},
        {1, " 1"}, {1, "1 "}, {1, "0x1"}, {1, "1.0"},
        {2, "-1"}, {2, "+1"}, {2, "01"}, {2, "abc"}, {2, "4294967296"},
        {3, "2147483648"}, {3, "-2147483649"}, {3, "--1"}, {3, "-0"}, {3, "-01"}, {3, "abc"},
        {3, "+1"}, {3, "1.5"},
        {4, "0000000"}, {4, "000000000"}, {4, "gggggggg"}, {4, "0000000G"}, {4, "ABCDEF12"},
        {4, "0000000 "}, {4, "+0000000"}, {4, "0000000\n"},
        {7, "-1"}, {7, "2"}, {7, "01"}, {7, "+0"}, {7, "abc"}, {7, "2147483648"},
        {8, "2"}, {8, "true"}, {8, "-1"}, {8, "01"}, {8, "False"},
        {9, "2"}, {9, "true"}, {9, "-1"}, {9, "+1"}, {9, "01"}, {9, "02"}, {9, "00"},
        {9, "abc"}, {9, "False"}, {9, "4294967296"}, {9, "1.0"},
        {10, "-1"}, {10, "+1"}, {10, "01"}, {10, "02"}, {10, "abc"}, {10, "4294967296"},
        {10, "2"}, {10, "0"},
        {11, "-1"}, {11, "+1"}, {11, "01"}, {11, "abc"}, {11, "4294967296"},
        {12, "2147483648"}, {12, "-2147483649"}, {12, "1.5"}, {12, "+1"}, {12, "abc"},
        {13, "-1"}, {13, "+1"}, {13, "01"}, {13, "abc"}, {13, "4294967296"},
        {14, "2147483648"}, {14, "+1"}, {14, "01"}, {14, "abc"}, {14, "1.5"},
        {24, "2147483648"}, {24, "-2147483649"}, {24, "+1"}, {24, "-0"}, {24, "abc"},
        {25, "32768"}, {25, "-32769"}, {25, "+1"}, {25, "-0"}, {25, "abc"}, {25, "1.0"},
    };
    for (const auto& mutation : badTokens) {
        ExpectRejected(ReplaceToken(valid, mutation.first, mutation.second),
                       "token " + std::to_string(mutation.first) + " -> " + mutation.second);
    }
    for (size_t index = 15; index <= 23; ++index) {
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
        CHECK(!decoded[0].hasNativeFirst);
        CHECK(decoded[0].items.size() == 1);
        if (decoded[0].items.size() == 1) {
            CHECK(decoded[0].items[0].queueItemId == id);
            CHECK(decoded[0].items[0].actionType == 55);
        }
    }
}

RawActionWP MakeRawSentinel(int32_t markerType) {
    RawActionWP raw{};
    raw.type = markerType;
    raw.targetId = 0xBADu;
    raw.flags = 0xDEADBEEFu;
    raw.state = 42;
    raw.ownerId = 999;
    raw.wpIndex = -7;
    raw.origin = Vec3{9.0f, 8.0f, 7.0f};
    raw.gocode = -99;
    raw.inventoryItem = -4;
    raw.waitForClearTime = 111;
    raw._pad = 9;
    raw.direction = Vec3{-8.0f, -8.0f, -8.0f};
    raw.v1 = Vec3{-7.0f, -7.0f, -7.0f};
    raw.v2 = Vec3{-6.0f, -6.0f, -6.0f};
    return raw;
}

void TestNativeFirstAppendSuppressesHoldAndMount() {
    ma::Reset();
    const Vec3 anchor{10.5f, -2.25f, 4.75f};
    QueuedAction firstFollowUp = MakeAction(2);
    CHECK(firstFollowUp.queueItemId == 0);
    const uint32_t firstId = ma::AppendFollowUpAfterNative(900, 3, anchor, firstFollowUp);
    CHECK(firstId != 0);
    const WaypointActionQueue* queue = ma::FindQueue(900, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->trooperId == 900);
    CHECK(queue->wpIndex == 3);
    CHECK(SameVec3(queue->anchorPos, anchor));
    CHECK(queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK(queue->items.size() == 1);
    if (queue->items.size() == 1) {
        QueuedAction expected = MakeAction(2);
        expected.queueItemId = firstId;
        CHECK(SameQueuedAction(queue->items[0], expected));
    }

    // Native ActionWP #1 owns the arrival: follow-ups neither hold nor mount before it finishes.
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(900, 3, anchor));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(900, 3, anchor, 100.0f));
    const RawActionWP sentinel = MakeRawSentinel(777);
    RawActionWP out = sentinel;
    CHECK(!ma::TryConsumePendingMount(900, 3, anchor, out));
    CHECK(SameRawAction(out, sentinel));
    CHECK(!ma::TryConsumePendingMount(900, 3, anchor, out, 100.0f));
    CHECK(SameRawAction(out, sentinel));
    CHECK(!ma::TryConsumePendingMount(901, 3, anchor, out));
    CHECK(!ma::TryConsumePendingMount(900, 4, anchor, out));
    CHECK(SameRawAction(out, sentinel));

    // A second follow-up before native completion keeps the native-first flag and order.
    const uint32_t secondId = ma::AppendFollowUpAfterNative(900, 3, anchor, MakeAction(3));
    CHECK(secondId != 0 && secondId > firstId);
    queue = ma::FindQueue(900, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{firstId, secondId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{2, 3}));
    CHECK(SameVec3(queue->anchorPos, anchor));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(900, 3, anchor));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(900, 3, anchor, 100.0f));
    CHECK(!ma::TryConsumePendingMount(900, 3, anchor, out));
    CHECK(!ma::TryConsumePendingMount(900, 3, anchor, out, 100.0f));
    CHECK(SameRawAction(out, sentinel));

    // Suppression is scoped to the native-first key; a regular queue still holds and mounts.
    const Vec3 otherAnchor{-3.5f, 0.5f, 2.25f};
    const uint32_t regularId = ma::AppendAction(901, 3, otherAnchor, MakeAction(7));
    CHECK(regularId != 0 && regularId > secondId);
    const WaypointActionQueue* regular = ma::FindQueue(901, 3);
    CHECK(regular != nullptr);
    if (regular) {
        CHECK(!regular->hasNativeFirst);
        CHECK(regular->activeIndex == 0);
        CHECK(!regular->completed);
    }
    CHECK(ma::ShouldHoldTrooperAtWaypoint(901, 3, otherAnchor));
    RawActionWP regularOut = sentinel;
    CHECK(ma::TryConsumePendingMount(901, 3, otherAnchor, regularOut));
    CHECK(regularOut.type == 7);
    CHECK(!ma::TryConsumePendingMount(901, 3, otherAnchor, regularOut));
    CHECK(SameRawAction(out, sentinel));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(900, 3, anchor));
    queue = ma::FindQueue(900, 3);
    CHECK(queue != nullptr && queue->hasNativeFirst && queue->activeIndex == 0 && !queue->completed);
}

void TestNativeFirstCompletionAdvancesAndReleases() {
    ma::Reset();
    const Vec3 anchor{-6.5f, 1.25f, 3.25f};
    const uint32_t firstId = ma::AppendFollowUpAfterNative(500, 3, anchor, MakeAction(2));
    const uint32_t secondId = ma::AppendFollowUpAfterNative(500, 3, anchor, MakeAction(3));
    CHECK(firstId != 0 && secondId > firstId);
    const RawActionWP sentinel = MakeRawSentinel(777);
    RawActionWP out = sentinel;
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, out));
    CHECK(SameRawAction(out, sentinel));

    // Native Action #1 completed: flip the flag and hand off items[0] as already mounted.
    CHECK(ma::OnNativeFirstActionCompleted(500, 3, out));
    QueuedAction expectedFirst = MakeAction(2);
    expectedFirst.queueItemId = firstId;
    CheckMappedRaw(out, expectedFirst, 500, 3, anchor);
    const WaypointActionQueue* queue = ma::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{firstId, secondId}));

    // Follow-ups now hold at the anchor, but items[0] is already mounted and must not be consumed again.
    CHECK(ma::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(500, 3, Vec3{anchor.x + 0.2f, anchor.y, anchor.z - 0.2f}));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(500, 3, Vec3{anchor.x + 0.6f, anchor.y, anchor.z}));
    const RawActionWP probeSentinel = MakeRawSentinel(778);
    RawActionWP probe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, probe));
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, probe, 100.0f));
    CHECK(SameRawAction(probe, probeSentinel));
    CHECK(!ma::PromoteNativeFirstToQueue(500, 3));
    probe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, probe));
    CHECK(SameRawAction(probe, probeSentinel));
    RawActionWP repeatOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(500, 3, repeatOut));
    CHECK(SameRawAction(repeatOut, sentinel));
    queue = ma::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst && queue->activeIndex == 0 && !queue->completed &&
          queue->items.size() == 2);

    // Completing items[0] continues with items[1] and marks it mounted.
    RawActionWP next{};
    CHECK(ma::OnMountedActionCompleted(500, 3, next));
    QueuedAction expectedSecond = MakeAction(3);
    expectedSecond.queueItemId = secondId;
    CheckMappedRaw(next, expectedSecond, 500, 3, anchor);
    const RawActionWP secondRaw = next;
    queue = ma::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->activeIndex == 1);
        CHECK(!queue->completed);
        CHECK(!queue->hasNativeFirst);
        CHECK((ActionTypes(*queue) == std::vector<int32_t>{2, 3}));
    }
    CHECK(ma::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    probe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, probe));
    CHECK(SameRawAction(probe, probeSentinel));

    // Completing items[1] releases the trooper without writing another action.
    RawActionWP releaseOut = secondRaw;
    CHECK(!ma::OnMountedActionCompleted(500, 3, releaseOut));
    CHECK(SameRawAction(releaseOut, secondRaw));
    queue = ma::FindQueue(500, 3);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 2);
        CHECK(queue->items.size() == 2);
        CHECK(!queue->hasNativeFirst);
    }
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(500, 3, anchor));
    RawActionWP afterRelease = secondRaw;
    CHECK(!ma::TryConsumePendingMount(500, 3, anchor, afterRelease));
    CHECK(SameRawAction(afterRelease, secondRaw));
    CHECK(!ma::OnMountedActionCompleted(500, 3, afterRelease));
    CHECK(SameRawAction(afterRelease, secondRaw));
    CHECK(!ma::OnNativeFirstActionCompleted(500, 3, afterRelease));
    CHECK(SameRawAction(afterRelease, secondRaw));

    // A single follow-up releases immediately when its mounted action finishes.
    ma::Reset();
    const Vec3 soloAnchor{8.0f, 0.5f, -2.0f};
    const uint32_t soloId = ma::AppendFollowUpAfterNative(501, 0, soloAnchor, MakeAction(9));
    CHECK(soloId != 0);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(501, 0, soloAnchor));
    RawActionWP solo{};
    CHECK(ma::OnNativeFirstActionCompleted(501, 0, solo));
    QueuedAction expectedSolo = MakeAction(9);
    expectedSolo.queueItemId = soloId;
    CheckMappedRaw(solo, expectedSolo, 501, 0, soloAnchor);
    const RawActionWP soloRaw = solo;
    CHECK(ma::ShouldHoldTrooperAtWaypoint(501, 0, soloAnchor));
    RawActionWP soloProbe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(501, 0, soloAnchor, soloProbe));
    CHECK(SameRawAction(soloProbe, probeSentinel));
    CHECK(!ma::OnMountedActionCompleted(501, 0, solo));
    CHECK(SameRawAction(solo, soloRaw));
    queue = ma::FindQueue(501, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 1);
        CHECK(!queue->hasNativeFirst);
        CHECK(queue->items.size() == 1);
    }
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(501, 0, soloAnchor));
    soloProbe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(501, 0, soloAnchor, soloProbe));
    CHECK(SameRawAction(soloProbe, probeSentinel));
}

void TestAppendFollowUpExistingQueuePreservesState() {
    // A panel-created queue keeps hasNativeFirst=false and its mounted marker across follow-up appends.
    ma::Reset();
    const Vec3 anchor{4.25f, -1.5f, 8.0f};
    const uint32_t regularId = ma::AppendAction(10, 0, anchor, MakeAction(1));
    CHECK(regularId == 1);
    const WaypointActionQueue* queue = ma::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);

    const uint32_t followId = ma::AppendFollowUpAfterNative(10, 0, anchor, MakeAction(2));
    CHECK(followId == 2);
    queue = ma::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{regularId, followId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 2}));

    RawActionWP out{};
    CHECK(ma::TryConsumePendingMount(10, 0, anchor, out));
    QueuedAction expectedFirst = MakeAction(1);
    expectedFirst.queueItemId = regularId;
    CheckMappedRaw(out, expectedFirst, 10, 0, anchor);
    const RawActionWP firstMounted = out;
    CHECK(!ma::TryConsumePendingMount(10, 0, anchor, out));
    CHECK(SameRawAction(out, firstMounted));

    const uint32_t thirdId = ma::AppendFollowUpAfterNative(10, 0, anchor, MakeAction(3));
    CHECK(thirdId == 3);
    const RawActionWP probeSentinel = MakeRawSentinel(777);
    RawActionWP probe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(10, 0, anchor, probe));
    CHECK(SameRawAction(probe, probeSentinel));
    queue = ma::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{regularId, followId, thirdId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 2, 3}));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(10, 0, anchor));
    RawActionWP next{};
    CHECK(ma::OnMountedActionCompleted(10, 0, next));
    QueuedAction expectedFollow = MakeAction(2);
    expectedFollow.queueItemId = followId;
    CheckMappedRaw(next, expectedFollow, 10, 0, anchor);
    CHECK(ma::OnMountedActionCompleted(10, 0, next));
    QueuedAction expectedThird = MakeAction(3);
    expectedThird.queueItemId = thirdId;
    CheckMappedRaw(next, expectedThird, 10, 0, anchor);
    CHECK(!ma::OnMountedActionCompleted(10, 0, next));
    queue = ma::FindQueue(10, 0);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 3 && !queue->hasNativeFirst);

    // Appending after native completion keeps the cleared flag and does not remount items[0].
    ma::Reset();
    const uint32_t nativeFirstId = ma::AppendFollowUpAfterNative(50, 0, anchor, MakeAction(40));
    const uint32_t nativeSecondId = ma::AppendFollowUpAfterNative(50, 0, anchor, MakeAction(41));
    RawActionWP raw{};
    CHECK(ma::OnNativeFirstActionCompleted(50, 0, raw));
    CHECK(raw.type == 40);
    const uint32_t addedId = ma::AppendFollowUpAfterNative(50, 0, anchor, MakeAction(42));
    CHECK(addedId > nativeSecondId);
    queue = ma::FindQueue(50, 0);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{nativeFirstId, nativeSecondId, addedId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{40, 41, 42}));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(50, 0, anchor));
    probe = probeSentinel;
    CHECK(!ma::TryConsumePendingMount(50, 0, anchor, probe));
    CHECK(SameRawAction(probe, probeSentinel));
    CHECK(ma::OnMountedActionCompleted(50, 0, raw));
    CHECK(raw.type == 41);
    CHECK(ma::OnMountedActionCompleted(50, 0, raw));
    CHECK(raw.type == 42);
    const RawActionWP lastMapped = raw;
    CHECK(!ma::OnMountedActionCompleted(50, 0, raw));
    CHECK(SameRawAction(raw, lastMapped));
    queue = ma::FindQueue(50, 0);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 3 && !queue->hasNativeFirst);
}

void TestAppendFollowUpRevivesCompletedQueues() {
    // A completed panel queue is revived at its newly appended tail with the mounted marker reset.
    ma::Reset();
    const Vec3 anchor{3.5f, 0.25f, -4.75f};
    const uint32_t a = ma::AppendAction(20, 1, anchor, MakeAction(10));
    const uint32_t b = ma::AppendAction(20, 1, anchor, MakeAction(11));
    RawActionWP out{};
    CHECK(ma::OnMountedActionCompleted(20, 1, out));
    CHECK(out.type == 11);
    const RawActionWP lastRegular = out;
    CHECK(!ma::OnMountedActionCompleted(20, 1, out));
    CHECK(SameRawAction(out, lastRegular));
    const WaypointActionQueue* queue = ma::FindQueue(20, 1);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->completed);
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 2);

    const uint32_t c = ma::AppendFollowUpAfterNative(20, 1, anchor, MakeAction(12));
    CHECK(c > b);
    queue = ma::FindQueue(20, 1);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(!queue->completed);
    CHECK(queue->activeIndex == 2);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{a, b, c}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{10, 11, 12}));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(20, 1, anchor));
    const RawActionWP sentinel = MakeRawSentinel(777);
    RawActionWP revived = sentinel;
    CHECK(ma::TryConsumePendingMount(20, 1, anchor, revived));
    QueuedAction expectedC = MakeAction(12);
    expectedC.queueItemId = c;
    CheckMappedRaw(revived, expectedC, 20, 1, anchor);
    const RawActionWP revivedMounted = revived;
    CHECK(!ma::TryConsumePendingMount(20, 1, anchor, revived));
    CHECK(SameRawAction(revived, revivedMounted));
    RawActionWP releaseOut = lastRegular;
    CHECK(!ma::OnMountedActionCompleted(20, 1, releaseOut));
    CHECK(SameRawAction(releaseOut, lastRegular));
    queue = ma::FindQueue(20, 1);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 3 && !queue->hasNativeFirst);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(20, 1, anchor));

    // A native-first queue that finished all follow-ups is revived without restoring native-first.
    ma::Reset();
    const Vec3 nativeAnchor{-2.25f, 1.0f, 5.5f};
    const uint32_t n0 = ma::AppendFollowUpAfterNative(30, 2, nativeAnchor, MakeAction(20));
    const uint32_t n1 = ma::AppendFollowUpAfterNative(30, 2, nativeAnchor, MakeAction(21));
    RawActionWP raw{};
    CHECK(ma::OnNativeFirstActionCompleted(30, 2, raw));
    CHECK(raw.type == 20);
    CHECK(ma::OnMountedActionCompleted(30, 2, raw));
    CHECK(raw.type == 21);
    CHECK(!ma::OnMountedActionCompleted(30, 2, raw));
    queue = ma::FindQueue(30, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->completed);
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 2);
    const uint32_t revivedId = ma::AppendFollowUpAfterNative(30, 2, nativeAnchor, MakeAction(22));
    CHECK(revivedId > n1);
    queue = ma::FindQueue(30, 2);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->completed);
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 2);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{n0, n1, revivedId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{20, 21, 22}));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(30, 2, nativeAnchor));
    RawActionWP mount = sentinel;
    CHECK(ma::TryConsumePendingMount(30, 2, nativeAnchor, mount));
    QueuedAction expectedRevived = MakeAction(22);
    expectedRevived.queueItemId = revivedId;
    CheckMappedRaw(mount, expectedRevived, 30, 2, nativeAnchor);
    const RawActionWP revivedRaw = mount;
    CHECK(!ma::TryConsumePendingMount(30, 2, nativeAnchor, mount));
    CHECK(SameRawAction(mount, revivedRaw));
    CHECK(!ma::OnMountedActionCompleted(30, 2, mount));
    CHECK(SameRawAction(mount, revivedRaw));
    queue = ma::FindQueue(30, 2);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 3 && !queue->hasNativeFirst);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(30, 2, nativeAnchor));

    // Restored completed native-first queue: completed/mounted reset, hasNativeFirst stays true.
    ma::Reset();
    const Vec3 snapshotAnchor{-7.0f, 2.0f, 1.5f};
    WaypointActionQueue snapshot;
    snapshot.trooperId = 40;
    snapshot.wpIndex = 5;
    snapshot.anchorPos = snapshotAnchor;
    snapshot.activeIndex = 0;
    snapshot.completed = true;
    snapshot.hasNativeFirst = true;
    QueuedAction existing = MakeAction(30);
    existing.queueItemId = 700;
    snapshot.items = {existing};
    ma::ReplaceAllQueues({snapshot});
    const uint32_t appendedId = ma::AppendFollowUpAfterNative(40, 5, snapshotAnchor, MakeAction(31));
    CHECK(appendedId == 701);
    queue = ma::FindQueue(40, 5);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->hasNativeFirst);
    CHECK(!queue->completed);
    CHECK(queue->activeIndex == 0);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{700, appendedId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{30, 31}));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(40, 5, snapshotAnchor));
    RawActionWP probe = sentinel;
    CHECK(!ma::TryConsumePendingMount(40, 5, snapshotAnchor, probe));
    CHECK(SameRawAction(probe, sentinel));
    RawActionWP firstOut{};
    CHECK(ma::OnNativeFirstActionCompleted(40, 5, firstOut));
    QueuedAction expectedExisting = MakeAction(30);
    expectedExisting.queueItemId = 700;
    CheckMappedRaw(firstOut, expectedExisting, 40, 5, snapshotAnchor);
    CHECK(ma::ShouldHoldTrooperAtWaypoint(40, 5, snapshotAnchor));
    CHECK(ma::OnMountedActionCompleted(40, 5, firstOut));
    QueuedAction expectedAppended = MakeAction(31);
    expectedAppended.queueItemId = appendedId;
    CheckMappedRaw(firstOut, expectedAppended, 40, 5, snapshotAnchor);
    CHECK(!ma::OnMountedActionCompleted(40, 5, firstOut));
    queue = ma::FindQueue(40, 5);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 2 && !queue->hasNativeFirst);
}

void TestNativeFirstExplicitIdsAndAllocator() {
    ma::Reset();
    const Vec3 anchor{1.0f, 2.0f, 3.0f};
    QueuedAction explicitHigh = MakeAction(1);
    explicitHigh.queueItemId = 500;
    CHECK(ma::AppendFollowUpAfterNative(10, 0, anchor, explicitHigh) == 500);
    const uint32_t afterHigh = ma::AppendFollowUpAfterNative(10, 0, anchor, MakeAction(2));
    CHECK(afterHigh == 501);
    QueuedAction explicitLow = MakeAction(3);
    explicitLow.queueItemId = 7;
    CHECK(ma::AppendFollowUpAfterNative(10, 0, anchor, explicitLow) == 7);
    const uint32_t acrossKeys = ma::AppendFollowUpAfterNative(10, 1, anchor, MakeAction(4));
    CHECK(acrossKeys == 502);
    const WaypointActionQueue* queue = ma::FindQueue(10, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->hasNativeFirst);
        CHECK((ItemIds(*queue) == std::vector<uint32_t>{500, 501, 7}));
        CHECK((ActionTypes(*queue) == std::vector<int32_t>{1, 2, 3}));
    }
    const WaypointActionQueue* other = ma::FindQueue(10, 1);
    CHECK(other != nullptr);
    if (other) {
        CHECK(other->hasNativeFirst);
        CHECK(other->items.size() == 1);
        if (other->items.size() == 1) CHECK(other->items[0].queueItemId == 502);
    }
    CHECK(ma::AppendAction(10, 2, anchor, MakeAction(5)) == 503);
    const WaypointActionQueue* regular = ma::FindQueue(10, 2);
    CHECK(regular != nullptr);
    if (regular) CHECK(!regular->hasNativeFirst);
}

void TestPromoteNativeFirstToQueue() {
    ma::Reset();
    const Vec3 anchor{-3.25f, 1.5f, 7.75f};
    const RawActionWP sentinel = MakeRawSentinel(321);
    RawActionWP probe = sentinel;
    CHECK(!ma::PromoteNativeFirstToQueue(123, 4));
    const uint32_t firstId = ma::AppendFollowUpAfterNative(60, 4, anchor, MakeAction(50));
    const uint32_t secondId = ma::AppendFollowUpAfterNative(60, 4, anchor, MakeAction(51));
    CHECK(firstId != 0 && secondId > firstId);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(60, 4, anchor));
    CHECK(!ma::TryConsumePendingMount(60, 4, anchor, probe));
    CHECK(SameRawAction(probe, sentinel));
    CHECK(!ma::PromoteNativeFirstToQueue(60, 5));
    CHECK(!ma::PromoteNativeFirstToQueue(61, 4));
    const WaypointActionQueue* queue = ma::FindQueue(60, 4);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{firstId, secondId}));

    // Deleting native Action #1 in planning promotes items[0] to the first queued action.
    CHECK(ma::PromoteNativeFirstToQueue(60, 4));
    queue = ma::FindQueue(60, 4);
    CHECK(queue != nullptr);
    if (!queue) return;
    CHECK(!queue->hasNativeFirst);
    CHECK(queue->activeIndex == 0);
    CHECK(!queue->completed);
    CHECK((ItemIds(*queue) == std::vector<uint32_t>{firstId, secondId}));
    CHECK((ActionTypes(*queue) == std::vector<int32_t>{50, 51}));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(60, 4, anchor));
    CHECK(ma::TryConsumePendingMount(60, 4, anchor, probe));
    QueuedAction expectedFirst = MakeAction(50);
    expectedFirst.queueItemId = firstId;
    CheckMappedRaw(probe, expectedFirst, 60, 4, anchor);
    const RawActionWP firstMounted = probe;
    CHECK(!ma::TryConsumePendingMount(60, 4, anchor, probe));
    CHECK(SameRawAction(probe, firstMounted));

    // Repeating promotion is refused and never clears the mounted marker.
    CHECK(!ma::PromoteNativeFirstToQueue(60, 4));
    RawActionWP dup = sentinel;
    CHECK(!ma::TryConsumePendingMount(60, 4, anchor, dup));
    CHECK(SameRawAction(dup, sentinel));
    queue = ma::FindQueue(60, 4);
    CHECK(queue != nullptr && !queue->hasNativeFirst && queue->activeIndex == 0 && !queue->completed);

    // The native completion callback has nothing to hand off once items[0] is already promoted.
    RawActionWP nativeOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(60, 4, nativeOut));
    CHECK(SameRawAction(nativeOut, sentinel));
    queue = ma::FindQueue(60, 4);
    CHECK(queue != nullptr && !queue->hasNativeFirst && queue->activeIndex == 0 && !queue->completed);
    RawActionWP next{};
    CHECK(ma::OnMountedActionCompleted(60, 4, next));
    QueuedAction expectedSecond = MakeAction(51);
    expectedSecond.queueItemId = secondId;
    CheckMappedRaw(next, expectedSecond, 60, 4, anchor);
    const RawActionWP lastMapped = next;
    CHECK(ma::ShouldHoldTrooperAtWaypoint(60, 4, anchor));
    CHECK(!ma::OnMountedActionCompleted(60, 4, next));
    CHECK(SameRawAction(next, lastMapped));
    queue = ma::FindQueue(60, 4);
    CHECK(queue != nullptr && queue->completed && queue->activeIndex == 2 && !queue->hasNativeFirst);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(60, 4, anchor));
    RawActionWP afterRelease = sentinel;
    CHECK(!ma::TryConsumePendingMount(60, 4, anchor, afterRelease));
    CHECK(SameRawAction(afterRelease, sentinel));

    // A regular queue refuses promotion without touching its mounted marker.
    ma::Reset();
    const uint32_t regularId = ma::AppendAction(70, 1, anchor, MakeAction(60));
    CHECK(regularId != 0);
    CHECK(!ma::PromoteNativeFirstToQueue(70, 1));
    RawActionWP regular{};
    CHECK(ma::TryConsumePendingMount(70, 1, anchor, regular));
    CHECK(regular.type == 60);
    const RawActionWP regularMounted = regular;
    CHECK(!ma::PromoteNativeFirstToQueue(70, 1));
    RawActionWP regularProbe = regular;
    CHECK(!ma::TryConsumePendingMount(70, 1, anchor, regularProbe));
    CHECK(SameRawAction(regularProbe, regularMounted));
    queue = ma::FindQueue(70, 1);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(!queue->hasNativeFirst);
        CHECK(queue->activeIndex == 0);
        CHECK(!queue->completed);
        CHECK(queue->items.size() == 1);
    }
}

void TestOnNativeFirstFailureGuards() {
    ma::Reset();
    const Vec3 anchor{2.5f, -3.0f, 4.5f};
    const RawActionWP sentinel = MakeRawSentinel(555);
    RawActionWP out = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(1, 0, out));
    CHECK(SameRawAction(out, sentinel));

    // A regular queue has hasNativeFirst=false and is never taken over by the native callback.
    CHECK(ma::AppendAction(2, 1, anchor, MakeAction(5)) != 0);
    RawActionWP regularOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(2, 1, regularOut));
    CHECK(SameRawAction(regularOut, sentinel));
    const WaypointActionQueue* queue = ma::FindQueue(2, 1);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(!queue->hasNativeFirst);
        CHECK(queue->activeIndex == 0);
        CHECK(!queue->completed);
    }
    RawActionWP regularMount{};
    CHECK(ma::TryConsumePendingMount(2, 1, anchor, regularMount));
    CHECK(regularMount.type == 5);

    WaypointActionQueue completedNative;
    completedNative.trooperId = 3;
    completedNative.wpIndex = 4;
    completedNative.anchorPos = anchor;
    completedNative.activeIndex = 2;
    completedNative.completed = true;
    completedNative.hasNativeFirst = true;
    QueuedAction doneA = MakeAction(6);
    doneA.queueItemId = 30;
    QueuedAction doneB = MakeAction(7);
    doneB.queueItemId = 31;
    completedNative.items = {doneA, doneB};
    WaypointActionQueue emptyNative;
    emptyNative.trooperId = 4;
    emptyNative.wpIndex = 6;
    emptyNative.anchorPos = anchor;
    emptyNative.activeIndex = 0;
    emptyNative.completed = false;
    emptyNative.hasNativeFirst = true;
    ma::ReplaceAllQueues({completedNative, emptyNative});

    RawActionWP completedOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(3, 4, completedOut));
    CHECK(SameRawAction(completedOut, sentinel));
    queue = ma::FindQueue(3, 4);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->hasNativeFirst);
        CHECK(queue->completed);
        CHECK(queue->activeIndex == 2);
        CHECK(queue->items.size() == 2);
    }

    RawActionWP emptyOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(4, 6, emptyOut));
    CHECK(SameRawAction(emptyOut, sentinel));
    queue = ma::FindQueue(4, 6);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->hasNativeFirst);
        CHECK(!queue->completed);
        CHECK(queue->activeIndex == 0);
        CHECK(queue->items.empty());
    }

    ma::Reset();
    CHECK(ma::AppendFollowUpAfterNative(5, 0, anchor, MakeAction(8)) != 0);
    RawActionWP wrongKeyOut = sentinel;
    CHECK(!ma::OnNativeFirstActionCompleted(5, 1, wrongKeyOut));
    CHECK(!ma::OnNativeFirstActionCompleted(6, 0, wrongKeyOut));
    CHECK(SameRawAction(wrongKeyOut, sentinel));
    queue = ma::FindQueue(5, 0);
    CHECK(queue != nullptr);
    if (queue) {
        CHECK(queue->hasNativeFirst);
        CHECK(!queue->completed);
        CHECK(queue->activeIndex == 0);
        CHECK(queue->items.size() == 1);
    }
}

std::string ConvertMaq2ToLegacyMaq1(const std::string& payload) {
    auto tokens = SplitTokens(payload);
    if (tokens.size() < 2 || tokens[0] != "MAQ2") return std::string();
    tokens[0] = "MAQ1";
    const uint32_t queueCount = static_cast<uint32_t>(std::stoul(tokens[1]));
    size_t index = 2;
    for (uint32_t q = 0; q < queueCount; ++q) {
        if (index + 8 >= tokens.size()) return std::string();
        const uint32_t itemCount = static_cast<uint32_t>(std::stoul(tokens[index + 8]));
        tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(index + 7));
        index += 8 + static_cast<size_t>(itemCount) * 15;
    }
    return JoinTokens(tokens);
}

void TestCodecMaq2PreservesNativeFirst() {
    ma::Reset();
    const Vec3 anchorA{6.5f, -2.25f, 3.75f};
    const Vec3 anchorB{-4.0f, 1.5f, 9.25f};
    const uint32_t id0 = ma::AppendFollowUpAfterNative(70, 2, anchorA, MakeAction(11));
    const uint32_t id1 = ma::AppendFollowUpAfterNative(70, 2, anchorA, MakeAction(12));
    const uint32_t regularId = ma::AppendAction(71, 0, anchorB, MakeAction(13));
    CHECK(id0 != 0 && id1 > id0 && regularId > id1);
    const auto before = ma::GetAllQueues();
    CHECK(before.size() == 2);
    if (before.size() == 2) {
        CHECK(before[0].trooperId == 70 && before[0].wpIndex == 2);
        CHECK(before[0].hasNativeFirst);
        CHECK(before[1].trooperId == 71 && before[1].wpIndex == 0);
        CHECK(!before[1].hasNativeFirst);
    }

    const std::string payload = ma::EncodeAllQueues();
    CHECK(payload.rfind("MAQ2,2,", 0) == 0);
    const auto tokens = SplitTokens(payload);
    CHECK(tokens.size() == 66);
    if (tokens.size() == 66) {
        // Per-queue header: trooper, wp, anchor x/y/z, activeIndex, completed, hasNativeFirst, itemCount.
        CHECK(tokens[2] == "70");
        CHECK(tokens[3] == "2");
        CHECK(tokens[7] == "0");
        CHECK(tokens[8] == "0");
        CHECK(tokens[9] == "1");
        CHECK(tokens[10] == "2");
        CHECK(tokens[41] == "71");
        CHECK(tokens[42] == "0");
        CHECK(tokens[46] == "0");
        CHECK(tokens[47] == "0");
        CHECK(tokens[48] == "0");
        CHECK(tokens[49] == "1");
        CHECK(tokens[65] == "END");
    }

    std::vector<WaypointActionQueue> decoded(1, WaypointActionQueue{});
    CHECK(ma::DecodeAllQueues(payload, decoded));
    CHECK(SameQueueList(decoded, before));
    CHECK(decoded.size() == 2);
    if (decoded.size() == 2) {
        CHECK(decoded[0].hasNativeFirst);
        CHECK(!decoded[1].hasNativeFirst);
        CHECK((ItemIds(decoded[0]) == std::vector<uint32_t>{id0, id1}));
        CHECK((ActionTypes(decoded[1]) == std::vector<int32_t>{13}));
    }

    // Restoring the round-tripped queues preserves native-first suppression and regular queue behavior.
    ma::Reset();
    ma::ReplaceAllQueues(decoded);
    CHECK(ma::EncodeAllQueues() == payload);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(70, 2, anchorA));
    const RawActionWP sentinel = MakeRawSentinel(777);
    RawActionWP probe = sentinel;
    CHECK(!ma::TryConsumePendingMount(70, 2, anchorA, probe));
    CHECK(SameRawAction(probe, sentinel));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(71, 0, anchorB));
    RawActionWP regularOut{};
    CHECK(ma::TryConsumePendingMount(71, 0, anchorB, regularOut));
    QueuedAction expectedRegular = MakeAction(13);
    expectedRegular.queueItemId = regularId;
    CheckMappedRaw(regularOut, expectedRegular, 71, 0, anchorB);
    const RawActionWP regularMapped = regularOut;
    CHECK(!ma::TryConsumePendingMount(71, 0, anchorB, regularOut));
    CHECK(SameRawAction(regularOut, regularMapped));

    RawActionWP first{};
    CHECK(ma::OnNativeFirstActionCompleted(70, 2, first));
    QueuedAction expectedFirst = MakeAction(11);
    expectedFirst.queueItemId = id0;
    CheckMappedRaw(first, expectedFirst, 70, 2, anchorA);
    CHECK(ma::ShouldHoldTrooperAtWaypoint(70, 2, anchorA));
    probe = sentinel;
    CHECK(!ma::TryConsumePendingMount(70, 2, anchorA, probe));
    CHECK(SameRawAction(probe, sentinel));
    CHECK(ma::OnMountedActionCompleted(70, 2, first));
    QueuedAction expectedSecond = MakeAction(12);
    expectedSecond.queueItemId = id1;
    CheckMappedRaw(first, expectedSecond, 70, 2, anchorA);
    const RawActionWP secondRaw = first;
    CHECK(!ma::OnMountedActionCompleted(70, 2, first));
    CHECK(SameRawAction(first, secondRaw));
    const WaypointActionQueue* nativeQueue = ma::FindQueue(70, 2);
    CHECK(nativeQueue != nullptr);
    if (nativeQueue) {
        CHECK(nativeQueue->completed);
        CHECK(!nativeQueue->hasNativeFirst);
        CHECK(nativeQueue->activeIndex == 2);
        CHECK(nativeQueue->items.size() == 2);
    }

    // Re-encoding after the native transition persists completed=false/true flags independently.
    const auto afterTransition = ma::GetAllQueues();
    const std::string afterPayload = ma::EncodeAllQueues();
    CHECK(afterPayload.rfind("MAQ2,2,", 0) == 0);
    std::vector<WaypointActionQueue> afterDecoded;
    CHECK(ma::DecodeAllQueues(afterPayload, afterDecoded));
    CHECK(SameQueueList(afterDecoded, afterTransition));
    CHECK(afterDecoded.size() == 2);
    if (afterDecoded.size() == 2) {
        CHECK(afterDecoded[0].completed);
        CHECK(!afterDecoded[0].hasNativeFirst);
        CHECK(afterDecoded[0].activeIndex == 2);
        CHECK(!afterDecoded[1].hasNativeFirst);
        CHECK(afterDecoded[1].activeIndex == 0);
        CHECK(!afterDecoded[1].completed);
    }
}

void TestCodecMaq1BackwardCompatibility() {
    ma::Reset();
    std::vector<WaypointActionQueue> decoded(1, WaypointActionQueue{});
    CHECK(ma::DecodeAllQueues("MAQ1,0,END", decoded));
    CHECK(decoded.empty());
    CHECK(ma::EncodeAllQueues() == "MAQ2,0,END");

    // A legacy v1 queue has no hasNativeFirst token, so decoding defaults it to false.
    const Vec3 anchorA{12.5f, -3.25f, 6.75f};
    const uint32_t id0 = ma::AppendFollowUpAfterNative(90, 2, anchorA, MakeAction(41));
    const uint32_t id1 = ma::AppendFollowUpAfterNative(90, 2, anchorA, MakeAction(42));
    CHECK(id0 != 0 && id1 > id0);
    const auto nativeSnapshot = ma::GetAllQueues();
    CHECK(nativeSnapshot.size() == 1);
    if (nativeSnapshot.size() == 1) CHECK(nativeSnapshot[0].hasNativeFirst);
    const std::string legacy = ConvertMaq2ToLegacyMaq1(ma::EncodeAllQueues());
    const auto legacyTokens = SplitTokens(legacy);
    CHECK(legacyTokens.size() == 41);
    if (legacyTokens.size() == 41) {
        CHECK(legacyTokens[0] == "MAQ1");
        CHECK(legacyTokens[1] == "1");
        CHECK(legacyTokens[9] == "2");
        CHECK(legacyTokens[40] == "END");
    }
    decoded.assign(1, WaypointActionQueue{});
    CHECK(ma::DecodeAllQueues(legacy, decoded));
    CHECK(decoded.size() == 1);
    if (decoded.size() == 1) {
        CHECK(!decoded[0].hasNativeFirst);
        CHECK(decoded[0].activeIndex == 0);
        CHECK(!decoded[0].completed);
        CHECK((ItemIds(decoded[0]) == std::vector<uint32_t>{id0, id1}));
        CHECK((ActionTypes(decoded[0]) == std::vector<int32_t>{41, 42}));
        if (nativeSnapshot.size() == 1) {
            WaypointActionQueue expectedLegacy = nativeSnapshot[0];
            expectedLegacy.hasNativeFirst = false;
            CHECK(SameQueue(decoded[0], expectedLegacy));
        }
    }

    // Legacy payloads remain strict: a stray v2 flag token, trailing token or missing terminator is rejected.
    {
        auto tokens = SplitTokens(legacy);
        tokens.insert(tokens.begin() + static_cast<std::ptrdiff_t>(9), "0");
        ExpectRejected(JoinTokens(tokens), "legacy payload with extra v2 flag token");
    }
    ExpectRejected(legacy + ",0", "legacy trailing token");
    ExpectRejected(legacy.substr(0, legacy.size() - 1), "legacy missing terminator character");
    ExpectRejected("MAQ1,1,8,1,00000000,00000000,00000000,0,0,1,END",
                   "legacy itemCount without item tokens");

    // Defaulting to false makes a restored v1 queue behave like a regular queue: hold and mount items[0].
    ma::Reset();
    ma::ReplaceAllQueues(decoded);
    CHECK(ma::ShouldHoldTrooperAtWaypoint(90, 2, anchorA));
    RawActionWP mounted{};
    CHECK(ma::TryConsumePendingMount(90, 2, anchorA, mounted));
    QueuedAction expectedFirst = MakeAction(41);
    expectedFirst.queueItemId = id0;
    CheckMappedRaw(mounted, expectedFirst, 90, 2, anchorA);
    const RawActionWP firstMounted = mounted;
    CHECK(!ma::TryConsumePendingMount(90, 2, anchorA, mounted));
    CHECK(SameRawAction(mounted, firstMounted));
    CHECK(ma::OnMountedActionCompleted(90, 2, mounted));
    QueuedAction expectedSecond = MakeAction(42);
    expectedSecond.queueItemId = id1;
    CheckMappedRaw(mounted, expectedSecond, 90, 2, anchorA);
    CHECK(!ma::OnMountedActionCompleted(90, 2, mounted));
    const auto finalSnapshot = ma::GetAllQueues();
    CHECK(finalSnapshot.size() == 1);
    if (finalSnapshot.size() == 1) {
        CHECK(finalSnapshot[0].completed);
        CHECK(!finalSnapshot[0].hasNativeFirst);
        CHECK(finalSnapshot[0].activeIndex == 2);
    }

    // Upgrading a v1 queue re-encodes it as MAQ2 with hasNativeFirst=0.
    const std::string upgraded = ma::EncodeAllQueues();
    CHECK(upgraded.rfind("MAQ2,", 0) == 0);
    const auto upgradedTokens = SplitTokens(upgraded);
    CHECK(upgradedTokens.size() == 42);
    if (upgradedTokens.size() == 42) {
        CHECK(upgradedTokens[0] == "MAQ2");
        CHECK(upgradedTokens[9] == "0");
        CHECK(upgradedTokens[10] == "2");
        CHECK(upgradedTokens[41] == "END");
    }
    std::vector<WaypointActionQueue> reDecoded;
    CHECK(ma::DecodeAllQueues(upgraded, reDecoded));
    CHECK(SameQueueList(reDecoded, finalSnapshot));

    // Multi-queue legacy payload: every queue defaults hasNativeFirst=false and keeps its own items.
    ma::Reset();
    const Vec3 anchorB{-2.0f, 0.5f, 4.0f};
    const uint32_t a0 = ma::AppendFollowUpAfterNative(60, 3, anchorB, MakeAction(50));
    const uint32_t a1 = ma::AppendFollowUpAfterNative(60, 3, anchorB, MakeAction(51));
    const uint32_t b0 = ma::AppendAction(61, 0, anchorA, MakeAction(52));
    const uint32_t b1 = ma::AppendAction(61, 0, anchorA, MakeAction(53));
    CHECK(a0 == 1 && a1 == 2 && b0 == 3 && b1 == 4);
    const auto mixedSnapshot = ma::GetAllQueues();
    CHECK(mixedSnapshot.size() == 2);
    if (mixedSnapshot.size() == 2) {
        CHECK(mixedSnapshot[0].hasNativeFirst);
        CHECK(!mixedSnapshot[1].hasNativeFirst);
    }
    const std::string multiLegacy = ConvertMaq2ToLegacyMaq1(ma::EncodeAllQueues());
    CHECK(multiLegacy.rfind("MAQ1,2,", 0) == 0);
    std::vector<WaypointActionQueue> multiDecoded;
    CHECK(ma::DecodeAllQueues(multiLegacy, multiDecoded));
    CHECK(multiDecoded.size() == 2);
    if (multiDecoded.size() == 2) {
        CHECK(!multiDecoded[0].hasNativeFirst);
        CHECK(!multiDecoded[1].hasNativeFirst);
        CHECK((ItemIds(multiDecoded[0]) == std::vector<uint32_t>{a0, a1}));
        CHECK((ItemIds(multiDecoded[1]) == std::vector<uint32_t>{b0, b1}));
        CHECK((ActionTypes(multiDecoded[0]) == std::vector<int32_t>{50, 51}));
        CHECK((ActionTypes(multiDecoded[1]) == std::vector<int32_t>{52, 53}));
        if (mixedSnapshot.size() == 2) {
            WaypointActionQueue expectedA = mixedSnapshot[0];
            expectedA.hasNativeFirst = false;
            WaypointActionQueue expectedB = mixedSnapshot[1];
            expectedB.hasNativeFirst = false;
            CHECK(SameQueue(multiDecoded[0], expectedA));
            CHECK(SameQueue(multiDecoded[1], expectedB));
        }
    }

    // Both restored legacy queues are independently active and mount items[0] without waiting for native input.
    ma::Reset();
    ma::ReplaceAllQueues(multiDecoded);
    CHECK(ma::ShouldHoldTrooperAtWaypoint(60, 3, anchorB));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(61, 0, anchorA));
    RawActionWP firstOfA{};
    CHECK(ma::TryConsumePendingMount(60, 3, anchorB, firstOfA));
    CHECK(firstOfA.type == 50);
    CHECK(!ma::TryConsumePendingMount(60, 3, anchorB, firstOfA));
    CHECK(ma::OnMountedActionCompleted(60, 3, firstOfA));
    CHECK(firstOfA.type == 51);
    CHECK(!ma::OnMountedActionCompleted(60, 3, firstOfA));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(60, 3, anchorB));
    CHECK(ma::ShouldHoldTrooperAtWaypoint(61, 0, anchorA));
    RawActionWP firstOfB{};
    CHECK(ma::TryConsumePendingMount(61, 0, anchorA, firstOfB));
    CHECK(firstOfB.type == 52);
    CHECK(!ma::TryConsumePendingMount(61, 0, anchorA, firstOfB));
    CHECK(ma::OnMountedActionCompleted(61, 0, firstOfB));
    CHECK(firstOfB.type == 53);
    CHECK(!ma::OnMountedActionCompleted(61, 0, firstOfB));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(61, 0, anchorA));
    const std::string multiUpgraded = ma::EncodeAllQueues();
    CHECK(multiUpgraded.rfind("MAQ2,2,", 0) == 0);
    std::vector<WaypointActionQueue> multiReDecoded;
    CHECK(ma::DecodeAllQueues(multiUpgraded, multiReDecoded));
    CHECK(SameQueueList(multiReDecoded, ma::GetAllQueues()));
    CHECK(multiReDecoded.size() == 2);
    if (multiReDecoded.size() == 2) {
        CHECK(!multiReDecoded[0].hasNativeFirst);
        CHECK(!multiReDecoded[1].hasNativeFirst);
        CHECK(multiReDecoded[0].completed && multiReDecoded[1].completed);
    }
}

void TestTwoTickDisableHandoffAndCompletion() {
    namespace ma = tps::multi_action;
    ma::Reset();
    const Vec3 anchor{5.0f, 0.0f, 12.0f};
    const QueuedAction a2 = MakeAction(1); // Reload
    const QueuedAction a3 = MakeAction(8); // Sprint
    CHECK(ma::AppendFollowUpAfterNative(77, 4, anchor, a2) != 0);
    CHECK(ma::AppendFollowUpAfterNative(77, 4, anchor, a3) != 0);

    // While native Action #1 runs, hold/mount are suppressed.
    RawActionWP mounted{};
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));
    CHECK(!ma::TryConsumePendingMount(77, 4, anchor, mounted));

    // Tick N: native Action #1 calls Disable() -> MarkNativeFirstFinished flips hasNativeFirst=false
    // without marking item 0 mounted yet (waits for next tick after Human_Server::Update cleans up #1).
    CHECK(ma::MarkNativeFirstFinished(77, 4));
    CHECK(!ma::MarkNativeFirstFinished(77, 4)); // idempotent
    CHECK(ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));

    // Tick N+1: TryConsumePendingMount mounts item 0 (Reload)
    CHECK(ma::TryConsumePendingMount(77, 4, anchor, mounted));
    CHECK(mounted.type == 1);
    CHECK(!ma::TryConsumePendingMount(77, 4, anchor, mounted)); // not mounted twice
    // Blocking action (Reload=1) keeps holding movement while mounted
    CHECK(ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));

    // Tick N+K: item 0 calls Disable() -> MarkMountedActionFinished advances activeIndex to 1
    CHECK(ma::MarkMountedActionFinished(77, 4));
    // Hold during the 1-tick handoff gap before Sprint mounts
    CHECK(ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));

    // Tick N+K+1: TryConsumePendingMount mounts item 1 (Sprint=8) -> releases movement immediately!
    CHECK(ma::TryConsumePendingMount(77, 4, anchor, mounted));
    CHECK(mounted.type == 8);
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));

    // Tick N+K+2: item 1 calls Disable() -> queue completes and releases movement
    CHECK(ma::MarkMountedActionFinished(77, 4));
    CHECK(!ma::ShouldHoldTrooperAtWaypoint(77, 4, anchor));
    const auto* q = ma::FindQueue(77, 4);
    CHECK(q != nullptr && q->completed && q->activeIndex == 2);

    // MarkQueueCompleted cleanly terminates an active queue (e.g. trooper walked past node)
    CHECK(ma::AppendFollowUpAfterNative(88, 2, anchor, a2) != 0);
    CHECK(ma::MarkQueueCompleted(88, 2));
    CHECK(!ma::MarkQueueCompleted(88, 2));
    const auto* q2 = ma::FindQueue(88, 2);
    CHECK(q2 != nullptr && q2->completed && !q2->hasNativeFirst);
}

void TestAimedThrowableAndEarlyTriggerHandoff() {
    namespace ma = tps::multi_action;
    ma::Reset();

    // 1. Aimed action classification & exact target geometry (verified vs DoorKickers2.exe)
    CHECK(ma::IsAimedActionType(23)); // ACTION_THROW_GRENADE
    CHECK(ma::IsAimedActionType(15)); // ACTION_GRENADE_LAUNCHER
    CHECK(ma::IsAimedActionType(16)); // ACTION_ROCKET_LAUNCHER
    CHECK(ma::IsAimedActionType(17)); // ACTION_SUPPRESS
    CHECK(!ma::IsAimedActionType(1)); // Reload
    CHECK(!ma::IsAimedActionType(8)); // Sprint
    CHECK(!ma::IsAimedActionType(9)); // Crouch

    const Vec3 anchor{5.0f, 0.0f, 10.0f};
    const Vec3 target{11.0f, 0.0f, 18.0f};
    QueuedAction gren{};
    gren.actionType = 23;
    gren.inventoryItem = 7;
    gren.targetEntityId = 999;
    ma::ConfigureAimedActionTarget(gren, anchor, target);
    // m_target (v1) = landing world pos, m_throwOrigin (direction) = anchor at hand height y+0.9m,
    // m_throwAngle (v2.x) = 45 deg, targetEntityId cleared to 0.
    CHECK(std::fabs(gren.targetPos.x - 11.0f) < 1e-4f);
    CHECK(std::fabs(gren.targetPos.y - 0.11f) < 1e-4f);
    CHECK(std::fabs(gren.targetPos.z - 18.0f) < 1e-4f);
    CHECK(std::fabs(gren.direction.x - 5.0f) < 1e-4f);
    CHECK(std::fabs(gren.direction.y - 0.9f) < 1e-4f);
    CHECK(std::fabs(gren.direction.z - 10.0f) < 1e-4f);
    CHECK(std::fabs(gren.extraVec.x - 45.0f) < 1e-4f);
    CHECK(gren.targetEntityId == 0);

    // Zero-distance clamp (>= 0.35m) prevents Ballistics::GetInitialVelocity 0/0 NaN
    QueuedAction zeroDistGren{};
    zeroDistGren.actionType = 23;
    ma::ConfigureAimedActionTarget(zeroDistGren, anchor, anchor);
    {
        float dx = zeroDistGren.targetPos.x - zeroDistGren.direction.x;
        float dz = zeroDistGren.targetPos.z - zeroDistGren.direction.z;
        CHECK(std::sqrt(dx * dx + dz * dz) >= 0.34f);
        CHECK(std::fabs(zeroDistGren.direction.y - 0.9f) < 1e-4f);
    }

    // Max-range clamp (<= 20.0m) matches DK2's UpdateGrenadeTrajectory cap
    QueuedAction farGren{};
    farGren.actionType = 23;
    ma::ConfigureAimedActionTarget(farGren, anchor, Vec3{anchor.x + 35.0f, 0.0f, anchor.z});
    {
        float dx = farGren.targetPos.x - farGren.direction.x;
        float dz = farGren.targetPos.z - farGren.direction.z;
        CHECK(std::fabs(std::sqrt(dx * dx + dz * dz) - 20.0f) < 1e-3f);
    }

    // Elevated floor preserves elevation offset for throw origin and target
    QueuedAction elevGren{};
    elevGren.actionType = 23;
    ma::ConfigureAimedActionTarget(elevGren, Vec3{2.0f, 3.0f, 4.0f}, Vec3{8.0f, 3.0f, 4.0f});
    CHECK(std::fabs(elevGren.direction.y - 3.9f) < 1e-4f);
    CHECK(std::fabs(elevGren.targetPos.y - 3.0f) < 1e-4f);

    QueuedAction gl{};
    gl.actionType = 15;
    ma::ConfigureAimedActionTarget(gl, anchor, target);
    CHECK(std::fabs(gl.direction.x - 0.6f) < 1e-4f);
    CHECK(std::fabs(gl.direction.z - 0.8f) < 1e-4f);
    CHECK(std::fabs(gl.extraVec.x) < 1e-4f);

    // 2. Early-triggered door action at wp=25 while trooper curIdx=22 and 1.1m away!
    const Vec3 doorAnchor{10.0f, 0.0f, 20.0f};
    const Vec3 trooperAtDoor{10.0f, 0.0f, 18.9f}; // 1.1m away (> old 0.65m radius!)
    const uint32_t gId = ma::AppendFollowUpAfterNative(101, 25, doorAnchor, gren);
    CHECK(gId != 0);
    QueuedAction sprint = MakeAction(8);
    CHECK(ma::AppendFollowUpAfterNative(101, 25, doorAnchor, sprint) != 0);

    // Re-aim queued grenade target before execution
    const Vec3 newTarget{14.0f, 0.0f, 26.0f};
    CHECK(ma::UpdateQueuedActionTarget(101, 25, gId, newTarget));

    // Native Action #1 (Open Door) fires Disable() with shifted wpIndex=23 and origin 0.9m away
    int32_t matchedWp = ma::MarkNearestNativeFirstFinished(101, 23, Vec3{10.0f, 0.0f, 19.1f}, 1.8f);
    CHECK(matchedWp == 25);
    CHECK(ma::IsQueueTriggered(101, 25));

    // Even with curIdx=22 (3 behind wp=25) and 1.1m distance, trooper MUST be held and grenade MUST mount!
    CHECK(ma::ShouldHoldTrooper(101, 22, trooperAtDoor, 0.75f));
    int32_t outWp = -1;
    RawActionWP mounted{};
    CHECK(ma::TryConsumeNextPendingMountForTrooper(101, 22, trooperAtDoor, outWp, mounted, 0.75f));
    CHECK(outWp == 25);
    CHECK(mounted.type == 23);
    CHECK(mounted.inventoryItem == 7);
    CHECK(std::fabs(mounted.v1.x - 14.0f) < 1e-4f);
    CHECK(std::fabs(mounted.v1.y - 0.11f) < 1e-4f);
    CHECK(std::fabs(mounted.v1.z - 26.0f) < 1e-4f);
    CHECK(std::fabs(mounted.v2.x - 45.0f) < 1e-4f);
    // Still held while grenade is executing
    CHECK(ma::ShouldHoldTrooper(101, 22, trooperAtDoor, 0.75f));

    // Grenade completes -> Sprint mounts next tick -> movement released immediately!
    CHECK(ma::MarkMountedActionFinished(101, 25));
    CHECK(ma::IsQueueTriggered(101, 25));
    CHECK(ma::ShouldHoldTrooper(101, 22, trooperAtDoor, 0.75f));
    CHECK(ma::TryConsumeNextPendingMountForTrooper(101, 22, trooperAtDoor, outWp, mounted, 0.75f));
    CHECK(outWp == 25);
    CHECK(mounted.type == 8);
    CHECK(!ma::ShouldHoldTrooper(101, 22, trooperAtDoor, 0.75f));

    // Sprint completes -> queue marked completed & untriggered
    CHECK(ma::MarkMountedActionFinished(101, 25));
    CHECK(!ma::IsQueueTriggered(101, 25));
    CHECK(!ma::ShouldHoldTrooper(101, 22, trooperAtDoor, 0.75f));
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
    Run("native_first_append_suppresses_hold_and_mount", TestNativeFirstAppendSuppressesHoldAndMount);
    Run("native_first_completion_advances_and_releases", TestNativeFirstCompletionAdvancesAndReleases);
    Run("append_follow_up_existing_queue_preserves_state", TestAppendFollowUpExistingQueuePreservesState);
    Run("append_follow_up_revives_completed_queues", TestAppendFollowUpRevivesCompletedQueues);
    Run("native_first_explicit_ids_and_allocator", TestNativeFirstExplicitIdsAndAllocator);
    Run("promote_native_first_to_queue", TestPromoteNativeFirstToQueue);
    Run("on_native_first_failure_guards", TestOnNativeFirstFailureGuards);
    Run("codec_maq2_preserves_native_first", TestCodecMaq2PreservesNativeFirst);
    Run("codec_maq1_backward_compatibility", TestCodecMaq1BackwardCompatibility);
    Run("two_tick_disable_handoff_and_completion", TestTwoTickDisableHandoffAndCompletion);
    Run("aimed_throwable_and_early_trigger_handoff", TestAimedThrowableAndEarlyTriggerHandoff);
    std::cout << (g_failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED") << ": " << g_checks
              << " checks, " << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
