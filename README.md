# Tactical Planning Suite / 战术规划增强套件

A native C++17 tactical planning & quality-of-life mod for **Door Kickers 2: Task Force North (v1.16+)** powered by **dk2ml (API v3)**, with full **Co-op Multiplayer** support and **English / Simplified Chinese** localization.

一款面向《破门而入2》（Door Kickers 2 v1.16+）的原生战术规划与操作优化 Mod，基于 `dk2ml`（API v3）开发，支持联机同步与中英双语界面。

## Features / 核心功能

1. **Plan Staging & Recall / 路线暂存与读取** — Save and load tactical plans per map (quick slots + named slots), preserving paths, actions, multi-action queues, sync points, and squads.
2. **Multi-Action Waypoints / 单点多顺序操作** — Queue multiple sequential actions on a single waypoint (e.g., Crouch → Reload → Flashbang → Kick Door) with visual order badges.
3. **Squad & Formation Movement / 组队协同行动** — `Ctrl + Click` troopers to form squads, choose from 5 formations (Column, Double Column, Line, Wedge, Staggered), split & merge routes, and auto-select or manually assign operators for single-person interactions.
4. **Custom Sync Points / 多种自定义同步点** — Unlimited custom sync rules (`S1..Sn`): wait for another trooper to reach a specific node, multi-trooper barrier synchronization, and optional post-arrival delay.
5. **Game Speed Multiplier / 倍速模式** — Adjust simulation speed from `0.25x` to `4.0x` with hotkeys and HUD controls, synced in co-op.
6. **Path Hover State Tooltip / 悬停路线状态预览** — Hover over any path segment to inspect predicted stance, concealment/stealth, sprint, silent mode, speed sync, ROE, queued actions, sync status, and ETA.

## Requirements / 安装前置

- Door Kickers 2: Task Force North **v1.16+** (Windows x64)
- **Door Kickers 2 Modloader (`dk2ml` v2.1.0+, API v3)**: https://github.com/gabrweu/doorkickers-modloader
- Launch via `DoorKickers2_sandbox.exe` for sandboxed native mod execution.
- In Co-op multiplayer, all players should install this mod for full sync of multi-actions, custom sync points, and speed control.

## Building & Testing / 编译与测试

```powershell
# Build Release DLL (MinGW-w64 GCC / Clang / MSVC x64)
.\tools\build.ps1

# Run C++17 unit tests
.\tools\test.ps1

# Validate against DoorKickers2.pdb (dry-run)
.\tools\build.ps1 -RunSymtest -GameDir "<path-to-DoorKickers2>" -SymtestPath "<path-to-symtest.exe>"
```
