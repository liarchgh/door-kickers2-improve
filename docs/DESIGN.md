# Tactical Planning Suite — Architecture & Design

## 1. Overview

**Tactical Planning Suite (`tactical_planning_suite.dll`)** is a native x64 C++17 quality-of-life and tactical planning mod for *Door Kickers 2: Task Force North* (v1.16+, built for `dk2ml` API v3). It enhances tactical planning and execution while maintaining full co-op multiplayer synchronization and bilingual UI (English / Simplified Chinese).

### Feature Scope
1. **Plan Staging & Recall (`plan_staging`)**: Save and load full tactical plans per map (5 quick slots + named slots), covering local player's troopers, waypoints, native actions, queued multi-actions, custom sync points, and squad groups.
2. **Multi-Action Waypoint Queue (`multi_action`)**: Attach an ordered sequence of actions to a single waypoint (e.g. Crouch -> Reload -> Throw Flash -> Kick Door). Engine always hosts the active front action natively while the authoritative host advances subsequent actions seamlessly on completion.
3. **Squad & Formation Movement (`squad_formation`)**: `Ctrl + Click` troopers to form squads; supports 5 tactical formations (Column, Double Column, Line, Wedge, Staggered), pathfinder collision-safe offset routing, split/merge segments, and automatic or manual operator assignment for single-operator interactions (doors, breaches, bombs, objectives).
4. **Advanced Custom Sync Points (`sync_points`)**: Unlimited custom sync rules (`S1..Sn`) supporting one-way Wait-For-Target (A waits until B reaches node Q), multi-trooper Barrier (all assigned troopers reach their nodes then release simultaneously), and optional post-arrival delay.
5. **Game Speed Multiplier (`speed_control`)**: Multi-step simulation speed (`0.25x` to `4.0x`) via safe-hooking `GameServer::Update` and adjusting `GameServer::m_gameSpeed`, respecting vanilla slow-motion and replay playback, synchronized in co-op.
6. **Path Hover State Tooltip (`path_hover`)**: Hovering over any path segment simulates the trooper's state along the path up to the hovered waypoint and displays concealment/stealth, stance (crouch/stand), sprint, silent mode, speed sync, ROE, queued actions, sync point status, and estimated ETA.

## 2. Co-op Multiplayer Architecture

Door Kickers 2 runs an authoritative `GameServer` (local host in singleplayer or co-op host) and `GameClient` instances.

- **Layer 1 — Native Protocol First**: Restored paths, formation-generated member paths, and single-operator interaction assignments are committed through the game's native path modification and waypoint creation functions (`Human_Client::NotifyServerOfPathModification`, `ActionWP_Client::RequestActionWaypointCreation`, etc.), strictly gated by `Human_Client::Net_CanLocalClientControl`.
- **Layer 2 — Mod Extension Bus (`NetBus`)**: Extended metadata (multi-action queues, custom sync rules, squad definitions, speed sync) is serialized into compact versioned packets framed with a non-printable magic header (`\x01TPS\x02`) and automatically chunked/reassembled for large payloads. Clients transmit frames via `GameClient::Net_AddNetworkCommand` (`CCMD_CHAT_MSG`, `reliable=true`) + `BitPacker::WriteBytes` (avoiding the 63-byte truncation in `Net_SendChatMessage`). Safe hooks on `GameServer::Net_OnClientCommand` and `GameClient::Net_ProcessCommand` read `BitPacker` slices non-destructively via PDB-resolved fields, relay frames selectively to known modded peers via `GameServer::Net_AddNetworkCommand` (`SCMD_CHAT_MSG`, preserving the 8-bit sender index prefix), and return `DK2ML_SKIP_ORIGINAL` so player chat stays clean for both modded and unmodded peers.
- **Authority & Safety**: Host executes multi-action mounting/advancement, spatial sync point arrival/release (combining `Waypoints::m_iCurrentIndex` with 2D arrival radius), and speed stepping authoritatively (enforcing configured co-op speed permissions) and broadcasts updates to modded clients. Pathfinder queries use dynamically resolved movement-blocking flags (`COL_WORLD | COL_SOLID | COL_MOVEMENT_BLOCK | COL_INACCESSIBLE`).

## 3. Compliance with `dk2ml` Safety Rules

- All game functions are hooked exclusively through `dk2ml::Hook` (`CreateSafeHook`), never raw detours or byte patches.
- All symbols, struct field offsets, type sizes, and enum values are resolved dynamically by name at `DK2ML_PluginInit` (`dk2ml::ResolveAll`), never hardcoded.
- User data and staged plans are stored solely under `api->GetConfigDir()`.
- ImGui overlays capture game input only while `ImGuiIO::WantCaptureMouse` or `WantCaptureKeyboard` is active; non-interactive HUD overlays and hover tooltips never capture input.

## 4. Verification Strategy

1. **Unit Tests (`tests/`)**: Standalone C++17 test suites validating serialization, multi-action queue state transitions, formation geometry & single-operator scoring, sync point barrier/dependency graphs, speed state machine, path hover simulation, NetBus framing/parsing, and bilingual i18n coverage.
2. **Real PDB Dry-Run (`symtest.exe`)**: Verifies every symbol/field/enum against `DoorKickers2.pdb` and asserts `DK2ML_PluginInit` returns `0` with exit code `0`.
3. **In-Game Sandboxed Verification**: Tested under `DoorKickers2_sandbox.exe` in singleplayer and co-op scenarios.
