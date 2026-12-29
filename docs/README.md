# 战术规划增强套件 / Tactical Planning Suite (v1.2.6 Beta)

> **⚠️ 测试版声明**：本 Mod 目前为**测试版**，正在积极开发中，尚未经过充分测试，部分功能可能不稳定或暂时不可用，欢迎反馈问题与建议。

一款面向《破门而入2》（Door Kickers 2: Task Force North v1.16+）的原生战术规划与操作优化 Mod，基于 `dk2ml`（API v3）开发，全面支持联机同步与中英双语界面。

- Steam 创意工坊页面：https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066
- 开源源码地址（MIT 许可证）：https://github.com/liarchgh/door-kickers2-improve （[LICENSE](../LICENSE)）
- 架构与设计文档：[DESIGN.md](./DESIGN.md)
- 测试流程与零打扰 E2E 指南：[TESTING.md](./TESTING.md)
- 测试用例与验收清单：[TEST_CASES.md](./TEST_CASES.md)

## 核心功能

1. **规划路线暂存、读取与撤销/重做（`Ctrl+Z` / `Ctrl+Y`）**：按地图独立保存与读取完整战术规划（5 个快速槽位 + 自定义命名槽位），完整保留路线、原生动作、多顺序操作队列（含 `hasNativeFirst` 原生首项标记）、自定义同步点与编队信息，支持全队或单干员恢复；新增 50 步规划撤销/重做历史栈，支持回退手动拖线、编队生成/调参、多操作与同步点修改。
2. **单点多顺序操作（原生超紧凑微偏移 + 缩放等比节点自适应 + 场内交互条）**：在已有操作的路径节点再次放置新操作时，自动保留第 1 项并按最大放大倍数联动的超紧凑最小间隔（默认 3x 下约 `0.107m`，5x 下约 `0.065m`）自动加密插点生成 **100% 原生动作**；投掷物自带原版爆炸/致盲影响范围圈、弹道反弹预览与拖拽落点，**重开任务原生完整记忆**、联机原生同步；同时默认提供 **3.0x** 相机最大放大扩展（`1.0x ~ 5.0x` 可调），突破原版最小缩放高度后每个原生动作节点的视觉图标与可点击范围同步等比缩小（保持与原版默认最小高度一致的屏幕大小），放大后多操作彻底分离可直接在地图上逐个点选；1x 下上方亦浮动显示「顺序动作簇交互条」（`#1/#2/#3/+`）支持一键删除、就地修改与前后调序。
3. **组队协同行动（V2 平滑算法 + 即时同步）**：默认按住 **`Alt + 左键`** 点击干员编队（可在 F9 设置页或 Modloader 选项自定义为 `Alt` / `Ctrl` / `Shift`），组队瞬间自动为队友生成平滑跟随路径；修改队形（纵队、双列纵队、横队、楔形、交错纵队）、间距、分兵/汇合或拖动队长路径时自动实时重算且可一键 `Ctrl+Z` 回退；V2 弧长平滑算法彻底消除转弯掉头、折返与无意义抖动；单人交互支持自动择优或手动指定。
4. **多种自定义同步点**：突破原版 4 个行动代号限制，支持无限编号同步点（`S1..Sn`）：单向等待他人到达某节点、多人/全员到达屏障同步及 0~10 秒可选延时。
5. **倍速模式（回放固定原速）**：正常游玩时支持 `0.25x ~ 4.0x` 多档倍速切换与顶部紧凑 HUD 倍速条，支持联机倍速同步与房主权限控制。**回放模式始终按原版真实 `1.0x` 速度播放**，模组加速/减速仅对正常游玩过程生效，完整保留原版慢动作、任务结束慢动作以及原生回放倍速控制（`0.5x` / `1x` / `2x` / `4x`）与时间轴拖动；回放期间模组 HUD 倍速条与场内叠加标记自动隐藏，倍速快捷键自动禁用，F9 倍速页显示双语原速提示。
6. **悬停路线状态预览（图文图标）与可缩放透明 F9 面板**：光标悬浮在路线上实时推演并显示隐藏/潜行、蹲伏/站立、奔跑/步行、静音模式、速度同步、交战规则、观察模式、队列动作、同步点与预计耗时，并在文本右侧精准显示游戏原生/矢量图标；F9 面板支持自由拖拽调整大小（最小 `460×400`，内容自适应换行）与背景透明度（`25% ~ 100%`）。

## 更新日志

### v1.2.6（测试版）

- **游戏内 F9 一键改键**：F9 面板「倍速与设置 → 快捷键一览」新增分兵/汇合快捷键录制，点击「修改快捷键」后直接按下任意按键，支持自定义修饰键组合（`Ctrl` / `Shift` / `Alt` 可任意搭配）+ 主按键；录制时按 `Esc` 或再次点击按钮即可取消，新组合立即生效并自动保存。
- **恢复默认与冲突提醒**：新增「恢复默认 (Ctrl+G)」按钮一键还原默认快捷键；若绑定 `Ctrl+M`，界面会显示与原版开发者模式「快速重开任务」冲突的警告。
- **Modloader 修饰键 + 主按键同步**：Modloader 配置项同步支持修饰键组合 + 主按键改键，与游戏内 F9 面板保持同步。

### v1.2.5（测试版）

- **分兵/汇合同步点快捷键调整**：默认快捷键由 `Ctrl+Shift+M`（会触发原版 `Ctrl+M` 快速重开，且难以单手按下）优化为左手单手无冲突的 `Ctrl+G`；老配置自动迁移，并支持通过 Modloader 自定义改键。
- **操作状态提示**：分兵/汇合操作结果新增 Toast 提示反馈。

### v1.2.4（测试版）

- **回放始终按原速 `1.0x` 播放**：模组的加速/减速仅对正常游玩过程生效，完整保留原版慢动作、任务结束慢动作，以及原生回放倍速控制（`0.5x` / `1x` / `2x` / `4x`）与时间轴拖动。
- **回放期间界面隔离**：模组 HUD 倍速条与场内叠加标记自动隐藏，倍速快捷键自动禁用；F9 面板「倍速与设置」页显示中英双语提示，说明回放固定按原速播放。

## 快捷键与入口

- `F9` 或暂停菜单（Esc）中的 **TPS** 按钮：开关战术主面板（支持中英文切换、自由调大小与透明度）。
- `Ctrl + Z` / `Ctrl + Y`：规划阶段撤销 / 重做（最多 50 步；顶部 HUD 倍速条亦提供快捷「撤销」按钮）。
- `F10` / `F11`：快速暂存 / 读取当前快速槽位路线。
- `Alt + 左键点击干员`（可修改为 `Alt` / `Ctrl` / `Shift`）：编组并立即生成跟随路线；`Ctrl + G`：在领队路线末端切换分兵/汇合点（可在 F9「倍速与设置」→「快捷键一览」中一键改键、恢复默认或查看 `Ctrl+M` 冲突提醒）。
- `小键盘 + / - / *` 或顶部 HUD 倍速条：正常游玩时调整倍速 / 切换 1x 与自定义倍速（回放期间 HUD 与倍速快捷键自动隐藏/禁用）。

## 安装前置（内置一键图形安装器）

本 Mod 包含原生 DLL 代码，需要官方沙盒加载器 **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)**。为免去手动查找目录与解压复制，本 Mod 目录内已自带**纯在线、纯明文可审查的图形化一键前置安装器**：

1. 在 Steam 创意工坊订阅本 Mod（订阅目录位于 `<Steam库>\steamapps\workshop\content\1239080\3864232066\`）。
2. 双击 Mod 目录中的 **`一键安装前置_OneClickSetup.bat`**，在弹出的双语窗口中点击 **「一键安装 dk2ml 前置并启动」** 按钮即可全自动完成：
   - 自动扫描 Steam 注册表与库文件定位《破门而入2》安装目录（也支持手动浏览）；
   - 直接从 GitHub 官方发布页（`https://github.com/gabrweu/doorkickers-modloader/releases/latest`）在线下载并安装最新版 `dk2ml`；
   - 自动在桌面创建「破门而入2 (Mod沙盒)」快捷方式并启动 `DoorKickers2_sandbox.exe`；
   - 同窗口提供 **「一键卸载前置（恢复原版）」** 按钮，随时一键恢复纯净原版。
3. 进游戏后在「模组（Mods）」菜单中启用本 Mod（联机模式下建议所有玩家均启用以获得完整同步体验）。

## 编译与测试

```powershell
# 编译 Release DLL（支持 MinGW-w64 GCC / Clang / MSVC x64）
.\tools\build.ps1

# 运行全部 10 套 C++17 单元测试
.\tools\test.ps1

# 针对真实 DoorKickers2.pdb 运行干跑校验
.\tools\build.ps1 -RunSymtest -GameDir "<游戏目录>" -SymtestPath "<symtest.exe路径>"

# 运行零打扰后台游戏内 E2E 跑测（不动鼠标/不抢焦点/静音隐形，详见 docs/TESTING.md）
.\tools\e2e.ps1 -Scenario v125
```

---

## Tactical Planning Suite (English, v1.2.6 Beta)

> **⚠️ BETA / WIP NOTICE**: This mod is currently a **beta build under active development** and has not been thoroughly tested. Some features may be unstable or temporarily unavailable. Bug reports and feedback are welcome.

A native C++17 tactical planning and quality-of-life mod for **Door Kickers 2: Task Force North (v1.16+)** powered by **dk2ml (API v3)**, with full **Co-op Multiplayer** synchronization and **Simplified Chinese / English** UI.

- Steam Workshop: https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066
- Source Code (MIT License): https://github.com/liarchgh/door-kickers2-improve ([LICENSE](../LICENSE))
- Architecture & Design: [DESIGN.md](./DESIGN.md)
- Testing & Zero-Disturbance E2E Guide: [TESTING.md](./TESTING.md)
- Test Cases & Verification Matrix: [TEST_CASES.md](./TEST_CASES.md)

### Features

1. **Plan Staging, Recall & Undo/Redo (`Ctrl+Z` / `Ctrl+Y`)** — Save and restore full tactical plans per map (5 quick slots + custom named slots) with trooper-name fallback across restarts, plus a 50-step planning Undo/Redo history stack covering manual path edits, squad formation/parameter edits, multi-action queues, sync rules, and plan recalls.
2. **Native Sequential Multi-Action Waypoints + Zoom-Proportional Node Scaling & Cluster Strip** — Placing another action on an occupied waypoint preserves Action #1 and inserts a **100% native action** at an ultra-tight zoom-scaled spacing (`~0.107m` at 3x, `~0.065m` at 5x), inheriting native throwable blast/stun radius rings, Restart Mission persistence, and Co-op sync. Camera max zoom-in is boosted to **3.0x** (`1.0x–5.0x`), and zooming past vanilla minimum height scales every native action node's visual icon AND clickable hitbox proportionally (keeping constant vanilla screen size) so adjacent actions separate cleanly for direct map clicking, complemented by an in-world floating Cluster Strip (`#1/#2/#3/+`) for instant 1x editing, reordering, and deletion.
3. **Squad & Formation V2 (Rebindable Hotkey + Live Smooth Routing)** — Hold **`Alt + Left Click`** (rebindable to `Alt` / `Ctrl` / `Shift`) to form squads and immediately generate smooth follower paths; editing formation, spacing, split/merge, or dragging the leader's path updates follower paths live (undoable via `Ctrl+Z`). V2 arc-length routing eliminates spins, U-turns, and jitter; supports Split/Merge barriers and Auto/Manual single-operator interactions.
4. **Custom Sync Points** — Unlimited custom sync rules (`S1..Sn`): one-way Wait-For-Target, multi-trooper All-Reach Barriers, and optional 0–10s post-arrival delay.
5. **Game Speed Multiplier (Native-Speed Replay)** — During normal gameplay, adjust simulation speed from `0.25x` to `4.0x` with hotkeys and HUD controls, synchronized in co-op with host permission controls. **Replays always play back at true native `1.0x` original speed**; mod speed-up/slow-down applies only during normal live gameplay, preserving vanilla slow-mo, mission-end slow-mo, and native replay speed controls (`0.5x` / `1x` / `2x` / `4x`) with timeline scrubbing. During replay playback, the mod HUD speed bar and gameplay overlays automatically hide and mod speed hotkeys are disabled; the F9 Speed tab shows a bilingual notice that replay runs at native speed.
6. **Path Hover State Tooltip with Icons & Resizable/Translucent F9 Panel** — Hover any path segment to inspect predicted stance, concealment, sprint, silent/wait/speed-sync, ROE, look mode, queued actions, sync status, and ETA with aligned native/vector icons right next to each line; resize the F9 panel freely (min `460x400`, adaptive wrapping) and tune background opacity (`25%–100%`).

### Changelog

#### v1.2.6 (Beta)

- **Full in-game F9 one-click rebinding**: The F9 Speed & Settings → Hotkeys section now records a new Split/Merge combo. Click **Rebind**, then press any key with optional custom modifiers (`Ctrl` / `Shift` / `Alt`, freely combinable) + main key; press `Esc` or click the button again to cancel. The new combo takes effect immediately and is saved automatically.
- **Reset to default & conflict warning**: A **Reset (Ctrl+G)** button restores the default hotkey in one click. Binding `Ctrl+M` shows a warning that it conflicts with vanilla DevMode Quick Restart Mission.
- **Modloader modifier + key sync**: Modloader options now support custom modifier + main-key combinations in sync with the in-game F9 panel.

#### v1.2.5 (Beta)

- **Split/Merge sync hotkey**: Changed the default Split/Merge sync point hotkey from `Ctrl+Shift+M` (which conflicted with vanilla `Ctrl+M` Quick Restart and was hard to reach one-handed) to conflict-free left-hand `Ctrl+G`. Legacy configs migrate automatically, and the hotkey can be rebound through Modloader.
- **Status toast feedback**: Split/Merge actions now report their result with a status toast.

#### v1.2.4 (Beta)

- **True native `1.0x` replay playback**: Mod speed-up/slow-down now applies only during normal live gameplay. Replays always play back at true original `1.0x` speed, preserving vanilla slow-mo, mission-end slow-mo, and native replay speed controls (`0.5x` / `1x` / `2x` / `4x`) with timeline scrubbing.
- **Replay UI isolation**: During replay playback, the mod HUD speed bar and gameplay overlays automatically hide and mod speed hotkeys are automatically disabled. The F9 Speed tab displays a bilingual notice explaining that replay runs at native speed.

### Requirements & One-Click Prerequisite Setup

This mod ships native DLL code and requires **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)** on Door Kickers 2 **v1.16+** (Windows x64). A plain-text bilingual graphical **One-Click Setup Tool** is bundled right inside the mod folder:

1. Subscribe on Steam Workshop (downloaded to `<SteamLibrary>\steamapps\workshop\content\1239080\3864232066\`).
2. Double-click **`一键安装前置_OneClickSetup.bat`** and click **"One-Click Install & Launch"**:
   - Auto-detects your Steam `DoorKickers2` folder via registry & `libraryfolders.vdf` (with manual browse fallback);
   - Fetches and installs the latest official `dk2ml` loader ZIP directly from GitHub (`https://github.com/gabrweu/doorkickers-modloader/releases/latest`);
   - Creates a desktop shortcut for `DoorKickers2_sandbox.exe` and launches sandbox mode immediately;
   - Includes an **"Uninstall & Restore Vanilla"** button in the same window.
3. Enable this mod in the in-game Mods menu (in Co-op multiplayer, all players should enable it for complete synchronization).

### Building & Testing

```powershell
.\tools\build.ps1
.\tools\test.ps1
.\tools\build.ps1 -RunSymtest -GameDir "<path-to-DoorKickers2>" -SymtestPath "<path-to-symtest.exe>"
.\tools\e2e.ps1 -Scenario v125
```
