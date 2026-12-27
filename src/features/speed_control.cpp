#include "features/speed_control.h"

namespace tps::speed_control {
void Reset() {}
void SetTargetMultiplier(float) {}
float GetTargetMultiplier() { return 1.0f; }
float GetEffectiveMultiplier(bool, bool, bool) { return 1.0f; }
void StepUp() {}
void StepDown() {}
void ToggleNormalAndCustom(float) {}
bool CanLocalChangeSpeed(bool, bool, int) { return true; }
std::string EncodeSpeedSync(float) { return {}; }
bool DecodeSpeedSync(const std::string&, float&) { return false; }
} // namespace tps::speed_control
