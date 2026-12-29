#include "core/i18n.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace tps::i18n {
namespace {

Language g_pref = Language::Auto;
bool g_chineseDetected = false;

struct Entry {
    const char* key;
    const char* en;
    const char* zh;
};

// Single source of truth for every user-facing string in the mod.
const Entry kEntries[] = {
    // ---- General / shared ----
    {"label_trooper_id_fmt", "Trooper #%u", "队员 #%u"},
    {"label_squad_id_fmt", "Squad #%u", "小队 #%u"},
    {"common_none", "None", "无"},
    {"common_wp_fmt", "WP #%d / %d", "节点 #%d / %d"},
    {"common_no_waypoints", "No waypoints on this trooper's path.", "该队员的路径上暂无节点。"},
    {"list_separator", ", ", "、"},
    {"tooltip_line_fmt", "%s: %s", "%s：%s"},
    {"tooltip_header_fmt", "%s:", "%s："},
    {"tooltip_item_fmt", "  %d. %s", "  %d. %s"},
    {"distance_value_fmt", "%.1f m", "%.1f 米"},
    {"eta_value_fmt", "~%.1fs", "约 %.1f 秒"},

    // ---- Main panel / tabs ----
    {"panel_title", "Tactical Planning Suite", "战术规划增强套件"},
    {"tab_plan", "Plan Staging", "规划暂存"},
    {"tab_multi_action", "Multi-Action Queue", "单点多操作"},
    {"tab_squad", "Squad & Formation", "组队行动"},
    {"tab_sync", "Sync Points", "自定义同步点"},
    {"tab_speed", "Speed & Settings", "倍速与设置"},

    // ---- Toast notifications ----
    {"toast_plan_saved", "Plan saved.", "规划已保存。"},
    {"toast_plan_loaded", "Plan loaded.", "规划已读取。"},
    {"toast_trooper_plan_loaded", "Trooper path loaded.", "已读取所选队员路径。"},
    {"toast_plan_save_failed", "Failed to save plan.", "保存规划失败。"},
    {"toast_plan_load_failed", "Failed to load plan.", "读取规划失败。"},
    {"toast_slot_deleted", "Saved slot deleted.", "已删除栏位存档。"},
    {"toast_slot_delete_failed", "Failed to delete saved slot.", "删除栏位存档失败。"},
    {"toast_no_trooper_selected", "No trooper selected.", "未选择队员。"},
    {"toast_named_slot_saved", "Named slot saved.", "命名槽位已保存。"},
    {"toast_named_slot_empty", "Enter a name for the named slot first.", "请先输入命名槽位的名称。"},
    {"toast_action_queued", "Action added to queue.", "动作已加入队列。"},
    {"toast_action_queue_failed", "Failed to add action.", "添加动作失败。"},
    {"toast_action_order_updated", "Action queue updated.", "动作队列已更新。"},
    {"toast_action_update_failed", "Failed to update action queue.", "更新动作队列失败。"},
    {"toast_queue_cleared", "Action queue cleared.", "动作队列已清空。"},
    {"toast_squad_created", "Squad created.", "已创建小队。"},
    {"toast_squad_create_failed", "Failed to create squad.", "创建小队失败。"},
    {"toast_squad_deleted", "Squad deleted.", "已删除小队。"},
    {"toast_squad_delete_failed", "Failed to delete squad.", "删除小队失败。"},
    {"toast_squad_member_updated", "Squad members updated.", "已更新小队成员。"},
    {"toast_squad_member_update_failed", "Failed to update squad members.", "更新小队成员失败。"},
    {"toast_squad_select_first", "Create or select a squad first.", "请先创建或选择一个小队。"},
    {"toast_squad_formation_updated", "Formation updated.", "已更新队形。"},
    {"toast_squad_formation_failed", "Failed to update formation.", "更新队形失败。"},
    {"toast_formation_generated", "Formation paths generated and submitted.", "已生成并提交队形路径。"},
    {"toast_formation_generate_failed", "Failed to generate formation paths.", "生成队形路径失败。"},
    {"toast_split_marked", "Split point marked.", "已标记分兵点。"},
    {"toast_merge_marked", "Merge point marked.", "已标记汇合点。"},
    {"toast_split_failed", "Failed to mark split point.", "标记分兵点失败。"},
    {"toast_merge_failed", "Failed to mark merge point.", "标记汇合点失败。"},
    {"toast_merge_barrier_created", "Merge point marked; auto-sync barrier created.", "已标记汇合点并创建自动同步屏障。"},
    {"toast_merge_barrier_failed", "Failed to create the merge sync barrier.", "创建汇合同步屏障失败。"},
    {"toast_singleop_assigned", "Single-operator assignment saved.", "已保存单人交互分配。"},
    {"toast_singleop_applied", "Single-operator assignment applied; action queued for execution.", "已应用单人交互分配，动作已加入执行队列。"},
    {"toast_singleop_failed", "Failed to assign single operator.", "分配单人交互队员失败。"},
    {"toast_sync_created", "Sync rule created.", "已创建同步规则。"},
    {"toast_sync_create_failed", "Failed to create sync rule.", "创建同步规则失败。"},
    {"toast_sync_deleted", "Sync rule deleted.", "已删除同步规则。"},
    {"toast_sync_delete_failed", "Failed to delete sync rule.", "删除同步规则失败。"},
    {"toast_sync_incomplete", "Select valid troopers and waypoints first.", "请先选择有效的队员与路径节点。"},
    {"toast_sync_self_deadlock", "Invalid sync rule: a trooper cannot wait for itself at the same or an earlier waypoint.", "同步规则无效：同一队员不能在同节点或更早节点等待自己。"},
    {"toast_settings_saved", "Settings saved.", "设置已保存。"},
    {"toast_settings_save_failed", "Failed to save settings.", "保存设置失败。"},
    {"toast_undo_done", "Undid the last change.", "已撤销上一步操作。"},
    {"toast_redo_done", "Redid the last change.", "已重做上一步操作。"},
    {"toast_undo_unavailable", "Nothing to undo.", "没有可撤销的操作。"},
    {"toast_redo_unavailable", "Nothing to redo.", "没有可重做的操作。"},

    // ---- Plan staging ----
    {"plan_quick_slots", "Quick Slots", "快捷栏位"},
    {"plan_slot_display_fmt", "Slot %d", "栏位 %d"},
    {"plan_target_slot_fmt", "Target Slot: %s", "目标栏位：%s"},
    {"plan_btn_save", "Save Current Plan", "保存当前规划"},
    {"plan_btn_load_full", "Load Full Plan", "读取完整规划"},
    {"plan_btn_load_selected", "Load Selected Trooper Only", "仅读取所选队员"},
    {"plan_btn_delete", "Delete Slot", "删除栏位"},
    {"plan_named_slot_label", "Named Slot:", "命名槽位："},
    {"plan_named_slot_hint", "Enter a slot name", "输入槽位名称"},
    {"plan_btn_save_named", "Save Named Slot", "保存命名槽位"},
    {"plan_selected_trooper_fmt", "Selected Trooper: %s", "所选队员：%s"},
    {"plan_saved_slots", "Saved Slots (click to select)", "已保存栏位（点击选择）"},
    {"plan_no_saved_slots", "No saved plans for this map yet.", "当前地图暂无已保存的规划。"},
    {"plan_slot_summary_fmt", "%s  |  Troopers: %d  Actions: %d  Sync: %d  Squads: %d", "%s  |  队员: %d  动作: %d  同步: %d  小队: %d"},
    {"btn_undo", "Undo", "撤销"},
    {"btn_redo", "Redo", "重做"},
    {"plan_history_status_fmt", "History: %d undo / %d redo available", "历史记录：可撤销 %d 步 / 可重做 %d 步"},

    // ---- Multi-action queue ----
    {"ma_no_troopers", "No controllable troopers available.", "当前没有可控制的队员。"},
    {"ma_fusion_hint", "Tip: Placing another action on an occupied waypoint automatically creates a real native action on the next micro-offset waypoint (preserving native throwable radius rings, Restart Mission memory, and Co-op sync). Zoom in closer with the scroll wheel to easily select adjacent icons.", "提示：对已有操作的节点再次放置操作时，会自动在路径上紧邻的下一微偏移节点创建真实原生动作（自带原生投掷范围圈与弹道预览、支持重新开始任务记忆与联机同步）；可用滚轮进一步放大画面以便轻松点选相邻图标。"},
    {"ma_section_native_list", "Native Path Actions on This Trooper", "该队员路径上的原生顺序动作"},
    {"ma_native_list_empty", "No native actions placed on this trooper's path yet.", "该队员的路径上尚未放置任何原生动作。"},
    {"ma_native_item_fmt", "WP #%d: %s", "节点 #%d：%s"},
    {"cluster_tip_edit_fmt", "#%d %s  (Click: Edit/Reorder | X: Delete)", "#%d %s（左键修改/排序 · 右上×删除）"},
    {"cluster_tip_add", "+ Add next sequential action", "+ 在此节点后追加新顺序动作"},
    {"cluster_popup_edit_fmt", "Edit #%d/%d: %s (WP #%d)", "编辑 #%d/%d：%s（节点 #%d）"},
    {"cluster_popup_add_fmt", "Add Sequential Action (after WP #%d)", "追加顺序动作（节点 #%d 后）"},
    {"cluster_btn_move_earlier", "< Earlier", "< 前移"},
    {"cluster_btn_move_later", "Later >", "后移 >"},
    {"cluster_btn_close", "Close", "关闭"},
    {"cluster_section_throwables", "Throwables / Launchers (native blast ring):", "投掷物 / 发射器（原生影响范围圈）："},
    {"cluster_section_modify_to", "Modify in-place to:", "就地修改为此动作："},
    {"cluster_section_add_action", "Choose action to append:", "选择要追加的动作："},
    {"toast_action_modified", "Action modified in-place.", "已就地修改该动作。"},
    {"toast_action_reordered", "Action order swapped.", "已调整动作顺序。"},
    {"ma_section_trooper", "Trooper", "选择队员"},
    {"ma_section_waypoint", "Waypoint", "路径节点"},
    {"ma_section_add_action", "Add Action", "添加动作"},
    {"ma_no_actions_available", "No actions available in this game build.", "当前游戏版本没有可用动作。"},
    {"ma_btn_add_action", "Add to Queue", "加入队列"},
    {"ma_section_queue", "Queued Actions at This Waypoint", "该节点的动作队列"},
    {"ma_queue_empty", "No queued actions at this waypoint.", "该节点暂无排队的动作。"},
    {"ma_queue_item_fmt", "%d. %s", "%d. %s"},
    {"ma_btn_move_up", "Up", "上移"},
    {"ma_btn_move_down", "Down", "下移"},
    {"ma_btn_remove", "Remove", "移除"},
    {"ma_btn_clear_queue", "Clear Queue", "清空队列"},

    // ---- Squad & formation ----
    {"squad_hint_ctrl_click", "Tip: Hold %s + Left Click a trooper on the map to toggle membership in the active squad.", "提示：在地图上按住 %s + 左键点击干员，可切换其是否属于当前小队。"},
    {"squad_section_list", "Squads", "小队列表"},
    {"squad_none", "No squads yet. Create one to get started.", "暂无小队，请先创建一个小队。"},
    {"squad_line_fmt", "%s  |  %d members  |  %s", "%s  |  %d 名队员  |  %s"},
    {"squad_default_name_fmt", "Squad %d", "小队 %d"},
    {"squad_btn_create", "Create Squad", "创建小队"},
    {"squad_btn_delete", "Delete Active Squad", "删除当前小队"},
    {"squad_active_fmt", "Active Squad: %s", "当前小队：%s"},
    {"squad_no_active", "No active squad.", "当前没有选中的小队。"},
    {"squad_section_members", "Members (click to toggle in active squad)", "成员（点击切换是否加入当前小队）"},
    {"squad_member_selected_fmt", "[+] %s", "[+] %s"},
    {"squad_member_unselected_fmt", "[ ] %s", "[ ] %s"},
    {"squad_member_leader_suffix", " (Leader)", "（队长）"},
    {"squad_select_first_hint", "Create or select a squad first.", "请先创建或选择一个小队。"},
    {"squad_section_formation", "Formation", "队形"},
    {"squad_spacing_label", "Spacing", "间距"},
    {"squad_spacing_value_fmt", "%.2f m", "%.2f 米"},
    {"squad_btn_generate", "Regenerate Paths", "重新生成路径"},
    {"squad_no_leader_path", "The squad leader has no waypoints.", "队长尚无路径节点。"},
    {"squad_section_splits", "Split / Merge Points", "分兵 / 汇合点"},
    {"squad_leader_wp_fmt", "Leader Waypoint: #%d / %d", "队长节点：#%d / %d"},
    {"squad_btn_mark_split", "Mark Split Point", "标记分兵点"},
    {"squad_btn_mark_merge", "Mark Merge Point", "标记汇合点"},
    {"squad_auto_sync_merge", "Auto sync at merge", "汇合时自动同步"},
    {"squad_splits_header", "Recorded segments:", "已记录分兵段："},
    {"squad_split_none", "No split segments.", "暂无分兵段。"},
    {"squad_split_line_fmt", "Split WP #%d -> Merge WP #%d", "分兵节点 #%d -> 汇合节点 #%d"},
    {"squad_split_line_open_fmt", "Split WP #%d -> Merge pending", "分兵节点 #%d -> 等待汇合"},
    {"squad_section_singleop", "Single-Operator Interaction", "单人交互分配"},
    {"squad_singleop_action", "Interaction Action", "交互动作"},
    {"squad_singleop_auto", "Auto-select best operator", "自动选择最佳队员"},
    {"squad_singleop_choose_operator", "Select operator:", "选择执行队员："},
    {"squad_singleop_auto_hint", "The best suited squad member will be chosen automatically.", "将自动选择最合适的队员执行。"},
    {"squad_singleop_btn_apply", "Apply Single-Op Assignment", "应用单人交互分配"},
    {"squad_singleop_current", "Current assignments:", "当前分配："},
    {"squad_singleop_none", "No single-operator assignments.", "暂无单人交互分配。"},
    {"squad_singleop_line_fmt", "WP #%d: %s -> %s (%s)", "节点 #%d：%s -> %s（%s）"},
    {"squad_singleop_mode_auto", "Auto", "自动"},
    {"squad_singleop_mode_manual", "Manual", "手动"},

    // ---- Sync points ----
    {"sync_section_create", "Create Sync Rule", "创建同步规则"},
    {"sync_waiter", "Waiter (waits at node)", "等待者（在该节点等待）"},
    {"sync_trigger", "Trigger (passes node)", "触发者（到达该节点后放行）"},
    {"sync_barrier_participants", "Barrier participants (select trooper and waypoint)", "屏障参与者（选择队员与节点）"},
    {"sync_barrier_none", "No participants selected yet.", "尚未选择参与者。"},
    {"sync_select_trooper", "Select trooper", "选择队员"},
    {"sync_btn_create_wait", "Create Wait-for-Target Rule", "创建等待目标规则"},
    {"sync_btn_create_barrier", "Create All-Reach Barrier Rule", "创建全员到位规则"},
    {"sync_delay_label", "Post-arrival delay", "到达后延迟"},
    {"sync_delay_fmt", "%.1f s", "%.1f 秒"},
    {"sync_section_rules", "Active Sync Rules", "当前同步规则"},
    {"sync_rules_none", "No custom sync rules yet.", "暂无自定义同步规则。"},
    {"sync_rule_title_fmt", "S%d  %s", "S%d  %s"},
    {"sync_rule_detail_fmt", "Mode: %s  |  Delay: %.1f s  |  Progress: %d / %d  |  %s", "模式: %s  |  延迟: %.1f 秒  |  进度: %d / %d  |  %s"},
    {"sync_status_released", "Released", "已放行"},
    {"sync_status_waiting", "Waiting", "等待中"},
    {"sync_btn_delete", "Delete", "删除"},
    {"sync_merge_barrier_label_fmt", "Merge Barrier (WP #%d)", "汇合屏障（节点 #%d）"},

    // ---- Speed & settings ----
    {"speed_current_fmt", "Current Speed: %s", "当前倍速：%s"},
    {"speed_presets", "Speed Presets", "倍速预设"},
    {"speed_perm_denied", "You cannot change speed in this co-op session.", "当前联机会话中你无权修改倍速。"},
    {"speed_replay_native_notice", "Replay mode plays at 1.0x original speed (mod speed applies to gameplay only).", "回放模式始终按原速播放（倍速仅对正常游玩过程生效）。"},
    {"hud_coop_badge_fmt", "Co-op %d", "联机 %d"},
    {"settings_language", "Language", "语言"},
    {"lang_auto", "Auto", "自动"},
    {"lang_zh_cn", "简体中文", "简体中文"},
    {"lang_en_us", "English", "English"},
    {"lang_active_fmt", "Active Language: %s", "当前生效语言：%s"},
    {"settings_features", "Features", "功能开关"},
    {"set_toggle_plan_staging", "Plan Staging & Recall", "规划暂存与读取"},
    {"set_toggle_multi_action", "Multi-Action Queue", "单点多操作队列"},
    {"set_toggle_squad_formation", "Squad & Formation", "组队与队形"},
    {"set_toggle_sync_points", "Custom Sync Points", "自定义同步点"},
    {"set_toggle_speed_control", "Speed Multiplier", "游戏倍速"},
    {"set_toggle_path_hover", "Path Hover Tooltip", "路线悬停状态预览"},
    {"set_toggle_extended_zoom", "Extended Camera Max Zoom-In", "扩展相机最大放大上限"},
    {"settings_max_zoom_factor", "Max Zoom-In Factor", "最大放大倍数"},
    {"settings_extended_zoom_hint", "Allows zooming in closer with the scroll wheel (default 3.0x) with safe near-plane adjustment so adjacent sequential action icons are easy to select.", "允许滚轮放大至更近距离（默认 3.0 倍），并自动安全下调近裁剪面防止穿模，方便精准点选相邻的顺序动作图标。"},
    {"settings_ui", "Interface", "界面显示"},
    {"set_toggle_hud_bar", "Show HUD Speed Bar", "显示倍速悬浮条"},
    {"set_toggle_overlay_badges", "Show Tactical Overlay Badges", "显示战术叠加标记"},
    {"settings_panel_opacity", "Panel Background Opacity", "面板背景透明度"},
    {"settings_panel_opacity_short", "Opacity", "透明度"},
    {"settings_resize_hint", "Drag the window edges to resize freely (minimum 460 x 400).", "拖拽窗口边缘可自由调整窗口大小（最小 460 × 400）。"},
    {"settings_hotkeys", "Hotkeys", "快捷键一览"},
    {"settings_squad_modifier", "Squad Hotkey Modifier", "组队快捷键修饰键"},
    {"settings_squad_modifier_hint", "Default: Alt. Changes take effect immediately; click Save Settings to keep them.", "默认 Alt，修改后立即生效；点击“保存设置”即可持久化。"},
    {"settings_split_merge_hotkey", "Split / Merge Sync Point Hotkey", "分兵 / 汇合同步点快捷键"},
    {"settings_btn_rebind_hotkey_fmt", "Rebind (%s)", "修改快捷键（%s）"},
    {"settings_btn_rebind_listening", "Press new key combo... (Esc to cancel)", "请按下新快捷键组合…（Esc 取消）"},
    {"settings_btn_reset_hotkey", "Reset (Ctrl+G)", "恢复默认 (Ctrl+G)"},
    {"settings_split_merge_rebind_hint", "Click Rebind and press any key (with optional Ctrl / Shift / Alt). Saved automatically.", "点击“修改快捷键”后直接按下任意按键（可组合 Ctrl / Shift / Alt），立即生效并自动保存。"},
    {"settings_split_merge_ctrl_m_warn", "Warning: Ctrl+M conflicts with vanilla DevMode Quick Restart Mission.", "提醒：Ctrl+M 与原版开发者模式「快速重开任务」冲突，建议改用其他按键。"},
    {"toast_hotkey_rebound_fmt", "Split/Merge hotkey updated: %s", "分兵/汇合快捷键已更新：%s"},
    {"toast_hotkey_rebind_canceled", "Hotkey rebind canceled.", "已取消快捷键修改。"},
    {"toast_hotkey_reset_default", "Split/Merge hotkey reset to Ctrl+G.", "分兵/汇合快捷键已恢复默认 Ctrl+G。"},
    {"hotkey_mod_alt", "Alt", "Alt"},
    {"hotkey_mod_ctrl", "Ctrl", "Ctrl"},
    {"hotkey_mod_shift", "Shift", "Shift"},
    {"hotkey_line_toggle_panel_fmt", "Toggle Panel: %s", "开关战术面板：%s"},
    {"hotkey_line_speed_up_fmt", "Speed Up: %s", "加快倍速：%s"},
    {"hotkey_line_speed_down_fmt", "Speed Down: %s", "降低倍速：%s"},
    {"hotkey_line_speed_toggle_fmt", "Toggle Normal / Custom Speed: %s", "切换常规 / 自定义倍速：%s"},
    {"hotkey_line_quick_save_fmt", "Quick Save Plan: %s", "快速保存规划：%s"},
    {"hotkey_line_quick_load_fmt", "Quick Load Plan: %s", "快速读取规划：%s"},
    {"hotkey_line_squad_split_merge_fmt", "Mark Split / Merge Point: %s", "标记分兵 / 汇合点：%s"},
    {"hotkey_line_squad_toggle_fmt", "Toggle Squad Member: %s + Left Click", "切换小队成员：%s + 左键点击"},
    {"hotkey_line_undo_fmt", "Undo: %s", "撤销：%s"},
    {"hotkey_line_redo_fmt", "Redo: %s", "重做：%s"},
    {"settings_coop", "Co-op Status", "联机状态"},
    {"coop_mode_single", "Single-player", "单人游戏"},
    {"coop_mode_coop", "Co-op session", "联机对战"},
    {"coop_role_host", "Host", "房主"},
    {"coop_role_client", "Client", "客户端"},
    {"coop_status_fmt", "Mode: %s  |  Role: %s", "模式: %s  |  身份: %s"},
    {"coop_modded_peers_fmt", "Modded peers: %d", "已安装模组的同伴: %d"},
    {"coop_peer_warning", "No modded peers detected yet; extended sync features may be unavailable.", "尚未检测到已安装模组的同伴，扩展同步功能可能不可用。"},
    {"settings_btn_save", "Save Settings", "保存设置"},

    // ---- Path hover tooltip ----
    {"tooltip_squad_word", "Squad", "小队"},
    {"tooltip_squad_tag_fmt", "%s [%s: %s]", "%s［%s：%s］"},
    {"tooltip_label_stance", "Stance", "姿态"},
    {"stance_crouched", "Crouched", "蹲伏"},
    {"stance_standing", "Standing", "站立"},
    {"tooltip_label_concealment", "Concealment", "隐蔽状态"},
    {"conceal_hidden", "Hidden / Concealed", "隐蔽 / 未被发现"},
    {"conceal_spotted", "Spotted", "已被发现"},
    {"conceal_exposed", "Exposed", "暴露"},
    {"tooltip_label_movement", "Movement", "移动方式"},
    {"move_sprinting", "Sprinting", "冲刺"},
    {"move_walking", "Walking", "步行"},
    {"movement_speed_sync_suffix", " + Speed Sync", " + 速度同步"},
    {"tooltip_label_roe", "ROE", "交战规则"},
    {"roe_silent", "Silent", "静默行动"},
    {"roe_always_wait", "Always Wait", "始终等待"},
    {"roe_standard", "Standard", "常规"},
    {"tooltip_label_look_mode", "Look Mode", "观察模式"},
    {"look_mode_free", "Free", "自由观察"},
    {"look_mode_dir", "Direction", "面向方向"},
    {"look_mode_locked_dir", "Locked Direction", "锁定方向"},
    {"look_mode_point", "Look at Point", "注视目标点"},
    {"look_mode_unknown", "Unknown", "未知"},
    {"tooltip_label_gocode", "Pending GoCode", "待命 GoCode"},
    {"gocode_none", "None", "无"},
    {"gocode_a", "A", "A"},
    {"gocode_b", "B", "B"},
    {"gocode_c", "C", "C"},
    {"gocode_d", "D", "D"},
    {"gocode_wait_for_clear", "Wait for Clear", "等待清场"},
    {"gocode_wait_in_place", "Wait in Place", "原地等待"},
    {"gocode_unknown_fmt", "Unknown (%d)", "未知（%d）"},
    {"tooltip_label_queued_actions", "Queued Actions", "排队动作"},
    {"tooltip_label_sync_points", "Sync Points", "同步点"},
    {"tooltip_label_distance", "Distance", "距离"},
    {"tooltip_label_eta", "Estimated ETA", "预计耗时"},

    // ---- v1.1.2 Throw/Aim Target Picker & Map Red-X Delete ----
    {"pick_target_banner", "Left-click map to set throw/aim target (Right-click / Esc to cancel)", "左键点击地图选择投掷/瞄准落点（右键 / Esc 取消）"},
    {"toast_throw_target_set", "Throw/aim target set and queued.", "已设定投掷/瞄准落点并加入队列。"},
    {"toast_throw_target_updated", "Throw/aim target updated.", "已更新投掷/瞄准落点。"},
    {"toast_throw_target_cancelled", "Target selection cancelled.", "已取消落点选择。"},
    {"toast_action_removed", "Action removed from queue.", "已从行为队列移除该动作。"},
    {"ma_btn_pick_target", "Pick Target", "选落点"},
    {"ma_tip_remove_item", "Click to remove action", "点击删除该行为"},
    {"ma_tip_reaim_item", "Click icon to re-aim target", "点击图标重选投掷落点"},

    // ---- Per-waypoint action labels (game eActionType ordinals) ----
    {"action_ignore", "None", "无"},
    {"action_reload_weapon", "Reload", "换弹"},
    {"action_switch_weapon", "Switch Weapon", "切换武器"},
    {"action_hide", "Hide", "隐蔽"},
    {"action_look_at_dir", "Look At Direction", "面向方向"},
    {"action_look_at_dir_locked", "Locked Look Direction", "锁定朝向"},
    {"action_look_at_point", "Look At Point", "注视目标点"},
    {"action_wait_for_gocode", "Wait for GoCode", "等待 GoCode"},
    {"action_sprint_toggle", "Sprint", "冲刺"},
    {"action_crouch_toggle", "Crouch", "蹲伏"},
    {"action_go_silent_toggle", "Silent", "静默行动"},
    {"action_always_wait_toggle", "Always Wait", "始终等待"},
    {"action_speed_sync_toggle", "Speed Sync", "速度同步"},
    {"action_jump_over_obstacle", "Vault Obstacle", "翻越障碍"},
    {"action_jump_through_window", "Jump Through Window", "翻越窗户"},
    {"action_grenade_launcher", "Grenade Launcher", "榴弹发射器"},
    {"action_rocket_launcher", "Rocket Launcher", "火箭筒"},
    {"action_suppress", "Suppress", "压制射击"},
    {"action_wait_for_sync", "Wait for Sync", "等待同步"},
    {"action_cancel_current_action", "Cancel Current Action", "取消当前动作"},
    {"action_door_kick", "Kick Door", "踹门"},
    {"action_door_open", "Open Door", "开门"},
    {"action_door_close", "Close Door", "关门"},
    {"action_throw_grenade", "Throw Grenade", "投掷手雷"},
    {"action_plant_explosives", "Plant Explosives", "安放炸药"},
    {"action_waiting_for_detonation", "Waiting for Detonation", "等待引爆"},
    {"action_spy_camera", "Spy Camera", "使用窥视镜"},
    {"action_crowbar", "Crowbar", "撬棍"},
    {"action_feet_of_steel", "Feet of Steel", "铁脚破门"},
    {"action_dynamic_hammer", "Dynamic Hammer", "破门锤"},
    {"action_pick_lock", "Pick Lock", "撬锁"},
    {"action_pick_lock_machine", "Lockpick Machine", "电动撬锁器"},
    {"action_window_clear", "Clear Window", "清理窗户"},
    {"action_timebomb_defuse", "Defuse Bomb", "拆弹"},
    {"action_breacher_shotgun", "Breaching Shotgun", "破门霰弹枪"},
    {"action_bolt_cutter", "Bolt Cutter", "断线钳"},
    {"action_retrieve_evidence", "Retrieve Evidence", "收集证据"},
    {"action_tec_torch", "Thermal Torch", "热切割枪"},
    {"action_sabotage", "Sabotage", "破坏"},
    {"action_interact", "Interact", "交互"},
    {"action_mount_weapon", "Mount Weapon", "架设武器"},
    {"action_arrest", "Arrest", "逮捕"},
    {"action_follow", "Follow", "跟随"},
    {"action_stop_follow", "Stop Following", "停止跟随"},
    {"action_secure_hostage", "Secure Hostage", "控制人质"},
    {"action_evacuate_hostage", "Evacuate Hostage", "疏散人质"},
    {"action_persuade_to_reveal", "Persuade to Reveal", "劝说招供"},
    {"action_scatter_civilians", "Scatter Civilians", "驱散平民"},
    {"action_ai_stop_follow", "AI Stop Follow", "AI 停止跟随"},
    {"action_ai_evacuate", "AI Evacuate", "AI 疏散"},
    {"action_invalid", "Invalid Action", "无效动作"},
    {"action_unknown", "Unknown Action", "未知动作"},

    // ---- Formation labels ----
    {"formation_column", "Column", "单路纵队"},
    {"formation_double_column", "Double Column", "双路纵队"},
    {"formation_line", "Line", "一字横队"},
    {"formation_wedge", "Wedge", "楔形队"},
    {"formation_staggered", "Staggered", "交错队形"},
    {"formation_unknown", "Unknown Formation", "未知队形"},

    // ---- Sync mode labels ----
    {"sync_mode_wait_for_target", "Wait for Target", "等待目标"},
    {"sync_mode_all_reach_barrier", "All-Reach Barrier", "全员到位屏障"},
    {"sync_mode_unknown", "Unknown Sync Mode", "未知同步模式"},
};

constexpr size_t kEntryCount = sizeof(kEntries) / sizeof(kEntries[0]);

const Entry* FindEntry(const char* key) {
    if (!key) return nullptr;
    for (size_t i = 0; i < kEntryCount; ++i) {
        if (std::strcmp(kEntries[i].key, key) == 0) return &kEntries[i];
    }
    return nullptr;
}

bool IsValidUtf8(const char* text) {
    if (!text) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
    while (*p != 0) {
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

struct ActionLabelEntry {
    int32_t value;
    const char* key;
};

// Ordinal values of Door Kickers 2's eActionType; unknown/new values fall back gracefully.
const ActionLabelEntry kActionLabels[] = {
    {0, "action_ignore"},
    {1, "action_reload_weapon"},
    {2, "action_switch_weapon"},
    {3, "action_hide"},
    {4, "action_look_at_dir"},
    {5, "action_look_at_dir_locked"},
    {6, "action_look_at_point"},
    {7, "action_wait_for_gocode"},
    {8, "action_sprint_toggle"},
    {9, "action_crouch_toggle"},
    {10, "action_go_silent_toggle"},
    {11, "action_always_wait_toggle"},
    {12, "action_speed_sync_toggle"},
    {13, "action_jump_over_obstacle"},
    {14, "action_jump_through_window"},
    {15, "action_grenade_launcher"},
    {16, "action_rocket_launcher"},
    {17, "action_suppress"},
    {18, "action_wait_for_sync"},
    {19, "action_cancel_current_action"},
    {20, "action_door_kick"},
    {21, "action_door_open"},
    {22, "action_door_close"},
    {23, "action_throw_grenade"},
    {24, "action_plant_explosives"},
    {25, "action_waiting_for_detonation"},
    {26, "action_spy_camera"},
    {27, "action_crowbar"},
    {28, "action_feet_of_steel"},
    {29, "action_dynamic_hammer"},
    {30, "action_pick_lock"},
    {31, "action_pick_lock_machine"},
    {32, "action_window_clear"},
    {33, "action_timebomb_defuse"},
    {34, "action_breacher_shotgun"},
    {35, "action_bolt_cutter"},
    {36, "action_retrieve_evidence"},
    {37, "action_tec_torch"},
    {38, "action_sabotage"},
    {39, "action_interact"},
    {40, "action_mount_weapon"},
    {41, "action_arrest"},
    {42, "action_follow"},
    {43, "action_stop_follow"},
    {44, "action_secure_hostage"},
    {45, "action_evacuate_hostage"},
    {46, "action_persuade_to_reveal"},
    {47, "action_scatter_civilians"},
    {48, "action_ai_stop_follow"},
    {49, "action_ai_evacuate"},
    {50, "action_invalid"},
    {51, "action_invalid"},
};

} // namespace

void SetLanguagePreference(Language pref) {
    g_pref = pref;
}

Language GetLanguagePreference() {
    return g_pref;
}

void SetGameChineseDetected(bool detected) {
    g_chineseDetected = detected;
}

Language GetActiveLanguage() {
    if (g_pref == Language::Auto) return g_chineseDetected ? Language::ZhCN : Language::EnUS;
    return g_pref;
}

const char* Tr(const char* key) {
    if (!key) return "";
    const Entry* e = FindEntry(key);
    if (!e) return key;
    const char* text = (GetActiveLanguage() == Language::ZhCN) ? e->zh : e->en;
    if (text && *text) return text;
    if (e->en && *e->en) return e->en;
    return key;
}

const char* ActionTypeLabel(int32_t actionType) {
    for (const auto& a : kActionLabels) {
        if (a.value == actionType) return Tr(a.key);
    }
    return Tr("action_unknown");
}

const char* FormationLabel(FormationType f) {
    switch (f) {
        case FormationType::Column: return Tr("formation_column");
        case FormationType::DoubleColumn: return Tr("formation_double_column");
        case FormationType::Line: return Tr("formation_line");
        case FormationType::Wedge: return Tr("formation_wedge");
        case FormationType::Staggered: return Tr("formation_staggered");
        default: return Tr("formation_unknown");
    }
}

const char* SyncModeLabel(SyncPointMode m) {
    switch (m) {
        case SyncPointMode::WaitForTarget: return Tr("sync_mode_wait_for_target");
        case SyncPointMode::AllReachBarrier: return Tr("sync_mode_all_reach_barrier");
        default: return Tr("sync_mode_unknown");
    }
}

size_t KeyCount() {
    return kEntryCount;
}

bool VerifyCompleteness(std::string* outMissingKey) {
    std::string problem;
    if (kEntryCount == 0) {
        problem = "(empty dictionary)";
    }
    for (size_t i = 0; i < kEntryCount && problem.empty(); ++i) {
        const Entry& e = kEntries[i];
        if (!e.key || !*e.key) {
            problem = "(empty key at index " + std::to_string(i) + ")";
            break;
        }
        if (!e.en || !*e.en) {
            problem = std::string(e.key) + " (missing EnUS)";
            break;
        }
        if (!e.zh || !*e.zh) {
            problem = std::string(e.key) + " (missing ZhCN)";
            break;
        }
        if (!IsValidUtf8(e.key) || !IsValidUtf8(e.en) || !IsValidUtf8(e.zh)) {
            problem = std::string(e.key) + " (invalid UTF-8)";
            break;
        }
        for (size_t j = 0; j < i; ++j) {
            if (std::strcmp(kEntries[j].key, e.key) == 0) {
                problem = std::string(e.key) + " (duplicate key)";
                break;
            }
        }
    }
    if (outMissingKey) *outMissingKey = problem;
    return problem.empty();
}

} // namespace tps::i18n
