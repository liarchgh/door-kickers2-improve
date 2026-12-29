#pragma once

#include <cstdint>
#include <string>

namespace tps::speed_control {

constexpr float kSpeedPresets[] = {0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
constexpr int kSpeedPresetCount = 7;

void Reset();
void SetTargetMultiplier(float mult);
float GetTargetMultiplier();
float GetEffectiveMultiplier(bool vanillaSlowMoActive, bool isReplaying, bool isPaused);

// Normalizes a replay snapshot interpolation interval (serverTime delta -> gameTime delta)
// so replays always play back at 1.0x real-time speed regardless of the gameplay speed multiplier,
// while preserving vanilla slow-motion, mission-end slow-motion, pause/deploy skips, and native replay speed controls.
int32_t ComputeReplayInterpDurationMs(int32_t dtServerMs,
                                      int32_t dtGameMs,
                                      bool isGameRunning,
                                      bool isGameEnded,
                                      bool isSlowMo,
                                      bool isPausedOrDeploy);

void StepUp();
void StepDown();
void ToggleNormalAndCustom(float defaultCustomSpeed);

// Returns true if local player is allowed to change speed right now
bool CanLocalChangeSpeed(bool isCoop, bool isHost, int permissionMode);

// NetBus serialization
std::string EncodeSpeedSync(float mult);
bool DecodeSpeedSync(const std::string& payload, float& outMult);

} // namespace tps::speed_control
