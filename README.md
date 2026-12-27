# 战术规划增强套件 / Tactical Planning Suite

一款面向《破门而入2》（Door Kickers 2: Task Force North v1.16+）的原生战术规划与操作优化 Mod，基于 `dk2ml`（API v3）开发，支持联机同步与中英双语界面。

## 核心功能

1. **规划路线暂存与读取**：按地图独立保存与读取完整战术规划（5 个快速槽位 + 自定义命名槽位），完整保留路线、原生动作、多顺序操作队列、自定义同步点与编队信息，支持全队或单干员恢复。
2. **单点多顺序操作**：支持在单个路径点上挂载多个顺序执行的操作（如蹲伏 → 换弹 → 投掷闪光弹 → 踢门），支持排序调整与 2D 顺序徽章显示。
3. **组队协同行动**：按住 `Ctrl + 左键` 点击干员即可编队，提供 5 种战术队形（纵队、双列纵队、横队、楔形、交错纵队）与碰撞安全路径生成；支持路径分支（Split）与汇合（Merge）自动屏障同步；遇到单人交互点支持按装备/距离自动择优或手动指定执行者。
4. **多种自定义同步点**：突破原版 4 个行动代号限制，支持无限编号同步点（`S1..Sn`）：单向等待他人到达某节点、多人/全员到达屏障同步及 0~10 秒可选延时。
5. **倍速模式**：支持 `0.25x ~ 4.0x` 多档倍速切换与顶部紧凑 HUD 倍速条，兼容原版慢动作与回放，支持联机倍速同步与房主权限控制。
6. **悬停路线状态预览**：光标悬浮在路线上实时推演并显示隐藏/潜行、蹲伏/站立、奔跑/步行、静音模式、速度同步、交战规则、队列动作、同步状态与预计耗时。

## 安装前置

- 《破门而入2》**v1.16+**（Windows x64）
- **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)**：https://github.com/gabrweu/doorkickers-modloader
- 启用后请通过游戏目录下的官方沙盒程序 `DoorKickers2_sandbox.exe` 启动游戏。
- 联机模式下建议所有玩家均启用本 Mod 以获得完整同步体验。

## 编译与测试

```powershell
# 编译 Release DLL（支持 MinGW-w64 GCC / Clang / MSVC x64）
.\tools\build.ps1

# 运行全部 C++17 单元测试
.\tools\test.ps1

# 针对真实 DoorKickers2.pdb 运行干跑校验
.\tools\build.ps1 -RunSymtest -GameDir "<游戏目录>" -SymtestPath "<symtest.exe路径>"
```

---

## English Overview

A native C++17 tactical planning & quality-of-life mod for **Door Kickers 2: Task Force North (v1.16+)** powered by **dk2ml (API v3)**, with full **Co-op Multiplayer** support and **English / Simplified Chinese** localization.

### Features

1. **Plan Staging & Recall** — Save and restore full tactical plans per map (5 quick slots + named slots), preserving waypoints, native actions, multi-action queues, custom sync points, and squads.
2. **Multi-Action Waypoints** — Queue multiple sequential actions on a single waypoint (e.g., Crouch -> Reload -> Flashbang -> Kick Door) with visual order badges.
3. **Squad & Formation Movement** — `Ctrl + Click` troopers to form squads, choose from 5 formations (Column, Double Column, Line, Wedge, Staggered), split & merge routes with auto-barriers, and auto-select or manually assign single-operator interactions.
4. **Custom Sync Points** — Unlimited custom sync rules (`S1..Sn`): wait for another trooper to reach a specific node, multi-trooper barrier synchronization, and optional 0-10s post-arrival delay.
5. **Game Speed Multiplier** — Adjust simulation speed from `0.25x` to `4.0x` with hotkeys and HUD controls, synced in co-op.
6. **Path Hover State Tooltip** — Hover over any path segment to inspect predicted concealment/stealth, stance, sprint, silent mode, speed sync, ROE, queued actions, sync status, and ETA.

### Requirements

- Door Kickers 2: Task Force North **v1.16+** (Windows x64)
- **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)**: https://github.com/gabrweu/doorkickers-modloader
- Launch via `DoorKickers2_sandbox.exe` for sandboxed native mod execution.
- In Co-op multiplayer, all players should install this mod for full sync of extended features.

### Building & Testing

```powershell
.\tools\build.ps1
.\tools\test.ps1
.\tools\build.ps1 -RunSymtest -GameDir "<path-to-DoorKickers2>" -SymtestPath "<path-to-symtest.exe>"
```
