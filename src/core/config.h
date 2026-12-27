#pragma once

#include <string>
#include "core/types.h"

namespace tps::config {

ModConfig& Get();

// Load/save under configDir (from api->GetConfigDir(), ending with backslash)
bool Load(const std::wstring& configDir);
bool Save(const std::wstring& configDir);
void ResetDefaults();

} // namespace tps::config
