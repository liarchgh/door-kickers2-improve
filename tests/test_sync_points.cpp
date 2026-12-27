#include "features/sync_points.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using namespace tps;
using namespace tps::sync_points;

int g_checks = 0;
int g_failures = 0;

void CheckTrue(bool condition, const char* expression, const char* file, int line) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << file << ":" << line << ": check failed: " << expression << "\n";
    }
}

template <typename T>
void CheckValue(const T& actual, const T& expected, const char* actualExpression,
                const char* expectedExpression, const char* file, int line) {
    ++g_checks;
    if (!(actual == expected)) {
        ++g_failures;
        std::cerr << file << ":" << line << ": check failed: " << actualExpression << " == "
                  << expectedExpression << " (actual=" << actual << ", expected=" << expected << ")\n";
    }
}

#define CHECK_TRUE(expression) CheckTrue(static_cast<bool>(expression), #expression, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected) \
    CheckValue((actual), (expected), #actual, #expected, __FILE__, __LINE__)

Vec3 MakePos(float x, float y, float z) {
    Vec3 position;
    position.x = x;
    position.y = y;
    position.z = z;
    return position;
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

float FloatFromBits(uint32_t bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool SameFloatBits(float a, float b) {
    return FloatBits(a) == FloatBits(b);
}

SyncParticipant MakeParticipant(uint32_t trooperId, int32_t wpIndex, float x = 0.0f,
                                float y = 0.0f, float z = 0.0f, bool isTriggerOnly = false,
                                bool arrived = false) {
    SyncParticipant participant;
    participant.trooperId = trooperId;
    participant.wpIndex = wpIndex;
    participant.anchorPos = MakePos(x, y, z);
    participant.isTriggerOnly = isTriggerOnly;
    participant.arrived = arrived;
    return participant;
}

SyncParticipant MakeParticipantBits(uint32_t trooperId, int32_t wpIndex, uint32_t xBits,
                                    uint32_t yBits, uint32_t zBits, bool isTriggerOnly,
                                    bool arrived) {
    SyncParticipant participant = MakeParticipant(trooperId, wpIndex, 0.0f, 0.0f, 0.0f,
                                                   isTriggerOnly, arrived);
    participant.anchorPos.x = FloatFromBits(xBits);
    participant.anchorPos.y = FloatFromBits(yBits);
    participant.anchorPos.z = FloatFromBits(zBits);
    return participant;
}

using ProgressMap = std::unordered_map<uint32_t, TrooperProgress>;

ProgressMap MakeProgress(
    std::initializer_list<std::pair<uint32_t, int32_t>> entries) {
    ProgressMap progress;
    for (const auto& entry : entries) {
        TrooperProgress item;
        item.currentWpIndex = entry.second;
        progress[entry.first] = item;
    }
    return progress;
}

ProgressMap MakeProgressAt(
    std::initializer_list<std::pair<uint32_t, std::pair<int32_t, Vec3>>> entries) {
    ProgressMap progress;
    for (const auto& entry : entries) {
        TrooperProgress item;
        item.currentWpIndex = entry.second.first;
        item.origin = entry.second.second;
        progress[entry.first] = item;
    }
    return progress;
}

bool WaitAtOrigin(uint32_t trooperId, int32_t currentWpIndex) {
    return (tps::sync_points::ShouldTrooperWaitAt)(trooperId, currentWpIndex, MakePos(0.0f, 0.0f, 0.0f));
}

bool RulesEqual(const SyncPointRule& actual, const SyncPointRule& expected) {
    if (actual.syncId != expected.syncId || actual.label != expected.label ||
        actual.mode != expected.mode || actual.delayMs != expected.delayMs ||
        actual.satisfiedAtMs != expected.satisfiedAtMs || actual.released != expected.released ||
        actual.participants.size() != expected.participants.size()) {
        return false;
    }
    for (size_t i = 0; i < actual.participants.size(); ++i) {
        const SyncParticipant& a = actual.participants[i];
        const SyncParticipant& b = expected.participants[i];
        if (a.trooperId != b.trooperId || a.wpIndex != b.wpIndex ||
            !SameFloatBits(a.anchorPos.x, b.anchorPos.x) ||
            !SameFloatBits(a.anchorPos.y, b.anchorPos.y) ||
            !SameFloatBits(a.anchorPos.z, b.anchorPos.z) ||
            a.isTriggerOnly != b.isTriggerOnly || a.arrived != b.arrived) {
            return false;
        }
    }
    return true;
}

bool RuleListsEqual(const std::vector<SyncPointRule>& actual,
                    const std::vector<SyncPointRule>& expected) {
    if (actual.size() != expected.size()) return false;
    for (size_t i = 0; i < actual.size(); ++i) {
        if (!RulesEqual(actual[i], expected[i])) return false;
    }
    return true;
}

std::vector<SyncPointRule> MakeSentinelRules() {
    SyncPointRule sentinel;
    sentinel.syncId = 777u;
    sentinel.label = "sentinel-rule";
    sentinel.mode = SyncPointMode::AllReachBarrier;
    sentinel.delayMs = 99;
    sentinel.satisfiedAtMs = 123;
    sentinel.released = false;
    sentinel.participants.push_back(MakeParticipant(5u, 1, 1.0f, 2.0f, 3.0f, false, true));
    return std::vector<SyncPointRule>{sentinel};
}

bool IsSentinelRules(const std::vector<SyncPointRule>& rules) {
    return RuleListsEqual(rules, MakeSentinelRules());
}

#define EXPECT_DECODE_FAIL(payload)                                      \
    do {                                                                 \
        std::vector<SyncPointRule> rejected = MakeSentinelRules();       \
        CHECK_TRUE(!DecodeAllRules((payload), rejected));                \
        CHECK_TRUE(IsSentinelRules(rejected));                           \
    } while (false)

uint32_t TestFnv1a32(std::string_view data) {
    uint32_t hash = 2166136261u;
    for (char raw : data) {
        const unsigned char c = static_cast<unsigned char>(raw);
        hash ^= static_cast<uint32_t>(c);
        hash *= 16777619u;
    }
    return hash;
}

std::string SignContent(std::string_view content) {
    std::string payload(content);
    payload.push_back('|');
    const char* hex = "0123456789abcdef";
    const uint32_t hash = TestFnv1a32(content);
    for (int shift = 28; shift >= 0; shift -= 4) {
        payload.push_back(hex[(hash >> static_cast<unsigned>(shift)) & 0xFu]);
    }
    return payload;
}

#define EXPECT_SIGNED_FAIL(content) EXPECT_DECODE_FAIL(SignContent(content))

std::string OneRuleContent(const std::string& syncId = "5", const std::string& label = "ok",
                           const std::string& mode = "0", const std::string& delay = "0",
                           const std::string& satisfiedAt = "-1", const std::string& released = "0",
                           const std::string& participantCount = "0",
                           const std::string& participantTail = "") {
    return "TPS-SYNC-1|1|" + syncId + "|" + label + "|" + mode + "|" + delay + "|" +
           satisfiedAt + "|" + released + "|" + participantCount + participantTail;
}

std::string ParticipantToken(const std::string& trooperId = "7", const std::string& wpIndex = "-1",
                             const std::string& x = "00000000", const std::string& y = "00000000",
                             const std::string& z = "00000000", const std::string& triggerOnly = "0",
                             const std::string& arrived = "0") {
    return "|" + trooperId + "|" + wpIndex + "|" + x + "|" + y + "|" + z + "|" + triggerOnly +
           "|" + arrived;
}

void TestAuthoringAndRuleLifecycle() {
    Reset();
    CHECK_EQ(GetAllRules().size(), size_t{0});
    CHECK_TRUE(FindRule(1u) == nullptr);
    CHECK_TRUE(!WaitAtOrigin(10u, 3));
    CHECK_EQ(EvaluateTick(0, MakeProgress({})).size(), size_t{0});

    const Vec3 waiterPos = MakePos(1.5f, -2.25f, 3.75f);
    const Vec3 triggerPos = MakePos(-4.5f, 5.125f, 6.25f);
    const uint32_t waitId = CreateWaitForTargetRule("Wait for Bravo", 10u, 3, waiterPos, 20u, 5,
                                                    triggerPos);
    CHECK_EQ(waitId, uint32_t{1});
    const SyncPointRule* rule = FindRule(waitId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_EQ(rule->syncId, uint32_t{1});
    CHECK_EQ(rule->label, std::string("Wait for Bravo"));
    CHECK_TRUE(rule->mode == SyncPointMode::WaitForTarget);
    CHECK_EQ(rule->delayMs, int32_t{0});
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->participants.size(), size_t{2});
    const SyncParticipant& waiter = rule->participants[0];
    CHECK_EQ(waiter.trooperId, uint32_t{10});
    CHECK_EQ(waiter.wpIndex, int32_t{3});
    CHECK_TRUE(SameFloatBits(waiter.anchorPos.x, 1.5f));
    CHECK_TRUE(SameFloatBits(waiter.anchorPos.y, -2.25f));
    CHECK_TRUE(SameFloatBits(waiter.anchorPos.z, 3.75f));
    CHECK_TRUE(!waiter.isTriggerOnly);
    CHECK_TRUE(!waiter.arrived);
    const SyncParticipant& trigger = rule->participants[1];
    CHECK_EQ(trigger.trooperId, uint32_t{20});
    CHECK_EQ(trigger.wpIndex, int32_t{5});
    CHECK_TRUE(SameFloatBits(trigger.anchorPos.x, -4.5f));
    CHECK_TRUE(SameFloatBits(trigger.anchorPos.y, 5.125f));
    CHECK_TRUE(SameFloatBits(trigger.anchorPos.z, 6.25f));
    CHECK_TRUE(trigger.isTriggerOnly);
    CHECK_TRUE(!trigger.arrived);

    const uint32_t wait2Id = CreateWaitForTargetRule(
        "Delayed wait", 11u, 1, MakePos(0.0f, 0.0f, 0.0f), 21u, 2,
        MakePos(0.0f, 0.0f, 0.0f), 1500);
    CHECK_EQ(wait2Id, uint32_t{2});
    rule = FindRule(wait2Id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_EQ(rule->delayMs, int32_t{1500});
    CHECK_TRUE(rule->mode == SyncPointMode::WaitForTarget);

    std::vector<SyncParticipant> barrierInput{
        MakeParticipant(101u, 2, 1.0f, 0.0f, 0.0f, true, true),
        MakeParticipant(102u, 4, 2.0f, 0.0f, 0.0f, false, false),
        MakeParticipant(103u, 7, 3.0f, 0.0f, 0.0f, true, false),
    };
    const uint32_t barrierId = CreateAllReachBarrierRule("Breach barrier", barrierInput, 2500);
    CHECK_EQ(barrierId, uint32_t{3});
    rule = FindRule(barrierId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_EQ(rule->syncId, uint32_t{3});
    CHECK_EQ(rule->label, std::string("Breach barrier"));
    CHECK_TRUE(rule->mode == SyncPointMode::AllReachBarrier);
    CHECK_EQ(rule->delayMs, int32_t{2500});
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->participants.size(), size_t{3});
    for (size_t i = 0; i < rule->participants.size(); ++i) {
        const SyncParticipant& participant = rule->participants[i];
        CHECK_EQ(participant.trooperId, barrierInput[i].trooperId);
        CHECK_EQ(participant.wpIndex, barrierInput[i].wpIndex);
        CHECK_TRUE(SameFloatBits(participant.anchorPos.x, barrierInput[i].anchorPos.x));
        CHECK_TRUE(SameFloatBits(participant.anchorPos.y, barrierInput[i].anchorPos.y));
        CHECK_TRUE(SameFloatBits(participant.anchorPos.z, barrierInput[i].anchorPos.z));
        CHECK_TRUE(!participant.isTriggerOnly);
        CHECK_TRUE(!participant.arrived);
    }
    // Creation copies input participants and normalizes only the stored rule.
    CHECK_TRUE(barrierInput[0].isTriggerOnly);
    CHECK_TRUE(barrierInput[0].arrived);

    const std::vector<SyncPointRule> all = GetAllRules();
    CHECK_EQ(all.size(), size_t{3});
    if (all.size() == 3) {
        CHECK_EQ(all[0].syncId, uint32_t{1});
        CHECK_EQ(all[1].syncId, uint32_t{2});
        CHECK_EQ(all[2].syncId, uint32_t{3});
    }

    CHECK_TRUE(DeleteRule(2u));
    CHECK_TRUE(FindRule(2u) == nullptr);
    CHECK_TRUE(!DeleteRule(2u));
    CHECK_TRUE(!DeleteRule(999u));
    CHECK_TRUE(!DeleteRule(0u));
    CHECK_EQ(GetAllRules().size(), size_t{2});
    CHECK_TRUE(FindRule(1u) != nullptr);
    CHECK_TRUE(FindRule(3u) != nullptr);

    // IDs are monotonic and never reused after deletion.
    const uint32_t fourthId = CreateWaitForTargetRule("After delete", 1u, 0, MakePos(0.0f, 0.0f, 0.0f),
                                                      2u, 1, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(fourthId, uint32_t{4});
    CHECK_EQ(GetAllRules().size(), size_t{3});

    Reset();
    CHECK_EQ(GetAllRules().size(), size_t{0});
    CHECK_TRUE(FindRule(1u) == nullptr);
    CHECK_TRUE(FindRule(4u) == nullptr);
    const uint32_t afterResetId = CreateWaitForTargetRule(
        "Fresh", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 1, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(afterResetId, uint32_t{1});
}

void TestCreationEdgeCasesAndDelayClamping() {
    Reset();
    const std::vector<SyncParticipant> empty;
    CHECK_EQ(CreateAllReachBarrierRule("Empty barrier", empty, 500), uint32_t{0});
    CHECK_EQ(GetAllRules().size(), size_t{0});
    CHECK_TRUE(FindRule(0u) == nullptr);

    // A rejected creation must not consume an ID.
    const uint32_t firstId = CreateAllReachBarrierRule("", empty, 0);
    CHECK_EQ(firstId, uint32_t{0});
    const uint32_t secondId = CreateWaitForTargetRule("", 0u, -1, MakePos(0.0f, 0.0f, 0.0f), 1u, -1,
                                                      MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(secondId, uint32_t{1});
    const SyncPointRule* rule = FindRule(secondId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_EQ(rule->label, std::string(""));

    const int32_t intMin = std::numeric_limits<int32_t>::min();
    const int32_t intMax = std::numeric_limits<int32_t>::max();
    const uint32_t negativeDelayId = CreateWaitForTargetRule(
        "negative", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), -500);
    CHECK_EQ(FindRule(negativeDelayId)->delayMs, int32_t{0});
    const uint32_t largeDelayId = CreateWaitForTargetRule(
        "large", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), 20000);
    CHECK_EQ(FindRule(largeDelayId)->delayMs, int32_t{10000});
    const uint32_t zeroDelayId = CreateWaitForTargetRule(
        "zero", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(FindRule(zeroDelayId)->delayMs, int32_t{0});
    const uint32_t exactMaxDelayId = CreateWaitForTargetRule(
        "exact max", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), 10000);
    CHECK_EQ(FindRule(exactMaxDelayId)->delayMs, int32_t{10000});
    const uint32_t intMinDelayId = CreateWaitForTargetRule(
        "int min", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), intMin);
    CHECK_EQ(FindRule(intMinDelayId)->delayMs, int32_t{0});
    const uint32_t intMaxDelayId = CreateWaitForTargetRule(
        "int max", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), intMax);
    CHECK_EQ(FindRule(intMaxDelayId)->delayMs, int32_t{10000});

    std::vector<SyncParticipant> oneMember{MakeParticipant(9u, 2, 1.0f, 2.0f, 3.0f)};
    const uint32_t barrierNegative = CreateAllReachBarrierRule("barrier negative", oneMember, -1);
    CHECK_EQ(FindRule(barrierNegative)->delayMs, int32_t{0});
    const uint32_t barrierLarge = CreateAllReachBarrierRule("barrier large", oneMember, 10001);
    CHECK_EQ(FindRule(barrierLarge)->delayMs, int32_t{10000});
    const uint32_t barrierExact = CreateAllReachBarrierRule("barrier exact", oneMember, 4321);
    CHECK_EQ(FindRule(barrierExact)->delayMs, int32_t{4321});
    CHECK_TRUE(FindRule(barrierExact)->mode == SyncPointMode::AllReachBarrier);
    CHECK_EQ(FindRule(barrierExact)->participants.size(), size_t{1});
    if (!FindRule(barrierExact)->participants.empty()) {
        CHECK_TRUE(!FindRule(barrierExact)->participants[0].isTriggerOnly);
    }

    // No small fixed limit on authored rules.
    Reset();
    const uint32_t ruleCount = 200;
    for (uint32_t i = 0; i < ruleCount; ++i) {
        const uint32_t id = CreateWaitForTargetRule("rule " + std::to_string(i), i + 1, 1,
                                                    MakePos(0.0f, 0.0f, 0.0f), i + 1000, 2,
                                                    MakePos(0.0f, 0.0f, 0.0f), static_cast<int32_t>(i));
        CHECK_EQ(id, i + 1);
    }
    CHECK_EQ(GetAllRules().size(), size_t{200});
    const std::vector<SyncPointRule> many = GetAllRules();
    CHECK_EQ(many.back().syncId, uint32_t{200});
    CHECK_EQ(many.front().syncId, uint32_t{1});
    const uint32_t nextAfterMany = CreateWaitForTargetRule(
        "next", 1u, 0, MakePos(0.0f, 0.0f, 0.0f), 2u, 0, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(nextAfterMany, uint32_t{201});
}

void TestReplaceAllRulesAndIdContinuation() {
    Reset();
    SyncPointRule ruleNine;
    ruleNine.syncId = 9u;
    ruleNine.label = "Nine";
    ruleNine.mode = SyncPointMode::AllReachBarrier;
    ruleNine.delayMs = 100;
    ruleNine.satisfiedAtMs = 50;
    ruleNine.released = true;
    ruleNine.participants.push_back(MakeParticipant(1u, 2, 3.0f, 4.0f, 5.0f, false, true));

    SyncPointRule ruleFour;
    ruleFour.syncId = 4u;
    ruleFour.label = "Four";
    ruleFour.mode = SyncPointMode::WaitForTarget;
    ruleFour.delayMs = 250;
    ruleFour.satisfiedAtMs = -1;
    ruleFour.released = false;
    ruleFour.participants.push_back(MakeParticipant(6u, 1, 0.0f, 0.0f, 0.0f, false, false));
    ruleFour.participants.push_back(MakeParticipant(7u, 2, 0.0f, 0.0f, 0.0f, true, false));

    const std::vector<SyncPointRule> incoming{ruleFour, ruleNine};
    ReplaceAllRules(incoming);
    CHECK_TRUE(RuleListsEqual(GetAllRules(), incoming));
    CHECK_TRUE(FindRule(4u) != nullptr);
    CHECK_TRUE(FindRule(9u) != nullptr);
    CHECK_TRUE(FindRule(1u) == nullptr);

    const uint32_t afterReplace = CreateWaitForTargetRule(
        "after replace", 8u, 1, MakePos(0.0f, 0.0f, 0.0f), 9u, 2, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(afterReplace, uint32_t{10});
    CHECK_EQ(GetAllRules().size(), size_t{3});

    // Replacing with an empty set restores the first monotonic ID.
    ReplaceAllRules(std::vector<SyncPointRule>{});
    CHECK_EQ(GetAllRules().size(), size_t{0});
    CHECK_TRUE(FindRule(10u) == nullptr);
    const uint32_t afterClear = CreateWaitForTargetRule(
        "after clear", 8u, 1, MakePos(0.0f, 0.0f, 0.0f), 9u, 2, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(afterClear, uint32_t{1});

    // next ID is always max(existing) + 1, even if prior issued IDs were higher.
    const uint32_t second = CreateWaitForTargetRule(
        "second", 8u, 1, MakePos(0.0f, 0.0f, 0.0f), 9u, 2, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(second, uint32_t{2});
    ReplaceAllRules(std::vector<SyncPointRule>{ruleFour});
    const uint32_t afterLowerReplace = CreateWaitForTargetRule(
        "after lower", 8u, 1, MakePos(0.0f, 0.0f, 0.0f), 9u, 2, MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(afterLowerReplace, uint32_t{5});
    CHECK_EQ(GetAllRules().size(), size_t{2});
}

void TestWaitForTargetOneWayDependency() {
    Reset();
    const uint32_t id = CreateWaitForTargetRule(
        "Alpha waits for Bravo", 100u, 3, MakePos(0.0f, 0.0f, 0.0f), 200u, 5,
        MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(id, uint32_t{1});

    CHECK_TRUE(WaitAtOrigin(100u, 3));
    CHECK_TRUE(!WaitAtOrigin(100u, 2));
    CHECK_TRUE(!WaitAtOrigin(100u, 4));
    CHECK_TRUE(!WaitAtOrigin(200u, 5));
    CHECK_TRUE(!WaitAtOrigin(200u, 3));
    CHECK_TRUE(!WaitAtOrigin(999u, 3));

    std::vector<uint32_t> released = EvaluateTick(100, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);

    // The waiter arriving does not matter; the trigger at index 4 has not reached index 5.
    released = EvaluateTick(200, MakeProgress({{200u, 4}, {100u, 3}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(!rule->participants[0].isTriggerOnly);
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].isTriggerOnly);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_TRUE(WaitAtOrigin(100u, 3));
    CHECK_TRUE(!WaitAtOrigin(200u, 5));
    int arrived = 99;
    int required = 99;
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 1);

    // Trigger arrival satisfies the rule and immediately releases a zero-delay rule.
    released = EvaluateTick(250, MakeProgress({{100u, 3}, {200u, 5}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], id);
    rule = FindRule(id);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{250});
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(!WaitAtOrigin(100u, 3));
    CHECK_TRUE(!WaitAtOrigin(100u, 2));
    CHECK_TRUE(!WaitAtOrigin(200u, 5));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 1);

    released = EvaluateTick(300, MakeProgress({{100u, 3}, {200u, 5}}));
    CHECK_EQ(released.size(), size_t{0});
    CHECK_EQ(FindRule(id)->satisfiedAtMs, int32_t{250});
    CHECK_EQ(GetAllRules().size(), size_t{1});

    // The waiter does not need to arrive when the trigger arrives.
    const uint32_t triggerOnlyId = CreateWaitForTargetRule(
        "Trigger alone releases", 300u, 1, MakePos(0.0f, 0.0f, 0.0f), 400u, 8,
        MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(triggerOnlyId, uint32_t{2});
    CHECK_TRUE(WaitAtOrigin(300u, 1));
    released = EvaluateTick(500, MakeProgress({{400u, 8}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], triggerOnlyId);
    rule = FindRule(triggerOnlyId);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{500});
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(!WaitAtOrigin(300u, 1));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 1);

    // Progress beyond the configured index also counts as arrival.
    const uint32_t overshootId = CreateWaitForTargetRule(
        "Overshoot", 500u, 4, MakePos(0.0f, 0.0f, 0.0f), 600u, 6,
        MakePos(0.0f, 0.0f, 0.0f), 0);
    CHECK_EQ(overshootId, uint32_t{3});
    released = EvaluateTick(600, MakeProgress({{500u, 10}, {600u, 99}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], overshootId);
    rule = FindRule(overshootId);
    CHECK_TRUE(rule->released);
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
}

void TestWaitForTargetMultipleTriggersAndStickyArrival() {
    Reset();
    SyncPointRule custom;
    custom.syncId = 7u;
    custom.label = "Multiple triggers";
    custom.mode = SyncPointMode::WaitForTarget;
    custom.delayMs = 0;
    custom.satisfiedAtMs = -1;
    custom.released = false;
    custom.participants.push_back(MakeParticipant(10u, 1, 0.0f, 0.0f, 0.0f, false, false));
    custom.participants.push_back(MakeParticipant(20u, 2, 0.0f, 0.0f, 0.0f, true, false));
    custom.participants.push_back(MakeParticipant(30u, 4, 0.0f, 0.0f, 0.0f, true, false));
    ReplaceAllRules(std::vector<SyncPointRule>{custom});

    CHECK_TRUE(WaitAtOrigin(10u, 1));
    CHECK_TRUE(!WaitAtOrigin(20u, 2));
    CHECK_TRUE(!WaitAtOrigin(30u, 4));

    int arrived = -1;
    int required = -1;
    GetRuleProgress(custom, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 2);

    std::vector<uint32_t> released = EvaluateTick(100, MakeProgress({{20u, 2}}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(7u);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(!rule->participants[2].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_TRUE(WaitAtOrigin(10u, 1));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 2);

    // Progress below the second trigger's node does not satisfy it.
    released = EvaluateTick(150, MakeProgress({{20u, 2}, {30u, 3}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(7u);
    CHECK_TRUE(!rule->participants[2].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 2);

    // Trigger 20 is absent on this tick, but its arrived flag is sticky.
    released = EvaluateTick(200, MakeProgress({{30u, 4}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], uint32_t{7});
    rule = FindRule(7u);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{200});
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(rule->participants[2].arrived);
    CHECK_TRUE(!WaitAtOrigin(10u, 1));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 2);
    CHECK_EQ(required, 2);
}

void TestAllReachBarrierThreeTroopers() {
    Reset();
    const std::vector<SyncParticipant> members{
        MakeParticipant(101u, 2, 0.0f, 0.0f, 0.0f, true, true),
        MakeParticipant(102u, 4, 0.0f, 0.0f, 0.0f, false, false),
        MakeParticipant(103u, 7, 0.0f, 0.0f, 0.0f, true, false),
    };
    const uint32_t id = CreateAllReachBarrierRule("Bravo breach barrier", members, 0);
    CHECK_EQ(id, uint32_t{1});
    const SyncPointRule* rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->mode == SyncPointMode::AllReachBarrier);
    CHECK_EQ(rule->participants.size(), size_t{3});
    CHECK_TRUE(!rule->participants[0].isTriggerOnly);
    CHECK_TRUE(!rule->participants[1].isTriggerOnly);
    CHECK_TRUE(!rule->participants[2].isTriggerOnly);
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_TRUE(!rule->participants[2].arrived);

    CHECK_TRUE(WaitAtOrigin(101u, 2));
    CHECK_TRUE(WaitAtOrigin(102u, 4));
    CHECK_TRUE(WaitAtOrigin(103u, 7));
    CHECK_TRUE(!WaitAtOrigin(101u, 1));
    CHECK_TRUE(!WaitAtOrigin(102u, 5));
    CHECK_TRUE(!WaitAtOrigin(103u, 6));
    CHECK_TRUE(!WaitAtOrigin(999u, 2));

    int arrived = -1;
    int required = -1;
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 3);

    std::vector<uint32_t> released = EvaluateTick(50, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});

    released = EvaluateTick(100, MakeProgress({{101u, 2}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_TRUE(!rule->participants[2].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    // An arrived member still waits while another member has not arrived.
    CHECK_TRUE(WaitAtOrigin(101u, 2));
    CHECK_TRUE(WaitAtOrigin(102u, 4));
    CHECK_TRUE(WaitAtOrigin(103u, 7));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 3);

    released = EvaluateTick(200, MakeProgress({{101u, 2}, {102u, 4}, {103u, 6}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(!rule->participants[2].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_TRUE(WaitAtOrigin(101u, 2));
    CHECK_TRUE(WaitAtOrigin(102u, 4));
    CHECK_TRUE(WaitAtOrigin(103u, 7));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 2);
    CHECK_EQ(required, 3);

    // Last member arrives: all three are still held before the tick and all release together.
    CHECK_TRUE(WaitAtOrigin(103u, 7));
    released = EvaluateTick(400, MakeProgress({{101u, 2}, {102u, 5}, {103u, 7}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], id);
    rule = FindRule(id);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{400});
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(rule->participants[2].arrived);
    CHECK_TRUE(!WaitAtOrigin(101u, 2));
    CHECK_TRUE(!WaitAtOrigin(102u, 4));
    CHECK_TRUE(!WaitAtOrigin(102u, 5));
    CHECK_TRUE(!WaitAtOrigin(103u, 7));
    GetRuleProgress(*rule, arrived, required);
    CHECK_EQ(arrived, 3);
    CHECK_EQ(required, 3);

    released = EvaluateTick(500, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{400});
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(rule->participants[2].arrived);
}

void TestDelayAfterSync() {
    Reset();
    const uint32_t waitId = CreateWaitForTargetRule(
        "Delayed wait", 10u, 3, MakePos(0.0f, 0.0f, 0.0f), 20u, 5, MakePos(0.0f, 0.0f, 0.0f),
        1500);
    CHECK_EQ(waitId, uint32_t{1});
    CHECK_EQ(FindRule(waitId)->delayMs, int32_t{1500});

    std::vector<uint32_t> released = EvaluateTick(500, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});
    CHECK_EQ(FindRule(waitId)->satisfiedAtMs, int32_t{-1});

    // Condition first becomes true at t=1000; release is due at 1000 + 1500 = 2500.
    released = EvaluateTick(1000, MakeProgress({{20u, 5}}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(waitId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(WaitAtOrigin(10u, 3));

    released = EvaluateTick(2499, MakeProgress({{20u, 2}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(waitId);
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(WaitAtOrigin(10u, 3));

    // Trigger progress regresses / disappears, but arrived is sticky and timing is preserved.
    released = EvaluateTick(2500, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], waitId);
    rule = FindRule(waitId);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(!WaitAtOrigin(10u, 3));
    CHECK_EQ(EvaluateTick(3000, MakeProgress({})).size(), size_t{0});
    CHECK_EQ(FindRule(waitId)->satisfiedAtMs, int32_t{1000});

    // Barrier with post-arrival delay.
    std::vector<SyncParticipant> barMembers{
        MakeParticipant(101u, 2), MakeParticipant(102u, 4), MakeParticipant(103u, 6)};
    const uint32_t barrierId = CreateAllReachBarrierRule("Delayed barrier", barMembers, 2000);
    CHECK_EQ(barrierId, uint32_t{2});
    released = EvaluateTick(100, MakeProgress({{101u, 2}, {102u, 4}, {103u, 6}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(barrierId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{100});
    CHECK_TRUE(WaitAtOrigin(101u, 2));
    CHECK_TRUE(WaitAtOrigin(102u, 4));
    CHECK_TRUE(WaitAtOrigin(103u, 6));

    released = EvaluateTick(2099, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});
    CHECK_EQ(FindRule(barrierId)->satisfiedAtMs, int32_t{100});
    CHECK_TRUE(!FindRule(barrierId)->released);
    CHECK_TRUE(WaitAtOrigin(101u, 2));
    CHECK_TRUE(WaitAtOrigin(102u, 4));
    CHECK_TRUE(WaitAtOrigin(103u, 6));

    released = EvaluateTick(2100, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], barrierId);
    CHECK_TRUE(FindRule(barrierId)->released);
    CHECK_EQ(FindRule(barrierId)->satisfiedAtMs, int32_t{100});
    CHECK_TRUE(!WaitAtOrigin(101u, 2));
    CHECK_TRUE(!WaitAtOrigin(102u, 4));
    CHECK_TRUE(!WaitAtOrigin(103u, 6));
    CHECK_EQ(EvaluateTick(2101, MakeProgress({})).size(), size_t{0});
}

void TestDelayClampAtRuntimeAndMultipleReleases() {
    Reset();
    const uint32_t overId = CreateWaitForTargetRule(
        "Clamped max", 1u, 1, MakePos(0.0f, 0.0f, 0.0f), 2u, 2, MakePos(0.0f, 0.0f, 0.0f),
        20000);
    CHECK_EQ(FindRule(overId)->delayMs, int32_t{10000});
    CHECK_EQ(EvaluateTick(0, MakeProgress({{2u, 2}})).size(), size_t{0});
    CHECK_EQ(FindRule(overId)->satisfiedAtMs, int32_t{0});
    CHECK_EQ(EvaluateTick(9999, MakeProgress({})).size(), size_t{0});
    CHECK_TRUE(!FindRule(overId)->released);
    std::vector<uint32_t> released = EvaluateTick(10000, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], overId);

    const uint32_t negativeId = CreateWaitForTargetRule(
        "Clamped min", 3u, 1, MakePos(0.0f, 0.0f, 0.0f), 4u, 1, MakePos(0.0f, 0.0f, 0.0f),
        -250);
    CHECK_EQ(FindRule(negativeId)->delayMs, int32_t{0});
    released = EvaluateTick(10050, MakeProgress({{4u, 1}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], negativeId);
    CHECK_EQ(FindRule(negativeId)->satisfiedAtMs, int32_t{10050});

    // Two rules triggered together release on separate ticks according to their own delays.
    const uint32_t fastId = CreateWaitForTargetRule(
        "Fast", 10u, 1, MakePos(0.0f, 0.0f, 0.0f), 99u, 9, MakePos(0.0f, 0.0f, 0.0f), 0);
    const uint32_t slowId = CreateWaitForTargetRule(
        "Slow", 11u, 1, MakePos(0.0f, 0.0f, 0.0f), 99u, 9, MakePos(0.0f, 0.0f, 0.0f), 500);
    released = EvaluateTick(11000, MakeProgress({{99u, 9}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], fastId);
    CHECK_TRUE(FindRule(fastId)->released);
    CHECK_TRUE(!FindRule(slowId)->released);
    CHECK_EQ(FindRule(slowId)->satisfiedAtMs, int32_t{11000});
    released = EvaluateTick(11499, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{0});
    released = EvaluateTick(11500, MakeProgress({}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], slowId);

    // Several rules releasing on the same tick are all reported in rule order.
    const uint32_t first = CreateWaitForTargetRule(
        "Together one", 20u, 1, MakePos(0.0f, 0.0f, 0.0f), 88u, 5, MakePos(0.0f, 0.0f, 0.0f),
        0);
    const uint32_t second = CreateWaitForTargetRule(
        "Together two", 21u, 1, MakePos(0.0f, 0.0f, 0.0f), 88u, 5, MakePos(0.0f, 0.0f, 0.0f),
        0);
    released = EvaluateTick(12000, MakeProgress({{88u, 5}}));
    const std::vector<uint32_t> expected{first, second};
    CHECK_TRUE(released == expected);
}

void TestMarkRuleReleasedAndSkipReleased() {
    Reset();
    const uint32_t hostReleased = CreateWaitForTargetRule(
        "Host released", 10u, 2, MakePos(0.0f, 0.0f, 0.0f), 20u, 4, MakePos(0.0f, 0.0f, 0.0f),
        0);
    const uint32_t pending = CreateWaitForTargetRule(
        "Still pending", 30u, 2, MakePos(0.0f, 0.0f, 0.0f), 40u, 4, MakePos(0.0f, 0.0f, 0.0f),
        5000);
    const std::vector<SyncParticipant> members{MakeParticipant(50u, 1), MakeParticipant(60u, 3)};
    const uint32_t markedDuringDelay = CreateAllReachBarrierRule("Marked early", members, 10000);

    CHECK_TRUE(WaitAtOrigin(10u, 2));
    CHECK_TRUE(WaitAtOrigin(50u, 1));
    CHECK_TRUE(WaitAtOrigin(60u, 3));
    MarkRuleReleased(hostReleased);
    const SyncPointRule* rule = FindRule(hostReleased);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!WaitAtOrigin(10u, 2));
    CHECK_TRUE(WaitAtOrigin(30u, 2));
    CHECK_TRUE(WaitAtOrigin(50u, 1));
    CHECK_TRUE(WaitAtOrigin(60u, 3));

    const auto allArrived = MakeProgress(
        {{10u, 2}, {20u, 4}, {30u, 2}, {40u, 4}, {50u, 1}, {60u, 3}});
    std::vector<uint32_t> released = EvaluateTick(1000, allArrived);
    CHECK_EQ(released.size(), size_t{0});
    CHECK_TRUE(FindRule(hostReleased)->released);
    CHECK_EQ(FindRule(hostReleased)->satisfiedAtMs, int32_t{-1});
    // Released rules are skipped entirely by runtime evaluation.
    CHECK_TRUE(!FindRule(hostReleased)->participants[0].arrived);
    CHECK_TRUE(!FindRule(pending)->released);
    CHECK_EQ(FindRule(pending)->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(!FindRule(markedDuringDelay)->released);
    CHECK_EQ(FindRule(markedDuringDelay)->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(WaitAtOrigin(30u, 2));
    CHECK_TRUE(WaitAtOrigin(50u, 1));

    // Marking a rule during its post-arrival delay cancels its pending release.
    MarkRuleReleased(markedDuringDelay);
    CHECK_TRUE(FindRule(markedDuringDelay)->released);
    CHECK_EQ(FindRule(markedDuringDelay)->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(!WaitAtOrigin(50u, 1));
    CHECK_TRUE(!WaitAtOrigin(60u, 3));

    released = EvaluateTick(11000, allArrived);
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], pending);
    CHECK_TRUE(FindRule(pending)->released);
    CHECK_EQ(FindRule(pending)->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(FindRule(markedDuringDelay)->released);
    CHECK_EQ(FindRule(markedDuringDelay)->satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(!WaitAtOrigin(30u, 2));

    // Unknown IDs and repeated marks are harmless no-ops.
    MarkRuleReleased(0u);
    MarkRuleReleased(9999u);
    MarkRuleReleased(hostReleased);
    CHECK_EQ(GetAllRules().size(), size_t{3});
    CHECK_TRUE(FindRule(0u) == nullptr);
    CHECK_TRUE(FindRule(9999u) == nullptr);
    CHECK_TRUE(FindRule(hostReleased)->released);
    CHECK_EQ(EvaluateTick(12000, allArrived).size(), size_t{0});
}

void TestProgressCounting() {
    SyncPointRule waitRule;
    waitRule.mode = SyncPointMode::WaitForTarget;
    waitRule.participants = {
        MakeParticipant(1u, 1, 0.0f, 0.0f, 0.0f, false, true),
        MakeParticipant(2u, 2, 0.0f, 0.0f, 0.0f, true, false),
        MakeParticipant(3u, 3, 0.0f, 0.0f, 0.0f, true, true),
        MakeParticipant(4u, 4, 0.0f, 0.0f, 0.0f, false, true),
    };
    int arrived = -1;
    int required = -1;
    GetRuleProgress(waitRule, arrived, required);
    CHECK_EQ(arrived, 1);
    CHECK_EQ(required, 2);

    waitRule.participants[1].arrived = true;
    GetRuleProgress(waitRule, arrived, required);
    CHECK_EQ(arrived, 2);
    CHECK_EQ(required, 2);

    SyncPointRule barrierRule;
    barrierRule.mode = SyncPointMode::AllReachBarrier;
    barrierRule.participants = {
        MakeParticipant(1u, 1, 0.0f, 0.0f, 0.0f, true, true),
        MakeParticipant(2u, 2, 0.0f, 0.0f, 0.0f, false, false),
        MakeParticipant(3u, 3, 0.0f, 0.0f, 0.0f, false, true),
        MakeParticipant(4u, 4, 0.0f, 0.0f, 0.0f, false, false),
    };
    GetRuleProgress(barrierRule, arrived, required);
    CHECK_EQ(arrived, 2);
    CHECK_EQ(required, 4);

    barrierRule.participants.clear();
    arrived = 77;
    required = 88;
    GetRuleProgress(barrierRule, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 0);

    waitRule.participants = {MakeParticipant(1u, 1, 0.0f, 0.0f, 0.0f, false, true)};
    arrived = 77;
    required = 88;
    GetRuleProgress(waitRule, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 0);

    SyncPointRule unknownMode;
    unknownMode.mode = static_cast<SyncPointMode>(42);
    unknownMode.participants = {MakeParticipant(1u, 1, 0.0f, 0.0f, 0.0f, false, true)};
    arrived = 77;
    required = 88;
    GetRuleProgress(unknownMode, arrived, required);
    CHECK_EQ(arrived, 0);
    CHECK_EQ(required, 0);
}

void TestCodecEmptyAndResetPayload() {
    Reset();
    const std::string payload = EncodeAllRules();
    CHECK_TRUE(!payload.empty());
    bool printableAscii = true;
    for (char raw : payload) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c < 0x21u || c > 0x7Eu) printableAscii = false;
    }
    CHECK_TRUE(printableAscii);
    CHECK_EQ(EncodeAllRules(), payload);

    std::vector<SyncPointRule> decoded = MakeSentinelRules();
    CHECK_TRUE(DecodeAllRules(payload, decoded));
    CHECK_EQ(decoded.size(), size_t{0});
    // Decoding alone does not mutate the live engine state.
    CHECK_EQ(GetAllRules().size(), size_t{0});

    const std::string signedEmpty = SignContent("TPS-SYNC-1|0");
    CHECK_EQ(signedEmpty, payload);
    std::vector<SyncPointRule> out = MakeSentinelRules();
    CHECK_TRUE(DecodeAllRules(signedEmpty, out));
    CHECK_EQ(out.size(), size_t{0});
}

void TestCodecRoundTripAllFields() {
    Reset();
    std::string labelWithNul("Sync \xE5\x90\x8C\xE6\xAD\xA5 | 100% \n\t \"q\" \\ ");
    labelWithNul.push_back('\0');
    labelWithNul += "end";

    std::string allBytes;
    for (int i = 0; i < 256; ++i) allBytes.push_back(static_cast<char>(static_cast<unsigned char>(i)));
    const std::string longLabel = std::string(2048, 'Z') + "\xE9\x95\xBF\xE6\xA0\x87\xE7\xAD\xBE";

    std::vector<SyncPointRule> rich;
    {
        SyncPointRule rule;
        rule.syncId = 7u;
        rule.label = labelWithNul;
        rule.mode = SyncPointMode::WaitForTarget;
        rule.delayMs = 12345;
        rule.satisfiedAtMs = 987654321;
        rule.released = true;
        rule.participants.push_back(MakeParticipantBits(0xDEADBEEFu, -1, 0x80000000u, 0x7F800000u,
                                                         0xFF800000u, false, false));
        rule.participants.push_back(MakeParticipantBits(0xFFFFFFFFu, 2147483647, 0x7FC00001u,
                                                         0x7FC00002u, 0x00000001u, true, true));
        rich.push_back(rule);
    }
    {
        SyncPointRule rule;
        rule.syncId = 42u;
        rule.label = allBytes;
        rule.mode = SyncPointMode::AllReachBarrier;
        rule.delayMs = std::numeric_limits<int32_t>::min();
        rule.satisfiedAtMs = std::numeric_limits<int32_t>::max();
        rule.released = false;
        rule.participants.push_back(MakeParticipantBits(0xFFFFFFFFu, std::numeric_limits<int32_t>::min(),
                                                         0x3F800000u, 0xBF800000u, 0x40490FDBu,
                                                         true, true));
        rule.participants.push_back(MakeParticipantBits(0u, 0, 0x00000000u, 0x80000000u, 0x00000000u,
                                                         false, false));
        rule.participants.push_back(MakeParticipantBits(123456789u, -123456789, 0x7F7FFFFFu,
                                                         0x00800000u, 0xC0C80000u, false, true));
        rich.push_back(rule);
    }
    {
        SyncPointRule rule;
        rule.syncId = std::numeric_limits<uint32_t>::max();
        rule.label = "";
        rule.mode = SyncPointMode::AllReachBarrier;
        rule.delayMs = 10000;
        rule.satisfiedAtMs = -1;
        rule.released = false;
        rich.push_back(rule);
    }
    {
        SyncPointRule rule;
        rule.syncId = 1u;
        rule.label = longLabel;
        rule.mode = SyncPointMode::WaitForTarget;
        rule.delayMs = 0;
        rule.satisfiedAtMs = -1;
        rule.released = false;
        rule.participants.push_back(MakeParticipant(5u, 9, -0.0f, 0.1f, 123456.789f, true, false));
        rich.push_back(rule);
    }

    ReplaceAllRules(rich);
    const std::string payload = EncodeAllRules();
    CHECK_TRUE(!payload.empty());
    bool printableAscii = true;
    for (char raw : payload) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c < 0x21u || c > 0x7Eu) printableAscii = false;
    }
    CHECK_TRUE(printableAscii);
    CHECK_EQ(EncodeAllRules(), payload);

    std::vector<SyncPointRule> decoded = MakeSentinelRules();
    CHECK_TRUE(DecodeAllRules(payload, decoded));
    CHECK_TRUE(RuleListsEqual(decoded, rich));
    CHECK_EQ(decoded.size(), rich.size());
    if (decoded.size() == rich.size()) {
        for (size_t i = 0; i < rich.size(); ++i) {
            CHECK_TRUE(RulesEqual(decoded[i], rich[i]));
        }
        if (!decoded.empty() && decoded[0].participants.size() == 2) {
            CHECK_EQ(FloatBits(decoded[0].participants[0].anchorPos.x), uint32_t{0x80000000u});
            CHECK_EQ(FloatBits(decoded[0].participants[1].anchorPos.x), uint32_t{0x7FC00001u});
            CHECK_EQ(FloatBits(decoded[0].participants[1].anchorPos.z), uint32_t{0x00000001u});
        }
    }

    // Decoding into outRules is pure; live state only changes through ReplaceAllRules.
    CHECK_TRUE(RuleListsEqual(GetAllRules(), rich));
    Reset();
    CHECK_EQ(GetAllRules().size(), size_t{0});
    ReplaceAllRules(decoded);
    CHECK_TRUE(RuleListsEqual(GetAllRules(), rich));
    CHECK_EQ(EncodeAllRules(), payload);
    Reset();
}

void TestCodecRoundTripRuntimeStates() {
    Reset();
    const std::string unicodeWait = "\xE5\x90\x8C\xE6\xAD\xA5\xE7\xAD\x89\xE5\xBE\x85%20->%20\xE7\x9B\xAE\xE6\xA0\x87";
    const std::string unicodeBarrier =
        "\xE4\xB8\x89\xE4\xBA\xBA\xE5\x88\xB0\xE8\xBE\xBE\xEF\xBD\x9C\xE5\xB1\x8F\xE9\x9A\x9C \"alpha\"";
    const uint32_t waitId = CreateWaitForTargetRule(
        unicodeWait, 10u, 3, MakePos(-1.25f, 2.5f, 3.75f), 20u, 5, MakePos(4.125f, -5.5f, 6.875f),
        1500);
    const std::vector<SyncParticipant> barrierMembers{
        MakeParticipant(101u, 2, -0.5f, 0.0f, 1.5f),
        MakeParticipant(102u, 4, 2.0f, -3.0f, 4.0f),
        MakeParticipant(103u, 7, 5.5f, 6.5f, -7.5f),
    };
    const uint32_t barrierId = CreateAllReachBarrierRule(unicodeBarrier, barrierMembers, 2500);
    const std::vector<SyncParticipant> quickMembers{MakeParticipant(201u, 1), MakeParticipant(202u, 2)};
    const uint32_t quickId = CreateAllReachBarrierRule("Release soon", quickMembers, 0);
    CHECK_EQ(waitId, uint32_t{1});
    CHECK_EQ(barrierId, uint32_t{2});
    CHECK_EQ(quickId, uint32_t{3});

    std::vector<uint32_t> released = EvaluateTick(
        1000, MakeProgressAt({{10u, {3, MakePos(-1.25f, 2.5f, 3.75f)}},
                              {20u, {5, MakePos(4.125f, -5.5f, 6.875f)}},
                              {101u, {2, MakePos(-0.5f, 0.0f, 1.5f)}},
                              {102u, {4, MakePos(2.0f, -3.0f, 4.0f)}},
                              {103u, {6, MakePos(5.5f, 6.5f, -7.5f)}},
                              {201u, {1, MakePos(0.0f, 0.0f, 0.0f)}}}));
    CHECK_EQ(released.size(), size_t{0});

    released = EvaluateTick(1500, MakeProgress({{201u, 1}, {202u, 2}}));
    const std::vector<uint32_t> expectedQuick{quickId};
    CHECK_TRUE(released == expectedQuick);

    released = EvaluateTick(2500, MakeProgressAt({{103u, {7, MakePos(5.5f, 6.5f, -7.5f)}}}));
    const std::vector<uint32_t> expectedWait{waitId};
    CHECK_TRUE(released == expectedWait);

    const std::vector<SyncPointRule> state = GetAllRules();
    CHECK_EQ(state.size(), size_t{3});
    if (state.size() != 3) return;
    CHECK_TRUE(state[0].released);
    CHECK_EQ(state[0].satisfiedAtMs, int32_t{1000});
    CHECK_TRUE(state[0].participants[0].arrived);
    CHECK_TRUE(state[0].participants[1].arrived);
    CHECK_TRUE(!state[1].released);
    CHECK_EQ(state[1].satisfiedAtMs, int32_t{2500});
    CHECK_TRUE(state[1].participants[0].arrived);
    CHECK_TRUE(state[1].participants[1].arrived);
    CHECK_TRUE(state[1].participants[2].arrived);
    CHECK_TRUE(state[2].released);
    CHECK_EQ(state[2].satisfiedAtMs, int32_t{1500});
    CHECK_TRUE(state[2].participants[0].arrived);
    CHECK_TRUE(state[2].participants[1].arrived);
    CHECK_EQ(state[0].label, unicodeWait);
    CHECK_EQ(state[1].label, unicodeBarrier);

    const std::string payload = EncodeAllRules();
    bool printableAscii = true;
    for (char raw : payload) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c < 0x21u || c > 0x7Eu) printableAscii = false;
    }
    CHECK_TRUE(printableAscii);

    std::vector<SyncPointRule> decoded;
    CHECK_TRUE(DecodeAllRules(payload, decoded));
    CHECK_TRUE(RuleListsEqual(decoded, state));
    if (decoded.size() == 3) {
        CHECK_TRUE(decoded[0].released);
        CHECK_EQ(decoded[0].satisfiedAtMs, int32_t{1000});
        CHECK_TRUE(!decoded[1].released);
        CHECK_EQ(decoded[1].satisfiedAtMs, int32_t{2500});
        CHECK_TRUE(decoded[2].released);
        CHECK_EQ(decoded[2].satisfiedAtMs, int32_t{1500});
    }

    Reset();
    ReplaceAllRules(decoded);
    released = EvaluateTick(5000, MakeProgress({}));
    const std::vector<uint32_t> expectedBarrier{barrierId};
    CHECK_TRUE(released == expectedBarrier);
    CHECK_TRUE(!WaitAtOrigin(101u, 2));
    CHECK_TRUE(!WaitAtOrigin(102u, 4));
    CHECK_TRUE(!WaitAtOrigin(103u, 7));
}

void TestCodecLabelEscaping() {
    Reset();
    std::string allBytes;
    for (int i = 0; i < 256; ++i) allBytes.push_back(static_cast<char>(static_cast<unsigned char>(i)));
    const std::vector<std::string> labels{
        "",
        "plain",
        "with spaces and 123",
        "pipe|inside",
        "percent%and%25",
        "semi;semi,colon:=quotes\"'\\",
        "line1\nline2\r\t",
        "\xE5\x90\x8C\xE6\xAD\xA5\xE7\x82\xB9",
        "emoji \xF0\x9F\x8E\xAF",
        allBytes,
        std::string(500, 'q'),
    };

    std::vector<SyncPointRule> expected;
    for (size_t i = 0; i < labels.size(); ++i) {
        const uint32_t id = CreateAllReachBarrierRule(
            labels[i], std::vector<SyncParticipant>{MakeParticipant(static_cast<uint32_t>(i + 1), 1)},
            static_cast<int32_t>(i * 11));
        CHECK_EQ(id, static_cast<uint32_t>(i + 1));
        const SyncPointRule* rule = FindRule(id);
        CHECK_TRUE(rule != nullptr);
        if (rule != nullptr) expected.push_back(*rule);
    }
    const std::string payload = EncodeAllRules();
    bool printableAscii = true;
    for (char raw : payload) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c < 0x21u || c > 0x7Eu) printableAscii = false;
    }
    CHECK_TRUE(printableAscii);

    std::vector<SyncPointRule> decoded;
    CHECK_TRUE(DecodeAllRules(payload, decoded));
    CHECK_TRUE(RuleListsEqual(decoded, expected));
    if (decoded.size() == labels.size()) {
        for (size_t i = 0; i < labels.size(); ++i) CHECK_EQ(decoded[i].label, labels[i]);
    }
    Reset();
}

void TestCodecRejectsMalformedPayloads() {
    EXPECT_DECODE_FAIL(std::string());
    EXPECT_DECODE_FAIL(std::string("garbage"));
    EXPECT_DECODE_FAIL(std::string("TPS-SYNC-1"));
    EXPECT_DECODE_FAIL(std::string("TPS-SYNC-1|0"));
    EXPECT_DECODE_FAIL(std::string("TPS-SYNC-1|0|00000000"));
    EXPECT_DECODE_FAIL(std::string("TPS-SYNC-1|0|zzzzzzzz"));
    EXPECT_DECODE_FAIL(std::string("TPS-SYNC-1|0|00000000\n"));
    EXPECT_DECODE_FAIL(std::string("tps-sync-1|0|00000000"));
    EXPECT_DECODE_FAIL(std::string("\0\xFF", 2));
    EXPECT_DECODE_FAIL(std::string("\xEF\xBB\xBFTPS-SYNC-1|0|00000000"));

    Reset();
    const uint32_t id = CreateWaitForTargetRule(
        "Payload integrity \xE5\x90\x8C\xE6\xAD\xA5", 10u, 3, MakePos(-1.25f, 2.5f, 3.75f), 20u, 5,
        MakePos(4.125f, -5.5f, 6.875f), 1500);
    CreateAllReachBarrierRule("Three",
                              std::vector<SyncParticipant>{MakeParticipant(101u, 2),
                                                           MakeParticipant(102u, 4),
                                                           MakeParticipant(103u, 7)},
                              250);
    CHECK_EQ(id, uint32_t{1});
    EvaluateTick(1000, MakeProgressAt({{20u, {5, MakePos(4.125f, -5.5f, 6.875f)}},
                                       {101u, {2, MakePos(0.0f, 0.0f, 0.0f)}},
                                       {102u, {4, MakePos(0.0f, 0.0f, 0.0f)}}}));
    const std::string payload = EncodeAllRules();
    CHECK_TRUE(payload.size() > 20);

    // Every proper prefix of a valid payload is rejected.
    for (size_t length = 0; length < payload.size(); ++length) {
        EXPECT_DECODE_FAIL(payload.substr(0, length));
    }

    // Any single-character corruption is rejected.
    for (size_t i = 0; i < payload.size(); ++i) {
        std::string mutated = payload;
        mutated[i] = (payload[i] == '0') ? '1' : '0';
        EXPECT_DECODE_FAIL(mutated);
    }

    EXPECT_DECODE_FAIL(payload + "0");
    EXPECT_DECODE_FAIL(payload + "|");
    EXPECT_DECODE_FAIL(payload + "|0");
    EXPECT_DECODE_FAIL(payload + "\n");
    EXPECT_DECODE_FAIL(std::string("x") + payload);
    EXPECT_DECODE_FAIL(std::string(" ") + payload);

    // Valid checksum but structurally invalid contents exercise the parser itself.
    EXPECT_SIGNED_FAIL(std::string(""));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-2|0"));
    EXPECT_SIGNED_FAIL(std::string("tps-sync-1|0"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1||0"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|-1"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|+1"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|1.0"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|one"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|4294967296"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|4294967295"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|2|5|ok|0|0|-1|0|0"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|0|extra"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|0|5|ok|0|0|-1|0|0"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|1|5|ok|0|0|-1|0|0|extra"));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|1|5|ok|0|0|-1|0|0|0"));

    const std::string validOneRule = OneRuleContent();
    {
        std::vector<SyncPointRule> decoded = MakeSentinelRules();
        CHECK_TRUE(DecodeAllRules(SignContent(validOneRule), decoded));
        CHECK_EQ(decoded.size(), size_t{1});
        if (decoded.size() == 1) {
            CHECK_EQ(decoded[0].syncId, uint32_t{5});
            CHECK_EQ(decoded[0].label, std::string("ok"));
            CHECK_TRUE(decoded[0].mode == SyncPointMode::WaitForTarget);
            CHECK_EQ(decoded[0].delayMs, int32_t{0});
            CHECK_EQ(decoded[0].satisfiedAtMs, int32_t{-1});
            CHECK_TRUE(!decoded[0].released);
            CHECK_EQ(decoded[0].participants.size(), size_t{0});
        }
    }
    // Rule header field validation.
    EXPECT_SIGNED_FAIL(OneRuleContent("-5"));
    EXPECT_SIGNED_FAIL(OneRuleContent("+5"));
    EXPECT_SIGNED_FAIL(OneRuleContent("five"));
    EXPECT_SIGNED_FAIL(OneRuleContent(""));
    EXPECT_SIGNED_FAIL(OneRuleContent("4294967296"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "%"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "%2"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "%GG"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "%2G"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "bad label"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "bad\nlabel"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", std::string("raw\x01", 4)));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", std::string("\xE4\xB8\xAD", 3)));
    EXPECT_SIGNED_FAIL(std::string("TPS-SYNC-1|1|5|bad|pipe|0|0|-1|0|0"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "2"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "-1"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "barrier"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", ""));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "2147483648"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "-2147483649"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "+1"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "1.5"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", ""));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "2147483648"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-2147483649"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "abc"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "2"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "-1"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "true"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "-1"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "abc"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "4294967296"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "4294967295"));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1"));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "2", ParticipantToken()));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken() + ParticipantToken()));

    const std::string validParticipant = OneRuleContent("5", "ok", "0", "0", "-1", "0", "1",
                                                        ParticipantToken());
    {
        std::vector<SyncPointRule> decoded = MakeSentinelRules();
        CHECK_TRUE(DecodeAllRules(SignContent(validParticipant), decoded));
        CHECK_EQ(decoded.size(), size_t{1});
        if (decoded.size() == 1 && decoded[0].participants.size() == 1) {
            const SyncParticipant& p = decoded[0].participants[0];
            CHECK_EQ(p.trooperId, uint32_t{7});
            CHECK_EQ(p.wpIndex, int32_t{-1});
            CHECK_EQ(FloatBits(p.anchorPos.x), uint32_t{0});
            CHECK_EQ(FloatBits(p.anchorPos.y), uint32_t{0});
            CHECK_EQ(FloatBits(p.anchorPos.z), uint32_t{0});
            CHECK_TRUE(!p.isTriggerOnly);
            CHECK_TRUE(!p.arrived);
        }
    }

    // Participant field validation.
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("-7")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("abc")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("4294967296")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "+1")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "1.0")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "2147483648")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-2147483649")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-1", "0000000")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-1", "000000000")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-1", "0000000g")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-1", "0x123456")));
    EXPECT_SIGNED_FAIL(
        OneRuleContent("5", "ok", "0", "0", "-1", "0", "1", ParticipantToken("7", "-1", "")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1",
                                      ParticipantToken("7", "-1", "00000000", "GGGGGGGG")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1",
                                      ParticipantToken("7", "-1", "00000000", "00000000", "1234567")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1",
                                      ParticipantToken("7", "-1", "00000000", "00000000", "00000000",
                                                       "2")));
    EXPECT_SIGNED_FAIL(OneRuleContent("5", "ok", "0", "0", "-1", "0", "1",
                                      ParticipantToken("7", "-1", "00000000", "00000000", "00000000",
                                                       "0", "true")));
    EXPECT_SIGNED_FAIL(OneRuleContent(
        "5", "ok", "0", "0", "-1", "0", "1",
        "|7|-1|00000000|00000000|00000000|0"));

    // Extreme representable values, uppercase hex and percent escapes are accepted.
    const std::string extreme = OneRuleContent(
        "4294967295", "%00%E4%B8%AD%7C%25", "1", "-2147483648", "2147483647", "1", "1",
        ParticipantToken("4294967295", "-2147483648", "7FC00001", "80000000", "00000001", "1", "1"));
    std::string expectedLabel;
    expectedLabel.push_back('\0');
    expectedLabel += "\xE4\xB8\xAD|%";
    std::vector<SyncPointRule> extremeOut = MakeSentinelRules();
    CHECK_TRUE(DecodeAllRules(SignContent(extreme), extremeOut));
    CHECK_EQ(extremeOut.size(), size_t{1});
    if (extremeOut.size() == 1) {
        const SyncPointRule& rule = extremeOut[0];
        CHECK_EQ(rule.syncId, std::numeric_limits<uint32_t>::max());
        CHECK_EQ(rule.label, expectedLabel);
        CHECK_TRUE(rule.mode == SyncPointMode::AllReachBarrier);
        CHECK_EQ(rule.delayMs, std::numeric_limits<int32_t>::min());
        CHECK_EQ(rule.satisfiedAtMs, std::numeric_limits<int32_t>::max());
        CHECK_TRUE(rule.released);
        CHECK_EQ(rule.participants.size(), size_t{1});
        if (rule.participants.size() == 1) {
            const SyncParticipant& p = rule.participants[0];
            CHECK_EQ(p.trooperId, std::numeric_limits<uint32_t>::max());
            CHECK_EQ(p.wpIndex, std::numeric_limits<int32_t>::min());
            CHECK_EQ(FloatBits(p.anchorPos.x), uint32_t{0x7FC00001u});
            CHECK_EQ(FloatBits(p.anchorPos.y), uint32_t{0x80000000u});
            CHECK_EQ(FloatBits(p.anchorPos.z), uint32_t{1u});
            CHECK_TRUE(p.isTriggerOnly);
            CHECK_TRUE(p.arrived);
        }
    }
}

void TestUnknownModeRuleNotReleased() {
    // Unknown mode is not released by EvaluateTick, even if every participant arrived.
    Reset();
    SyncPointRule unknown;
    unknown.syncId = 55u;
    unknown.mode = static_cast<SyncPointMode>(9);
    unknown.participants.push_back(MakeParticipant(1u, 1, 0.0f, 0.0f, 0.0f, false, true));
    ReplaceAllRules(std::vector<SyncPointRule>{unknown});
    CHECK_EQ(EvaluateTick(100, MakeProgress({})).size(), size_t{0});
    CHECK_TRUE(!FindRule(55u)->released);
    Reset();
}

void TestWaitForTargetRejectsSelfDeadlock() {
    Reset();
    const Vec3 pos = MakePos(2.0f, 3.0f, 4.0f);
    CHECK_EQ(CreateWaitForTargetRule("self equal", 7u, 4, pos, 7u, 4, pos), uint32_t{0});
    CHECK_EQ(CreateWaitForTargetRule("self earlier", 7u, 3, pos, 7u, 5, pos), uint32_t{0});
    CHECK_EQ(CreateWaitForTargetRule("self negative", 0u, -2, pos, 0u, 0, pos), uint32_t{0});
    CHECK_EQ(CreateWaitForTargetRule("self extreme", 9u, std::numeric_limits<int32_t>::min(), pos, 9u,
                                     std::numeric_limits<int32_t>::max(), pos),
             uint32_t{0});
    CHECK_EQ(GetAllRules().size(), size_t{0});
    CHECK_TRUE(FindRule(1u) == nullptr);
    CHECK_TRUE(!ShouldTrooperWaitAt(7u, 4, pos));

    // Rejections do not consume an ID; the same trooper may wait at a later node.
    const uint32_t laterId = CreateWaitForTargetRule("self later", 7u, 6, pos, 7u, 5, pos);
    CHECK_EQ(laterId, uint32_t{1});
    const SyncPointRule* rule = FindRule(laterId);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_EQ(rule->participants[0].trooperId, uint32_t{7});
    CHECK_EQ(rule->participants[0].wpIndex, int32_t{6});
    CHECK_TRUE(!rule->participants[0].isTriggerOnly);
    CHECK_EQ(rule->participants[1].trooperId, uint32_t{7});
    CHECK_EQ(rule->participants[1].wpIndex, int32_t{5});
    CHECK_TRUE(rule->participants[1].isTriggerOnly);

    // Different troopers may synchronize at equal or decreasing waypoint indices.
    CHECK_EQ(CreateWaitForTargetRule("other same wp", 8u, 5, pos, 9u, 5, pos), uint32_t{2});
    CHECK_EQ(CreateWaitForTargetRule("other earlier", 9u, 2, pos, 8u, 5, pos), uint32_t{3});
    CHECK_EQ(GetAllRules().size(), size_t{3});

    CHECK_EQ(CreateWaitForTargetRule("self equal again", 7u, 6, pos, 7u, 6, pos), uint32_t{0});
    CHECK_EQ(CreateWaitForTargetRule("self earlier again", 7u, 4, pos, 7u, 6, pos), uint32_t{0});
    CHECK_EQ(CreateWaitForTargetRule("other self deadlock", 8u, 5, pos, 8u, 6, pos), uint32_t{0});
    CHECK_EQ(GetAllRules().size(), size_t{3});
    CHECK_EQ(CreateWaitForTargetRule("next valid", 12u, 100, pos, 12u, -100, pos), uint32_t{4});
}

void TestSpatialArrivalAtInitialWaypointRequiresRadius() {
    Reset();
    const Vec3 anchor = MakePos(10.0f, 0.0f, 20.0f);
    const std::vector<SyncParticipant> members{MakeParticipant(101u, 0, 10.0f, 0.0f, 20.0f)};
    const uint32_t id = CreateAllReachBarrierRule("wp0 spatial", members, 0);
    CHECK_EQ(id, uint32_t{1});

    // wpIndex 0 alone is not arrival while the trooper is still away from the node.
    std::vector<uint32_t> released =
        EvaluateTick(100, MakeProgressAt({{101u, {0, MakePos(9.0f, 0.0f, 20.0f)}}}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(!rule->released);
    CHECK_TRUE(!ShouldTrooperWaitAt(101u, 0, MakePos(9.0f, 0.0f, 20.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(101u, 0, MakePos(10.4f, 0.0f, 20.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(101u, 0, MakePos(10.0f, 0.0f, 21.0f)));
    CHECK_TRUE(ShouldTrooperWaitAt(101u, 0, MakePos(10.0f, 500.0f, 20.0f)));

    // Within the 2D X-Z ground-plane radius arrives; Y elevation is ignored.
    released = EvaluateTick(150, MakeProgressAt({{101u, {0, MakePos(10.2f, 500.0f, 20.2f)}}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], id);
    rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{150});
    CHECK_TRUE(!ShouldTrooperWaitAt(101u, 0, anchor));
}

void TestSpatialArrivalRadiusBoundaryAndStickyBarrier() {
    Reset();
    const std::vector<SyncParticipant> members{
        MakeParticipant(201u, 3, 5.0f, 5.0f, 0.0f),
        MakeParticipant(202u, 3, -5.0f, -5.0f, 0.0f),
    };
    const uint32_t id = CreateAllReachBarrierRule("radius barrier", members, 0);
    CHECK_EQ(id, uint32_t{1});

    std::vector<uint32_t> released = EvaluateTick(
        100, MakeProgressAt({{201u, {2, MakePos(5.0f, 5.0f, 0.0f)}},
                             {202u, {3, MakePos(-4.4f, -5.0f, 0.0f)}}}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(!rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    // Standing at the node while still one waypoint early does not hold the waiter.
    CHECK_TRUE(!ShouldTrooperWaitAt(201u, 2, MakePos(5.0f, 5.0f, 0.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(201u, 3, MakePos(0.0f, 0.0f, 0.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(202u, 3, MakePos(-4.4f, -5.0f, 0.0f)));
    CHECK_TRUE(ShouldTrooperWaitAt(202u, 3, MakePos(-5.0f, -5.0f, 0.0f)));

    // 201 is inside the default radius (Y elevation ignored); 202 is still 0.6m away.
    released = EvaluateTick(
        200, MakeProgressAt({{201u, {3, MakePos(5.3f, 123.0f, 0.15f)}},
                             {202u, {3, MakePos(-4.4f, -5.0f, 0.0f)}}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});
    CHECK_TRUE(ShouldTrooperWaitAt(201u, 3, MakePos(5.0f, 5.0f, 0.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(201u, 3, MakePos(0.0f, 0.0f, 0.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(201u, 4, MakePos(5.0f, 5.0f, 0.0f)));

    const Vec3 halfMeterAway = MakePos(-4.5f, -5.0f, 0.0f);
    CHECK_TRUE(!ShouldTrooperWaitAt(202u, 3, halfMeterAway));
    CHECK_TRUE(ShouldTrooperWaitAt(202u, 3, halfMeterAway, 0.5f));
    CHECK_TRUE(!ShouldTrooperWaitAt(202u, 3, halfMeterAway, 0.49f));
    CHECK_TRUE(ShouldTrooperWaitAt(202u, 3, halfMeterAway, 0.6f));

    // 201 stays arrived even after regressing and moving away; 202 is outside default radius.
    released = EvaluateTick(
        225, MakeProgressAt({{201u, {1, MakePos(0.0f, 0.0f, 0.0f)}}, {202u, {3, halfMeterAway}}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{-1});

    // A custom radius applies at the exact boundary and releases the whole barrier.
    released = EvaluateTick(
        250, MakeProgressAt({{201u, {1, MakePos(0.0f, 0.0f, 0.0f)}}, {202u, {3, halfMeterAway}}}), 0.5f);
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], id);
    rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{250});
    CHECK_TRUE(!ShouldTrooperWaitAt(201u, 3, MakePos(5.0f, 5.0f, 0.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(202u, 3, MakePos(-5.0f, -5.0f, 0.0f)));

    // Progress past the node counts as arrival regardless of physical distance.
    Reset();
    const uint32_t overshootId = CreateAllReachBarrierRule(
        "spatial overshoot", std::vector<SyncParticipant>{MakeParticipant(301u, 5, 100.0f, 100.0f, 0.0f)}, 0);
    CHECK_EQ(overshootId, uint32_t{1});
    released = EvaluateTick(300, MakeProgressAt({{301u, {4, MakePos(100.0f, 100.0f, 0.0f)}}}));
    CHECK_EQ(released.size(), size_t{0});
    rule = FindRule(overshootId);
    CHECK_TRUE(rule != nullptr);
    if (rule != nullptr) CHECK_TRUE(!rule->participants[0].arrived);
    released = EvaluateTick(400, MakeProgressAt({{301u, {6, MakePos(-999.0f, -999.0f, 0.0f)}}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], overshootId);
    rule = FindRule(overshootId);
    CHECK_TRUE(rule != nullptr);
    if (rule != nullptr) {
        CHECK_TRUE(rule->participants[0].arrived);
        CHECK_TRUE(rule->released);
        CHECK_EQ(rule->satisfiedAtMs, int32_t{400});
    }
}

void TestShouldTrooperWaitAtRequiresPhysicalArrivalAtNode() {
    Reset();
    const Vec3 waiterAnchor = MakePos(12.0f, 4.0f, 30.0f);
    const Vec3 triggerAnchor = MakePos(50.0f, 0.0f, 60.0f);
    const uint32_t id = CreateWaitForTargetRule("Wait at node", 501u, 2, waiterAnchor, 502u, 4,
                                                triggerAnchor, 0);
    CHECK_EQ(id, uint32_t{1});

    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 1, waiterAnchor));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, MakePos(11.5f, 4.0f, 30.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, MakePos(12.36f, 4.0f, 30.0f)));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, MakePos(12.0f, 4.0f, 31.0f)));
    CHECK_TRUE(ShouldTrooperWaitAt(501u, 2, waiterAnchor));
    CHECK_TRUE(ShouldTrooperWaitAt(501u, 2, MakePos(12.0f, 999.0f, 30.0f)));
    CHECK_TRUE(ShouldTrooperWaitAt(501u, 2, MakePos(12.1f, 4.0f, 30.1f)));
    const Vec3 halfMeterAway = MakePos(12.5f, 4.0f, 30.0f);
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, halfMeterAway));
    CHECK_TRUE(ShouldTrooperWaitAt(501u, 2, halfMeterAway, 0.5f));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, MakePos(12.5001f, 4.0f, 30.0f), 0.5f));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, halfMeterAway, 0.49f));
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 3, waiterAnchor));
    CHECK_TRUE(!ShouldTrooperWaitAt(502u, 4, triggerAnchor));
    CHECK_TRUE(!ShouldTrooperWaitAt(502u, 4, triggerAnchor, 10.0f));
    CHECK_TRUE(!ShouldTrooperWaitAt(999u, 2, waiterAnchor));

    // The waiter reaches its node while the trigger is still one index early.
    std::vector<uint32_t> released = EvaluateTick(
        100, MakeProgressAt({{501u, {2, waiterAnchor}}, {502u, {3, triggerAnchor}}}));
    CHECK_EQ(released.size(), size_t{0});
    const SyncPointRule* rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(!rule->participants[1].arrived);
    CHECK_TRUE(!rule->released);
    CHECK_TRUE(ShouldTrooperWaitAt(501u, 2, waiterAnchor));

    // The trigger arrives at its node in the same tick and releases the waiter (Y ignored).
    released = EvaluateTick(200, MakeProgressAt({{502u, {4, MakePos(50.0f, 50.0f, 60.0f)}}}));
    CHECK_EQ(released.size(), size_t{1});
    if (!released.empty()) CHECK_EQ(released[0], id);
    rule = FindRule(id);
    CHECK_TRUE(rule != nullptr);
    if (rule == nullptr) return;
    CHECK_TRUE(rule->participants[0].arrived);
    CHECK_TRUE(rule->participants[1].arrived);
    CHECK_TRUE(rule->released);
    CHECK_EQ(rule->satisfiedAtMs, int32_t{200});
    CHECK_TRUE(!ShouldTrooperWaitAt(501u, 2, waiterAnchor));
}

void RunAllTests() {
    const std::vector<std::pair<const char*, std::function<void()>>> tests{
        {"AuthoringAndRuleLifecycle", TestAuthoringAndRuleLifecycle},
        {"CreationEdgeCasesAndDelayClamping", TestCreationEdgeCasesAndDelayClamping},
        {"ReplaceAllRulesAndIdContinuation", TestReplaceAllRulesAndIdContinuation},
        {"WaitForTargetOneWayDependency", TestWaitForTargetOneWayDependency},
        {"WaitForTargetMultipleTriggersAndStickyArrival",
         TestWaitForTargetMultipleTriggersAndStickyArrival},
        {"WaitForTargetRejectsSelfDeadlock", TestWaitForTargetRejectsSelfDeadlock},
        {"SpatialArrivalAtInitialWaypointRequiresRadius",
         TestSpatialArrivalAtInitialWaypointRequiresRadius},
        {"SpatialArrivalRadiusBoundaryAndStickyBarrier",
         TestSpatialArrivalRadiusBoundaryAndStickyBarrier},
        {"ShouldTrooperWaitAtRequiresPhysicalArrivalAtNode",
         TestShouldTrooperWaitAtRequiresPhysicalArrivalAtNode},
        {"AllReachBarrierThreeTroopers", TestAllReachBarrierThreeTroopers},
        {"DelayAfterSync", TestDelayAfterSync},
        {"DelayClampAtRuntimeAndMultipleReleases", TestDelayClampAtRuntimeAndMultipleReleases},
        {"MarkRuleReleasedAndSkipReleased", TestMarkRuleReleasedAndSkipReleased},
        {"ProgressCounting", TestProgressCounting},
        {"CodecEmptyAndResetPayload", TestCodecEmptyAndResetPayload},
        {"CodecRoundTripAllFields", TestCodecRoundTripAllFields},
        {"CodecRoundTripRuntimeStates", TestCodecRoundTripRuntimeStates},
        {"CodecLabelEscaping", TestCodecLabelEscaping},
        {"CodecRejectsMalformedPayloads", TestCodecRejectsMalformedPayloads},
        {"UnknownModeRuleNotReleased", TestUnknownModeRuleNotReleased},
    };

    for (const auto& test : tests) {
        const int failuresBefore = g_failures;
        try {
            test.second();
        } catch (const std::exception& ex) {
            ++g_failures;
            std::cerr << "Unhandled exception in " << test.first << ": " << ex.what() << "\n";
        } catch (...) {
            ++g_failures;
            std::cerr << "Unhandled unknown exception in " << test.first << "\n";
        }
        const bool passed = g_failures == failuresBefore;
        std::cout << (passed ? "[PASS] " : "[FAIL] ") << test.first << "\n";
    }
    std::cout << "Checks: " << g_checks << ", failures: " << g_failures << "\n";
}

} // namespace

int main() {
    RunAllTests();
    if (g_failures != 0) {
        std::cerr << "test_sync_points FAILED (" << g_failures << " failures)\n";
        return 1;
    }
    std::cout << "test_sync_points PASSED\n";
    return 0;
}
