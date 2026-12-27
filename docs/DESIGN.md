# 战术规划增强套件 — 架构与设计文档 / Architecture & Design

## 1. 项目概述（中文）

**战术规划增强套件（`tactical_planning_suite.dll`）** 是一款面向《破门而入2》（Door Kickers 2: Task Force North v1.16+）的 x64 原生 C++17 Mod，基于官方沙盒支持的 `dk2ml`（API v3）构建，提供 6 大规划与执行增强功能、联机同步以及中英双语界面。

### 功能范围
1. **规划路线暂存与读取（`plan_staging`）**：按地图哈希隔离存至 `GetConfigDir()/plans/`（5 个快速槽位 + 自定义命名槽位），完整保存本地干员路径、全部原生动作、多顺序操作队列、自定义同步点与编队数据；读取时按实体 ID 优先、干员名称回退匹配。
2. **单点多顺序操作队列（`multi_action`）**：单个路径点支持挂载有序操作列表（如蹲伏 → 换弹 → 投掷闪光弹 → 踢门）；干员到达锚点（引擎 X-Z 地面平面半径判定，Y 为竖直高度）后挂载当前队首操作，Host 监听动作完成回调并无缝切换下一项，全部完成后释放移动。
3. **组队协同行动（`squad_formation`）**：`Ctrl + 左键` 点击干员编组，支持 5 种战术队形（纵队、双列纵队、横队、楔形、交错纵队），在 X-Z 地面平面结合引擎原生 `Pathfinder` 避障（使用动态解析掩码 `COL_WORLD | COL_SOLID | COL_MOVEMENT_BLOCK | COL_INACCESSIBLE`）；支持 Split 分支保留各队员独立路径及 Merge 汇合自动创建屏障同步；单人交互点支持读取干员背包装备名自动择优或手动指定。
4. **多种自定义同步点（`sync_points`）**：无限编号规则 `S1..Sn`，支持单向等待他人到达（拒绝同兵自死锁）、多人屏障同时释放及 0~10 秒可选延时；以 `Waypoints::m_iCurrentIndex` + X-Z 地面平面到达半径双条件判定。
5. **倍速模式（`speed_control`）**：支持 `0.25x ~ 4.0x` 多档倍速，通过 `dk2ml::Hook` 安全挂钩 `GameServer::Update` 调节 `GameServer::m_gameSpeed`，禁用或回放时自动恢复 `1.0x`，尊重原版 `L` 慢动作，联机按房主权限同步。
6. **悬停路线状态预览（`path_hover`）**：从 `currentWpIndex` 起沿干员剩余路线推演所有原生与队列动作，按屏幕投影点精确插值距离与预计耗时，以无焦点透明 Tooltip 展示隐蔽/蹲伏/奔跑/静音/速度同步/ROE/朝向/队列与同步状态。

### 联机同步双层架构
- **第一层（原生协议优先）**：路线读取、编队生成的各成员路径与原生动作通过 `Path::ReplacePoints`（同步更新客户端渲染脏标记与包围盒 `m_renderObjectDirtyIndex` / `m_pathBounds`）及游戏原生 `Human_Client::NotifyServerOfPathModification(wps, startIdx, numPoints, numActions, actionsArray, resetPath)` 一次性原子提交，严格校验 `Human_Client::Net_CanLocalClientControl`，确保单人/联机（含非 Host 客户端）在规划界面立即显示路线且不越权操作队友干员。
- **多顺序动作执行状态机（实机验证）**：干员抵达锚点后由 Host 通过 `Human_Server::OnPlayerRequestedWaypointCreation` 挂载当前队首动作并显式调用 `ActionWP_Server::Trigger` 触发执行（因 `UpdateWaypointsMove` 在保持期间被跳过）；瞬时切换类动作（蹲伏/冲刺/静音等）同步完成后在同帧无缝顺延下一项，持续动画类动作（换弹/投掷/破门等）等待 `ActionWP_Server::Update` 结束或实体生命周期回收后自动触发下一项并最终释放移动。
- **坐标系与屏幕投影规范（实机反汇编验证）**：
  - 引擎采用 **Y 轴朝上、X-Z 地面平面**（`Vector3(x, y_up, z)`，其中 `y ≈ 0`）；`Waypoints::GetRemainingDistanceToPoint`、`Path::DeletePathFromIndexOnward`、`Pathfinder` 二维查询（`Vector2(x, z)`）以及 `multi_action` / `sync_points` / `squad_formation` 均在 `(x, z)` 平面计算并保持 `y`。
  - 3D 到 2D 投影直接调用引擎原生行主序函数 `Math::ProjectToScreen(&out, &world, &m_matProjection, &m_matView, m_viewport)`，并将 OpenGL 自底向上视口坐标转换为 ImGui 自顶向下 `DisplaySize` 坐标，确保 2D 叠加层、路线悬停命中测试与 `Ctrl+Click` 干员拾取在任意分辨率和缩放下像素对齐。
  - ImGui 同行互斥模式/语言切换控件统一采用高亮 `Button`，避免 `SameLine` + 默认全宽 `Selectable` 的点击区重叠。
- **第二层（扩展协议总线 `NetBus`）**：
  - 使用不可见魔术头 `\x01TPS\x02` 封装带版本号与 IEEE CRC32 校验的紧凑控制帧，超长负载自动分片并按 `(sender, msgId)` 乱序重组。
  - 发送端直接调用 `GameClient::Net_AddNetworkCommand(true, CCMD_CHAT_MSG, NET_ALL, ...)` + `BitPacker::WriteBytes`，彻底绕过 `Net_SendChatMessage` 的 63 字节截断限制。
  - Host 在 `GameServer::Net_OnClientCommand` 通过 PDB 解析的 `BitPacker` 字段无副作用读取帧、`sClient::index` 读取真实发件人、执行联机倍速权限校验，并通过 `GameServer::Net_AddNetworkCommand(..., SCMD_CHAT_MSG, targetMask, ...)`（保留 8-bit 发件人前缀）仅向已握手安装本 Mod 的客户端定向中继；客户端在 `GameClient::Net_ProcessCommand` 跳过首字节解析消费并返回 `DK2ML_SKIP_ORIGINAL`，确保所有玩家（含未装 Mod 队友）聊天框零污染。

### `dk2ml` 安全与工程规范
- 全部游戏钩子严格使用 `dk2ml::Hook`（SafeHook），严禁硬编码地址、偏移、原始 Detour 或字节补丁。
- 所有函数、字段偏移、类型大小与枚举均在 `DK2ML_PluginInit` 动态解析；ImGui 结构体参数严格遵守 x64 Microsoft ABI（`const ImVec2*`、`const RawActionWP*` 及精确重载修饰名）。
- 所有配置文件与暂存计划严格写入 `api->GetConfigDir()`；交互式窗口与 HUD 倍速条遵循 R28 仅在 ImGui 需要输入时捕获游戏输入。

### 目录结构
```text
door-kickers-mod/
├── CMakeLists.txt
├── docs/
│   ├── README.md              # 项目总览与使用文档（中英双语）
│   ├── DESIGN.md              # 架构与设计文档（中英双语）
│   └── TEST_CASES.md          # 完整测试用例与验收矩阵（中英双语）
├── dk2ml/                     # dk2ml API v3 头文件
├── mod/                       # Steam 创意工坊资源（mod.xml, mod_image.jpg, 一键安装前置器）
│   ├── 一键安装前置_OneClickSetup.bat  # 图形化一键前置安装启动入口
│   └── setup/one_click_setup.ps1      # 在线拉取官方 dk2ml、自动定位目录、建快捷方式与卸载工具
├── src/
│   ├── plugin_main.cpp        # 插件入口、SafeHook、热键与事件路由
│   ├── core/                  # types, symbols, i18n, config, game_bridge
│   ├── net/                   # net_bus（联机可靠分片总线）
│   ├── features/              # 6 大功能模块实现
│   └── ui/                    # ImGui 战术面板、HUD 倍速条与 2D 叠加层
├── tests/                     # 7 套独立 C++17 单元测试（130 用例 / 8,657 断言）
└── tools/                     # build.ps1, test.ps1, install.ps1, package.ps1
```

### 一键前置安装器设计（方案 B：纯在线拉取官方 `dk2ml`）
- **背景与限制**：《破门而入2》本体创意工坊仅支持声明式 XML 数据，无内置脚本引擎，因此 6 项深度交互优化必须依赖官方沙盒加载器 `dk2ml`；为免去玩家手动查目录、下载、解压复制与找沙盒启动程序的操作，在 Mod 根目录内置纯明文、免杀软误报的中英双语 WinForms 图形一键安装器。
- **核心流程**：
  1. 读取 Steam 注册表与 `libraryfolders.vdf` 自动跨盘符定位 `DoorKickers2` 安装目录（支持手动浏览兜底）。
  2. 通过免限流的 `https://github.com/gabrweu/doorkickers-modloader/releases/latest` 302 跳转 + `expanded_assets/<tag>` 获取最新版 `dk2ml-loader-*.zip` 下载地址（避开 `api.github.com` 匿名限流），在线下载并校验提取 `dk2ml.dll`、`dbghelp.dll` 及 `*.dk2sym` 写入游戏根目录。
  3. 自动创建桌面「破门而入2 (Mod沙盒)」快捷方式并可选立即启动 `DoorKickers2_sandbox.exe`；同窗口提供「一键卸载恢复原版」按钮。

---

## 2. Architecture & Design (English)

**Tactical Planning Suite (`tactical_planning_suite.dll`)** is a native x64 C++17 quality-of-life and tactical planning mod for *Door Kickers 2: Task Force North* (v1.16+, built for `dk2ml` API v3). It enhances tactical planning and execution while maintaining full co-op multiplayer synchronization and bilingual UI (Simplified Chinese / English).

### Feature Scope
1. **Plan Staging & Recall (`plan_staging`)**: Save and load full tactical plans per map (5 quick slots + named slots) under `GetConfigDir()/plans/`, covering local player's troopers, waypoints, all native actions, queued multi-actions, custom sync points, and squad groups, with trooper-name fallback across mission restarts.
2. **Multi-Action Waypoint Queue (`multi_action`)**: Attach an ordered sequence of actions to a single waypoint (e.g. Crouch -> Reload -> Throw Flash -> Kick Door). Once the trooper physically arrives at the anchor point on the engine's X-Z ground plane (`Y` is elevation), the host mounts the front action and advances subsequent actions seamlessly upon completion.
3. **Squad & Formation Movement (`squad_formation`)**: `Ctrl + Click` troopers to form squads; supports 5 tactical formations (Column, Double Column, Line, Wedge, Staggered), pathfinder collision-safe offset routing on the X-Z ground plane (`COL_WORLD | COL_SOLID | COL_MOVEMENT_BLOCK | COL_INACCESSIBLE`), split-segment preservation, merge auto-barriers, and automatic (equipment/distance/health scored) or manual operator assignment for single-operator interactions.
4. **Advanced Custom Sync Points (`sync_points`)**: Unlimited custom sync rules (`S1..Sn`) supporting one-way Wait-For-Target (rejecting self-deadlocks), multi-trooper All-Reach Barriers, and optional 0-10s post-arrival delay, evaluated using `Waypoints::m_iCurrentIndex` + X-Z ground-plane arrival radius.
5. **Game Speed Multiplier (`speed_control`)**: Multi-step simulation speed (`0.25x` to `4.0x`) via safe-hooking `GameServer::Update` and adjusting `GameServer::m_gameSpeed` with clean restoration to `1.0x`, respecting vanilla slow-motion and replay playback, synchronized in co-op with host permission enforcement.
6. **Path Hover State Tooltip (`path_hover`)**: Hovering over any active path segment from `currentWpIndex` onward simulates the trooper's state and displays concealment/stealth, stance, sprint, silent mode, speed sync, ROE, look mode, queued actions, sync point status, and interpolated ETA.

### Co-op Multiplayer & Engine Coordinate Architecture
- **Layer 1 — Native Protocol First**: Restored paths, formation-generated member paths, and all native actions update client rendering immediately via `Path::ReplacePoints` (refreshing `m_renderObjectDirtyIndex` and `m_pathBounds`) and commit atomically via `Human_Client::NotifyServerOfPathModification(wps, startIdx, numPoints, numActions, actionsArray, resetPath)`, gated by `Human_Client::Net_CanLocalClientControl`.
- **Multi-Action Execution State Machine (Live Verified)**: Upon waypoint arrival, the host mounts the active queued action via `Human_Server::OnPlayerRequestedWaypointCreation` and explicitly invokes `ActionWP_Server::Trigger` (since `UpdateWaypointsMove` is held during execution). Instant toggle actions advance synchronously within the same tick, while multi-tick actions hold movement until `ActionWP_Server::Update` finishes or the action entity completes, preventing any deadlock.
- **Coordinate Space & Projection (Verified on Live Binary)**:
  - The engine operates on a **Y-up, X-Z ground plane** (`Vector3(x, y_up, z)`). All 2D navigation, arrival checks, and `Pathfinder` (`Vector2(x, z)`) queries operate on `(x, z)` while preserving `y`.
  - World-to-screen projection calls native `Math::ProjectToScreen(&out, &world, &m_matProjection, &m_matView, m_viewport)` directly and maps OpenGL bottom-up viewport coordinates into ImGui top-down `DisplaySize` coordinates for pixel-accurate 2D overlays, path hover hit-testing, and `Ctrl+Click` picking.
  - Inline exclusive mode/language selectors use highlighted `Button` widgets instead of `SameLine` + full-width `Selectable` to prevent click-rect overlap.
- **Layer 2 — Mod Extension Bus (`NetBus`)**: Extended metadata is serialized into compact versioned, CRC32-checked frames (`\x01TPS\x02`) with automatic chunking and out-of-order reassembly. Clients send frames via `GameClient::Net_AddNetworkCommand` (`CCMD_CHAT_MSG`, `reliable=true`) + `BitPacker::WriteBytes` (bypassing the 63-byte cap in `Net_SendChatMessage`). Safe hooks on `GameServer::Net_OnClientCommand` and `GameClient::Net_ProcessCommand` inspect `BitPacker` non-destructively via PDB-resolved fields, relay selectively to known modded peers via `GameServer::Net_AddNetworkCommand` (`SCMD_CHAT_MSG`, preserving the 8-bit sender prefix), and return `DK2ML_SKIP_ORIGINAL` to keep player chat clean.

### Compliance with `dk2ml` Safety Rules & One-Click Prerequisite Setup
- Exclusively uses `dk2ml::Hook` (`CreateSafeHook`) — no raw detours or byte patches.
- All symbols, field offsets, type sizes, and enums are resolved dynamically at init; all x64 MSVC ABI conventions (`const ImVec2*`, `const RawActionWP*`, exact decorated overload names) are strictly followed.
- All persisted files live under `api->GetConfigDir()`. Interactive ImGui panels and HUD bar capture input only when ImGui requires it (R28).
- **One-Click Prerequisite Installer (`mod/一键安装前置_OneClickSetup.bat` + `mod/setup/one_click_setup.ps1`)**: Because vanilla Door Kickers 2 has no built-in script engine, the mod ships a plain-text bilingual Windows Forms GUI installer that auto-detects the Steam `DoorKickers2` folder via registry + `libraryfolders.vdf`, fetches the latest official `dk2ml` loader ZIP directly from GitHub (`releases/latest` redirect + `expanded_assets`, avoiding `api.github.com` rate limits), installs `dk2ml.dll` / `dbghelp.dll` / `*.dk2sym`, creates a Sandbox desktop shortcut, launches `DoorKickers2_sandbox.exe`, and provides one-click uninstallation.
