#pragma once

#include <cstdint>
#include <string>
#include "core/types.h"

namespace tps::i18n {

// Set configured language preference (Auto / ZhCN / EnUS)
void SetLanguagePreference(Language pref);
Language GetLanguagePreference();

// Inform i18n whether game's simplified Chinese localization is active (for Auto mode)
void SetGameChineseDetected(bool detected);

// Resolve active concrete language (ZhCN or EnUS)
Language GetActiveLanguage();

// Lookup localized UTF-8 string by key; falls back to English then key itself.
const char* Tr(const char* key);

// Localized human-readable label for a game eActionType enum value
const char* ActionTypeLabel(int32_t actionType);

// Localized label for FormationType
const char* FormationLabel(FormationType f);

// Localized label for SyncPointMode
const char* SyncModeLabel(SyncPointMode m);

// For unit tests: verify all registered keys have both English and Chinese strings
size_t KeyCount();
bool VerifyCompleteness(std::string* outMissingKey = nullptr);

} // namespace tps::i18n
