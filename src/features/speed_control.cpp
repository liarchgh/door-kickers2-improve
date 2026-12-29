#include "features/speed_control.h"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <system_error>

namespace tps::speed_control {
namespace {

constexpr float kMinMultiplier = 0.25f;
constexpr float kMaxMultiplier = 4.0f;
constexpr float kDefaultTarget = 1.0f;
constexpr float kDefaultCustom = 2.0f;
constexpr float kNormalTolerance = 0.01f;
constexpr float kPresetEpsilon = 1e-4f;
constexpr int32_t kMaxValidReplayGameDtMs = 10000;

float g_targetMultiplier = kDefaultTarget;
float g_lastCustomMultiplier = kDefaultCustom;

float ClampMultiplier(float mult) {
    if (std::isnan(mult)) return kDefaultTarget;
    if (mult < kMinMultiplier) return kMinMultiplier;
    if (mult > kMaxMultiplier) return kMaxMultiplier;
    return mult;
}

bool IsNormalMultiplier(float mult) {
    return std::fabs(mult - kDefaultTarget) <= kNormalTolerance;
}

} // namespace

void Reset() {
    g_targetMultiplier = kDefaultTarget;
    g_lastCustomMultiplier = kDefaultCustom;
}

void SetTargetMultiplier(float mult) {
    if (std::isnan(mult)) return;
    const float clamped = ClampMultiplier(mult);
    g_targetMultiplier = clamped;
    if (!IsNormalMultiplier(clamped)) {
        g_lastCustomMultiplier = clamped;
    }
}

float GetTargetMultiplier() {
    return g_targetMultiplier;
}

float GetEffectiveMultiplier(bool vanillaSlowMoActive, bool isReplaying, bool isPaused) {
    // Pause and replay override everything, including vanilla slow motion.
    if (isPaused || isReplaying) return 1.0f;
    if (vanillaSlowMoActive) return 0.3f;
    return g_targetMultiplier;
}

int32_t ComputeReplayInterpDurationMs(int32_t dtServerMs,
                                      int32_t dtGameMs,
                                      bool isGameRunning,
                                      bool isGameEnded,
                                      bool isSlowMo,
                                      bool isPausedOrDeploy) {
    // Empty, paused snapshot intervals and corrupt game deltas keep the server delta.
    if (dtGameMs <= 0 || dtGameMs > kMaxValidReplayGameDtMs) return dtServerMs;
    if (isPausedOrDeploy) return dtServerMs;
    if (isSlowMo) return dtServerMs;
    // Running replays ignore the gameplay speed multiplier and follow game time.
    if (isGameRunning) return dtGameMs;
    if (isGameEnded) {
        // Legacy mission-end replays ran fast; vanilla mission-end slow-motion does not.
        if (dtServerMs <= 0 || dtGameMs > dtServerMs) return dtGameMs;
        return dtServerMs;
    }
    return dtServerMs;
}

void StepUp() {
    for (int i = 0; i < kSpeedPresetCount; ++i) {
        if (kSpeedPresets[i] > g_targetMultiplier + kPresetEpsilon) {
            SetTargetMultiplier(kSpeedPresets[i]);
            return;
        }
    }
    SetTargetMultiplier(kSpeedPresets[kSpeedPresetCount - 1]);
}

void StepDown() {
    for (int i = kSpeedPresetCount - 1; i >= 0; --i) {
        if (kSpeedPresets[i] < g_targetMultiplier - kPresetEpsilon) {
            SetTargetMultiplier(kSpeedPresets[i]);
            return;
        }
    }
    SetTargetMultiplier(kSpeedPresets[0]);
}

void ToggleNormalAndCustom(float defaultCustomSpeed) {
    if (IsNormalMultiplier(g_targetMultiplier)) {
        float custom = g_lastCustomMultiplier;
        if (IsNormalMultiplier(custom)) {
            custom = ClampMultiplier(defaultCustomSpeed);
        }
        if (IsNormalMultiplier(custom)) {
            g_targetMultiplier = kDefaultTarget;
            return;
        }
        SetTargetMultiplier(custom);
    } else {
        SetTargetMultiplier(kDefaultTarget);
    }
}

bool CanLocalChangeSpeed(bool isCoop, bool isHost, int permissionMode) {
    if (!isCoop) return true;
    switch (permissionMode) {
    case 0: // HostOnly
        return isHost;
    case 1: // HostWithVote: clients request through NetBus
    case 2: // AnyPlayer
        return true;
    default:
        return isHost;
    }
}

std::string EncodeSpeedSync(float mult) {
    if (!std::isfinite(mult) || mult < kMinMultiplier || mult > kMaxMultiplier) return {};
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), mult);
    if (result.ec != std::errc()) return {};
    return std::string(buffer, result.ptr);
}

bool DecodeSpeedSync(const std::string& payload, float& outMult) {
    if (payload.empty()) return false;
    bool hasDigit = false;
    // Only plain decimal tokens are accepted; whitespace, hex, nan and inf are rejected.
    for (char ch : payload) {
        if (ch >= '0' && ch <= '9') {
            hasDigit = true;
        } else if (ch != '.' && ch != '+' && ch != '-' && ch != 'e' && ch != 'E') {
            return false;
        }
    }
    if (!hasDigit) return false;

    errno = 0;
    const char* begin = payload.c_str();
    char* end = nullptr;
    const float value = std::strtof(begin, &end);
    if (end != begin + payload.size()) return false;
    if (errno == ERANGE || !std::isfinite(value)) return false;
    if (value < kMinMultiplier || value > kMaxMultiplier) return false;
    outMult = value;
    return true;
}

} // namespace tps::speed_control
