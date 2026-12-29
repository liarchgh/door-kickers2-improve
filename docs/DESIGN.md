# 战术规划增强套件 — 架构与设计文档 / Architecture & Design

## 1. 项目概述（中文）

**战术规划增强套件（`tactical_planning_suite.dll`）** 是一款面向《破门而入2》（Door Kickers 2: Task Force North v1.16+）的 x64 原生 C++17 Mod，基于官方沙盒支持的 `dk2ml`（API v3）构建，提供 6 大规划与执行增强功能、联机同步以及中英双语界面。

### 功能范围（v1.1 体验与算法升级）
1. **规划路线暂存与读取（`plan_staging`）** + **规划撤销/重做（`plan_history`，默认 `Ctrl+Z` / `Ctrl+Y`）**：
   - 按地图哈希隔离存至 `GetConfigDir()/plans/`（5 个快速槽位 + 自定义命名槽位），完整保存本地干员路径、全部原生动作、多顺序操作队列、自定义同步点与编队数据；读取时按实体 ID 优先、干员名称回退匹配。
   - 新增规划撤销栈（最多 50 步，基于状态指纹去重）：自动捕获玩家手动拖拽路线、组队瞬间生成路径、修改队形/间距参数、单点多操作追加、同步点改动与规划读取前的状态；`Ctrl+Z` 一键回退、`Ctrl+Y` 重做，即时重绘白线并同步联机。
2. **单点多顺序操作队列（`multi_action`，深度融合游戏原生节点编辑）**：
   - 玩家在地图上直接用原版右键/轮盘对已有操作的路径点再次放置操作时，Host 侧 `Human_Server::OnPlayerRequestedWaypointCreation` 安全钩子自动拦截并保留原第 1 项原生操作，将新操作顺序追加至该节点队列（`hasNativeFirst = true`），免去反复切到 F9 面板；F9 面板仍保留完整排序/删除/编辑管理。
   - 地图 2D 渲染在第一个原生操作图标右侧按顺序紧跟绘制剩余队列操作的小图标（优先读取引擎 `TextureManagerImpl` 原生 DDS/图集纹理 + UV，缺省回退矢量小图标）。
   - 执行时第 1 项原生动作完成后自动无缝接管挂载并显式 `ActionWP_Server::Trigger` 顺延执行后续动作。
3. **组队协同行动（`squad_formation` V2 平滑算法与实时联动）**：
   - 组队快捷键可自定义配置，默认改为 **`Alt + 左键点击干员`**（支持 `Alt` / `Ctrl` / `Shift` 切换）。
   - 组队瞬间即刻为新入队队友生成跟随队长的平滑队形路径；玩家在面板修改队形/间距/分兵汇合或拖动队长路径后，自动实时更新全队路径，且每次更新均入撤销栈支持 `Ctrl+Z` 一键回退。
   - **V2 平滑队形路径算法**：基于弧长窗口平滑切线（消除鼠标抖动）、单路纵队直接沿队长弧长脊线跟随、其余队形采用起始位置 `smoothstep` 过渡（消除原地掉头）、内弯尖点/折返点裁剪（消除 180° 转身回环）、障碍安全缩放走廊平滑（过门自然收拢展开）及 RDP + 视距拉直简化重采样。
4. **多种自定义同步点（`sync_points`）**：无限编号规则 `S1..Sn`，支持单向等待他人到达（拒绝同兵自死锁）、多人屏障同时释放及 0~10 秒可选延时；以 `Waypoints::m_iCurrentIndex` + X-Z 地面平面到达半径双条件判定。
5. **倍速模式（`speed_control`）**：支持 `0.25x ~ 4.0x` 多档倍速，通过 `dk2ml::Hook` 安全挂钩 `GameServer::Update` 调节 `GameServer::m_gameSpeed`，禁用或回放时自动恢复 `1.0x`，尊重原版 `L` 慢动作，联机按房主权限同步。
6. **悬停路线状态预览（`path_hover` + 原生图标提示）** 与 **可调大小/透明度 F9 面板（`overlay_ui`）**：
   - 悬停 Tooltip 在每条状态文本右侧附加对应的游戏原生纹理图标（隐蔽/可疑/阴影/蹲伏/奔跑/静音/等待/速度同步/排队动作等，通过 `TextureManagerImpl` 动态解析 GL 纹理 ID 与图集 UV，缺省回退矢量图标）。
   - F9 主面板支持自由拖拽调整窗口大小（最小 `460×400` 保护、响应式流式换行排版防窄窗溢出）与背景透明度调节（`25% ~ 100%` 持久化保存，保持文字清晰锐利）。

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

- **单点多操作深度融合与真执行状态机（v1.1.1 根因修复）**：
  - **仅拦截显式用户操作（零拖线穿门误触发）**：移除服务端 `OnPlayerRequestedWaypointCreation` 拦截（该入口会被左键拖线穿门自动建门动作反复触发），改为仅在客户端 SafeHook `ActionWP_Client::OnChangeAction`（点击已有动作圆环选新动作）与 `ActionWP_Client::RequestActionWaypointCreation`（在已有动作节点上显式确认新动作/手雷瞄准）。
  - **两帧安全接力真执行（经二进制反汇编核实）**：调用 `Human_Server::OnPlayerRequestedWaypointCreation(hs, mask, &action, /*isBranch=*/false, false)` 写入主列表 `m_actionWaypoints`（`+0x1528`），并将挂载项 `wpIndex` 置 `0` 以确保排入 `m_actionWaypoints[0]`（避免被后续节点或 `LookAt` 抢占队首）；SafeHook `ActionWP_Server::Disable` 精确捕获完成位 `0x1`，并引入队列 `triggered` 激活态：一旦原生第 1 项通过 `Disable()` 匹配完成（支持 `±4` 节点索引或 `1.8m` 空间邻近匹配，彻底解决门/交互动作提前触发导致 `curIdx != wpIndex` 漏挂后续动作的缺陷），立即锁定该干员移动并在下一帧顺序挂载执行全部后续项直至队列完成。针对位移耦合型动作 **冲刺（`ActionSprint = 8`）**，挂载后自动放行 `UpdateWaypointsMove`，避免原地死锁。
  - **投掷物/瞄准类动作落点选择器（v1.1.2）**：经反汇编 `ActionGrenade`（`0x1402cb820`）、`Task_Grenade`（`0x1402ef8e0`）与 `ActionWP_Client::OnChangeAction`（`0x1400a22ec`）核实，`ACTION_THROW_GRENADE (23)` 需写入 `v1 = direction = {targetX, 0.11f, targetZ}`、`v2.x = 45.0f` 与正确 `inventoryItem`；`ACTION_GRENADE_LAUNCHER (15)`、`ACTION_ROCKET_LAUNCHER (16)`、`ACTION_SUPPRESS (17)` 需写入 `v1 = {targetX, 0.11f, targetZ}` 与单位方向 `direction`。在已有动作节点通过圆环菜单或 F9 面板追加上述瞄准类动作时，自动进入场内「投掷/瞄准落点选择模式」（通过 `GameClient::ConvertScreenToMapCoords` 经 OpenGL 视口坐标反算精确地面世界坐标，绘制实时橙色弹道线、落点准星与范围圈，捕获左键确认/右键或 `Esc` 取消，悬停已排队投掷物可预览落点并点击重选）。
  - **地图行为队列逐项红叉删除按钮（v1.1.2）**：在地图节点行为队列中每个行为图标的右上角绘制醒目可点击红叉按钮（含原生第 1 项与所有后续排队项），悬停高亮并捕获输入防止点穿地图；点击直接移除对应行为（删第 1 项自动移除原生动作并将第 2 项晋升为首项），全程同步联机并支持 `Ctrl+Z` 原子撤销。
  - **节点经过与路径重绘清理 + Esc 菜单隔离**：干员走过节点（非 `triggered` 执行中且 `currentWpIndex > wpIndex + 2`）或规划期路径缩短/重绘后自动隐藏并清理过期队列；`IsGameMenuOpen()` 为真（Esc 暂停菜单等）时自动关闭 F9、取消瞄准态并彻底隐藏所有 2D 叠加层与 HUD 条；在 F9 面板打开时按 `Esc` 也可直接关闭面板。
- **悬停图标像素级对齐与候选过滤**：通过 `ImGuiWindow::DC + ImGuiWindowTempData::CursorPos` 精确读取每个图标槽位的屏幕坐标绘制矢量回退图标，彻底消除高 DPI / 4K 下行高漂移；在 `CollectClientTroopers` 中过滤临时圆环候选实体 `ActionWP_Client::s_potential`，避免悬停圆环菜单污染撤销历史栈。
- **队长路线变动实时联动（v1.1.1）**：将小队实时同步从规划撤销采样中解耦为独立管线 `TickLiveSquadFollowerSync`，支持规划模式与局中暂停/实时态（`gameTime >= 0`）：1) 仅对队长完整 `m_vPoints` 做毫米级哈希，避免正常行进 `currentWpIndex` 递增触发误重算；2) 拖拽队长路线按住左键期间以 80ms 节流实时重算并重绘队员路径（不刷历史栈），松手瞬间补一次精确终态并由规划历史栈合并为单步 `Ctrl+Z` 撤销；3) 局中修改队长路线时自动截取 `currentWpIndex..end` 剩余路径供 V2 算法从队员当前坐标平滑跟进，避免队员折返出生点；4) 清空队长路径时同步清空本地队员路径。
- **测试体系**：`tests/` 包含 8 套独立 C++17 单元测试（共 157 用例 / 14,203 断言，新增 `test_plan_history` 撤销/重做指纹与栈测试）。

### 一键前置安装器设计（方案 B：纯在线拉取官方 `dk2ml`）
- **背景与限制**：《破门而入2》本体创意工坊仅支持声明式 XML 数据，无内置脚本引擎，因此 6 项深度交互优化必须依赖官方沙盒加载器 `dk2ml`；为免去玩家手动查目录、下载、解压复制与找沙盒启动程序的操作，在 Mod 根目录内置纯明文、免杀软误报的中英双语 WinForms 图形一键安装器。
- **核心流程**：
  1. 读取 Steam 注册表与 `libraryfolders.vdf` 自动跨盘符定位 `DoorKickers2` 安装目录（支持手动浏览兜底）。
  2. 通过免限流的 `https://github.com/gabrweu/doorkickers-modloader/releases/latest` 302 跳转 + `expanded_assets/<tag>` 获取最新版 `dk2ml-loader-*.zip` 下载地址（避开 `api.github.com` 匿名限流），在线下载并校验提取 `dk2ml.dll`、`dbghelp.dll` 及 `*.dk2sym` 写入游戏根目录。
  3. 自动创建桌面「破门而入2 (Mod沙盒)」快捷方式并可选立即启动 `DoorKickers2_sandbox.exe`；同窗口提供「一键卸载恢复原版」按钮。

### v1.1.3 根因修复设计（投掷物弹道抛射原点 + 组队首次拖拽实时同步）
- **投掷物弹道抛射原点修正（`multi_action.cpp` + `game_bridge.cpp` + `plugin_main.cpp`）**：
  - 经 `DoorKickers2.exe` 反汇编（`ActionWP_Client::UpdateGrenadeTrajectory`、`Task_Grenade`、`Grenade::Update`、`GameServer::CreateProjectile`、`Ballistics::GetInitialVelocity`）与 PDB 字段（`Grenade::m_throwOrigin` @ `+0x40`、`m_throwAngle` @ `+0x4c`、`m_target` @ `+0x50`）精确确认：
    - `RawActionWP::direction` 实际存储**三维抛射起点 `m_throwOrigin`**（手部高度 `y = origin.y + 0.9f`），**并非落点坐标**；
    - `RawActionWP::v1` 存储**三维落点 `m_target`**（`y = 0.11f`，水平距离限制在 `[0.35m, 20.0m]`）；
    - `RawActionWP::v2.x` 存储**抛射仰角 `m_throwAngle`**（`45.0f` 度）。
  - 旧版将 `direction` 与 `v1` 设为同一落点导致 `Ballistics::GetInitialVelocity` 中水平距离 `dist == 0`，`v0 = 0 / t_hit = INT_MIN`，投掷动画播完且扣减数量后弹体无效无引爆。
  - 修复方案：
    1. `ConfigureAimedActionTarget` 对 `ACTION_THROW_GRENADE (23)` 写入 `direction = {anchorPos.x, anchorPos.y + 0.9f, anchorPos.z}`、`targetPos = clampedLanding(y=0.11f)`、`extraVec = {45.0f, 0, 0}`。
    2. `MountAndTriggerServerAction` 在服务端挂载 `type == 23` 时，将 `localCopy.direction` 同步为干员当前真实站位手高 `{hsOrigin.x, hsOrigin.y + 0.9f, hsOrigin.z}` 并做 `[0.35m, 20.0m]` 最小/最大水平距离钳制（兼容旧存档及门口提前触发站位偏差，同时将 `targetId` 置 `0` 避免失效实体引用）。
    3. 局内圆环对已有操作节点追加投掷物/发射器（`Pre_HumanServerOnPlayerRequestedWaypointCreation` 拦截）时，自动呼出场内落点选择器 `BeginTargetPicker`，避免跳过原生 `GrenadeTarget_Client` 后落点停在默认点。
- **组队首次拖拽立即同步（`symbols.h/cpp` + `game_bridge.cpp` + `plugin_main.cpp`）**：
  - 解析 `Human_Client::m_pathEditMode`（`offset 3460`：`0=无`、`1=主路径绘制`、`2=中段分支编辑`），`GetLiveEditedPath` 仅在 `m_pathEditMode == 2` 时拼接 `m_pathBranch`，消除残留分支数据干扰。
  - 组队（`Alt+点击` 或 F9 面板）创建/增删成员时立即为 `g_squadLiveTrack[squadId]` 播种基线（即使队长当前为空路径）；`TickLiveSquadFollowerSync` 若遇到未播种小队但队长已有路径且任一本地队员无路径，**不再吞掉本次拖拽**而是立即生成队员路径。
  - 队长路径首拖过短或刚起手（`RegenerateSquadPaths` 补齐 `leader == nullptr` 空指针保护）时，仅在至少 1 名本地队员确实获得 `>= 2` 点有效路径时才认为已同步，并在鼠标松开时确保最终一次全量生成，避免首次短拖被 1 点路径吞掉且不再重试。
  - 将 `Alt+点击` 选中干员的屏幕点击半径从 `30px` 放宽至 `42px`，减少高分屏点偏导致的漏选。

### v1.1.4 规划重做（Ctrl+Y）稳定化、倍速跨重开记忆与测试版声明
- **规划重做（`Ctrl+Y`）与手动改动清栈（`plan_history.h/cpp` + `plugin_main.cpp` + `overlay_ui.cpp`）**：
  - 根因：`ApplyPlanningSnapshot` 还原路径/动作后经过 `350ms` 静默期，服务端网络压缩与链表逆序回传导致 `CaptureCurrentPlanningSnapshot` 指纹出现微小漂移，`TickPlanningHistory` 误判为用户手动编辑并调用 `CommitState` 静默清空了整个 `redo` 栈。
  - 方案：1) `ComputeFingerprint` 对 `nativeActions` 做副本规范化排序并对 `QueuedAction::targetPos/direction` 纳入哈希；2) 新增 `plan_history::SyncCurrentAfterRestore` 在撤销/重做静默期结束后仅刷新栈顶基线、**不入新栈且不清空 `redo`**；3) 一旦检测到任何真实手动输入（鼠标拖线按下、`EnsureCurrentBaseline`、`CommitCurrentState`），立即取消 `g_pendingRestoreSync` 并由 `CommitState` **彻底清空所有可重做记录**；4) 顶部 HUD 栏同步提供「重做」快捷按钮。
- **倍速记忆（`types.h` + `config.cpp` + `plugin_main.cpp` + `overlay_ui.cpp`）**：
  - 在 `ModConfig` 新增 `savedSpeedMultiplier`（持久化至 `settings.ini` `[Tuning] SavedSpeedMultiplier`，范围 `[0.25, 4.0]`）；
  - 启动时自动恢复用户上次设定的倍速；移除 `OnMapLoaded` 中的 `speed_control::Reset()`，使**重开任务、切换关卡及重启游戏**均记住玩家所选倍速；每次通过快捷键、HUD 倍速条或 F9 预设调整倍速时即时写盘保存。
- **测试版声明**：在创意工坊页面、`mod.xml` 及 `docs/README.md` 顶部醒目注明本 Mod 为测试版、正在开发中、未经充分测试且部分功能可能不可用。

### v1.2.0 架构重构：行为队列底层切换为原生微延迟路径动作 + 相机最大放大倍数提升
- **核心动机**：旧版自定义行为队列依赖自定义服务端挂载、自定义落点器与自绘地图小图标，导致“重新开始任务”无法由游戏原生记忆、投掷物缺少原生爆炸/致盲影响范围圈与弹道反弹预览，且维护大量执行期补丁。
- **原生微延迟顺序动作架构（`game_bridge.cpp` + `plugin_main.cpp` + `overlay_ui.cpp`）**：
  - 拦截 `ActionWP_Client::OnChangeAction`（针对已有真实动作节点）与 `ActionWP_Client::RequestActionWaypointCreation`（针对同索引冲突），不再覆盖第 1 项动作、也不再使用伪造队列，而是：
    1. 沿干员路径在 `wpIndex + 1` 起自动寻找下一个空闲路径点（若已在路径末端，则沿切线安全方向自动追加一个 `0.22m` 微步路径点并保留所有既有原生动作）；
    2. 写入 `ActionWP_Client::s_potential` 并依次调用原生 `ActionWP_Client::OnChangeAction(s_potential, newType, invItem, targetId)` 与 `ActionWP_Client::RequestActionWaypointCreation(s_potential)`。
  - **天然收益**：
    - 投掷物（手雷/闪光弹/烟雾弹/榴弹/火箭筒）自动由引擎生成原生 `GrenadeTarget_Client`，自带**完整橙/蓝影响范围圈、蓝色抛物线弹道、墙壁反弹与拖拽瞄准**；
    - 游戏「重新开始任务」**100% 原生记住全部顺序动作**，联机 **100% 原生同步**，执行时按微延迟顺序严格执行、经过自动消失、Esc 菜单自动隐藏，彻底移除旧版运行时挂载补丁、自定义落点器与自绘队列红叉叠加层；
    - 兼容旧版存档：读取含旧 `multiActions` 字段的存档时自动将其转换为顺序原生动作。
- **相机最大放大倍数提升（`symbols.h/cpp` + `config.cpp` + `plugin_main.cpp`）**：
  - 解析 `Camera::m_minHeight`、`Camera::m_bounds`、`Camera::m_nearPlane`/`m_farPlane`/`m_fov`/`m_aspectRatio` 与 `Camera::SetProjectionPerspective(width, height, fov, near, far)`。
  - 新增 `enableExtendedZoom` 与 `maxZoomInFactor`（默认 `3.0x`，支持 `1.0x ~ 5.0x` 可调），降低最小相机高度 `m_bounds.minY` / `m_minHeight` 并同步安全下调 `m_nearPlane`（`>= 1.0m`）防止近裁剪，使滚轮放大后可清晰、轻松地用光标点选相邻的顺序动作节点。
- **v1.2.1 场内顺序动作簇交互条与就地编辑弹窗（`overlay_ui.cpp` + `game_bridge.cpp` + `plugin_main.cpp`）**：
  - 实机截屏发现：由于游戏原生 3D 动作圆标直径约 `0.56m`，微偏移（`0.16m`）相邻的多个原生动作在 1x 乃至 3x 放大下仍会严重重叠，中间项（如 `#2 换弹`）难以辨认与点击；且原版圆环点击被默认拦截为追加，无法直接就地修改单项。
  - 优化方案：
    1. **自动聚簇识别**：自动将干员路径上相邻距离 `<= 0.65m` 或节点差 `<= 6` 的 `>= 2` 个真实原生动作识别为一个「顺序动作簇」，悬停路线 Tooltip 同步列出簇内全部动作顺序。
    2. **场内浮动交互条（Cluster Strip）**：在每个动作簇上方浮动绘制带连线的顺序徽章条（`#1`、`#2`、`#3`… 原生游戏图标 + 右上角红叉 `×` + 末尾 `+` 新增按钮），任意缩放倍率下都清晰可辨、一键点选；悬停任意徽章时在地图上高亮对应原生节点圆环并预览投掷物目标连线；经过节点或打开 Esc 菜单自动隐藏。
    3. **左键就地编辑弹窗（Inline Editor）**：左键点击交互条内任意徽章直接弹出轻量操作菜单，支持 **就地修改动作**（经 `ActionWP_Client::OnChangeAction` 原生改写，自动列出干员当前背包装备的各类手雷/闪光弹并直接触发原版范围圈）、**前移/后移排序**（交换相邻原生动作的 `wpIndex` 与 `origin` 并保留投掷目标）、**一键删除**（`ActionWP_Client::OnDelete`）；点击末尾 `+` 一键在簇末追加新原生动作；在原版地图圆环上按住 `Shift` 点击也可直接就地修改。
- **v1.2.2 缩放等比动作节点尺寸/点击区自适应 + 超紧凑单点间隔 + 深度审计闭环修复（`symbols.h/cpp` + `game_bridge.cpp` + `plugin_main.cpp` + `overlay_ui.cpp` + `net_bus.cpp`）**：
  - **等比缩放原生 `ActionWP_Client` 视觉与点击碰撞区**：
    - 经 `DoorKickers2.exe` 反汇编核实：游戏内全部路径线宽（`RenderPath`）、动作节点圆标（`RenderPaths_BatchActionWaypoints`）、行动代号徽章（`BatchGoCodeIcon`）以及鼠标点击/悬停/拖拽命中半径（`GameInput::RayVsEntities`、`Button1_Click`、`Button1_Drag`、`Button2_Drag`）均统一调用引擎函数 **`GameRenderer::GetPathUIScale`**（`0x14014c850`），但原版在 `curCamY < origMinY` 时因插值参数 `t` 钳制在 `0.0` 而停止缩小，导致放大后节点在屏幕上等比变大重叠。
    - 同时解析 `Camera::m_actualPos`（实时相机高度 `curCamY = m_actualPos.y`）、`GameRenderer::GetPathUIScale`（SafeHook Post 钩子）及 `Entity_Common::SetTransform`（同步重建 PhysX 3D 碰撞体）。
    - 当 `curCamY >= origMinY`（原版默认缩放范围内）时保持 `zoomScale = 1.0f`（零改变）；当滚轮突破原版最小高度深入放大（`curCamY < origMinY`）时，按 `zoomScale = clamp(curCamY / origMinY, 1.0f / maxZoomInFactor, 1.0f)` 同步缩放 `GameRenderer::GetPathUIScale` 返回值与 `ActionWP_Client` 碰撞体，使放大后的每个原生行为节点在屏幕上始终保持**与原版默认最小高度一致的像素大小与可点击范围**，相邻微距动作点自然拉开、互不遮挡、可直接在地图上逐个精准点选！
  - **超紧凑单点多操作最小间隔（随最大放大倍数联动）**：
    - 计算缩放联动最小间隔 `minSpacing = clamp(0.32f / maxZoomInFactor, 0.065f, 0.16f)`（默认 3.0x 放大下为 **`0.107m`**，5.0x 放大下为 **`0.065m`**，与缩后节点直径精确匹配以实现 80%+ 独立可点区）。
    - 向已有动作节点追加新动作时：若下一路径段 `DistXZ(path[tailWp], path[tailWp + 1]) > minSpacing * 1.45f`（例如直线上相邻原生航点间隔 `0.30m~0.80m`），自动在 `tailWp` 与 `tailWp + 1` 之间精确距离 `minSpacing` 处插入一个加密航点并顺移后续原生动作 `wpIndex`；若已在路径末端，则沿安全方向延伸 `minSpacing`（而非原 `0.22m`），令同一位置的多操作真正紧紧贴合在单点处。
  - **全仓深度审计 P1/P2/P3 根因修复闭环**：
    - **P1-01 局中暂停安全切片**：`gameTimeMs > 0 && currentWpIndex > 0` 时，路径插点/延伸/换序均仅保留 `[origin, path[currentWpIndex..end]]` 并平移保留动作的 `wpIndex`，杜绝局中编辑导致干员折返出生点。
    - **P1-02 门/场景 `targetId` 保留**：`ModifyNativeActionInPlace` 与就地弹窗保留原动作或簇内门/交互目标的 `targetId`；F3 单人交互先校验目标干员路径非空并复用附近门目标 ID。
    - **P1-03 交互条防穿透与 Esc 边缘同步**：`RenderFrame` 顶部无条件同步左键边缘；交互条命中/点击前检查 `!WantCaptureMouse` 防点穿 F9/HUD/弹窗，弹窗支持点击空白处自动关闭。
    - **P1-04 读档单步原子撤销**：`F11` 与 F9 读档置 `g_pendingRestoreSync = true`，等待静默期结束由 `SyncCurrentAfterRestore` 一次性对齐基线，确保 `Ctrl+Z` 严格单步回退。
    - **P1-05 联机零聊天污染与真发件人回填**：`Hello` 不再使用 `allMask` 广播污染未装 Mod 队友，仅向已确认 peer 或单播回 `v1_ack`；`HandleIncomingServerChat` 强制以服务端 `sClient::index` 覆写 `env.senderClientIndex`；`PeekBitPackerString` 增加 `m_bitCursor` 字节对齐检查。
    - **P2/P3 全量收敛**：本地控制权与 `flags&1` 过滤、榴弹发射器关键字优先级、移除不可排队 LookAt 选项、`Ctrl+Shift+M` 失败回滚孤儿规则、防折返误聚簇（`wpDiff <= 20`）、`tps::ui::OnMapLoaded()` 切图清瞬态、槽位摘要计入原生动作数、回放移动钩子豁免、`path_hover` 过滤已完成动作、4 处默认名双语化及 `goCode` 透传。

---

## 2. Architecture & Design (English)

**Tactical Planning Suite (`tactical_planning_suite.dll`)** is a native x64 C++17 quality-of-life and tactical planning mod for *Door Kickers 2: Task Force North* (v1.16+, built for `dk2ml` API v3). It enhances tactical planning and execution while maintaining full co-op multiplayer synchronization and bilingual UI (Simplified Chinese / English).

### Feature Scope (v1.1 UX & Algorithm Upgrades)
1. **Plan Staging & Recall (`plan_staging`) + Planning Undo/Redo (`plan_history`, `Ctrl+Z` / `Ctrl+Y`)**: Save/load full tactical plans per map (5 quick slots + named slots) and undo/redo up to 50 planning changes (manual path edits, squad formation generation/parameter edits, multi-action edits, sync rules, plan recalls) with instant client white-line redraw and co-op sync.
2. **In-World Multi-Action Waypoint Queue (`multi_action`)**: Placing a new native action on an already-occupied waypoint automatically appends it to that node's sequential queue (preserving native Action #1 via `Human_Server::OnPlayerRequestedWaypointCreation` safe hook). Follow-up queued actions render as crisp sequential mini-icons to the right of Action #1 using native game icon textures (`TextureManagerImpl` GL handle + atlas UVs, with vector icon fallback).
3. **Squad & Formation V2 (`squad_formation`)**: Rebindable squad hotkey (defaults to **`Alt + Click`**), instant follower path generation on squad join, live auto-regeneration when changing formation/spacing/split or leader path (fully undoable via `Ctrl+Z`), and V2 smooth routing (arc-length smoothed tangents, Column trail following, smooth origin blend-in, inner-corner cusp elimination, smooth obstacle corridor tuck-in, and RDP/LOS simplification).
4. **Advanced Custom Sync Points (`sync_points`)**: Unlimited custom sync rules (`S1..Sn`) supporting one-way Wait-For-Target (rejecting self-deadlocks), multi-trooper All-Reach Barriers, and optional 0-10s post-arrival delay on the X-Z ground plane.
5. **Game Speed Multiplier (`speed_control`)**: Multi-step simulation speed (`0.25x` to `4.0x`) via safe-hooking `GameServer::Update` and adjusting `GameServer::m_gameSpeed` with clean restoration to `1.0x`, synchronized in co-op.
6. **Path Hover State Tooltip with Icons (`path_hover`) & Resizable/Translucent F9 Panel (`overlay_ui`)**: Hover tooltip displays native game status/action icons right after each status line; the F9 tactical panel supports free window resizing (min `460x400`, adaptive responsive wrapping layout) and live background opacity (`25%..100%`, persisted in config).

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

### v1.1.3 Root-Cause Fixes (Grenade Throw Ballistics & First-Drag Squad Sync)
- **Queued Throwable Ballistics (`multi_action.cpp`, `game_bridge.cpp`, `plugin_main.cpp`)**: Disassembly of `Grenade::Update`, `GameServer::CreateProjectile`, and `Ballistics::GetInitialVelocity` confirmed that `RawActionWP::direction` holds `Grenade::m_throwOrigin` (`{origin.x, origin.y + 0.9f, origin.z}`), `RawActionWP::v1` holds `m_target` (`{tx, 0.11f, tz}`, clamped to `[0.35m, 20.0m]` horizontal distance), and `RawActionWP::v2.x` holds `m_throwAngle` (`45.0f`). Setting `direction == v1` caused zero horizontal distance (`v0 = 0`, `t_hit = INT_MIN`), making the throw animation play and decrement ammo with no projectile detonation. Both planning configuration and server-side mount sanitization now populate the true throw origin, and in-world radial throwable appends automatically open the interactive target picker.
- **Squad First-Drag Real-Time Sync (`symbols.h/cpp`, `game_bridge.cpp`, `plugin_main.cpp`)**: Resolves `Human_Client::m_pathEditMode` so `GetLiveEditedPath` splices `m_pathBranch` only when `m_pathEditMode == 2`; seeds `g_squadLiveTrack` immediately upon squad creation/membership change (even with an empty leader path); never swallows an unseeded squad's first non-empty drag when local followers still lack paths; guards `leader == nullptr`; and ensures first-drag updates always trigger follower path generation cleanly without requiring repeated drags.

### v1.1.4 Reliable Redo (`Ctrl+Y`), Persistent Speed Multiplier & Beta Notice
- **Reliable `Ctrl+Y` Replay & Manual-Edit Redo Clearing (`plan_history.h/cpp`, `plugin_main.cpp`, `overlay_ui.cpp`)**: Canonicalizes `nativeActions` ordering inside `ComputeFingerprint`, hashes `QueuedAction::targetPos`/`direction`, and adds `SyncCurrentAfterRestore` so server-side waypoint quantization after `Ctrl+Z`/`Ctrl+Y` settles cleanly without wiping `redo`. Any genuine manual edit immediately clears `g_pendingRestoreSync` and wipes the entire redo stack via `CommitState`.
- **Speed Persistence Across Restarts (`types.h`, `config.cpp`, `plugin_main.cpp`, `overlay_ui.cpp`)**: Persists `ModConfig::savedSpeedMultiplier` in `settings.ini` (`[Tuning] SavedSpeedMultiplier`), restores it on plugin init, removes `speed_control::Reset()` from `OnMapLoaded`, and saves immediately on any local speed change so mission restarts, map changes, and game restarts keep the player's chosen speed.
- **Beta / WIP Notice**: Prominently notes on Steam Workshop, `mod.xml`, and `docs/README.md` that the mod is a beta build under active development and features may be unstable or unavailable.

### v1.2.0 Architecture Refactor: Native Micro-Offset Sequential Actions & Extended Camera Zoom-In
- **Native Sequential Waypoint Actions (`game_bridge.cpp`, `plugin_main.cpp`, `overlay_ui.cpp`)**: Replaces the custom runtime queue-mounting layer, custom target picker, and custom map badge overlay with **100% native `ActionWP` placement** at the next free micro-spaced waypoint (`wpIndex + 1`, appending a clear `0.22m` micro-step if at the path endpoint) via `ActionWP_Client::s_potential` -> `OnChangeAction` -> `RequestActionWaypointCreation`. Throwables natively spawn `GrenadeTarget_Client` with full blast/stun radius rings and bounce arcs; "Restart Mission" natively retains every sequential action; Co-op replicates natively; and all runtime execution/deadlock/Esc-menu workarounds are eliminated.
- **Extended Camera Zoom-In & Constant-Screen-Size Node Scaling (`symbols.h/cpp`, `game_bridge.cpp`, `plugin_main.cpp`)**:
  - **Root cause verified via `DoorKickers2.exe` disassembly (`v1.2.3`)**: `Camera::CollideWithBounds` (`0x1401c0610`) clamps zoom-in strictly against `Camera::m_bounds[0].y`, whereas `Camera::m_minHeight` (`+0x70`) is only read by `GameRenderer::GetPathUIScale` (`t = clamp(1 - (90 - camY)/(90 - m_minHeight), 0, 1)`) and `Camera::Update` pitch tilt (`0x1401c1139`). Lowering `m_minHeight` previously inflated `t > 0` at and below vanilla max zoom, enlarging icons/hitboxes by +20%..+35%, while restoring `m_nearPlane` immediately on disabling extended zoom near-clipped the ground to black.
  - **Fix (`v1.2.3`)**: Keep `Camera::m_minHeight` completely untouched at vanilla `origMinHeight`; only lower `Camera::m_bounds[0].y` by `maxZoomInFactor` (`1.0x..5.0x`, default `3.0x`) and always clamp `m_nearPlane <= curCamY * 0.45f` (including when disabling extended zoom while zoomed in, smoothly returning `Camera::m_pos.y` to `origMinY`).
  - **Exact-frame constant screen size & proportional clickable hitbox**: `Post_GameRendererGetPathUIScale` reads `GameRenderer::m_camera.m_actualPos.y` and untouched `m_minHeight` directly from `rcx` (zero 1-frame lag), scaling the returned `baseSize` by `exactScale = clamp(camY / vanillaMinY, 0.10, 1.0)` for both rendered icons (`RenderPaths_BatchActionWaypoints`, `BatchGoCodeIcon`, `RenderPath`) and `GameInput::RayVsEntities` sphere-sweep radius; simultaneously `UpdateActionNodeZoomScaling` updates every placed `ActionWP_Client`'s CollisionWorld shape via `Entity_Common::SetTransform(..., exactScale)` (`eps = 0.003f`). Because `R_world(camY) / camY == baseSize / vanillaMinY`, both visual diameter and clickable pixel radius stay strictly identical to vanilla max zoom-in from `1.0x` down to `5.0x`.
  - **Zoom-linked tight sequential spacing**: `GetSequentialActionMinSpacing()` scales node insertion spacing inversely with `maxZoomInFactor` (`clamp(0.32 / maxZoomInFactor, 0.065, 0.16)` m, ~0.107m at 3x / 0.065m at 5x) and subdivides mid-path segments cleanly.

### v1.2.4 回放原速归一化与游玩阶段倍速隔离（Replay Normal-Speed Normalization）
- **根因（经 `DoorKickers2.exe` 反汇编 100% 核实）**：
  - 正常游玩期间，`GameServer::Update`（`0x140312340`）按真实墙钟步长 `realDtMs` 推进 `GameServer::m_serverTime`（`+0x7e208`），按 `gameDtMs = max(1, (int)(realDtMs * m_gameSpeed))` 推进 `GameCommon::m_gameTime`（`+0x8`），并将两者同步写入每个 `Snapshot`（`Snapshot::time = m_serverTime`、`Snapshot::gameTime = m_gameTime`）；`GameClient::Net_OnRawMessageReceived`（`0x1401a16e0`）直接把原始服务端快照包录盘为 `.rpl`。
  - 当玩家以 `2.0x / 3.0x / 4.0x` 加速（或 `0.5x` 减速）完成任务后，录盘快照的 `ΔserverTime` 仍为真实耗时（如 `25ms`），而 `ΔgameTime` 已按倍率缩放（如 `50ms / 75ms / 100ms`）。
  - 回放播放时，`GameClient::UpdateReplay`（`0x1401a2610`）与 `GameClient::UpdateGame`（`0x1401a1c2c` / `0x1401a227a`）以及 `Entity_Client::Update` / `Human_Client::Update` 均以 `m_interpTimeTarget - m_interpTimeSource`（即录盘 `ΔserverTime`）作为每帧快照消耗与实体插值时长，导致即使 `GameServer::Update` 在回放期间未运行、玩家选择原版回放 `1x`，**回放画面、时钟、实体动画与音效仍会按游玩时的加速倍率快放**。
  - 同时发现两个关联缺口：1）`Pre_GameServerUpdate` 未校验 `GameCommon::m_gameState == GAMESTATE_RUNNING`，导致任务结束（`GAMESTATE_ENDED`）后的原版慢动作收尾仍被强行覆写为加速倍率；2）回放状态下未屏蔽 Mod 顶栏倍速条、倍速快捷键与规划期叠加层。
- **修复架构（`symbols.h/cpp` + `speed_control.h/cpp` + `game_bridge.h/cpp` + `plugin_main.cpp` + `overlay_ui.h/cpp`）**：
  1. **回放快照间隔原速归一化（不改环形缓冲、零破坏增量解压）**：
     - 动态绑定 `GameClient::AdvanceSnapshot`（唯一非折叠函数）、`GameClient::m_flags`、`GameClient::m_interpTimeSource/Target`、`GameClient::m_interpGameTimeSource/Target`、`GameCommon::m_gameState` 与枚举 `CGAMEFLAG_REPLAYING`、`GAMESTATE_RUNNING`、`GAMESTATE_ENDED`、`GAMEFLAG_DEPLOY`。
     - 通过 `dk2ml::Hook` 在 `GameClient::AdvanceSnapshot` 的 Post 回调中仅当 `bridge::IsReplaying()` 为真时，调用纯函数 `speed_control::ComputeReplayInterpDurationMs(dtServerMs, dtGameMs, isGameRunning, isGameEnded, isSlowMo, isPausedOrDeploy)`：
       - 对正常推进帧（`GAMESTATE_RUNNING` 且无 `GAMEFLAG_SLOWMO | GAMEFLAG_PAUSED | GAMEFLAG_DEPLOY` 且 `0 < dtGameMs <= 10000`），将 `m_interpTimeTarget` 归一化为 `m_interpTimeSource + dtGameMs`，使 `UpdateReplay` 消耗节奏、`UpdateGame` 时间插值及 `Entity_Client` / `Human_Client` 位姿插值均精确锁定 **1.0x 真实原速**；同时原版回放面板自带的 `0.5x / 1x / 2x / 4x`、暂停与进度条拖拽（`ReplaySkipTo`）保持 100% 原生可用，且**对历史已录制的加速回放文件同样生效**。
       - 原版 `GAMEFLAG_SLOWMO` 慢动作帧保持原速比；`GAMESTATE_ENDED` 帧在 `dtGameMs <= dtServerMs` 时保留原版任务结束慢动作，仅当 `dtGameMs > dtServerMs`（兼容旧版录制的加速尾帧）时归一回 `dtGameMs`。
       - 绝不修改 `m_server.updates[48]` 环形缓冲中的 `Snapshot::time`，确保 `Net_ReadServerUpdate` 的增量基帧查找 100% 稳定。
  2. **仅正常游玩生效的倍速隔离**：
     - `bridge::IsReplaying()` 同时结合 `dk2ml::IsReplaying(api)` 与直接读取 `GameClient::m_flags & CGAMEFLAG_REPLAYING` 双保险。
     - `Pre_GameServerUpdate` 仅在 `enableSpeedControl && !replaying && !paused && !vanillaSlowMo && IsServerGameRunning(server)` 时覆写 `m_gameSpeed`，一旦进入 `GAMESTATE_ENDED` / 回放 / 禁用立即恢复 `1.0f`，使任务结束慢动作与回放均完全不受加速影响。
     - 回放模式下自动隐藏 Mod 顶栏倍速条、场内规划叠加层与悬停提示，禁用 Mod 倍速与规划快捷键，并在 F9 倍速页清晰提示「回放模式始终按原速播放（倍速仅对正常游玩过程生效）」。

- **v1.2.4 Replay Normal-Speed Normalization & Gameplay-Only Speed Isolation (English)**:
  - **Root cause**: `GameServer::Update` advances `m_serverTime` at wall-clock 1x while advancing `m_gameTime` by `realDtMs * m_gameSpeed`, writing both into recorded `.rpl` snapshots. During replay playback, `GameClient::UpdateReplay`, `GameClient::UpdateGame`, `Entity_Client::Update`, and `Human_Client::Update` pace snapshots and interpolation by `m_interpTimeTarget - m_interpTimeSource` (`ΔserverTime`), causing replays recorded at 2x-4x (or 0.25x-0.5x) to play back at the recorded speed multiplier even at vanilla replay `1x`. Additionally, `Pre_GameServerUpdate` previously kept overriding `m_gameSpeed` after `GAMESTATE_ENDED`.
  - **Fix**: Safe-hook `GameClient::AdvanceSnapshot` (Post) while replaying (`IsReplaying()` via both `dk2ml::IsReplaying` and `GameClient::m_flags & CGAMEFLAG_REPLAYING`) to normalize `m_interpTimeTarget = m_interpTimeSource + dtGameMs` via `speed_control::ComputeReplayInterpDurationMs` for normal running snapshots (without touching `m_server.updates` so delta decoding stays intact, preserving vanilla `GAMEFLAG_SLOWMO`, mission-end slow-mo, and native replay `0.5x/1x/2x/4x`/pause/scrubbing, while also fixing previously recorded replays). Restrict `Pre_GameServerUpdate` overrides strictly to `GAMESTATE_RUNNING` during live non-replay gameplay, and hide the mod's HUD speed bar / gameplay overlays and disable speed hotkeys during replays.

### v1.2.5 分兵/汇合同步点快捷键优化（`Ctrl+Shift+M` → `Ctrl+G`）
- **冲突根因（经 `DoorKickers2.exe` 反汇编 100% 核实）**：
  - `GameInput::CheckKeyboardEvents`（`0x140142809`）对 `Ctrl+M` 快速重开任务（`m_keys[CTRL] && m_keys['m'] && m_keysThisFrame['m']`）**未校验 `!SHIFT`**，因此按下 `Ctrl+Shift+M` 会同时触发原版 `Ctrl+M` 快速重开；且 `M` 键位于键盘右侧，无法左手单手顺手按下。
  - 全量审计 `Options::LoadKeymapTemplate`（`Default` 与 `WASD` 两套预设）、`InputMap::JustDown`（不检查修饰键）、`GameInput::CheckKeyboardEvents`、`GameGUI::Update`、`GameServer::DoCheats` 与 `WndProc`（`WM_SYSCHAR 0x106` 透传 `DefWindowProcW`，`Alt+字母` 会触发系统提示音）确认：
    - 键盘左半区中，`1-4/Q/W/E/R/T/A/S/D/F/Z/X/C/B/\`` 均已被两套预设或 `Ctrl+E/R/T/F/C/V` 硬编码占用，唯独 **`G`（`0x47`）** 在全部游戏对局、菜单、规划、回放、联机与 DevMode 中 **0 引用**（仅地图编辑器网格键使用）。
- **设计方案（`types.h` + `config.cpp` + `plugin_main.cpp` + `overlay_ui.cpp`）**：
  1. **默认快捷键改为 `Ctrl + G`（`vkSquadSplitMerge = 0x47`）**：左手小指按左 `Ctrl` + 食指按 `G`，仅两键单手轻松触发（助记 **G = Group / Gather**），0 原版/DevMode/系统/平台热键冲突，0 `WM_SYSCHAR` 提示音，且不与联机聊天输入框冲突。
  2. **既有配置无感迁移（`[Hotkeys] SchemaVersion=2`）**：`config::Load` 读取 `[Hotkeys] SchemaVersion`（缺省为 `1`）；若 `SchemaVersion < 2` 且 `SquadSplitMerge == 0x4D`（旧默认 `M`），自动迁移为 `0x47`（`G`）并立即回写 `SquadSplitMerge=71` 与 `SchemaVersion=2` 至 `settings.ini`；既保留老用户此前自定义的非 `M` 键位，也确保 `SchemaVersion >= 2` 后若用户主动改键不被覆盖。
  3. **可自定义与清晰反馈**：在 `plugin_main.cpp` 将 `g_keySplitMerge` 切换为 `CheckCtrl`（并移除无用的 `CheckCtrlShift`），触发成功/失败时展示既有双语 Toast（`toast_split_marked` / `toast_merge_barrier_created` 等），同时在 Modloader 选项新增 `DK2ML_OPTION_KEY` 支持用户自由改键（`Ctrl+<Key>`），F9 快捷键一览同步动态显示 `Ctrl+<Key>`。

- **v1.2.5 Split/Merge Sync Hotkey Optimization (`Ctrl+Shift+M` -> `Ctrl+G`, English)**:
  - **Root cause**: `GameInput::CheckKeyboardEvents` (`0x140142809`) checks `Ctrl+M` for Quick Restart Map without checking `!Shift`, so `Ctrl+Shift+M` also triggers mission restart; additionally, `M` is on the right half of the keyboard and cannot be comfortably pressed with one left hand. Binary audit of `Options::LoadKeymapTemplate` (Default & WASD presets), `InputMap::JustDown`, `GameInput::CheckKeyboardEvents`, `GameGUI::Update`, `GameServer::DoCheats`, and `WndProc` (where `WM_SYSCHAR` falls through to `DefWindowProcW`, causing system beeps on `Alt+letter`) confirmed **`G` (`0x47`)** is the sole left-hand letter completely unbound across all gameplay, planning, replay, co-op, menu, and DevMode paths.
  - **Design**: Switch default `vkSquadSplitMerge` to `0x47` (`Ctrl+G` via `CheckCtrl`, ergonomic left-hand 2-key chord, mnemonic Group/Gather, zero conflicts and zero system beep), add idempotent `[Hotkeys] SchemaVersion=2` migration in `config::Load` that auto-upgrades legacy `0x4D` (`M`) to `0x47` (`G`) while preserving custom bindings, expose `vkSquadSplitMerge` as a `DK2ML_OPTION_KEY`, emit bilingual split/merge status toasts on trigger, and update F9/docs to show `Ctrl+G`.

### v1.2.6 同步点（分兵/汇合）局内与 Modloader 全功能自定义改键
- **需求与缺口**：v1.2.5 仅在主菜单 Modloader 选项开放了 `Ctrl+<主键>` 改键，在局内 F9 设置页无法直接改键，且无法自定义修饰键组合（如无修饰单键、`Ctrl`、`Shift`、`Alt`、`Ctrl+Shift` 等）。
- **设计方案（`types.h` + `config.cpp` + `plugin_main.cpp` + `overlay_ui.h/cpp` + `i18n.cpp`）**：
  1. **完整组合键配置模型**：`ModConfig` 新增 `uint32_t splitMergeModifiers = 1u`（位掩码：`1=Ctrl`、`2=Shift`、`4=Alt`，按 `& 0x7u` 掩码持久化为 `[Hotkeys] SquadSplitMergeModifiers`），默认 `mods=1, vk=0x47`（`Ctrl+G`）。旧配置无该键时默认 `1`（`Ctrl`），老版 `SchemaVersion < 2 && vk == 0x4D` 迁移同时置 `vk=0x47, mods=1`。
  2. **精确修饰键匹配与录入防误触发**：`KeyEdge::CheckChord(api, vk, requiredMods, allowFire)` 严格要求 `Ctrl/Shift/Alt` 实际按下状态与 `requiredMods` 完全一致并遵循 R27 每帧更新 `wasDown`；当 `tps::ui::IsCapturingHotkey()` 为真时，暂停所有局内热键与 Esc 关面板（仍轮询更新 `wasDown`，并在退出录入态的下一帧对所有 `KeyEdge` 预置 `wasDown = true` 防止新键松手瞬间误触发）。同时经实机 E2E 与反汇编核实，`dk2ml::CaptureGameInput(1)` 仅通过 `GameGUI::IsAnyMenuOpened` 屏蔽地图键，但 `GameInput::CheckKeyboardEvents` 在菜单分支之后仍会处理 `VK_ESCAPE`（弹暂停菜单，见 `0x140142453`）与 `Ctrl+M` 快速重开（见 `0x140142809`）；因此补充绑定可选符号 `GameInput::CheckKeyboardEvents` 并在 Pre-Hook 中于录入态及录入结束后的 3 帧吞键缓冲窗口内返回 `DK2ML_SKIP`，确保按 `Esc` 仅取消改键而不弹游戏暂停菜单、录制 `Ctrl+M` 也不触发原版重开。
  3. **局内 F9 即点即录 + 一键复位 + 冲突提醒**：
     - F9「倍速与设置 → 快捷键一览」新增「分兵/汇合同步点快捷键」交互行：点击「修改快捷键（当前：Ctrl+G）」进入按键录入态（`Esc` 取消），按下任意非纯修饰键即自动捕获其当前 `Ctrl/Shift/Alt` 修饰组合 + 主键、立即生效并自动写盘持久化、弹出双语确认 Toast；旁设「恢复默认」按钮一键恢复 `Ctrl+G`；若用户主动绑定了 `Ctrl+M` / `Ctrl+Shift+M`，下方给出黄色提示说明其与原版 DevMode 快速重开冲突（不强行阻止）。
     - 同步扩展 `VirtualKeyName` 覆盖小键盘数字、常用标点与功能/导航键，并在 Modloader 选项同步开放「分兵/汇合修饰键」与「分兵/汇合主键」双项联动。
     - 面板关闭或切图（`OnMapLoaded`）自动退出录入态，杜绝卡死。

- **v1.2.6 Full In-Game & Modloader Rebinding for Split/Merge Sync Hotkey (English)**:
  - Adds `ModConfig::splitMergeModifiers` bitmask (`1=Ctrl, 2=Shift, 4=Alt`, persisted as `[Hotkeys] SquadSplitMergeModifiers`, default `Ctrl+G`) and `KeyEdge::CheckChord` with exact modifier matching. Exposes one-click live key-combo capture ("Press new combo, Esc to cancel") plus "Reset to Ctrl+G" directly inside the in-game F9 Speed & Settings tab (auto-persisting immediately, pausing gameplay hotkeys via `tps::ui::IsCapturingHotkey()` while keeping R27 edge tracking so the capture keystroke never fires an action, and displaying a non-blocking amber warning if bound to `Ctrl+M`), mirrored in Modloader Options.

### 零打扰后台游戏内端到端测试框架（`tps_e2e_harness`，仅本地测试）
- **背景与目标**：纯无头单测（CTest）与 `symtest` 无法覆盖真实引擎 Hook、OpenGL/ImGui 渲染排版及多状态机流转；传统外部 `SendInput` / `SetCursorPos` 会抢占用户鼠标与前台窗口。经反汇编确认 `DoorKickers2.exe` 不使用 DirectInput/RawInput，全部鼠标/键盘输入经 Win32 `WndProc` 入 `g_pInputQueueRef`，仅在 `WndProc` 鼠标分支调用 `GetForegroundWindow()`（4 处）且全二进制仅 1 处 `GetCursorPos()`；`dk2ml.dll` 仅导入 `GetForegroundWindow`/`GetAsyncKeyState`，`tactical_planning_suite.dll` 仅导入 `GetAsyncKeyState`。
- **架构设计（零发行污染、双向隔离）**：
  1. **本地测试专用驱动 DLL（`tests/e2e/tps_e2e_harness.cpp` + `tests/e2e/e2e_protocol.h/cpp` + `tests/e2e/mod.xml`）**：
     - 通过 `CMakeLists.txt` 的 `TPS_BUILD_E2E` 选项独立编译为 `build/tps_e2e_harness.dll`，绝不被 `tools/package.ps1` / `tools/install.ps1` 打包进发布包或创意工坊；正式 Mod DLL 零修改。
     - **进程内 IAT 输入/焦点隔离**：对进程内 `DoorKickers2.exe`、`dk2ml.dll`、`tactical_planning_suite.dll` 三个模块的 IAT 进行局部替换：
       - `GetForegroundWindow` 返回游戏窗口句柄 `g_gameHwnd`；
       - `GetCursorPos` 返回虚拟测试光标屏幕坐标 `(clientOrigin + virtualPos)`；
       - `GetAsyncKeyState` 仅读取进程内虚拟键表 `g_virtKeys[256]`（用户真实打字与测试按键双向彻底隔离）；
       - `SetForegroundWindow` / `SetFocus` / `SetCursorPos` / `ClipCursor` 置为空操作；`ShowWindow` / `SetWindowPos` 强制 `SW_SHOWNOACTIVATE` / `SWP_NOACTIVATE` 并维持置底/离屏；
       - 窗口附加 `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`，优先调用 `DwmSetWindowAttribute(DWMWA_CLOAK, 1)` 隐形渲染（失败则自动降级移至屏幕外 `(-2800, 0)`）。
     - **真实消息注入**：收到指令后更新虚拟坐标/键表并向 `g_gameHwnd` 投递真实 `WM_MOUSEMOVE` / `WM_LBUTTONDOWN` / `WM_LBUTTONUP` / `WM_RBUTTONDOWN` / `WM_RBUTTONUP` / `WM_MOUSEWHEEL`（带 `ClientToScreen` 屏幕坐标）/ `WM_KEYDOWN` / `WM_KEYUP`（带 `MapVirtualKeyW` 硬件扫描码 `lParam`），使 `DoorKickers2.exe`、`dk2ml` ImGui 与 `tactical_planning_suite.dll` 100% 走真实生产路径。
     - **GPU 显存直采截屏**：IAT Hook `DoorKickers2.exe` 的 `GDI32.dll!SwapBuffers`，在每帧游戏世界与 ImGui 绘制完毕、缓冲区交换前，通过 `glReadPixels(..., GL_BGR_EXT, GL_UNSIGNED_BYTE)` 直接导出 24-bit BMP（零翻转、零第三方库依赖），不受遮挡或隐形状态影响。
     - **AppContainer 安全通道**：复用 `api->GetConfigDir()` 下的文件指令队列（`cmd_<seq>.txt` → `ack_<seq>.json` + `shot_<seq>.bmp` + `ready.json`），零权限/ACL 障碍；同步提供可选引擎状态遥测（`frameCount`、`clientSize`、`isReplaying`、`gameTime`、`gameSpeed` 等）。
  2. **零打扰编排脚本（`tools/e2e_driver.py` + `tools/e2e.ps1`）**：
     - 运行前备份宿主机与沙盒 AC 两处 `options.xml`（`try/finally` 保证异常也 100% 还原并清理临时 `mods_upload/tps_e2e_harness`），临时切为窗口化 `1280x720`（`mode="0"`）、`skipLogo="true"`、`muteInBackground="true"`、`lockCursorInBorderless="false"`。
     - 窗口隐藏在宿主机与进程内双端均优先尝试 `DWMWA_CLOAK`，降级离屏坐标按 `SM_XVIRTUALSCREEN` / `SM_YVIRTUALSCREEN` + `SM_CYVIRTUALSCREEN` 动态计算（适配左侧多屏并保持在 `int16_t` 范围内）；全程记录运行前后用户光标坐标（`initialCursor` / `finalCursor` / `cursorDelta`）及零物理输入计数（`physicalInputCalls == 0`，支持 `--assert-cursor-still` 严格零位移断言），将 BMP 转存 PNG 并校验画面非全黑，同时监控全部候选 `dk2ml` 目录确保新增崩溃日志为 0。
  3. **协议单测（`tests/e2e/test_e2e_protocol.cpp`）**：覆盖指令解析、归一化坐标映射、扫描码 `lParam` 打包、虚拟键/修饰符状态机与 BMP 编码校验。

- **Zero-Disturbance Background In-Game E2E Test Harness (`tps_e2e_harness`, Local-Only, English)**:
  - Builds a separate test-only `dk2ml` plugin (`build/tps_e2e_harness.dll`, excluded from `dist/` and Workshop) that patches process-local Win32 IAT entries across `DoorKickers2.exe`, `dk2ml.dll`, and `tactical_planning_suite.dll` (`GetForegroundWindow`, `GetCursorPos`, `GetAsyncKeyState`, `SetForegroundWindow`, `SetFocus`, `SetCursorPos`, `ClipCursor`, `ShowWindow`, `SetWindowPos`, and `GDI32!SwapBuffers`) while cloaking/off-screening the windowed muted game (`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` + `DWMWA_CLOAK` / off-screen fallback). Commands flow over an AppContainer-safe file channel in `api->GetConfigDir()`, injecting real Win32 mouse/keyboard messages (with hardware scan codes and `ClientToScreen` wheel coords) and capturing true GPU frames via `glReadPixels` before `SwapBuffers`, leaving the user's physical mouse, keyboard, and foreground focus 100% untouched.
