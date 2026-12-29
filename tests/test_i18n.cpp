#include "core/i18n.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

using namespace tps;

int g_checks = 0;
int g_failures = 0;

void Check(bool condition, const std::string& what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "[FAIL] %s\n", what.c_str());
    }
}

std::string KeyText(const char* key) {
    const char* t = tps::i18n::Tr(key);
    return std::string(t ? t : "");
}

bool IsValidUtf8(const std::string& s) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
    const unsigned char* end = p + s.size();
    while (p < end) {
        unsigned char c = *p;
        if (c < 0x80) {
            ++p;
            continue;
        }
        int extra = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            extra = 1;
            cp = static_cast<uint32_t>(c & 0x1F);
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
            cp = static_cast<uint32_t>(c & 0x0F);
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3;
            cp = static_cast<uint32_t>(c & 0x07);
        } else {
            return false;
        }
        if (end - p < extra + 1) return false;
        for (int i = 1; i <= extra; ++i) {
            if ((p[i] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | static_cast<uint32_t>(p[i] & 0x3F);
        }
        if (extra == 1 && cp < 0x80) return false;
        if (extra == 2 && cp < 0x800) return false;
        if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;
        p += extra + 1;
    }
    return true;
}

bool HasNonAscii(const std::string& s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return true;
    }
    return false;
}

bool HasCjk(const std::string& s) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
    const unsigned char* end = p + s.size();
    while (p < end) {
        unsigned char c = *p;
        uint32_t cp = 0;
        if (c < 0x80) {
            ++p;
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && end - p >= 2) {
            cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if ((c & 0xF0) == 0xE0 && end - p >= 3) {
            cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else if ((c & 0xF8) == 0xF0 && end - p >= 4) {
            cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            p += 4;
        } else {
            ++p;
            continue;
        }
        if (cp >= 0x4E00 && cp <= 0x9FFF) return true;
    }
    return false;
}

void TestCompleteness() {
    using namespace tps::i18n;
    std::string missing = "sentinel";
    bool ok = VerifyCompleteness(&missing);
    Check(ok, "VerifyCompleteness() reports no missing/invalid entries");
    Check(missing.empty(), "VerifyCompleteness() leaves outMissingKey empty on success");
    Check(VerifyCompleteness(nullptr), "VerifyCompleteness(nullptr) still succeeds");
    Check(KeyCount() >= 250, "KeyCount() covers the full UI/action dictionary");
    Check(KeyCount() == KeyCount(), "KeyCount() is stable between calls");

    // Spot-check that the catalogue contains the required public keys.
    const char* requiredKeys[] = {
        "toast_plan_saved", "toast_plan_loaded",
        "toast_named_slot_saved", "toast_named_slot_empty",
        "toast_merge_barrier_created", "toast_merge_barrier_failed",
        "toast_singleop_applied", "toast_sync_self_deadlock",
        "panel_title", "tab_plan", "tab_multi_action", "tab_squad", "tab_sync", "tab_speed",
        "plan_named_slot_label", "plan_named_slot_hint", "plan_btn_save_named",
        "sync_merge_barrier_label_fmt",
        "action_reload_weapon", "action_switch_weapon", "action_hide", "action_look_at_dir",
        "action_wait_for_gocode", "action_sprint_toggle", "action_crouch_toggle",
        "action_go_silent_toggle", "action_always_wait_toggle", "action_speed_sync_toggle",
        "action_door_kick", "action_door_open", "action_door_close", "action_throw_grenade",
        "action_plant_explosives", "action_spy_camera", "action_pick_lock", "action_bolt_cutter",
        "action_dynamic_hammer", "action_timebomb_defuse", "action_interact",
        "formation_column", "formation_double_column", "formation_line", "formation_wedge",
        "formation_staggered", "sync_mode_wait_for_target", "sync_mode_all_reach_barrier",
        "btn_undo", "btn_redo", "plan_history_status_fmt",
        "ma_fusion_hint", "ma_section_native_list", "ma_native_list_empty", "ma_native_item_fmt",
        "cluster_tip_edit_fmt", "cluster_tip_add", "cluster_popup_edit_fmt", "cluster_popup_add_fmt",
        "cluster_btn_move_earlier", "cluster_btn_move_later", "cluster_btn_close",
        "cluster_section_throwables", "cluster_section_modify_to", "cluster_section_add_action",
        "toast_action_modified", "toast_action_reordered",
        "set_toggle_extended_zoom", "settings_max_zoom_factor", "settings_extended_zoom_hint",
        "settings_panel_opacity", "settings_panel_opacity_short",
        "settings_resize_hint", "settings_hotkeys", "settings_squad_modifier",
        "settings_squad_modifier_hint", "hotkey_mod_alt", "hotkey_mod_ctrl", "hotkey_mod_shift",
        "settings_split_merge_hotkey", "settings_btn_rebind_hotkey_fmt", "settings_btn_rebind_listening",
        "settings_btn_reset_hotkey", "settings_split_merge_rebind_hint", "settings_split_merge_ctrl_m_warn",
        "toast_hotkey_rebound_fmt", "toast_hotkey_rebind_canceled", "toast_hotkey_reset_default",
        "hotkey_line_toggle_panel_fmt", "hotkey_line_speed_up_fmt", "hotkey_line_speed_down_fmt",
        "hotkey_line_speed_toggle_fmt", "hotkey_line_quick_save_fmt", "hotkey_line_quick_load_fmt",
        "hotkey_line_squad_split_merge_fmt", "hotkey_line_squad_toggle_fmt",
        "hotkey_line_undo_fmt", "hotkey_line_redo_fmt",
        "toast_undo_done", "toast_redo_done", "toast_undo_unavailable", "toast_redo_unavailable",
        "speed_replay_native_notice",
    };
    for (const char* key : requiredKeys) {
        Check(std::strcmp(Tr(key), key) != 0, std::string("dictionary contains key: ") + key);
    }
}

void TestOverlayWiringStrings() {
    using namespace tps::i18n;
    SetGameChineseDetected(false);

    SetLanguagePreference(Language::EnUS);
    Check(KeyText("plan_btn_save_named") == "Save Named Slot", "EnUS named-slot button text");
    Check(KeyText("sync_merge_barrier_label_fmt").find("%d") != std::string::npos,
          "EnUS merge barrier label keeps the waypoint format placeholder");

    SetLanguagePreference(Language::ZhCN);
    Check(KeyText("plan_btn_save_named") == "保存命名槽位", "ZhCN named-slot button text");
    Check(KeyText("sync_merge_barrier_label_fmt").find("%d") != std::string::npos,
          "ZhCN merge barrier label keeps the waypoint format placeholder");
    for (const char* key : {"toast_named_slot_saved", "toast_named_slot_empty", "toast_merge_barrier_created",
                            "toast_merge_barrier_failed", "toast_singleop_applied", "toast_sync_self_deadlock",
                            "plan_named_slot_label", "plan_named_slot_hint", "plan_btn_save_named",
                            "sync_merge_barrier_label_fmt"}) {
        std::string zh = KeyText(key);
        Check(HasCjk(zh) && IsValidUtf8(zh), std::string("ZhCN new UI string contains valid CJK: ") + key);
    }

    SetLanguagePreference(Language::EnUS);
    const std::string replayNoticeEn = KeyText("speed_replay_native_notice");
    Check(replayNoticeEn == "Replay mode plays at 1.0x original speed (mod speed applies to gameplay only).",
          "EnUS replay speed notice explains native 1.0x playback");
    Check(IsValidUtf8(replayNoticeEn), "EnUS replay speed notice is valid UTF-8");
    SetLanguagePreference(Language::ZhCN);
    const std::string replayNoticeZh = KeyText("speed_replay_native_notice");
    Check(replayNoticeZh == "回放模式始终按原速播放（倍速仅对正常游玩过程生效）。",
          "ZhCN replay speed notice explains native 1.0x playback");
    Check(HasCjk(replayNoticeZh) && IsValidUtf8(replayNoticeZh) && replayNoticeZh != replayNoticeEn,
          "ZhCN replay speed notice is localized valid UTF-8 CJK");

    SetGameChineseDetected(false);
    SetLanguagePreference(Language::Auto);
}

void TestAutoLanguageAndSwitching() {
    using namespace tps::i18n;

    SetGameChineseDetected(false);
    SetLanguagePreference(Language::Auto);
    Check(GetLanguagePreference() == Language::Auto, "preference reports Auto");
    Check(GetActiveLanguage() == Language::EnUS, "Auto + non-Chinese game => EnUS");
    Check(KeyText("toast_plan_saved") == "Plan saved.", "Auto(EnUS) returns English toast_plan_saved");
    Check(KeyText("toast_plan_loaded") == "Plan loaded.", "Auto(EnUS) returns English toast_plan_loaded");

    const std::string enSaved = KeyText("toast_plan_saved");
    SetGameChineseDetected(true);
    Check(GetLanguagePreference() == Language::Auto, "preference stays Auto after locale detection changes");
    Check(GetActiveLanguage() == Language::ZhCN, "Auto + Chinese game => ZhCN");
    const std::string zhSaved = KeyText("toast_plan_saved");
    Check(zhSaved != enSaved, "toast_plan_saved differs between EnUS and ZhCN");
    Check(HasCjk(zhSaved) && IsValidUtf8(zhSaved), "Chinese toast_plan_saved contains valid UTF-8 CJK");
    Check(zhSaved == "规划已保存。", "Chinese toast_plan_saved is the expected localized text");
    Check(KeyText("toast_plan_loaded") == "规划已读取。", "Chinese toast_plan_loaded is localized");

    // Explicit preference always wins over auto-detection.
    SetLanguagePreference(Language::EnUS);
    Check(GetLanguagePreference() == Language::EnUS, "preference reports EnUS");
    Check(GetActiveLanguage() == Language::EnUS, "explicit EnUS overrides Chinese detection");
    Check(KeyText("toast_plan_saved") == enSaved, "explicit EnUS returns English");
    SetGameChineseDetected(false);
    SetLanguagePreference(Language::ZhCN);
    Check(GetActiveLanguage() == Language::ZhCN, "explicit ZhCN overrides non-Chinese detection");
    Check(KeyText("toast_plan_saved") == zhSaved, "explicit ZhCN returns Chinese");

    // Representative UI entries must have distinct, valid, non-empty translations.
    const char* distinctKeys[] = {
        "toast_plan_saved", "toast_plan_loaded", "toast_plan_save_failed", "toast_settings_saved",
        "panel_title", "tab_plan", "tab_multi_action", "tab_squad", "tab_sync", "tab_speed",
        "plan_btn_save", "plan_btn_load_full", "plan_btn_load_selected", "plan_btn_delete",
        "plan_quick_slots", "plan_named_slot_label", "plan_named_slot_hint", "plan_btn_save_named",
        "toast_named_slot_saved", "toast_named_slot_empty",
        "ma_btn_add_action", "ma_section_queue", "ma_btn_move_up",
        "squad_btn_create", "squad_btn_generate", "squad_hint_ctrl_click", "squad_btn_mark_split",
        "toast_merge_barrier_created", "toast_merge_barrier_failed", "toast_singleop_applied",
        "sync_btn_create_wait", "sync_btn_create_barrier", "sync_delay_label", "sync_btn_delete",
        "sync_merge_barrier_label_fmt", "toast_sync_self_deadlock",
        "speed_presets", "settings_language", "lang_auto", "settings_btn_save",
        "tooltip_label_stance", "stance_crouched", "tooltip_label_concealment", "conceal_hidden",
        "tooltip_label_roe", "roe_always_wait", "tooltip_label_distance",
        "action_reload_weapon", "action_door_kick", "action_bolt_cutter", "formation_wedge",
        "sync_mode_wait_for_target",
    };
    for (const char* key : distinctKeys) {
        SetLanguagePreference(Language::EnUS);
        std::string en = KeyText(key);
        SetLanguagePreference(Language::ZhCN);
        std::string zh = KeyText(key);
        Check(!en.empty(), std::string("EnUS non-empty: ") + key);
        Check(!zh.empty(), std::string("ZhCN non-empty: ") + key);
        Check(IsValidUtf8(en) && IsValidUtf8(zh), std::string("valid UTF-8: ") + key);
        Check(en != zh, std::string("EnUS and ZhCN differ: ") + key);
        Check(HasNonAscii(zh), std::string("ZhCN contains non-ASCII UTF-8: ") + key);
    }

    Check(tps::i18n::Tr(nullptr) != nullptr && tps::i18n::Tr(nullptr)[0] == '\0', "Tr(nullptr) returns empty string");
    Check(std::strcmp(tps::i18n::Tr(""), "") == 0, "Tr(empty) falls back to the key");
    Check(std::strcmp(tps::i18n::Tr("missing.key.for.test"), "missing.key.for.test") == 0,
          "missing key falls back to key itself");

    SetGameChineseDetected(false);
    SetLanguagePreference(Language::Auto);
}

void TestActionTypeLabels() {
    using namespace tps::i18n;
    SetGameChineseDetected(false);

    struct Expected {
        int32_t value;
        const char* en;
        const char* zh;
    };
    const Expected expected[] = {
        {1, "Reload", "换弹"},
        {2, "Switch Weapon", "切换武器"},
        {3, "Hide", "隐蔽"},
        {4, "Look At Direction", "面向方向"},
        {7, "Wait for GoCode", "等待 GoCode"},
        {8, "Sprint", "冲刺"},
        {9, "Crouch", "蹲伏"},
        {10, "Silent", "静默行动"},
        {11, "Always Wait", "始终等待"},
        {12, "Speed Sync", "速度同步"},
        {20, "Kick Door", "踹门"},
        {21, "Open Door", "开门"},
        {22, "Close Door", "关门"},
        {23, "Throw Grenade", "投掷手雷"},
        {24, "Plant Explosives", "安放炸药"},
        {26, "Spy Camera", "使用窥视镜"},
        {29, "Dynamic Hammer", "破门锤"},
        {30, "Pick Lock", "撬锁"},
        {33, "Defuse Bomb", "拆弹"},
        {35, "Bolt Cutter", "断线钳"},
        {39, "Interact", "交互"},
    };
    for (const auto& e : expected) {
        SetLanguagePreference(Language::EnUS);
        std::string en = ActionTypeLabel(e.value);
        SetLanguagePreference(Language::ZhCN);
        std::string zh = ActionTypeLabel(e.value);
        Check(en == e.en, "ActionTypeLabel EnUS mismatch for value " + std::to_string(e.value) + ": got " + en);
        Check(zh == e.zh, "ActionTypeLabel ZhCN mismatch for value " + std::to_string(e.value) + ": got " + zh);
        Check(IsValidUtf8(en) && IsValidUtf8(zh), "ActionTypeLabel valid UTF-8 for value " + std::to_string(e.value));
        Check(HasCjk(zh), "ActionTypeLabel ZhCN contains CJK for value " + std::to_string(e.value));
    }

    // Every known eActionType ordinal 0..50 has a localized label (never the unknown fallback).
    for (int32_t v = 0; v <= 50; ++v) {
        SetLanguagePreference(Language::EnUS);
        std::string en = ActionTypeLabel(v);
        std::string unknownEn = KeyText("action_unknown");
        Check(!en.empty() && IsValidUtf8(en), "ActionTypeLabel EnUS non-empty UTF-8 for " + std::to_string(v));
        Check(en != unknownEn, "ActionTypeLabel EnUS mapped for " + std::to_string(v));

        SetLanguagePreference(Language::ZhCN);
        std::string zh = ActionTypeLabel(v);
        std::string unknownZh = KeyText("action_unknown");
        Check(!zh.empty() && IsValidUtf8(zh), "ActionTypeLabel ZhCN non-empty UTF-8 for " + std::to_string(v));
        Check(HasCjk(zh), "ActionTypeLabel ZhCN contains CJK for " + std::to_string(v));
        Check(zh != unknownZh, "ActionTypeLabel ZhCN mapped for " + std::to_string(v));
        Check(en != zh, "ActionTypeLabel differs by language for " + std::to_string(v));
    }

    // Unknown and out-of-range ordinals fall back cleanly instead of crashing or returning empty text.
    const int32_t unknowns[] = {-1, -100, 52, 99, 123456};
    for (int32_t u : unknowns) {
        SetLanguagePreference(Language::EnUS);
        std::string en = ActionTypeLabel(u);
        Check(en == "Unknown Action", "ActionTypeLabel unknown EnUS fallback for " + std::to_string(u));
        SetLanguagePreference(Language::ZhCN);
        std::string zh = ActionTypeLabel(u);
        Check(zh == "未知动作", "ActionTypeLabel unknown ZhCN fallback for " + std::to_string(u));
        Check(IsValidUtf8(zh) && HasCjk(zh), "ActionTypeLabel unknown ZhCN is valid CJK");
    }

    SetLanguagePreference(Language::Auto);
}

void TestFormationAndSyncLabels() {
    using namespace tps::i18n;
    SetGameChineseDetected(false);

    const FormationType types[] = {
        FormationType::Column, FormationType::DoubleColumn, FormationType::Line,
        FormationType::Wedge, FormationType::Staggered,
    };
    const char* enFormation[] = {"Column", "Double Column", "Line", "Wedge", "Staggered"};
    const char* zhFormation[] = {"单路纵队", "双路纵队", "一字横队", "楔形队", "交错队形"};

    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        SetLanguagePreference(Language::EnUS);
        std::string en = FormationLabel(types[i]);
        SetLanguagePreference(Language::ZhCN);
        std::string zh = FormationLabel(types[i]);
        Check(en == enFormation[i], "FormationLabel EnUS mismatch at index " + std::to_string(i));
        Check(zh == zhFormation[i], "FormationLabel ZhCN mismatch at index " + std::to_string(i));
        Check(!en.empty() && !zh.empty(), "FormationLabel non-empty at index " + std::to_string(i));
        Check(IsValidUtf8(en) && IsValidUtf8(zh), "FormationLabel valid UTF-8 at index " + std::to_string(i));
        Check(en != zh && HasCjk(zh), "FormationLabel localized Chinese at index " + std::to_string(i));
    }

    // Out-of-range enum values degrade to a localized "unknown" label.
    const FormationType badFormation[] = {static_cast<FormationType>(-7), static_cast<FormationType>(999)};
    for (FormationType f : badFormation) {
        SetLanguagePreference(Language::EnUS);
        Check(std::string(FormationLabel(f)) == "Unknown Formation", "FormationLabel unknown EnUS fallback");
        SetLanguagePreference(Language::ZhCN);
        std::string zh = FormationLabel(f);
        Check(zh == "未知队形" && HasCjk(zh) && IsValidUtf8(zh), "FormationLabel unknown ZhCN fallback");
    }

    const SyncPointMode modes[] = {SyncPointMode::WaitForTarget, SyncPointMode::AllReachBarrier};
    const char* enSync[] = {"Wait for Target", "All-Reach Barrier"};
    const char* zhSync[] = {"等待目标", "全员到位屏障"};
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        SetLanguagePreference(Language::EnUS);
        std::string en = SyncModeLabel(modes[i]);
        SetLanguagePreference(Language::ZhCN);
        std::string zh = SyncModeLabel(modes[i]);
        Check(en == enSync[i], "SyncModeLabel EnUS mismatch at index " + std::to_string(i));
        Check(zh == zhSync[i], "SyncModeLabel ZhCN mismatch at index " + std::to_string(i));
        Check(IsValidUtf8(en) && IsValidUtf8(zh), "SyncModeLabel valid UTF-8 at index " + std::to_string(i));
        Check(en != zh && HasCjk(zh), "SyncModeLabel localized Chinese at index " + std::to_string(i));
    }

    const SyncPointMode badModes[] = {static_cast<SyncPointMode>(-3), static_cast<SyncPointMode>(77)};
    for (SyncPointMode m : badModes) {
        SetLanguagePreference(Language::EnUS);
        Check(std::string(SyncModeLabel(m)) == "Unknown Sync Mode", "SyncModeLabel unknown EnUS fallback");
        SetLanguagePreference(Language::ZhCN);
        std::string zh = SyncModeLabel(m);
        Check(zh == "未知同步模式" && HasCjk(zh) && IsValidUtf8(zh), "SyncModeLabel unknown ZhCN fallback");
    }

    SetLanguagePreference(Language::Auto);
}

template <typename... Args>
std::string Format(const char* fmt, Args... args) {
    char buf[512];
    std::snprintf(buf, sizeof(buf), fmt, args...);
    return std::string(buf);
}

void TestV11UiAndHotkeyStrings() {
    using namespace tps::i18n;
    SetGameChineseDetected(false);

    const char* newTextKeys[] = {
        "btn_undo", "btn_redo", "plan_history_status_fmt",
        "toast_undo_done", "toast_redo_done", "toast_undo_unavailable", "toast_redo_unavailable",
        "ma_fusion_hint", "ma_section_native_list", "ma_native_list_empty", "ma_native_item_fmt",
        "cluster_tip_edit_fmt", "cluster_tip_add", "cluster_popup_edit_fmt", "cluster_popup_add_fmt",
        "cluster_btn_move_earlier", "cluster_btn_move_later", "cluster_btn_close",
        "cluster_section_throwables", "cluster_section_modify_to", "cluster_section_add_action",
        "toast_action_modified", "toast_action_reordered",
        "set_toggle_extended_zoom", "settings_max_zoom_factor", "settings_extended_zoom_hint",
        "settings_panel_opacity", "settings_panel_opacity_short",
        "settings_resize_hint", "settings_hotkeys", "settings_squad_modifier",
        "settings_squad_modifier_hint",
        "hotkey_line_toggle_panel_fmt", "hotkey_line_speed_up_fmt", "hotkey_line_speed_down_fmt",
        "hotkey_line_speed_toggle_fmt", "hotkey_line_quick_save_fmt", "hotkey_line_quick_load_fmt",
        "hotkey_line_squad_split_merge_fmt", "hotkey_line_squad_toggle_fmt",
        "hotkey_line_undo_fmt", "hotkey_line_redo_fmt",
    };
    for (const char* key : newTextKeys) {
        SetLanguagePreference(Language::EnUS);
        std::string en = KeyText(key);
        SetLanguagePreference(Language::ZhCN);
        std::string zh = KeyText(key);
        Check(!en.empty() && IsValidUtf8(en), std::string("v1.1 EnUS non-empty UTF-8: ") + key);
        Check(!zh.empty() && IsValidUtf8(zh), std::string("v1.1 ZhCN non-empty UTF-8: ") + key);
        Check(en != zh, std::string("v1.1 EnUS and ZhCN differ: ") + key);
        Check(HasCjk(zh), std::string("v1.1 ZhCN contains CJK: ") + key);
    }
    for (Language lang : {Language::EnUS, Language::ZhCN}) {
        SetLanguagePreference(lang);
        Check(KeyText("settings_squad_modifier_hint").find("Alt") != std::string::npos,
              "modifier hint documents the default Alt key");
        const std::string resizeHint = KeyText("settings_resize_hint");
        Check(resizeHint.find("460") != std::string::npos && resizeHint.find("400") != std::string::npos,
              "resize hint documents the 460 x 400 minimum size");
        Check(KeyText("ma_fusion_hint").size() > 20, "multi-action fusion hint is present and descriptive");
    }
    SetLanguagePreference(Language::EnUS);
    Check(KeyText("squad_btn_generate") == "Regenerate Paths", "manual regeneration button is relabeled in EnUS");
    SetLanguagePreference(Language::ZhCN);
    Check(KeyText("squad_btn_generate") == "重新生成路径", "manual regeneration button is relabeled in ZhCN");

    const char* modifierKeys[] = {"hotkey_mod_alt", "hotkey_mod_ctrl", "hotkey_mod_shift"};
    const char* modifierNames[] = {"Alt", "Ctrl", "Shift"};
    for (size_t i = 0; i < 3; ++i) {
        for (Language lang : {Language::EnUS, Language::ZhCN}) {
            SetLanguagePreference(lang);
            const std::string text = KeyText(modifierKeys[i]);
            Check(text == modifierNames[i], std::string("modifier label is stable: ") + modifierKeys[i]);
            Check(IsValidUtf8(text), std::string("modifier label is valid UTF-8: ") + modifierKeys[i]);
        }
    }

    // Dynamic shortcuts: old hard-coded Ctrl hint is now a %s format string.
    for (Language lang : {Language::EnUS, Language::ZhCN}) {
        SetLanguagePreference(lang);
        const std::string hintFmt = KeyText("squad_hint_ctrl_click");
        Check(hintFmt.find("%s") != std::string::npos, "squad_hint_ctrl_click keeps a %s modifier placeholder");
        Check(hintFmt.find("%%s") == std::string::npos, "squad_hint_ctrl_click uses single %s placeholder");
        Check(hintFmt.find("Ctrl") == std::string::npos, "squad_hint_ctrl_click no longer hard-codes Ctrl");
        Check(IsValidUtf8(hintFmt), "squad_hint_ctrl_click format is valid UTF-8");
        if (lang == Language::ZhCN) {
            Check(HasCjk(KeyText("settings_panel_opacity")) && HasCjk(KeyText("squad_hint_ctrl_click")),
                  "v1.1 localized labels contain CJK in ZhCN");
        }
        for (const char* mod : modifierNames) {
            const std::string rendered = Format(hintFmt.c_str(), mod);
            Check(rendered.find(mod) != std::string::npos, std::string("squad hint renders modifier ") + mod);
            Check(rendered.find("%s") == std::string::npos, "squad hint leaves no raw placeholder");
        }
    }

    const char* hotkeyFormatKeys[] = {
        "hotkey_line_toggle_panel_fmt", "hotkey_line_speed_up_fmt", "hotkey_line_speed_down_fmt",
        "hotkey_line_speed_toggle_fmt", "hotkey_line_quick_save_fmt", "hotkey_line_quick_load_fmt",
        "hotkey_line_squad_split_merge_fmt", "hotkey_line_squad_toggle_fmt",
        "hotkey_line_undo_fmt", "hotkey_line_redo_fmt",
    };
    for (const char* key : hotkeyFormatKeys) {
        for (Language lang : {Language::EnUS, Language::ZhCN}) {
            SetLanguagePreference(lang);
            const std::string fmt = KeyText(key);
            Check(fmt.find("%s") != std::string::npos, std::string("hotkey line has %s placeholder: ") + key);
            const std::string rendered = Format(fmt.c_str(), "Ctrl+Z");
            Check(rendered.find("Ctrl+Z") != std::string::npos,
                  std::string("hotkey line renders dynamic key name: ") + key);
            Check(rendered.find("%s") == std::string::npos,
                  std::string("hotkey line leaves no raw placeholder: ") + key);
        }
    }

    for (Language lang : {Language::EnUS, Language::ZhCN}) {
        SetLanguagePreference(lang);
        std::string undoLine = Format(KeyText("hotkey_line_undo_fmt").c_str(), "Ctrl+Z");
        std::string redoLine = Format(KeyText("hotkey_line_redo_fmt").c_str(), "Ctrl+Y");
        std::string splitMergeLine = Format(KeyText("hotkey_line_squad_split_merge_fmt").c_str(), "Ctrl+G");
        Check(undoLine.find("Ctrl+Z") != std::string::npos, "undo hotkey line includes Ctrl+Z");
        Check(redoLine.find("Ctrl+Y") != std::string::npos, "redo hotkey line includes Ctrl+Y");
        Check(splitMergeLine.find("Ctrl+G") != std::string::npos,
              "split/merge hotkey line includes Ctrl+G");
        Check(splitMergeLine.find("%s") == std::string::npos && splitMergeLine.find("Shift") == std::string::npos,
              "split/merge hotkey line leaves no raw placeholder or legacy Shift modifier");
        std::string history = Format(KeyText("plan_history_status_fmt").c_str(), 3, 2);
        Check(history.find('3') != std::string::npos && history.find('2') != std::string::npos,
              "history status renders undo and redo counts");
    }

    SetLanguagePreference(Language::Auto);
}

bool HasSingleStringPlaceholder(const std::string& s) {
    const size_t first = s.find("%s");
    return first != std::string::npos && s.find("%s", first + 2) == std::string::npos;
}

bool HasAnyPercent(const std::string& s) {
    return s.find('%') != std::string::npos;
}

void TestV126HotkeyRebindStrings() {
    using namespace tps::i18n;
    SetGameChineseDetected(false);

    struct ExpectedEntry {
        const char* key;
        const char* en;
        const char* zh;
        bool hasStringPlaceholder;
    };
    const ExpectedEntry expected[] = {
        {"settings_split_merge_hotkey", "Split / Merge Sync Point Hotkey", "分兵 / 汇合同步点快捷键", false},
        {"settings_btn_rebind_hotkey_fmt", "Rebind (%s)", "修改快捷键（%s）", true},
        {"settings_btn_rebind_listening", "Press new key combo... (Esc to cancel)", "请按下新快捷键组合…（Esc 取消）", false},
        {"settings_btn_reset_hotkey", "Reset (Ctrl+G)", "恢复默认 (Ctrl+G)", false},
        {"settings_split_merge_rebind_hint", "Click Rebind and press any key (with optional Ctrl / Shift / Alt). Saved automatically.", "点击“修改快捷键”后直接按下任意按键（可组合 Ctrl / Shift / Alt），立即生效并自动保存。", false},
        {"settings_split_merge_ctrl_m_warn", "Warning: Ctrl+M conflicts with vanilla DevMode Quick Restart Mission.", "提醒：Ctrl+M 与原版开发者模式「快速重开任务」冲突，建议改用其他按键。", false},
        {"toast_hotkey_rebound_fmt", "Split/Merge hotkey updated: %s", "分兵/汇合快捷键已更新：%s", true},
        {"toast_hotkey_rebind_canceled", "Hotkey rebind canceled.", "已取消快捷键修改。", false},
        {"toast_hotkey_reset_default", "Split/Merge hotkey reset to Ctrl+G.", "分兵/汇合快捷键已恢复默认 Ctrl+G。", false},
    };

    for (const auto& e : expected) {
        SetLanguagePreference(Language::EnUS);
        const std::string en = KeyText(e.key);
        Check(en == e.en, std::string("v1.2.6 EnUS exact text: ") + e.key);
        Check(IsValidUtf8(en), std::string("v1.2.6 EnUS valid UTF-8: ") + e.key);
        Check(HasSingleStringPlaceholder(en) == e.hasStringPlaceholder,
              std::string("v1.2.6 EnUS placeholder invariant: ") + e.key);
        if (!e.hasStringPlaceholder) {
            Check(!HasAnyPercent(en), std::string("v1.2.6 EnUS non-format key has no stray percent: ") + e.key);
        }

        SetLanguagePreference(Language::ZhCN);
        const std::string zh = KeyText(e.key);
        Check(zh == e.zh, std::string("v1.2.6 ZhCN exact text: ") + e.key);
        Check(IsValidUtf8(zh), std::string("v1.2.6 ZhCN valid UTF-8: ") + e.key);
        Check(HasCjk(zh), std::string("v1.2.6 ZhCN contains CJK: ") + e.key);
        Check(zh != en, std::string("v1.2.6 ZhCN differs from EnUS: ") + e.key);
        Check(HasSingleStringPlaceholder(zh) == e.hasStringPlaceholder,
              std::string("v1.2.6 ZhCN placeholder invariant: ") + e.key);
        if (!e.hasStringPlaceholder) {
            Check(!HasAnyPercent(zh), std::string("v1.2.6 ZhCN non-format key has no stray percent: ") + e.key);
        }
    }

    // Format keys must interpolate rebound combos cleanly without leaving raw placeholders.
    struct FormattedExpectation {
        const char* key;
        const char* en;
        const char* zh;
    };
    const FormattedExpectation formatted[] = {
        {"settings_btn_rebind_hotkey_fmt", "Rebind (Ctrl+H)", "修改快捷键（Ctrl+H）"},
        {"toast_hotkey_rebound_fmt", "Split/Merge hotkey updated: Ctrl+H", "分兵/汇合快捷键已更新：Ctrl+H"},
    };
    for (const auto& f : formatted) {
        for (Language lang : {Language::EnUS, Language::ZhCN}) {
            SetLanguagePreference(lang);
            const std::string fmt = KeyText(f.key);
            const std::string rendered = Format(fmt.c_str(), "Ctrl+H");
            const std::string expectedRendered = lang == Language::EnUS ? f.en : f.zh;
            Check(rendered == expectedRendered, std::string("v1.2.6 formats Ctrl+H cleanly: ") + f.key);
            Check(rendered.find("Ctrl+H") != std::string::npos,
                  std::string("v1.2.6 rendered combo contains Ctrl+H: ") + f.key);
            Check(rendered.find("%s") == std::string::npos,
                  std::string("v1.2.6 rendered combo leaves no raw placeholder: ") + f.key);
            Check(IsValidUtf8(rendered), std::string("v1.2.6 rendered combo valid UTF-8: ") + f.key);
        }
    }

    // Reset and conflict guidance stay explicit in both languages.
    for (Language lang : {Language::EnUS, Language::ZhCN}) {
        SetLanguagePreference(lang);
        Check(KeyText("settings_btn_reset_hotkey").find("Ctrl+G") != std::string::npos,
              "v1.2.6 reset button advertises Ctrl+G default");
        Check(KeyText("toast_hotkey_reset_default").find("Ctrl+G") != std::string::npos,
              "v1.2.6 reset toast reports Ctrl+G default");
        Check(KeyText("settings_split_merge_ctrl_m_warn").find("Ctrl+M") != std::string::npos,
              "v1.2.6 Ctrl+M conflict warning names the conflicting shortcut");
    }
    SetLanguagePreference(Language::EnUS);
    Check(KeyText("settings_split_merge_ctrl_m_warn").find("Quick Restart") != std::string::npos,
          "v1.2.6 EnUS Ctrl+M warning names Quick Restart");
    SetLanguagePreference(Language::ZhCN);
    Check(KeyText("settings_split_merge_ctrl_m_warn").find("快速重开任务") != std::string::npos,
          "v1.2.6 ZhCN Ctrl+M warning names Quick Restart");

    SetGameChineseDetected(false);
    SetLanguagePreference(Language::Auto);
}

} // namespace

int main() {
    TestCompleteness();
    TestOverlayWiringStrings();
    TestAutoLanguageAndSwitching();
    TestActionTypeLabels();
    TestFormationAndSyncLabels();
    TestV11UiAndHotkeyStrings();
    TestV126HotkeyRebindStrings();

    std::printf("[test_i18n] %d checks executed, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
