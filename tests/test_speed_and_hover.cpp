#include "features/path_hover.h"
#include "features/speed_control.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace tps;

int g_checks = 0;
int g_failures = 0;

void ReportFailure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::printf("[FAIL] %s:%d: %s\n", file, line, message.c_str());
}

#define TPS_CHECK(cond)                                                                       \
    do {                                                                                      \
        ++g_checks;                                                                           \
        if (!(cond)) ReportFailure(__FILE__, __LINE__, #cond);                                \
    } while (false)

#define TPS_CHECK_NEAR(actual, expected, eps)                                                 \
    do {                                                                                      \
        ++g_checks;                                                                           \
        const double tpsActual = static_cast<double>(actual);                                 \
        const double tpsExpected = static_cast<double>(expected);                             \
        if (!(std::fabs(tpsActual - tpsExpected) <= static_cast<double>(eps))) {              \
            char tpsBuf[256];                                                                 \
            std::snprintf(tpsBuf, sizeof(tpsBuf), "%s = %.9f, expected %.9f (eps %.9g)",      \
                          #actual, tpsActual, tpsExpected, static_cast<double>(eps));          \
            ReportFailure(__FILE__, __LINE__, tpsBuf);                                        \
        }                                                                                     \
    } while (false)

using TestFn = void (*)();

struct TestCase {
    const char* name;
    TestFn fn;
};

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct RegisterTest {
    RegisterTest(const char* name, TestFn fn) {
        Registry().push_back({name, fn});
    }
};

#define TPS_TEST(name)                                                                        \
    void name();                                                                              \
    const RegisterTest tpsRegister_##name(#name, &name);                                      \
    void name()

constexpr int32_t ACTION_HIDE = 3;
constexpr int32_t ACTION_LOOK_AT_DIR = 4;
constexpr int32_t ACTION_LOOK_AT_DIR_LOCKED = 5;
constexpr int32_t ACTION_LOOK_AT_POINT = 6;
constexpr int32_t ACTION_WAIT_FOR_GOCODE = 7;
constexpr int32_t ACTION_SPRINT_TOGGLE = 8;
constexpr int32_t ACTION_CROUCH_TOGGLE = 9;
constexpr int32_t ACTION_GO_SILENT_TOGGLE = 10;
constexpr int32_t ACTION_ALWAYS_WAIT_TOGGLE = 11;
constexpr int32_t ACTION_SPEED_SYNC_TOGGLE = 12;
constexpr int32_t ACTION_DOOR_KICK = 20;
constexpr int32_t ACTION_THROW_GRENADE = 23;
constexpr int32_t ACTION_PLANT_EXPLOSIVES = 24;
constexpr int32_t ACTION_DYNAMIC_HAMMER = 29;
constexpr int32_t ACTION_BREACHER_SHOTGUN = 34;

Vec3 V3(float x, float y = 0.0f, float z = 0.0f) {
    Vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

TrooperSnapshot MakeTrooper(uint32_t id, const std::string& name, const Vec3& origin,
                            std::vector<Vec3> pathPoints) {
    TrooperSnapshot trooper;
    trooper.entityId = id;
    trooper.name = name;
    trooper.origin = origin;
    trooper.pathPoints = std::move(pathPoints);
    return trooper;
}

RawActionWP NativeAction(int32_t type, int32_t wpIndex, int32_t gocode = 0) {
    RawActionWP action;
    action.type = type;
    action.wpIndex = wpIndex;
    action.gocode = gocode;
    return action;
}

QueuedAction QueueAction(int32_t type, int32_t goCode = 0) {
    QueuedAction action;
    action.actionType = type;
    action.goCode = goCode;
    return action;
}

WaypointActionQueue MakeQueue(uint32_t trooperId, int32_t wpIndex, std::vector<QueuedAction> items) {
    WaypointActionQueue queue;
    queue.trooperId = trooperId;
    queue.wpIndex = wpIndex;
    queue.items = std::move(items);
    return queue;
}

SyncParticipant MakeParticipant(uint32_t trooperId, int32_t wpIndex, bool isTriggerOnly = false) {
    SyncParticipant participant;
    participant.trooperId = trooperId;
    participant.wpIndex = wpIndex;
    participant.isTriggerOnly = isTriggerOnly;
    return participant;
}

SyncPointRule MakeRule(uint32_t syncId, bool released, std::vector<SyncParticipant> participants) {
    SyncPointRule rule;
    rule.syncId = syncId;
    rule.released = released;
    rule.participants = std::move(participants);
    return rule;
}

SquadGroup MakeSquad(uint32_t squadId, std::vector<uint32_t> members) {
    SquadGroup squad;
    squad.squadId = squadId;
    squad.memberIds = std::move(members);
    return squad;
}

// World (x, y) maps to (offsetX + scale*x, offsetY - scale*y).
tps::path_hover::WorldToScreenFn OrthoProjection(float scale = 10.0f, float offsetX = 100.0f,
                                                 float offsetY = 300.0f) {
    return [scale, offsetX, offsetY](const Vec3& world, ImVec2& out) {
        out.x = offsetX + world.x * scale;
        out.y = offsetY - world.y * scale;
        return true;
    };
}

HoverPathInfo Simulate(const TrooperSnapshot& trooper, int32_t targetWpIndex) {
    const std::vector<WaypointActionQueue> noQueues;
    const std::vector<SyncPointRule> noRules;
    HoverPathInfo info;
    path_hover::SimulateStateUpToWaypoint(trooper, targetWpIndex, noQueues, noRules, info);
    return info;
}

HoverPathInfo Simulate(const TrooperSnapshot& trooper, int32_t targetWpIndex,
                       const std::vector<WaypointActionQueue>& queues) {
    const std::vector<SyncPointRule> noRules;
    HoverPathInfo info;
    path_hover::SimulateStateUpToWaypoint(trooper, targetWpIndex, queues, noRules, info);
    return info;
}

HoverPathInfo Simulate(const TrooperSnapshot& trooper, int32_t targetWpIndex,
                       const std::vector<WaypointActionQueue>& queues,
                       const std::vector<SyncPointRule>& rules) {
    HoverPathInfo info;
    path_hover::SimulateStateUpToWaypoint(trooper, targetWpIndex, queues, rules, info);
    return info;
}

HoverPathInfo Hover(const ImVec2& mouse, float radius, const std::vector<TrooperSnapshot>& troopers,
                    const tps::path_hover::WorldToScreenFn& project,
                    const std::vector<WaypointActionQueue>& queues = {},
                    const std::vector<SyncPointRule>& rules = {},
                    const std::vector<SquadGroup>& squads = {}) {
    return path_hover::EvaluateHover(mouse, radius, troopers, queues, rules, squads, project);
}

// ============================================================================
// speed_control
// ============================================================================

TPS_TEST(SpeedDefaultsAndReset) {
    speed_control::Reset();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, false), 1.0f, 1e-7);

    speed_control::SetTargetMultiplier(2.5f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.5f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, false), 2.5f, 1e-7);

    speed_control::Reset();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, false), 1.0f, 1e-7);
}

TPS_TEST(SpeedClampsOutOfRangeValues) {
    speed_control::Reset();
    speed_control::SetTargetMultiplier(0.01f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.25f, 1e-7);
    speed_control::SetTargetMultiplier(99.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 4.0f, 1e-7);
    speed_control::SetTargetMultiplier(-3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.25f, 1e-7);
    speed_control::SetTargetMultiplier(0.25f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.25f, 1e-7);
    speed_control::SetTargetMultiplier(4.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 4.0f, 1e-7);
}

TPS_TEST(SpeedLastCustomStoresClampedValue) {
    speed_control::Reset();
    speed_control::SetTargetMultiplier(99.0f); // clamps to 4.0
    speed_control::SetTargetMultiplier(1.0f);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 4.0f, 1e-7);

    speed_control::Reset();
    speed_control::SetTargetMultiplier(0.001f); // clamps to 0.25
    speed_control::SetTargetMultiplier(1.0f);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.25f, 1e-7);
}

TPS_TEST(SpeedStepUpWalksPresetsAndClampsAtTop) {
    speed_control::Reset();
    const float expected[] = {1.5f, 2.0f, 3.0f, 4.0f, 4.0f};
    for (float want : expected) {
        speed_control::StepUp();
        TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), want, 1e-7);
    }

    speed_control::Reset();
    speed_control::SetTargetMultiplier(2.4f);
    speed_control::StepUp();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 3.0f, 1e-7);
    speed_control::SetTargetMultiplier(3.9f);
    speed_control::StepUp();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 4.0f, 1e-7);
    speed_control::SetTargetMultiplier(0.25f);
    speed_control::StepUp();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.5f, 1e-7);
}

TPS_TEST(SpeedStepDownWalksPresetsAndClampsAtBottom) {
    speed_control::Reset();
    const float expected[] = {0.5f, 0.25f, 0.25f};
    for (float want : expected) {
        speed_control::StepDown();
        TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), want, 1e-7);
    }

    speed_control::SetTargetMultiplier(4.0f);
    const float reverse[] = {3.0f, 2.0f, 1.5f, 1.0f, 0.5f, 0.25f, 0.25f};
    for (float want : reverse) {
        speed_control::StepDown();
        TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), want, 1e-7);
    }

    speed_control::SetTargetMultiplier(2.4f);
    speed_control::StepDown();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.0f, 1e-7);
    speed_control::SetTargetMultiplier(0.3f);
    speed_control::StepDown();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 0.25f, 1e-7);
}

TPS_TEST(SpeedToggleNormalAndCustomRoundTrip) {
    speed_control::Reset();
    // Fresh state: lastCustom defaults to 2.0, so the configured default is not needed.
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.0f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);

    speed_control::SetTargetMultiplier(2.5f);
    speed_control::SetTargetMultiplier(1.0f);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.5f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);

    // A newer non-normal value replaces the remembered custom speed.
    speed_control::SetTargetMultiplier(3.5f);
    speed_control::SetTargetMultiplier(1.0f);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 3.5f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);
}

TPS_TEST(SpeedToggleRespectsNearNormalTolerance) {
    speed_control::Reset();
    speed_control::SetTargetMultiplier(3.0f);
    speed_control::SetTargetMultiplier(1.004f); // inside 0.01 tolerance: last custom stays 3.0
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.004f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.5f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 3.0f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.5f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);

    speed_control::SetTargetMultiplier(1.02f); // outside tolerance: becomes the custom value
    speed_control::SetTargetMultiplier(1.0f);
    speed_control::ToggleNormalAndCustom(3.5f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.02f, 1e-7);
}

TPS_TEST(SpeedStepsRecordLastCustom) {
    speed_control::Reset();
    speed_control::StepUp();
    speed_control::StepUp();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.0f, 1e-7);
    speed_control::StepDown();
    speed_control::StepDown();
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.0f, 1e-7);
    speed_control::ToggleNormalAndCustom(3.0f);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 1.5f, 1e-7);
}

TPS_TEST(SpeedEffectiveMultiplierPrecedence) {
    speed_control::Reset();
    speed_control::SetTargetMultiplier(2.5f);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, false), 2.5f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(true, false, false), 0.3f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, true, false), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, true), 1.0f, 1e-7);
    // Pause and replay outrank vanilla slow motion.
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(true, true, false), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(true, false, true), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, true, true), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(true, true, true), 1.0f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetTargetMultiplier(), 2.5f, 1e-7);

    speed_control::Reset();
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(true, false, false), 0.3f, 1e-7);
    TPS_CHECK_NEAR(speed_control::GetEffectiveMultiplier(false, false, false), 1.0f, 1e-7);
}

TPS_TEST(ReplayInterpRunningKeepsExactGameDelta) {
    // Normal 1.0x running.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 25, true, false, false, false) == 25);

    // Accelerated 1.5x, 2.0x, 3.0x and 4.0x gameplay.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 38, true, false, false, false) == 38);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, true, false, false, false) == 50);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 75, true, false, false, false) == 75);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 100, true, false, false, false) == 100);

    // Mod-slowed 0.5x and 0.25x gameplay.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 12, true, false, false, false) == 12);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 6, true, false, false, false) == 6);

    // A 1.5x interval from a non-25 ms server tick stays exact game time too.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(20, 30, true, false, false, false) == 30);
    // Running takes precedence over the game-ended branch when both flags are set.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 10, true, true, false, false) == 10);
}

TPS_TEST(ReplayInterpSlowMoPreservesServerDelta) {
    // Vanilla 0.3x Shift slow-motion keeps server time while gameplay is running.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 7, true, false, true, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(40, 7, true, false, true, false) == 40);
    // Slow-motion also outranks the game-ended fast-replay normalization.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, false, true, true, false) == 25);
}

TPS_TEST(ReplayInterpPausedOrDeployPreservesServerDelta) {
    // Pause/deploy skip frames are never normalized to accelerated game time.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, true, false, false, true) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, false, true, false, true) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(30, 50, true, false, false, true) == 30);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 7, true, false, true, true) == 25);
}

TPS_TEST(ReplayInterpMissionEndPreservesVanillaSlowMo) {
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 10, false, true, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 25, false, true, false, false) == 25);
    // A larger server tick shows the server delta, not a hardcoded result or dtGameMs.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(40, 12, false, true, false, false) == 40);
}

TPS_TEST(ReplayInterpMissionEndNormalizesLegacyFastReplay) {
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, false, true, false, false) == 50);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(0, 50, false, true, false, false) == 50);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(-10, 50, false, true, false, false) == 50);
    // Any positive game delta above the server delta is legacy fast replay.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 26, false, true, false, false) == 26);
}

TPS_TEST(ReplayInterpNotRunningPreservesServerDelta) {
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 50, false, false, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(40, 6, false, false, false, false) == 40);
}

TPS_TEST(ReplayInterpRejectsInvalidGameDeltaAndAcceptsUpperBoundary) {
    // Invalid game deltas return dtServerMs even when running would otherwise use dtGameMs.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 0, true, false, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, -10, true, false, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 10001, true, false, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(17, 0, true, false, false, false) == 17);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(-3, 10001, true, false, false, false) == -3);
    // The validity guard also precedes the game-ended legacy fast-replay branch.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(0, 10001, false, true, false, false) == 0);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(-5, 0, false, true, false, false) == -5);
    // Extreme int32 values are rejected without overflow or wraparound.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(
                  25, std::numeric_limits<int32_t>::max(), true, false, false, false) == 25);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(
                  25, std::numeric_limits<int32_t>::min(), true, false, false, false) == 25);
    // The inclusive upper boundary is still a valid interval.
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 10000, true, false, false, false) == 10000);
    TPS_CHECK(speed_control::ComputeReplayInterpDurationMs(25, 10000, false, true, false, false) == 10000);
}

TPS_TEST(SpeedCoopPermissions) {
    for (int mode = 0; mode <= 2; ++mode) {
        TPS_CHECK(speed_control::CanLocalChangeSpeed(false, false, mode));
        TPS_CHECK(speed_control::CanLocalChangeSpeed(false, true, mode));
        TPS_CHECK(speed_control::CanLocalChangeSpeed(true, true, mode));
    }
    TPS_CHECK(!speed_control::CanLocalChangeSpeed(true, false, 0));
    TPS_CHECK(speed_control::CanLocalChangeSpeed(true, false, 1));
    TPS_CHECK(speed_control::CanLocalChangeSpeed(true, false, 2));

    // Unknown modes fall back to host-only.
    TPS_CHECK(!speed_control::CanLocalChangeSpeed(true, false, 99));
    TPS_CHECK(speed_control::CanLocalChangeSpeed(true, true, 99));
}

TPS_TEST(SpeedEncodeDecodeRoundTripsPresetsAndCustomValues) {
    for (float preset : speed_control::kSpeedPresets) {
        const std::string payload = speed_control::EncodeSpeedSync(preset);
        TPS_CHECK(!payload.empty());
        TPS_CHECK(payload.size() <= 12);
        for (char ch : payload) {
            TPS_CHECK((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '+' || ch == 'e' || ch == 'E');
        }
        float decoded = 0.0f;
        TPS_CHECK(speed_control::DecodeSpeedSync(payload, decoded));
        TPS_CHECK_NEAR(decoded, preset, 1e-6);
    }

    const float custom[] = {0.25f, 0.3f, 0.5f, 1.0f, 1.25f, 1.005f, 1.234567f, 2.7182817f,
                            3.999999f, 4.0f, 0.33333334f};
    for (float value : custom) {
        const std::string payload = speed_control::EncodeSpeedSync(value);
        TPS_CHECK(!payload.empty());
        float decoded = 0.0f;
        TPS_CHECK(speed_control::DecodeSpeedSync(payload, decoded));
        TPS_CHECK_NEAR(decoded, value, 1e-6);
    }
}

TPS_TEST(SpeedEncodeRejectsInvalidValues) {
    TPS_CHECK(speed_control::EncodeSpeedSync(0.249f).empty());
    TPS_CHECK(speed_control::EncodeSpeedSync(4.001f).empty());
    TPS_CHECK(speed_control::EncodeSpeedSync(0.0f).empty());
    TPS_CHECK(speed_control::EncodeSpeedSync(-2.0f).empty());
    TPS_CHECK(speed_control::EncodeSpeedSync(std::numeric_limits<float>::quiet_NaN()).empty());
    TPS_CHECK(speed_control::EncodeSpeedSync(std::numeric_limits<float>::infinity()).empty());
}

TPS_TEST(SpeedDecodeAcceptsValidDecimalTokens) {
    struct ValidToken {
        const char* text;
        float expected;
    };
    const ValidToken valid[] = {
        {"0.25", 0.25f}, {"0.2500", 0.25f}, {"4", 4.0f}, {"4.000", 4.0f}, {"0.5", 0.5f},
        {"2.5e0", 2.5f}, {"+1.5", 1.5f},    {".5", 0.5f}, {"02.5", 2.5f},  {"3.", 3.0f},
    };
    for (const auto& entry : valid) {
        float decoded = -1.0f;
        TPS_CHECK(speed_control::DecodeSpeedSync(entry.text, decoded));
        TPS_CHECK_NEAR(decoded, entry.expected, 1e-6);
    }
}

TPS_TEST(SpeedDecodeRejectsMalformedOrOutOfRangePayloads) {
    const char* invalid[] = {
        "",      " ",       "2.0 ",   " 2.0",   "abc",    "2x",     "0x1p1", "nan",
        "inf",   "-inf",    "0.249",  "4.01",   "0",      "-2",     "1e9",   "1e-9",
        "1.2.3", "+",       ".",      "2,5",    "2\n",    "1e",     "--1",   "1e999",
    };
    for (const char* text : invalid) {
        float decoded = -123.0f;
        TPS_CHECK(!speed_control::DecodeSpeedSync(text, decoded));
        TPS_CHECK_NEAR(decoded, -123.0f, 0.0);
    }
    const std::string embeddedNull("2\0", 2);
    float decoded = -123.0f;
    TPS_CHECK(!speed_control::DecodeSpeedSync(embeddedNull, decoded));
    TPS_CHECK_NEAR(decoded, -123.0f, 0.0);
}

// ============================================================================
// path_hover: geometry
// ============================================================================

TPS_TEST(HoverHitsFirstSegmentAtInterpolatedPoint) {
    const TrooperSnapshot trooper = MakeTrooper(7, "Alpha", V3(0.0f, 0.0f, 0.0f), {V3(10.0f, 0.0f, 0.0f)});
    const HoverPathInfo info = Hover(ImVec2{140.0f, 305.0f}, 10.0f, {trooper}, OrthoProjection());

    TPS_CHECK(info.valid);
    TPS_CHECK(info.trooperId == 7);
    TPS_CHECK(info.trooperName == "Alpha");
    TPS_CHECK(info.squadId == 0);
    TPS_CHECK(info.segmentIndex == 0);
    TPS_CHECK(info.nearestWpIndex == 0);
    TPS_CHECK_NEAR(info.worldPos.x, 4.0, 1e-4);
    TPS_CHECK_NEAR(info.worldPos.y, 0.0, 1e-4);
    TPS_CHECK_NEAR(info.worldPos.z, 0.0, 1e-4);
    TPS_CHECK_NEAR(info.screenPos.x, 140.0, 1e-3);
    TPS_CHECK_NEAR(info.screenPos.y, 300.0, 1e-3);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 4.0, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 4.0 / 2.4, 1e-4);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK(info.activeSyncIds.empty());
}

TPS_TEST(HoverPicksClosestSegmentAndWaypointIndex) {
    // Screen polyline: (100,300) -> (200,300) -> (200,200) -> (300,200).
    const TrooperSnapshot trooper = MakeTrooper(9, "Bent", V3(0.0f, 0.0f, 0.0f),
                                                {V3(10.0f, 0.0f, 0.0f), V3(10.0f, 10.0f, 0.0f), V3(20.0f, 10.0f, 0.0f)});
    const auto project = OrthoProjection();
    const std::vector<TrooperSnapshot> troopers = {trooper};

    // Near the vertical second segment; radius is wide enough to include other segments too.
    const HoverPathInfo vertical = Hover(ImVec2{203.0f, 250.0f}, 60.0f, troopers, project);
    TPS_CHECK(vertical.valid);
    TPS_CHECK(vertical.segmentIndex == 1);
    TPS_CHECK(vertical.nearestWpIndex == 1);
    TPS_CHECK_NEAR(vertical.worldPos.x, 10.0, 1e-4);
    TPS_CHECK_NEAR(vertical.worldPos.y, 5.0, 1e-4);
    TPS_CHECK_NEAR(vertical.screenPos.x, 200.0, 1e-3);
    TPS_CHECK_NEAR(vertical.screenPos.y, 250.0, 1e-3);

    // Near the horizontal third segment.
    const HoverPathInfo horizontal = Hover(ImVec2{250.0f, 205.0f}, 60.0f, troopers, project);
    TPS_CHECK(horizontal.valid);
    TPS_CHECK(horizontal.segmentIndex == 2);
    TPS_CHECK(horizontal.nearestWpIndex == 2);
    TPS_CHECK_NEAR(horizontal.worldPos.x, 15.0, 1e-4);
    TPS_CHECK_NEAR(horizontal.worldPos.y, 10.0, 1e-4);
    TPS_CHECK_NEAR(horizontal.screenPos.x, 250.0, 1e-3);
    TPS_CHECK_NEAR(horizontal.screenPos.y, 200.0, 1e-3);
}

TPS_TEST(HoverUsesExactPerpendicularDistanceOnDiagonal) {
    const TrooperSnapshot trooper = MakeTrooper(3, "Diag", V3(0.0f, 0.0f, 0.0f), {V3(30.0f, 40.0f, 0.0f)});
    const tps::path_hover::WorldToScreenFn identity = [](const Vec3& world, ImVec2& out) {
        out.x = world.x;
        out.y = world.y;
        return true;
    };

    // Segment length is 50 px; mouse (0,40) sits at perpendicular distance 24 px.
    const HoverPathInfo hit = Hover(ImVec2{0.0f, 40.0f}, 25.0f, {trooper}, identity);
    TPS_CHECK(hit.valid);
    TPS_CHECK(hit.segmentIndex == 0);
    TPS_CHECK(hit.nearestWpIndex == 0);
    TPS_CHECK_NEAR(hit.worldPos.x, 19.2, 1e-3);
    TPS_CHECK_NEAR(hit.worldPos.y, 25.6, 1e-3);
    TPS_CHECK_NEAR(hit.screenPos.x, 19.2, 1e-3);
    TPS_CHECK_NEAR(hit.screenPos.y, 25.6, 1e-3);
    TPS_CHECK_NEAR(hit.distanceFromTrooperM, 32.0, 1e-4);
    TPS_CHECK_NEAR(hit.estimatedEtaSec, 32.0 / 2.4, 1e-4);

    const HoverPathInfo miss = Hover(ImVec2{0.0f, 40.0f}, 23.0f, {trooper}, identity);
    TPS_CHECK(!miss.valid);
}

TPS_TEST(HoverClampsProjectionToSegmentEndpoints) {
    const TrooperSnapshot trooper = MakeTrooper(4, "Line", V3(0.0f, 0.0f, 0.0f), {V3(10.0f, 0.0f, 0.0f)});
    const auto project = OrthoProjection();
    const std::vector<TrooperSnapshot> troopers = {trooper};

    // Beyond the end waypoint: clamped to waypoint 0.
    const HoverPathInfo afterEnd = Hover(ImVec2{207.0f, 300.0f}, 10.0f, troopers, project);
    TPS_CHECK(afterEnd.valid);
    TPS_CHECK(afterEnd.segmentIndex == 0);
    TPS_CHECK(afterEnd.nearestWpIndex == 0);
    TPS_CHECK_NEAR(afterEnd.worldPos.x, 10.0, 1e-4);
    TPS_CHECK_NEAR(afterEnd.screenPos.x, 200.0, 1e-3);
    TPS_CHECK_NEAR(afterEnd.screenPos.y, 300.0, 1e-3);

    // Before the origin: clamped to the origin end.
    const HoverPathInfo beforeStart = Hover(ImVec2{94.0f, 300.0f}, 10.0f, troopers, project);
    TPS_CHECK(beforeStart.valid);
    TPS_CHECK(beforeStart.segmentIndex == 0);
    TPS_CHECK(beforeStart.nearestWpIndex == 0);
    TPS_CHECK_NEAR(beforeStart.worldPos.x, 0.0, 1e-4);
    TPS_CHECK_NEAR(beforeStart.worldPos.y, 0.0, 1e-4);
    TPS_CHECK_NEAR(beforeStart.screenPos.x, 100.0, 1e-3);
    TPS_CHECK_NEAR(beforeStart.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(beforeStart.estimatedEtaSec, 0.0, 1e-6);
}

TPS_TEST(HoverMissesOutsideRadiusAndOnZeroRadius) {
    const TrooperSnapshot trooper = MakeTrooper(5, "Radius", V3(0.0f, 0.0f, 0.0f), {V3(10.0f, 0.0f, 0.0f)});
    const auto project = OrthoProjection();
    const std::vector<TrooperSnapshot> troopers = {trooper};

    const HoverPathInfo miss = Hover(ImVec2{150.0f, 311.0f}, 10.0f, troopers, project);
    TPS_CHECK(!miss.valid);
    TPS_CHECK(miss.trooperId == 0);
    TPS_CHECK(miss.nearestWpIndex == -1);

    // Exactly at the hit radius is still a hit.
    const HoverPathInfo boundary = Hover(ImVec2{150.0f, 310.0f}, 10.0f, troopers, project);
    TPS_CHECK(boundary.valid);
    TPS_CHECK_NEAR(boundary.screenPos.x, 150.0, 1e-3);
    TPS_CHECK_NEAR(boundary.screenPos.y, 300.0, 1e-3);

    // Zero radius only accepts points exactly on the projected path.
    const HoverPathInfo exact = Hover(ImVec2{150.0f, 300.0f}, 0.0f, troopers, project);
    TPS_CHECK(exact.valid);
    const HoverPathInfo tooFar = Hover(ImVec2{150.0f, 301.0f}, 0.0f, troopers, project);
    TPS_CHECK(!tooFar.valid);

    // Negative radius can never hit, even on the path.
    const HoverPathInfo negative = Hover(ImVec2{150.0f, 300.0f}, -1.0f, troopers, project);
    TPS_CHECK(!negative.valid);
}

TPS_TEST(HoverHandlesDegenerateZeroLengthSegment) {
    const TrooperSnapshot trooper = MakeTrooper(6, "Still", V3(5.0f, 5.0f, 0.0f), {V3(5.0f, 5.0f, 0.0f)});
    const HoverPathInfo info = Hover(ImVec2{153.0f, 254.0f}, 6.0f, {trooper}, OrthoProjection());
    TPS_CHECK(info.valid);
    TPS_CHECK(info.segmentIndex == 0);
    TPS_CHECK(info.nearestWpIndex == 0);
    TPS_CHECK_NEAR(info.worldPos.x, 5.0, 1e-4);
    TPS_CHECK_NEAR(info.worldPos.y, 5.0, 1e-4);
    TPS_CHECK_NEAR(info.screenPos.x, 150.0, 1e-3);
    TPS_CHECK_NEAR(info.screenPos.y, 250.0, 1e-3);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.0, 1e-6);
}

TPS_TEST(HoverSelectsClosestTrooperAndResolvesSquad) {
    TrooperSnapshot empty = MakeTrooper(3, "Empty", V3(0.0f, 0.5f, 0.0f), {});
    TrooperSnapshot lower = MakeTrooper(1, "Lower", V3(0.0f, 0.0f, 0.0f), {V3(10.0f, 0.0f, 0.0f)});
    TrooperSnapshot upper = MakeTrooper(2, "Upper", V3(0.0f, 0.5f, 0.0f), {V3(10.0f, 0.5f, 0.0f)});
    const std::vector<TrooperSnapshot> troopers = {empty, lower, upper};
    const std::vector<SquadGroup> squads = {MakeSquad(100, {1}), MakeSquad(200, {2})};
    const auto project = OrthoProjection();

    // Lower path is at y=300, upper path at y=295; mouse y=297 is closer to upper.
    const HoverPathInfo upperHit = Hover(ImVec2{150.0f, 297.0f}, 10.0f, troopers, project, {}, {}, squads);
    TPS_CHECK(upperHit.valid);
    TPS_CHECK(upperHit.trooperId == 2);
    TPS_CHECK(upperHit.trooperName == "Upper");
    TPS_CHECK(upperHit.squadId == 200);

    // Mouse y=298 is closer to lower.
    const HoverPathInfo lowerHit = Hover(ImVec2{150.0f, 298.0f}, 10.0f, troopers, project, {}, {}, squads);
    TPS_CHECK(lowerHit.valid);
    TPS_CHECK(lowerHit.trooperId == 1);
    TPS_CHECK(lowerHit.trooperName == "Lower");
    TPS_CHECK(lowerHit.squadId == 100);
}

TPS_TEST(HoverSkipsFailedProjectionsAndMissingCallback) {
    const TrooperSnapshot trooper = MakeTrooper(8, "Blocked", V3(0.0f, 0.0f, 0.0f),
                                                {V3(10.0f, 0.0f, 0.0f), V3(20.0f, 0.0f, 0.0f)});
    const std::vector<TrooperSnapshot> troopers = {trooper};

    const tps::path_hover::WorldToScreenFn alwaysFails = [](const Vec3&, ImVec2&) { return false; };
    TPS_CHECK(!Hover(ImVec2{150.0f, 300.0f}, 20.0f, troopers, alwaysFails).valid);

    const tps::path_hover::WorldToScreenFn missing = {};
    TPS_CHECK(!Hover(ImVec2{150.0f, 300.0f}, 20.0f, troopers, missing).valid);

    // The middle point fails to project, so both segments touching it are skipped.
    const tps::path_hover::WorldToScreenFn middleFails = [](const Vec3& world, ImVec2& out) {
        if (world.x > 9.0f && world.x < 11.0f) return false;
        out.x = 100.0f + world.x * 10.0f;
        out.y = 300.0f;
        return true;
    };
    TPS_CHECK(!Hover(ImVec2{150.0f, 300.0f}, 20.0f, troopers, middleFails).valid);

    // With no troopers at all the result stays invalid.
    TPS_CHECK(!Hover(ImVec2{150.0f, 300.0f}, 20.0f, {}, OrthoProjection()).valid);
}

// ============================================================================
// path_hover: state simulation
// ============================================================================

TPS_TEST(SimulateSeedsStateFromTrooperSnapshot) {
    TrooperSnapshot trooper = MakeTrooper(1, "Seed", V3(2.0f, 3.0f, 4.0f), {V3(2.0f, 3.0f, 4.0f)});
    trooper.concealed = true;
    trooper.spotted = true;
    trooper.crouched = true;
    trooper.sprinting = false;
    trooper.silent = true;
    trooper.alwaysWait = true;
    trooper.syncingSpeed = true;

    const HoverPathInfo info = Simulate(trooper, 0);
    TPS_CHECK(info.trooperId == 1);
    TPS_CHECK(info.trooperName == "Seed");
    TPS_CHECK(info.isConcealed);
    TPS_CHECK(info.isSpotted);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(info.isAlwaysWait);
    TPS_CHECK(info.isSpeedSync);
    TPS_CHECK(info.lookMode == 0);
    TPS_CHECK(info.pendingGoCode == 0);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.0, 1e-6);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK(info.activeSyncIds.empty());
}

TPS_TEST(SimulateEtaUsesStanceAppropriateSpeeds) {
    struct Case {
        float distance;
        bool crouched;
        bool sprinting;
        bool syncing;
    };
    const Case cases[] = {
        {2.4f, false, false, false}, // standing 2.4 m/s
        {4.2f, false, true, false},  // sprinting 4.2 m/s
        {1.5f, true, false, false},  // crouched 1.5 m/s
        {1.8f, false, false, true},  // speed-sync 1.8 m/s
    };
    for (const auto& c : cases) {
        TrooperSnapshot trooper = MakeTrooper(2, "Speed", V3(0.0f, 0.0f, 0.0f), {V3(c.distance, 0.0f, 0.0f)});
        trooper.crouched = c.crouched;
        trooper.sprinting = c.sprinting;
        trooper.syncingSpeed = c.syncing;
        const HoverPathInfo info = Simulate(trooper, 0);
        TPS_CHECK_NEAR(info.distanceFromTrooperM, c.distance, 1e-4);
        TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0, 1e-4);
        TPS_CHECK(info.isCrouched == c.crouched);
        TPS_CHECK(info.isSprinting == c.sprinting);
        TPS_CHECK(info.isSpeedSync == c.syncing);
    }
}

TPS_TEST(SimulateEtaAccumulates3DDistanceAcrossSegments) {
    const TrooperSnapshot trooper = MakeTrooper(3, "Diagonal", V3(0.0f, 0.0f, 0.0f),
                                                {V3(3.0f, 4.0f, 0.0f), V3(3.0f, 4.0f, 12.0f)});
    const HoverPathInfo info = Simulate(trooper, 1);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 17.0, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 17.0 / 2.4, 1e-4);
}

TPS_TEST(SimulateCrouchAndSprintTogglesMutuallyCancel) {
    TrooperSnapshot trooper = MakeTrooper(4, "Stance", V3(0.0f, 0.0f, 0.0f),
                                          {V3(2.4f, 0.0f, 0.0f), V3(2.4f, 1.5f, 0.0f), V3(6.6f, 1.5f, 0.0f),
                                           V3(6.6f, 3.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 0));
    trooper.actions.push_back(NativeAction(ACTION_SPRINT_TOGGLE, 1));
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 2));
    trooper.actions.push_back(NativeAction(ACTION_SPRINT_TOGGLE, 3));

    // Waypoint 0: walk standing, then crouch.
    HoverPathInfo info = Simulate(trooper, 0);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 2.4, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0, 1e-4);

    // Waypoint 1: crouch-walk, then sprint cancels crouch.
    info = Simulate(trooper, 1);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isSprinting);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 3.9, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 2.0, 1e-4);

    // Waypoint 2: sprint, then crouch cancels sprint.
    info = Simulate(trooper, 2);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 8.1, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 3.0, 1e-4);

    // Waypoint 3: crouch-walk, then sprint cancels crouch again.
    info = Simulate(trooper, 3);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isSprinting);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 9.6, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 4.0, 1e-4);
}

TPS_TEST(SimulateStanceTogglesTurnBackOff) {
    TrooperSnapshot sprinting = MakeTrooper(5, "Sprinter", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    sprinting.sprinting = true;
    sprinting.crouched = false;
    sprinting.actions.push_back(NativeAction(ACTION_SPRINT_TOGGLE, 0));
    HoverPathInfo info = Simulate(sprinting, 0);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(!info.isCrouched);

    TrooperSnapshot crouching = MakeTrooper(6, "Croucher", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    crouching.crouched = true;
    crouching.sprinting = false;
    crouching.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 0));
    info = Simulate(crouching, 0);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(!info.isSprinting);
}

TPS_TEST(SimulateSilentAlwaysWaitAndSpeedSyncTogglesDriveEta) {
    TrooperSnapshot trooper = MakeTrooper(7, "Utility", V3(0.0f, 0.0f, 0.0f), {V3(2.4f, 0.0f, 0.0f), V3(4.2f, 0.0f, 0.0f)});
    for (int32_t type : {ACTION_GO_SILENT_TOGGLE, ACTION_ALWAYS_WAIT_TOGGLE, ACTION_SPEED_SYNC_TOGGLE}) {
        trooper.actions.push_back(NativeAction(type, 0));
        trooper.actions.push_back(NativeAction(type, 1));
    }

    HoverPathInfo info = Simulate(trooper, 0);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(info.isAlwaysWait);
    TPS_CHECK(info.isSpeedSync);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 2.4, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0, 1e-4);

    // Second leg is 1.8 m at speed-sync pace 1.8 m/s, then all three toggles turn off at wp1.
    info = Simulate(trooper, 1);
    TPS_CHECK(!info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSpeedSync);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 4.2, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 2.0, 1e-4);
}

TPS_TEST(SimulateHideAndLoudActionsDriveConcealment) {
    TrooperSnapshot trooper = MakeTrooper(8, "Shadow", V3(0.0f, 0.0f, 0.0f),
                                          {V3(1.0f, 0.0f, 0.0f), V3(2.0f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f), V3(4.0f, 0.0f, 0.0f)});
    trooper.spotted = true;
    trooper.concealed = false;
    trooper.actions.push_back(NativeAction(ACTION_HIDE, 0));
    trooper.actions.push_back(NativeAction(ACTION_DOOR_KICK, 1));
    trooper.actions.push_back(NativeAction(ACTION_HIDE, 2));
    trooper.actions.push_back(NativeAction(ACTION_THROW_GRENADE, 3));

    HoverPathInfo info = Simulate(trooper, 0);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK(info.isSpotted);
    info = Simulate(trooper, 1);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK(info.isSpotted);
    info = Simulate(trooper, 2);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK(info.isSpotted);
    info = Simulate(trooper, 3);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK(info.isSpotted);
}

TPS_TEST(SimulateEveryLoudActionBreaksConcealmentAlongPath) {
    const int32_t loudActions[] = {ACTION_DOOR_KICK, ACTION_THROW_GRENADE, ACTION_PLANT_EXPLOSIVES,
                                   ACTION_DYNAMIC_HAMMER, ACTION_BREACHER_SHOTGUN};
    for (int32_t type : loudActions) {
        TrooperSnapshot trooper = MakeTrooper(9, "Loud", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f), V3(2.0f, 0.0f, 0.0f)});
        trooper.concealed = true;
        trooper.spotted = false;
        trooper.actions.push_back(NativeAction(type, 0));
        const HoverPathInfo atAction = Simulate(trooper, 0);
        TPS_CHECK(!atAction.isConcealed);
        TPS_CHECK(!atAction.isSpotted);
        const HoverPathInfo later = Simulate(trooper, 1);
        TPS_CHECK(!later.isConcealed);
        TPS_CHECK(!later.isSpotted);
    }

    // Non-loud unknown actions leave concealment untouched.
    TrooperSnapshot other = MakeTrooper(10, "Other", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    other.concealed = true;
    other.actions.push_back(NativeAction(99, 0));
    TPS_CHECK(Simulate(other, 0).isConcealed);
}

TPS_TEST(SimulateSameWaypointNativeActionsApplyInVectorOrder) {
    TrooperSnapshot hideThenKick = MakeTrooper(11, "OrderA", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    hideThenKick.actions.push_back(NativeAction(ACTION_HIDE, 0));
    hideThenKick.actions.push_back(NativeAction(ACTION_DOOR_KICK, 0));
    TPS_CHECK(!Simulate(hideThenKick, 0).isConcealed);

    TrooperSnapshot kickThenHide = MakeTrooper(12, "OrderB", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    kickThenHide.concealed = true;
    kickThenHide.actions.push_back(NativeAction(ACTION_DOOR_KICK, 0));
    kickThenHide.actions.push_back(NativeAction(ACTION_HIDE, 0));
    TPS_CHECK(Simulate(kickThenHide, 0).isConcealed);
}

TPS_TEST(SimulateLookAtActionsMapToLookModes) {
    TrooperSnapshot trooper = MakeTrooper(13, "Lookout", V3(0.0f, 0.0f, 0.0f),
                                          {V3(1.0f, 0.0f, 0.0f), V3(2.0f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f), V3(4.0f, 0.0f, 0.0f), V3(5.0f, 0.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_LOOK_AT_DIR, 0));
    trooper.actions.push_back(NativeAction(ACTION_LOOK_AT_DIR_LOCKED, 1));
    trooper.actions.push_back(NativeAction(ACTION_LOOK_AT_POINT, 2));
    trooper.actions.push_back(NativeAction(ACTION_LOOK_AT_DIR, 4));
    TPS_CHECK(Simulate(trooper, 0).lookMode == 1);
    TPS_CHECK(Simulate(trooper, 1).lookMode == 2);
    TPS_CHECK(Simulate(trooper, 2).lookMode == 3);
    TPS_CHECK(Simulate(trooper, 3).lookMode == 3);
    TPS_CHECK(Simulate(trooper, 4).lookMode == 1);
}

TPS_TEST(SimulateTracksPendingGoCodeOnlyAtTargetWaypoint) {
    TrooperSnapshot trooper = MakeTrooper(14, "Wait", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f), V3(2.0f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_WAIT_FOR_GOCODE, 1, 42));
    TPS_CHECK(Simulate(trooper, 0).pendingGoCode == 0);
    TPS_CHECK(Simulate(trooper, 1).pendingGoCode == 42);
    TPS_CHECK(Simulate(trooper, 2).pendingGoCode == 0);

    // Queued actions at the hovered waypoint also expose their go-code.
    const std::vector<WaypointActionQueue> queues = {MakeQueue(14, 1, {QueueAction(ACTION_WAIT_FOR_GOCODE, 77)})};
    HoverPathInfo info = Simulate(trooper, 1, queues);
    TPS_CHECK(info.pendingGoCode == 77);
    const std::vector<int32_t> expectedTypes = {ACTION_WAIT_FOR_GOCODE};
    TPS_CHECK(info.queuedActionTypes == expectedTypes);

    // Any native action carrying a non-zero go-code at the target is reported.
    TrooperSnapshot other = MakeTrooper(15, "AnyCode", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    other.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 0, 5));
    info = Simulate(other, 0);
    TPS_CHECK(info.pendingGoCode == 5);
    TPS_CHECK(info.isCrouched);
}

TPS_TEST(SimulateAppliesMultiActionQueuesAndReportsThemForHoveredWaypoint) {
    TrooperSnapshot trooper = MakeTrooper(11, "Queue", V3(0.0f, 0.0f, 0.0f),
                                          {V3(1.5f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f), V3(7.2f, 0.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 0));
    const std::vector<WaypointActionQueue> queues = {
        MakeQueue(11, 0, {QueueAction(ACTION_ALWAYS_WAIT_TOGGLE)}),
        MakeQueue(11, 1, {QueueAction(ACTION_SPRINT_TOGGLE), QueueAction(ACTION_HIDE),
                          QueueAction(ACTION_GO_SILENT_TOGGLE), QueueAction(ACTION_THROW_GRENADE)}),
        MakeQueue(99, 1, {QueueAction(ACTION_ALWAYS_WAIT_TOGGLE)}), // other trooper: ignored
        MakeQueue(11, 5, {QueueAction(ACTION_GO_SILENT_TOGGLE)}),   // beyond path: ignored
    };

    HoverPathInfo info = Simulate(trooper, 0, queues);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(info.isAlwaysWait);
    TPS_CHECK(!info.isSilent);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 1.5, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.5 / 2.4, 1e-4);
    const std::vector<int32_t> typesAt0 = {ACTION_ALWAYS_WAIT_TOGGLE};
    TPS_CHECK(info.queuedActionTypes == typesAt0);

    info = Simulate(trooper, 1, queues);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isSprinting);
    TPS_CHECK(info.isAlwaysWait);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isConcealed); // HIDE then grenade: the loud action clears concealment again.
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 3.0, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.625 + 1.0, 1e-4);
    const std::vector<int32_t> typesAt1 = {ACTION_SPRINT_TOGGLE, ACTION_HIDE, ACTION_GO_SILENT_TOGGLE,
                                           ACTION_THROW_GRENADE};
    TPS_CHECK(info.queuedActionTypes == typesAt1);

    info = Simulate(trooper, 2, queues);
    TPS_CHECK(info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 7.2, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.625 + 1.0 + 1.0, 1e-4);
}

TPS_TEST(SimulateCombinesMultipleQueuesOnSameWaypoint) {
    TrooperSnapshot trooper = MakeTrooper(41, "MultiQueue", V3(0.0f, 0.0f, 0.0f), {V3(1.0f, 0.0f, 0.0f)});
    const std::vector<WaypointActionQueue> queues = {
        MakeQueue(41, 0, {QueueAction(ACTION_HIDE), QueueAction(ACTION_CROUCH_TOGGLE)}),
        MakeQueue(41, 0, {QueueAction(ACTION_GO_SILENT_TOGGLE), QueueAction(ACTION_SPRINT_TOGGLE)}),
        MakeQueue(41, 1, {QueueAction(ACTION_ALWAYS_WAIT_TOGGLE)}),
        MakeQueue(42, 0, {QueueAction(ACTION_SPEED_SYNC_TOGGLE)}),
    };
    const HoverPathInfo info = Simulate(trooper, 0, queues);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK(info.isSprinting); // sprint toggle cancels the earlier crouch toggle
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSpeedSync);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0 / 2.4, 1e-4);
    const std::vector<int32_t> expectedTypes = {ACTION_HIDE, ACTION_CROUCH_TOGGLE, ACTION_GO_SILENT_TOGGLE,
                                                ACTION_SPRINT_TOGGLE};
    TPS_CHECK(info.queuedActionTypes == expectedTypes);
}

TPS_TEST(SimulateReportsUnreleasedSyncRulesForTargetWaypoint) {
    const TrooperSnapshot trooper = MakeTrooper(21, "Sync", V3(0.0f, 0.0f, 0.0f),
                                                {V3(1.0f, 0.0f, 0.0f), V3(2.0f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f)});
    SyncPointRule satisfiedButWaiting = MakeRule(12, false, {MakeParticipant(21, 1)});
    satisfiedButWaiting.satisfiedAtMs = 500;
    const std::vector<SyncPointRule> rules = {
        MakeRule(5, false, {MakeParticipant(21, 1), MakeParticipant(22, 1)}),
        MakeRule(6, true, {MakeParticipant(21, 1)}),   // already released
        MakeRule(7, false, {MakeParticipant(22, 1)}),  // other trooper only
        MakeRule(8, false, {MakeParticipant(21, 1, true)}),
        MakeRule(9, false, {MakeParticipant(21, 2)}),
        MakeRule(10, false, {MakeParticipant(21, 0)}),
        MakeRule(11, false, {MakeParticipant(21, 1), MakeParticipant(21, 1)}),
        satisfiedButWaiting,
    };
    const std::vector<WaypointActionQueue> noQueues;

    HoverPathInfo info = Simulate(trooper, 0, noQueues, rules);
    const std::vector<uint32_t> expected0 = {10};
    TPS_CHECK(info.activeSyncIds == expected0);

    info = Simulate(trooper, 1, noQueues, rules);
    const std::vector<uint32_t> expected1 = {5, 8, 11, 12};
    TPS_CHECK(info.activeSyncIds == expected1);

    info = Simulate(trooper, 2, noQueues, rules);
    const std::vector<uint32_t> expected2 = {9};
    TPS_CHECK(info.activeSyncIds == expected2);
}

TPS_TEST(SimulateClampsTargetIndexAndHandlesNegativeTarget) {
    TrooperSnapshot trooper = MakeTrooper(51, "Clamp", V3(0.0f, 0.0f, 0.0f), {V3(1.5f, 0.0f, 0.0f), V3(3.0f, 0.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_HIDE, 1));
    trooper.concealed = false;
    const std::vector<WaypointActionQueue> queues = {MakeQueue(51, 1, {QueueAction(ACTION_GO_SILENT_TOGGLE)})};
    const std::vector<SyncPointRule> rules = {MakeRule(91, false, {MakeParticipant(51, 1)})};

    const HoverPathInfo inRange = Simulate(trooper, 1, queues, rules);
    const HoverPathInfo clamped = Simulate(trooper, 99, queues, rules);
    TPS_CHECK(clamped.isConcealed);
    TPS_CHECK(clamped.isSilent);
    TPS_CHECK_NEAR(clamped.distanceFromTrooperM, inRange.distanceFromTrooperM, 1e-6);
    TPS_CHECK_NEAR(clamped.estimatedEtaSec, inRange.estimatedEtaSec, 1e-6);
    TPS_CHECK(clamped.queuedActionTypes == inRange.queuedActionTypes);
    TPS_CHECK(clamped.activeSyncIds == inRange.activeSyncIds);

    const HoverPathInfo negative = Simulate(trooper, -1, queues, rules);
    TPS_CHECK(!negative.isConcealed);
    TPS_CHECK(!negative.isSilent);
    TPS_CHECK_NEAR(negative.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(negative.estimatedEtaSec, 0.0, 1e-6);
    TPS_CHECK(negative.queuedActionTypes.empty());
    TPS_CHECK(negative.activeSyncIds.empty());
}

// ============================================================================
// path_hover: integrated hover + simulation
// ============================================================================

TPS_TEST(HoverIntegrationSimulatesStateQueueSyncAndEta) {
    TrooperSnapshot trooper = MakeTrooper(31, "Bravo", V3(0.0f, 0.0f, 0.0f), {V3(2.4f, 0.0f, 0.0f), V3(4.5f, 0.0f, 0.0f)});
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 0));
    trooper.concealed = false;
    trooper.silent = false;
    const std::vector<TrooperSnapshot> troopers = {trooper};
    const std::vector<WaypointActionQueue> queues = {
        MakeQueue(31, 1, {QueueAction(ACTION_HIDE), QueueAction(ACTION_GO_SILENT_TOGGLE)})};
    const std::vector<SyncPointRule> rules = {MakeRule(55, false, {MakeParticipant(31, 1)})};
    const std::vector<SquadGroup> squads = {MakeSquad(9, {31})};
    const auto project = OrthoProjection();

    // Screen: origin (100,300), wp0 (124,300), wp1 (145,300); hover on segment 0 -> 1.
    const HoverPathInfo info = Hover(ImVec2{134.0f, 303.0f}, 10.0f, troopers, project, queues, rules, squads);
    TPS_CHECK(info.valid);
    TPS_CHECK(info.trooperId == 31);
    TPS_CHECK(info.trooperName == "Bravo");
    TPS_CHECK(info.squadId == 9);
    TPS_CHECK(info.segmentIndex == 1);
    TPS_CHECK(info.nearestWpIndex == 1);
    TPS_CHECK_NEAR(info.worldPos.x, 3.4, 1e-3);
    TPS_CHECK_NEAR(info.worldPos.y, 0.0, 1e-4);
    TPS_CHECK_NEAR(info.screenPos.x, 134.0, 1e-3);
    TPS_CHECK_NEAR(info.screenPos.y, 300.0, 1e-3);

    // State: crouched from wp0, then hide + silent queued at wp1.
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isSpotted);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSpeedSync);
    TPS_CHECK(info.lookMode == 0);
    TPS_CHECK(info.pendingGoCode == 0);
    const std::vector<int32_t> expectedTypes = {ACTION_HIDE, ACTION_GO_SILENT_TOGGLE};
    TPS_CHECK(info.queuedActionTypes == expectedTypes);
    const std::vector<uint32_t> expectedSync = {55};
    TPS_CHECK(info.activeSyncIds == expectedSync);

    // Hovered point is 3.4 m along the route: all 2.4 m standing (1.0 s) + 1.0 m crouched.
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 3.4, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0 + 1.0 / 1.5, 1e-4);

    // Hovering the first segment only predicts up to waypoint 0.
    const HoverPathInfo first = Hover(ImVec2{112.0f, 300.0f}, 10.0f, troopers, project, queues, rules, squads);
    TPS_CHECK(first.valid);
    TPS_CHECK(first.segmentIndex == 0);
    TPS_CHECK(first.nearestWpIndex == 0);
    TPS_CHECK_NEAR(first.worldPos.x, 1.2, 1e-3);
    TPS_CHECK_NEAR(first.screenPos.x, 112.0, 1e-3);
    TPS_CHECK(first.isCrouched);
    TPS_CHECK(!first.isConcealed);
    TPS_CHECK(!first.isSilent);
    TPS_CHECK(first.queuedActionTypes.empty());
    TPS_CHECK(first.activeSyncIds.empty());
    // Halfway along the first leg: 1.2 m at standing pace.
    TPS_CHECK_NEAR(first.distanceFromTrooperM, 1.2, 1e-4);
    TPS_CHECK_NEAR(first.estimatedEtaSec, 0.5, 1e-4);
}

TPS_TEST(SimulateRespectsCurrentWaypointIndex) {
    TrooperSnapshot trooper =
        MakeTrooper(61, "Progress", V3(0.0f, 0.0f, 0.0f),
                    {V3(100.0f, 0.0f, 0.0f), V3(2.4f, 0.0f, 0.0f), V3(4.5f, 0.0f, 0.0f)});
    trooper.currentWpIndex = 1;
    trooper.silent = true; // Executed at passed waypoint 0.
    trooper.actions.push_back(NativeAction(ACTION_GO_SILENT_TOGGLE, 0));
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 1));
    trooper.actions.push_back(NativeAction(ACTION_HIDE, 2));
    const std::vector<WaypointActionQueue> queues = {
        MakeQueue(61, 0, {QueueAction(ACTION_ALWAYS_WAIT_TOGGLE), QueueAction(ACTION_SPRINT_TOGGLE)}),
    };
    const std::vector<SyncPointRule> rules = {
        MakeRule(71, false, {MakeParticipant(61, 1)}),
        MakeRule(72, false, {MakeParticipant(61, 2)}),
    };

    // Active route: origin -> wp1 -> wp2. Passed wp0 distance, toggles and queue are ignored.
    HoverPathInfo info = Simulate(trooper, 2, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 4.5, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 2.4, 1e-4);
    TPS_CHECK(info.queuedActionTypes.empty());
    const std::vector<uint32_t> expectedSync2 = {72};
    TPS_CHECK(info.activeSyncIds == expectedSync2);

    info = Simulate(trooper, 1, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(info.isCrouched);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 2.4, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 1.0, 1e-4);
    TPS_CHECK(info.queuedActionTypes.empty());
    const std::vector<uint32_t> expectedSync1 = {71};
    TPS_CHECK(info.activeSyncIds == expectedSync1);

    // A target before currentWpIndex is already passed: only the live snapshot remains.
    info = Simulate(trooper, 0, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.0, 1e-6);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK(info.activeSyncIds.empty());

    // Negative currentWpIndex clamps to 0 and plays the whole route from origin.
    TrooperSnapshot rewound = trooper;
    rewound.currentWpIndex = -7;
    info = Simulate(rewound, 0, queues, rules);
    TPS_CHECK(!info.isSilent);
    TPS_CHECK(info.isAlwaysWait);
    TPS_CHECK(info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 100.0, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 100.0 / 2.4, 1e-4);
    const std::vector<int32_t> expectedRewoundTypes = {ACTION_ALWAYS_WAIT_TOGGLE,
                                                       ACTION_SPRINT_TOGGLE};
    TPS_CHECK(info.queuedActionTypes == expectedRewoundTypes);
    TPS_CHECK(info.activeSyncIds.empty());

    // currentWpIndex 2 skips wp1 entirely: origin goes straight to the active wp2.
    TrooperSnapshot midway = trooper;
    midway.currentWpIndex = 2;
    info = Simulate(midway, 99, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 4.5, 1e-4);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 4.5 / 2.4, 1e-4);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK(info.activeSyncIds == expectedSync2);

    // currentWpIndex at or beyond pathPoints.size() means no active waypoints remain.
    TrooperSnapshot finished = trooper;
    finished.currentWpIndex = 3;
    info = Simulate(finished, 2, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isAlwaysWait);
    TPS_CHECK(!info.isSprinting);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.0, 1e-6);
    TPS_CHECK(info.queuedActionTypes.empty());
    TPS_CHECK(info.activeSyncIds.empty());

    TrooperSnapshot beyond = trooper;
    beyond.currentWpIndex = 999;
    info = Simulate(beyond, 999, queues, rules);
    TPS_CHECK(info.isSilent);
    TPS_CHECK(!info.isCrouched);
    TPS_CHECK(!info.isConcealed);
    TPS_CHECK_NEAR(info.distanceFromTrooperM, 0.0, 1e-6);
    TPS_CHECK_NEAR(info.estimatedEtaSec, 0.0, 1e-6);
    TPS_CHECK(info.activeSyncIds.empty());
}

TPS_TEST(EvaluateHoverRespectsCurrentWpIndexAndInterpolatesEta) {
    // Bent path: passed legs origin->P0->P1, active legs origin->P1->P2->P3.
    TrooperSnapshot trooper =
        MakeTrooper(81, "ProgressHover", V3(0.0f, 0.0f, 0.0f),
                    {V3(0.0f, 10.0f, 0.0f), V3(10.0f, 10.0f, 0.0f), V3(10.0f, 0.0f, 0.0f),
                     V3(20.0f, 0.0f, 0.0f)});
    trooper.currentWpIndex = 1;
    trooper.silent = true; // Executed at passed waypoint 0.
    trooper.crouched = false;
    trooper.sprinting = false;
    trooper.concealed = false;
    trooper.actions.push_back(NativeAction(ACTION_GO_SILENT_TOGGLE, 0));
    trooper.actions.push_back(NativeAction(ACTION_CROUCH_TOGGLE, 1));
    trooper.actions.push_back(NativeAction(ACTION_HIDE, 2));
    trooper.actions.push_back(NativeAction(ACTION_SPRINT_TOGGLE, 3));
    const std::vector<WaypointActionQueue> queues = {
        MakeQueue(81, 0, {QueueAction(ACTION_SPRINT_TOGGLE)}),
        MakeQueue(81, 1, {QueueAction(ACTION_ALWAYS_WAIT_TOGGLE)}),
        MakeQueue(81, 2, {QueueAction(ACTION_HIDE)}),
        MakeQueue(81, 3, {QueueAction(ACTION_HIDE)}),
    };
    const std::vector<SyncPointRule> rules = {
        MakeRule(91, false, {MakeParticipant(81, 1)}),
        MakeRule(92, false, {MakeParticipant(81, 2)}),
        MakeRule(93, false, {MakeParticipant(81, 3)}),
    };
    const std::vector<TrooperSnapshot> troopers = {trooper};
    const auto project = OrthoProjection();

    // Screen coordinates of the passed route: origin(100,300) P0(100,200) P1(200,200).
    TPS_CHECK(!Hover(ImVec2{100.0f, 200.0f}, 5.0f, troopers, project, queues, rules).valid);
    TPS_CHECK(!Hover(ImVec2{150.0f, 200.0f}, 5.0f, troopers, project, queues, rules).valid);

    // First active leg origin->P1 (screen diagonal), midpoint world (5,5) at t=0.5.
    int projectedCount = 0;
    const tps::path_hover::WorldToScreenFn countingProject =
        [&projectedCount](const Vec3& world, ImVec2& out) {
            ++projectedCount;
            out.x = 100.0f + world.x * 10.0f;
            out.y = 300.0f - world.y * 10.0f;
            return true;
        };
    const HoverPathInfo first =
        Hover(ImVec2{150.0f, 250.0f}, 5.0f, troopers, countingProject, queues, rules);
    TPS_CHECK(projectedCount == 4); // origin plus P1..P3; passed P0 is never projected.
    TPS_CHECK(first.valid);
    TPS_CHECK(first.trooperId == 81);
    TPS_CHECK(first.segmentIndex == 1);
    TPS_CHECK(first.nearestWpIndex == 1);
    TPS_CHECK_NEAR(first.worldPos.x, 5.0, 1e-4);
    TPS_CHECK_NEAR(first.worldPos.y, 5.0, 1e-4);
    TPS_CHECK_NEAR(first.worldPos.z, 0.0, 1e-4);
    TPS_CHECK_NEAR(first.screenPos.x, 150.0, 1e-3);
    TPS_CHECK_NEAR(first.screenPos.y, 250.0, 1e-3);
    // Half of sqrt(200) m at seeded standing pace; target crouch does not affect this leg.
    TPS_CHECK_NEAR(first.distanceFromTrooperM, std::sqrt(200.0) * 0.5, 1e-4);
    TPS_CHECK_NEAR(first.estimatedEtaSec, (std::sqrt(200.0) * 0.5) / 2.4, 1e-4);
    TPS_CHECK(first.isSilent);
    TPS_CHECK(first.isAlwaysWait);
    TPS_CHECK(!first.isSprinting);
    TPS_CHECK(first.isCrouched);
    TPS_CHECK(!first.isConcealed);
    TPS_CHECK(!first.isSpotted);
    TPS_CHECK(!first.isSpeedSync);
    TPS_CHECK(first.lookMode == 0);
    TPS_CHECK(first.pendingGoCode == 0);
    const std::vector<int32_t> expectedFirstTypes = {ACTION_ALWAYS_WAIT_TOGGLE};
    TPS_CHECK(first.queuedActionTypes == expectedFirstTypes);
    const std::vector<uint32_t> expectedSync1 = {91};
    TPS_CHECK(first.activeSyncIds == expectedSync1);

    // Second active leg P1->P2 at t=0.5: crouched partial leg after the full standing first leg.
    const HoverPathInfo second = Hover(ImVec2{200.0f, 250.0f}, 5.0f, troopers, project, queues, rules);
    TPS_CHECK(second.valid);
    TPS_CHECK(second.segmentIndex == 2);
    TPS_CHECK(second.nearestWpIndex == 2);
    TPS_CHECK_NEAR(second.worldPos.x, 10.0, 1e-4);
    TPS_CHECK_NEAR(second.worldPos.y, 5.0, 1e-4);
    TPS_CHECK_NEAR(second.screenPos.x, 200.0, 1e-3);
    TPS_CHECK_NEAR(second.screenPos.y, 250.0, 1e-3);
    TPS_CHECK_NEAR(second.distanceFromTrooperM, std::sqrt(200.0) + 5.0, 1e-4);
    TPS_CHECK_NEAR(second.estimatedEtaSec, std::sqrt(200.0) / 2.4 + 5.0 / 1.5, 1e-4);
    TPS_CHECK(second.isSilent);
    TPS_CHECK(second.isAlwaysWait);
    TPS_CHECK(!second.isSprinting);
    TPS_CHECK(second.isCrouched);
    TPS_CHECK(second.isConcealed);
    const std::vector<int32_t> expectedHide = {ACTION_HIDE};
    TPS_CHECK(second.queuedActionTypes == expectedHide);
    const std::vector<uint32_t> expectedSync2 = {92};
    TPS_CHECK(second.activeSyncIds == expectedSync2);

    // Third active leg P2->P3 at t=0.5: target sprint toggle comes after the crouched partial leg.
    const HoverPathInfo third = Hover(ImVec2{250.0f, 300.0f}, 5.0f, troopers, project, queues, rules);
    TPS_CHECK(third.valid);
    TPS_CHECK(third.segmentIndex == 3);
    TPS_CHECK(third.nearestWpIndex == 3);
    TPS_CHECK_NEAR(third.worldPos.x, 15.0, 1e-4);
    TPS_CHECK_NEAR(third.worldPos.y, 0.0, 1e-4);
    TPS_CHECK_NEAR(third.screenPos.x, 250.0, 1e-3);
    TPS_CHECK_NEAR(third.screenPos.y, 300.0, 1e-3);
    TPS_CHECK_NEAR(third.distanceFromTrooperM, std::sqrt(200.0) + 15.0, 1e-4);
    TPS_CHECK_NEAR(third.estimatedEtaSec, std::sqrt(200.0) / 2.4 + 10.0 / 1.5 + 5.0 / 1.5,
                   1e-4);
    TPS_CHECK(third.isSilent);
    TPS_CHECK(third.isAlwaysWait);
    TPS_CHECK(third.isSprinting);
    TPS_CHECK(!third.isCrouched);
    TPS_CHECK(third.isConcealed);
    TPS_CHECK(third.queuedActionTypes == expectedHide);
    const std::vector<uint32_t> expectedSync3 = {93};
    TPS_CHECK(third.activeSyncIds == expectedSync3);

    // Negative currentWpIndex clamps to 0, so the passed first leg is active again.
    TrooperSnapshot rewound = trooper;
    rewound.currentWpIndex = -4;
    const HoverPathInfo replay =
        Hover(ImVec2{100.0f, 250.0f}, 5.0f, {rewound}, project, queues, rules);
    TPS_CHECK(replay.valid);
    TPS_CHECK(replay.segmentIndex == 0);
    TPS_CHECK(replay.nearestWpIndex == 0);
    TPS_CHECK_NEAR(replay.worldPos.x, 0.0, 1e-4);
    TPS_CHECK_NEAR(replay.worldPos.y, 5.0, 1e-4);
    TPS_CHECK_NEAR(replay.screenPos.x, 100.0, 1e-3);
    TPS_CHECK_NEAR(replay.screenPos.y, 250.0, 1e-3);
    TPS_CHECK_NEAR(replay.distanceFromTrooperM, 5.0, 1e-4);
    TPS_CHECK_NEAR(replay.estimatedEtaSec, 5.0 / 2.4, 1e-4);
    TPS_CHECK(!replay.isSilent);
    TPS_CHECK(!replay.isCrouched);
    TPS_CHECK(replay.isSprinting);
    TPS_CHECK(!replay.isAlwaysWait);
    TPS_CHECK(!replay.isConcealed);
    const std::vector<int32_t> expectedReplayTypes = {ACTION_SPRINT_TOGGLE};
    TPS_CHECK(replay.queuedActionTypes == expectedReplayTypes);
    TPS_CHECK(replay.activeSyncIds.empty());

    // A trooper whose currentWpIndex is at or past the path end has no active hover segments.
    TrooperSnapshot finished = trooper;
    finished.currentWpIndex = 4;
    TPS_CHECK(!Hover(ImVec2{150.0f, 250.0f}, 60.0f, {finished}, project, queues, rules).valid);
    TrooperSnapshot beyond = trooper;
    beyond.currentWpIndex = 999;
    TPS_CHECK(!Hover(ImVec2{150.0f, 250.0f}, 60.0f, {beyond}, project, queues, rules).valid);
}

} // namespace

int main() {
    int passed = 0;
    for (const auto& test : Registry()) {
        const int failuresBefore = g_failures;
        test.fn();
        if (g_failures == failuresBefore) {
            ++passed;
        } else {
            std::printf("[FAILED] %s\n", test.name);
        }
    }
    const int total = static_cast<int>(Registry().size());
    std::printf("[test_speed_and_hover] %d/%d tests passed (%d checks, %d failures)\n", passed, total,
                g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
