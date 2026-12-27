# 战术规划增强套件 / Tactical Planning Suite

一款面向《破门而入2》（Door Kickers 2: Task Force North v1.16+）的原生战术规划与操作优化 Mod，基于 `dk2ml`（API v3）开发，全面支持联机同步与中英双语界面。

- Steam 创意工坊页面：https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066
- 架构与设计文档：[DESIGN.md](./DESIGN.md)
- 测试用例与验收清单：[TEST_CASES.md](./TEST_CASES.md)

## 核心功能

1. **规划路线暂存与读取**：按地图独立保存与读取完整战术规划（5 个快速槽位 + 自定义命名槽位），完整保留路线、原生动作、多顺序操作队列、自定义同步点与编队信息，支持全队或单干员恢复，重开任务后自动按干员名称回退匹配。
2. **单点多顺序操作**：支持在单个路径点上挂载多个顺序执行的操作（如蹲伏 → 换弹 → 投掷闪光弹 → 踢门），支持排序调整与 2D 顺序徽章显示。
3. **组队协同行动**：按住 `Ctrl + 左键` 点击干员即可编队，提供 5 种战术队形（纵队、双列纵队、横队、楔形、交错纵队）与碰撞安全路径生成；支持路径分支（Split）与汇合（Merge）自动屏障同步；遇到单人交互点支持按装备/距离自动择优或手动指定执行者。
4. **多种自定义同步点**：突破原版 4 个行动代号限制，支持无限编号同步点（`S1..Sn`）：单向等待他人到达某节点、多人/全员到达屏障同步及 0~10 秒可选延时。
5. **倍速模式**：支持 `0.25x ~ 4.0x` 多档倍速切换与顶部紧凑 HUD 倍速条，兼容原版慢动作与回放，支持联机倍速同步与房主权限控制。
6. **悬停路线状态预览**：光标悬浮在路线上实时推演并显示隐藏/潜行、蹲伏/站立、奔跑/步行、静音模式、速度同步、交战规则、队列动作、同步状态与预计耗时。

## 快捷键与入口

- `F9` 或暂停菜单（Esc）中的 **TPS** 按钮：开关战术主面板（支持局内实时切换简体中文 / English）。
- `F10` / `F11`：快速暂存 / 读取当前快速槽位路线。
- `Ctrl + 左键点击干员`：将干员加入或移出当前编队；`Ctrl + Shift + M`：在领队路线末端切换分支/汇合点。
- `小键盘 + / - / *` 或顶部 HUD 倍速条：调整倍速 / 切换 1x 与自定义倍速。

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

# 运行全部 7 套 C++17 单元测试
.\tools\test.ps1

# 针对真实 DoorKickers2.pdb 运行干跑校验
.\tools\build.ps1 -RunSymtest -GameDir "<游戏目录>" -SymtestPath "<symtest.exe路径>"
```

---

## Tactical Planning Suite (English)

A native C++17 tactical planning and quality-of-life mod for **Door Kickers 2: Task Force North (v1.16+)** powered by **dk2ml (API v3)**, with full **Co-op Multiplayer** synchronization and **Simplified Chinese / English** UI.

- Steam Workshop: https://steamcommunity.com/sharedfiles/filedetails/?id=3864232066
- Architecture & Design: [DESIGN.md](./DESIGN.md)
- Test Cases & Verification Matrix: [TEST_CASES.md](./TEST_CASES.md)

### Features

1. **Plan Staging & Recall** — Save and restore full tactical plans per map (5 quick slots + custom named slots), preserving waypoints, native actions, multi-action queues, custom sync points, and squads, with trooper-name fallback across restarts.
2. **Multi-Action Waypoints** — Queue multiple sequential actions on a single waypoint (e.g., Crouch -> Reload -> Flashbang -> Kick Door) with visual order badges.
3. **Squad & Formation Movement** — `Ctrl + Click` troopers to form squads, choose from 5 formations (Column, Double Column, Line, Wedge, Staggered), split & merge routes with automatic barriers, and auto-select or manually assign single-operator interactions.
4. **Custom Sync Points** — Unlimited custom sync rules (`S1..Sn`): one-way Wait-For-Target, multi-trooper All-Reach Barriers, and optional 0-10s post-arrival delay.
5. **Game Speed Multiplier** — Adjust simulation speed from `0.25x` to `4.0x` with hotkeys and HUD controls, synchronized in co-op.
6. **Path Hover State Tooltip** — Hover over any path segment to inspect predicted concealment/stealth, stance, sprint, silent mode, speed sync, ROE, queued actions, sync status, and estimated ETA.

### Requirements & One-Click Prerequisite Setup

This mod ships native DLL code and requires **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)** on Door Kickers 2 **v1.16+** (Windows x64). A plain-text bilingual graphical **One-Click Setup Tool** is bundled right inside the mod folder:

1. Subscribe on Steam Workshop (downloaded to `<SteamLibrary>\steamapps\workshop\content\1239080\3864232066\`).
2. Double-click **`一键安装前置_OneClickSetup.bat`** and click **"One-Click Install & Launch"**:
   - Auto-detects your Steam `DoorKickers2` folder via registry & `libraryfolders.vdf` (with manual browse fallback);
   - Fetches and installs the latest official `dk2ml` loader ZIP directly from GitHub (`https://github.com/gabrweu/doorkickers-modloader/releases/latest`);
   - Creates a desktop shortcut for `DoorKickers2_sandbox.exe` and launches sandbox mode immediately;
   - Includes a **"Uninstall & Restore Vanilla"** button in the same window.
3. Enable this mod in the in-game Mods menu (in Co-op multiplayer, all players should enable it for complete synchronization).

### Building & Testing

```powershell
.\tools\build.ps1
.\tools\test.ps1
.\tools\build.ps1 -RunSymtest -GameDir "<path-to-DoorKickers2>" -SymtestPath "<path-to-symtest.exe>"
```
