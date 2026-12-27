#include "core/i18n.h"

namespace tps::i18n {
namespace {
Language g_pref = Language::Auto;
bool g_chineseDetected = false;
}
void SetLanguagePreference(Language pref) { g_pref = pref; }
Language GetLanguagePreference() { return g_pref; }
void SetGameChineseDetected(bool detected) { g_chineseDetected = detected; }
Language GetActiveLanguage() {
    if (g_pref == Language::Auto) return g_chineseDetected ? Language::ZhCN : Language::EnUS;
    return g_pref;
}
const char* Tr(const char* key) { return key ? key : ""; }
const char* ActionTypeLabel(int32_t) { return "Action"; }
const char* FormationLabel(FormationType) { return "Column"; }
const char* SyncModeLabel(SyncPointMode) { return "Barrier"; }
size_t KeyCount() { return 0; }
bool VerifyCompleteness(std::string*) { return true; }
} // namespace tps::i18n
