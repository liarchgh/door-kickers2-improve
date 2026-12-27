# 测试用例与验收清单 / Test Cases & Verification Matrix

本文档记录 **战术规划增强套件（Tactical Planning Suite）** 的全部自动化单元测试用例、PDB 符号干跑校验以及实机沙盒/联机验收用例。

## 1. 自动化验证总览（中文）

运行命令：`.\tools\test.ps1`（构建 Release DLL 并运行 CTest 全套 8 个 C++17 测试可执行程序）。

| # | 测试套件 | 源文件 | 用例数 | 断言数 | 覆盖模块与目标 | 状态 |
|---|---|---|---:|---:|---|---|
| 1 | `test_net_bus` | `tests/test_net_bus.cpp` | 27 | 1,339 | 联机扩展协议帧、CRC32、分片重组、Peer 握手与定向掩码 | PASS |
| 2 | `test_plan_staging` | `tests/test_plan_staging.cpp` | 8 | 649 | 路线暂存 JSON 编解码（含 `hasNativeFirst` 及 v1.0 兼容）、防路径穿越、联机本地过滤 | PASS |
| 3 | `test_plan_history` | `tests/test_plan_history.cpp` | 14 | 502 | 规划撤销/重做历史栈、64 位 FNV-1a 确定性指纹、基线去重与 50 步容量钳制 | PASS |
| 4 | `test_multi_action` | `tests/test_multi_action.cpp` | 28 | 3,177 | 单点多顺序操作队列、原生首项 `hasNativeFirst` 接管与晋升、`MAQ2`/`MAQ1` 联机编解码 | PASS |
| 5 | `test_squad_formation` | `tests/test_squad_formation.cpp` | 15 | 4,747 | 编队管理、V2 弧长平滑队形（84 点抖动转弯/出发前向汇入/窄门渐收）、分支保留与选人 | PASS |
| 6 | `test_sync_points` | `tests/test_sync_points.cpp` | 20 | 2,137 | 单向等待/多人屏障/延时同步、X-Z 地面到达半径、自死锁拦截 | PASS |
| 7 | `test_speed_and_hover` | `tests/test_speed_and_hover.cpp` | 40 | 633 | 倍速档位与权限控制、悬停命中、沿线状态推演与插值 ETA | PASS |
| 8 | `test_i18n` | `tests/test_i18n.cpp` | 5 | 1,019 | 296 条中英双语词条完备性、UTF-8 校验、动态快捷键格式串与标签映射 | PASS |
| — | **总计** | **8 套测试套件** | **157** | **14,203** | **全量核心逻辑、V2 平滑算法与协议编解码** | **100% PASS** |

---

## 2. 单元测试用例明细

### 2.1 `test_net_bus` — 联机扩展协议总线（27 用例 / 1,339 断言）
1. `IsModFrameRequiresExactMagicPrefix`：校验 `\x01TPS\x02` 魔数头严格匹配与空指针保护。
2. `EncodeFrameProducesVersionedCompactWireFormat`：验证版本、消息类型、发件人索引与 CRC32 线格式。
3. `RoundTripsEveryMessageTypeAndSenderIndex`：遍历全部消息类型（1..8）与客户端索引（0..3）往返一致。
4. `RoundTripsSpecialCharactersAndUtf8ByteExact`：验证 `\r`、`\n`、`\0`、`|`、`\` 与中文 UTF-8 无损转义。
5. `EncodeFrameRejectsInvalidEnvelopeFields`：非法版本/类型/发件人编码拒绝。
6. `DecodeFrameRejectsCorruptionAndMalformedFields`：篡改 CRC、截断字段、越界类型均安全拒绝。
7. `OversizedFramesAreRejected`：超长单帧上限拦截。
8. `NormalChatPassesThroughBothHooks`：普通玩家聊天消息不被服务端/客户端钩子误吞。
9. `SingleplayerBroadcastDispatchesLocallyOnly`：单机模式本地同步分发，不触发网络传输。
10. `AllHandlersForTypeFireInRegistrationOrder`：同类型多监听器按注册顺序触发。
11. `ResetClearsSessionStateButKeepsHandlersAndTransport`：`Reset()` 仅清空会话状态与 Peer 集合，保留回调。
12. `CoopClientBroadcastUsesTransportWithoutLocalDispatch`：联机客机发送走传输层，不产生本地重复触发。
13. `CoopHostBroadcastSendsAndLoopbackFiresOnce`：联机房主发送并确保回环仅执行一次。
14. `CoopBroadcastRejectsInvalidTypesAndMissingTransport`：缺少传输回调或非法类型安全返回。
15. `HandleIncomingServerChatConsumesAndTracksPeers`：Host 消费控制帧并记录已握手 Peer。
16. `HandleIncomingClientChatConsumesAndTracksPeers`：客机消费中继帧并记录远端 Peer。
17. `HelloHandshakeAndRemotePeerMask`：`Hello` 握手流程与远端 Peer 掩码构建。
18. `GetModdedPeerMaskExcludesLocalClientIndex`：掩码与计数严格排除本机 `localClientIndex`。
19. `HelloAckRepliesOnceAndNeverLoops`：收到远端 `v1` 仅回复一次 `v1_ack`，不触发死循环。
20. `EncodeChunkedFramesSingleAndMultiFrameWireFormat`：短负载单帧、长负载自动拆片。
21. `ChunkedFramesRespectBudgetForEscapedPayload`：含大量转义字符的负载仍严格受限于每片字节预算。
22. `ChunkEncoderRejectsUnencodablePayloads`：超出 32 片上限等不可编码载荷拒绝。
23. `CoopBroadcastChunksLargePayloadAndReassemblesOutOfOrder`：大负载分片发送与乱序重组还原。
24. `ServerChatHookReassemblesChunksForObservedSender`：服务端按真实发件人索引重组分片。
25. `ChunkReassemblyIsKeyedBySenderAndMsgId`：不同发件人/消息 ID 分片互不串扰。
26. `ChunkReassemblyRejectsInvalidBoundsAndAcceptsThirtyTwoChunks`：边界校验与满 32 片重组通过。
27. `ChunkBuffersEvictOldestBeyondSixteenActive`：超过 16 个活跃分片缓冲时按 LRU 淘汰最旧缓冲。

### 2.2 `test_plan_staging` — 规划路线暂存与读取（8 用例 / 644 断言）
1. `serialize_deserialize_roundtrip`：完整 `StagedPlan`（中文/Emoji/干员路径/全字段原生动作/多操作队列/同步规则/5 种队形/分支/单人分配）JSON 往返。
2. `unicode_escapes_and_bom`：UTF-8 BOM、`\uXXXX` 与代理对转义解析。
3. `corrupted_input_rejected`：损坏 JSON、截断、错误版本号、非法 UTF-8、越界数值与深层嵌套拒绝。
4. `path_traversal_sanitization`：`..`、斜杠、冒号及 Windows 保留设备名（`CON`/`NUL` 等）路径清洗。
5. `file_storage_lifecycle`：按地图隔离保存、列表排序（`quick_1..5` 优先，后接命名槽）、覆盖与删除。
6. `capture_local_only_coop`：联机暂存仅采集 `localControlled == true` 的本机干员及关联数据。
7. `single_trooper_recall_filtering`：仅读取指定单名干员路线与队列时的过滤一致性。
8. `active_quick_slot_clamping`：快速槽索引严格钳制在 `0..4`。

### 2.3 `test_multi_action` — 单点多顺序操作队列（19 用例 / 2,444 断言）
1. `empty_and_reset`：空状态与重置校验。
2. `append_sequence`：同一点顺序追加 4 步连招（蹲伏 → 换弹 → 闪光弹 → 踢门）。
3. `queue_ordering`：多干员多路径点按 `(trooperId, wpIndex)` 确定性排序。
4. `explicit_ids_and_monotonic_allocator`：显式 ID 与单调非零 ID 分配器。
5. `append_resets_completed`：向已完成队列追加新动作时复位 `completed` 状态。
6. `remove_and_active_index`：删除任意位置项时安全修正 `activeIndex`。
7. `remove_erases_empty_queue`：删空队列自动移除节点条目。
8. `move_up_down_and_boundaries`：上下调整执行顺序及首尾越界保护。
9. `clear_trooper_queues`：清空指定干员全部队列。
10. `clear_queue_isolation`：单点 `ClearQueue(trooperId, wpIndex)` 仅清当前点，不影响同干员其他点。
11. `replace_all_and_resync`：整体替换后同步 ID 分配器上限。
12. `should_hold_conditions`：未到达锚点半径不驻停、到达 X-Z 地面平面半径内驻停（忽略 Y 高度）、全部完成后释放。
13. `pending_mount_lifecycle`：`TryConsumePendingMount` 到达锚点时一次性产出首项且不重复挂载。
14. `pending_mount_invalidation`：队列编辑/重置后失效旧挂载标记。
15. `execution_lifecycle`：逐项调用 `OnMountedActionCompleted` 映射全部 `RawActionWP` 字段并在末项后释放。
16. `execution_isolation`：多干员、多节点并发执行互不干扰。
17. `codec_round_trip_all_fields`：NetBus 编解码全字段与浮点位精确往返。
18. `codec_runtime_continuation`：执行中途同步队列后继续无缝推进。
19. `codec_malformed_payloads`：畸形载荷拒绝且不破坏现有状态。

### 2.4 `test_squad_formation` — 组队协同行动（11 用例 / 671 断言）
1. `TestSquadManagement`：创建/删除编队、`Ctrl+Click` 切换成员、单干员仅隶属单一编队不变量。
2. `TestFormationLocalOffsets`：纵队、双列纵队、横队、楔形、交错纵队 5 种队形相对偏移与间距钳制。
3. `TestFormationPathGeometry`：直线与转弯切线/法向量在 X-Z 地面平面投影与 Y 高度保持。
4. `TestObstacleAvoidance`：障碍阻挡时偏移收缩（`0.5x` / `0.25x`）、最近空点吸附及安全回退领队路径。
5. `TestSplitAndMergeSegments`：标记 Split/Merge 分支段与自动屏障 `mergeSyncId` 持久化。
6. `TestSplitPathPreservation`：重算队形路径时保留 Split 区间内各队员既有独立路径，区间外正常应用队形。
7. `TestSingleOperatorRecognition`：识别全部 19 种单人交互动作类型。
8. `TestOperatorSelection`：按背包装备匹配（+100）、距离、生命值与顺位综合打分自动选人。
9. `TestSingleOpAssignments`：手动/自动单人分配记录增改查。
10. `TestNetBusCodecRoundTrip`：编队全字段 NetBus 编解码往返。
11. `TestNetBusCodecRejectsMalformed`：畸形编队载荷拒绝。

### 2.5 `test_sync_points` — 多种自定义同步点（20 用例 / 2,137 断言）
1. `AuthoringAndRuleLifecycle`：规则创建、查询、删除与单调 `syncId`。
2. `CreationEdgeCasesAndDelayClamping`：空参与者拒绝与 0~10,000ms 延时钳制。
3. `ReplaceAllRulesAndIdContinuation`：替换规则并延续 ID 分配。
4. `WaitForTargetOneWayDependency`：单向依赖（A 等 B 到达 Q，B 不被阻塞）。
5. `WaitForTargetMultipleTriggersAndStickyArrival`：多触发者与触发者走过节点后到达状态粘滞。
6. `WaitForTargetRejectsSelfDeadlock`：拒绝同干员 `waiterWp <= triggerWp` 自死锁且不消耗 ID。
7. `SpatialArrivalAtInitialWaypointRequiresRadius`：初始节点 `wpIndex=0` 需进入 X-Z 地面到达半径（忽略 Y 高度）才算到达。
8. `SpatialArrivalRadiusBoundaryAndStickyBarrier`：自定义半径精确边界、超越节点即到达、到达粘滞。
9. `ShouldTrooperWaitAtRequiresPhysicalArrivalAtNode`：等待者仅在物理抵达锚点 X-Z 半径内时驻停，不提前冻结。
10. `AllReachBarrierThreeTroopers`：3 名干员分时到达，末位到达同帧同时释放全部 3 人。
11. `DelayAfterSync`：满足条件后精确延时释放（例 `t=1000ms + 1500ms -> 2499ms` 仍等待，`2500ms` 释放）。
12. `DelayClampAtRuntimeAndMultipleReleases`：运行时延时边界与同帧多规则同时释放。
13. `MarkRuleReleasedAndSkipReleased`：客机接收 Host 释放广播及已释放规则跳过。
14. `ProgressCounting`：`WaitForTarget` 与 `AllReachBarrier` 的 `arrived/required` 进度统计。
15. `CodecEmptyAndResetPayload`：空规则集编解码。
16. `CodecRoundTripAllFields`：全字段 NetBus 往返。
17. `CodecRoundTripRuntimeStates`：运行时到达/释放时间戳往返。
18. `CodecLabelEscaping`：含特殊字符/中文标签转义。
19. `CodecRejectsMalformedPayloads`：校验和错误、截断与非法字段拒绝。
20. `UnknownModeRuleNotReleased`：未知模式规则安全兜底。

### 2.6 `test_speed_and_hover` — 倍速模式与悬停状态推演（40 用例 / 633 断言）
- **倍速模块（18 项）**：7 档预设升降与首尾钳制、目标倍率钳制、`1x <-> 自定义倍速` 一键切换、暂停/回放/原版 `L` 慢动作优先级覆盖、联机 3 种权限策略（仅房主/房主主导/任意玩家）、NetBus 倍速编解码与越界拒绝。
- **悬停状态模块（22 项）**：屏幕空间点到线段精确命中与超出半径未命中、多干员多路段最近段选择、投影失败保护、结合 `currentWpIndex` 跳过已走过路段与已执行切换、蹲伏/奔跑互斥切换、静音/等待/速度同步切换、`ACTION_HIDE` 隐蔽恢复与破门/投雷等大噪音动作破隐、朝向模式、GoCode、多操作队列徽章、自定义同步点 ID 关联，以及按命中参数 `t` 精确插值距离与姿态相关 ETA。

### 2.7 `test_i18n` — 中英双语本地化（5 用例 / 789 断言）
1. `TestCompleteness`：校验全部 269 条词条在英文与简体中文中均非空、无重复键且为合法 UTF-8。
2. `TestOverlayWiringStrings`：验证所有面板、按钮、悬浮提示、命名槽位与警告提示键存在且中英文区分明确。
3. `TestAutoLanguageAndSwitching`：验证 `Auto` 模式跟随游戏中文环境检测及手动 `ZhCN <-> EnUS` 切换。
4. `TestActionTypeLabels`：验证 `eActionType` 全枚举区间（`0..50`）双语标签及未知值回退。
5. `TestFormationAndSyncLabels`：验证全部 5 种队形与 2 种同步模式双语标签。

---

## 3. 引擎级与实机验收用例

| 编号 | 验收类型 | 验证方式 | 预期结果 | 实测结论 |
|---|---|---|---|---|
| E2E-01 | 真实 PDB 符号干跑 | `symtest.exe <GameDir> build/tactical_planning_suite.dll` | 全部函数/字段/枚举/Esc 按钮解析成功，`plugin init returned 0` (exit 0) | PASS |
| E2E-02 | 官方沙盒权限探针 | `DoorKickers2_sandbox.exe --probe` | 0 unexpected results，exit 0 | PASS |
| E2E-03 | 实机沙盒加载 | 启用本地 Mod 后启动 `DoorKickers2_sandbox.exe`，检查 `dk2ml.log` | `sandbox: on`、`loaded tactical_planning_suite.dll`、`Esc-menu button 0 added (TPS)`、0 崩溃日志 | PASS |
| E2E-04 | 全仓脱敏审计 | 扫描全部 tracked 文本文件与 git 提交作者/邮箱 | 0 敏感路径/域名/个人信息命中 | PASS |
| E2E-05 | 局内单人实机全功能验收 | 启动 `DoorKickers2_sandbox.exe` 进入 4 人关卡，实机逐项测试中文/英文 UI 渲染与切换、跨重启规划暂存与读取、单点多顺序动作（蹲伏+冲刺）执行、Ctrl+点击编队与双列队形白线生成行进、自定义同步点等待与绿灯放行、2.0x 倍速与 1.0x 复位、悬停路线动态状态与 ETA 预览 | 全部 6 项功能、中英文 UI 渲染与实机运行均正常，0 死锁、0 崩溃日志 | PASS |
| E2E-06 | 双人联机远程协同复测 | 两台 Steam 客户端联机房间内验证 NetBus 握手、倍速权限同步、自定义同步点/编队/多操作广播 | 两端同步一致、聊天框零原始帧污染（协议与中继逻辑已通过 `test_net_bus` 27 项单测与主机反汇编核验） | 待双机联机复测 |
| E2E-07 | 图形化一键前置安装器验证 | 运行 `one_click_setup.ps1 -SelfTest` 及双击 `一键安装前置_OneClickSetup.bat` 实机截图校验 DPI 缩放与中文渲染 | 自动定位 Steam 游戏目录、免限流拉取 GitHub 官方最新 `dk2ml` v2.1.0、安装校验与一键卸载全通过，4K 高 DPI 界面无裁切无乱码 | PASS |
| E2E-08 | v1.1 场内多操作融合、V2 平滑组队、撤销与 4K 图标实机验收 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」规划模式，实机测试：1) 对已有蹲伏节点直接圆环追加换弹+冲刺并验证右侧无重叠顺序迷你图标及实机连续执行；2) `Alt+左键` 组队瞬间生成平滑纵队、切换楔形队实时刷新、`Ctrl+Z` 一键原子回退；3) F9 调低透明度至 0.41 并缩窄窗口校验自适应排版；4) 悬停路线核对全部状态/动作图标与文本精准同行对齐 | 全部 5 项 v1.1 升级实机截屏与运行验证 100% 通过，0 死锁、0 图标漂移、0 崩溃日志 | PASS |

---

## 4. Test Cases Summary (English)

Run `.\tools\test.ps1` to build the Release DLL and execute all 8 standalone C++17 unit test suites via CTest (**157 test cases, 14,203 checks, 0 failures**):

- **`test_net_bus` (27 tests / 1,339 checks)**: Magic framing (`\x01TPS\x02`), IEEE CRC32, escaping/UTF-8, chat pass-through, singleplayer vs co-op dispatch, `Hello`/`v1_ack` non-looping handshake, remote peer mask excluding local client, automatic chunking (up to 32 chunks), out-of-order reassembly, and 16-buffer LRU eviction.
- **`test_plan_staging` (8 tests / 649 checks)**: Dependency-free JSON round-trip (UTF-8/Chinese, waypoints, full native actions, multi-action queues including `hasNativeFirst` with v1.0 compatibility, sync rules, squads), malformed input rejection, path traversal & Windows reserved-name sanitization, per-map slot lifecycle, co-op local-only capture, single-trooper recall filtering, and quick-slot clamping.
- **`test_plan_history` (14 tests / 502 checks)**: Local-only trooper snapshot filtering/sorting, deterministic 64-bit FNV-1a fingerprinting, baseline deduplication, 50-step capacity clamping, and Undo/Redo stack transitions.
- **`test_multi_action` (28 tests / 3,177 checks)**: Sequential queueing on a single waypoint, native Action #1 preservation (`hasNativeFirst`), seamless `OnNativeFirstActionCompleted` handoff, planning-mode promotion, `MAQ2` codec with `MAQ1` backward compatibility, X-Z ground-plane spatial hold radius, and sequential execution advancement.
- **`test_squad_formation` (15 tests / 4,747 checks)**: Squad management, V2 arc-length smooth routing (84-point jittered 90° L-route without reversals, forward origin blend-in without U-turns, narrow doorway corridor tuck & recovery, secondary closest-clear snapping), split path preservation, 19 single-operator action recognition, equipment/distance/health operator scoring, and NetBus codec.
- **`test_sync_points` (20 tests / 2,137 checks)**: One-way Wait-For-Target, 3-trooper All-Reach Barrier, post-arrival delay, X-Z ground-plane arrival radius (ignoring Y elevation), self-deadlock rejection, sticky arrival, progress counting, and NetBus codec.
- **`test_speed_and_hover` (40 tests / 633 checks)**: Speed presets/clamping/toggle, pause/replay/vanilla slow-mo precedence, co-op speed permissions, screen-space segment hit testing, `currentWpIndex`-aware path state simulation, and interpolated distance/ETA.
- **`test_i18n` (5 tests / 1,019 checks)**: Completeness & UTF-8 validity across all 296 bilingual keys, `Auto`/manual language switching, dynamic hotkey formatting, and full `eActionType`/formation/sync-mode labels.

Engine & live in-mission gates verified: real `DoorKickers2.pdb` `symtest.exe` dry-run (exit 0), `DoorKickers2_sandbox.exe --probe` (0 unexpected results), live sandboxed `DoorKickers2_sandbox.exe` in-mission verification of all v1.0 & v1.1 features (in-world multi-action fusion + sequential execution, `Alt+Click` instant smooth V2 formation + live Wedge switch + atomic `Ctrl+Z` undo, resizable/translucent F9 panel at 0.41 opacity, and pixel-aligned native/vector hover tooltip icons on 4K display; 0 deadlocks, 0 crash reports), and zero-hit repository sanitization audit. Two-client remote co-op session testing remains open for a live 2-PC co-op playtest (protocol & relay verified by 27 `test_net_bus` tests and binary disassembly).
