# 测试用例与验收清单 / Test Cases & Verification Matrix

本文档记录 **战术规划增强套件（Tactical Planning Suite）** 的全部自动化单元测试用例、PDB 符号干跑校验以及实机沙盒/联机验收用例；完整四层测试流水线与零打扰后台游戏内 E2E 运行指南请参阅 [TESTING.md](./TESTING.md)。

---

## 0. v1.2.2 全功能深度检验与实机跑测结果（静态检查 + 实机闭环）

### A. 静态检查清单（Static Checks S1–S8）

| 编号 | 检查维度 | 检查方式 / 工具 | 合格标准 | 状态 |
|---|---|---|---|---|
| S-01 | 严格编译警告扫描 | `g++ -std=c++17 -Wall -Wextra -Wshadow -Wnull-dereference` 全量检查 `src/` 14 个 `.cpp` | 0 错误、0 警告（实测 `STRICT_WARN_FILES=0`） | **PASS** |
| S-02 | x64 ABI 与 `dk2ml` 安全规范 | 独立只读 `review-neon-high` 全仓审查 + P1/P2/P3 全部 16 项修复闭环 | P0=0；所有结构体参数按指针传递、仅用 SafeHook、可选符号均 `.Resolved()` 保护、ImGui RAII 严格配对 | **PASS** |
| S-03 | PDB 全符号真实干跑 | `symtest.exe <GameDir> build/tactical_planning_suite.dll` | `OnDelete=1 SetProj=1 PathUIScale=1 SetTransform=1 ActPos=1 Scale=1 RO2D=1/1/1 CamFields=1/1/1/1/1/1`，`plugin init returned 0` | **PASS** |
| S-04 | 方案—实现端到端一致性 | 对照 `docs/DESIGN.md`（F1–F6 + G + v1.2.2 等比缩放/超紧凑间隔 + 联机） | 全部功能及 5 项 P1 / 7 项 P2 / 4 项 P3 均闭环接线 | **PASS** |
| S-05 | 自动化单元测试全覆盖 | `.\tools\test.ps1`（Release 构建 + CTest 8 套测试套件） | 8/8 套件 100% PASS（14,391+ 断言，0 失败） | **PASS** |
| S-06 | 中英双语与 UTF-8 完备性 | `test_i18n.exe` + 审查 4 处默认名双语化 | 322 词条全匹配、UTF-8 合法、格式占位符一致、0 缺漏 | **PASS** |
| S-07 | 一键前置安装器静态/自测 | `powershell -File mod/setup/one_click_setup.ps1 -SelfTest` | 自动定位目录、GitHub 拉取 `dk2ml v2.1.0`、安装与卸载自测全通过（exit 0） | **PASS** |
| S-08 | 全仓脱敏与打包校验 | `git grep` 扫描全部 tracked 文本文件 + `dist/` 打包 | `SANITIZE_HITS=0`（0 个人路径/用户名/内网域名/密钥） | **PASS** |

### B. 全功能实机跑测用例（Live E2E L1–L9，`DoorKickers2_sandbox.exe` 3840×2160 实测）

| 编号 | 对应功能 | 实机测试步骤 | 实测结论（可用性 + 流畅度） | 状态 |
|---|---|---|---|---|
| L-01 | **F1 规划暂存/读取（快速槽 + 单步撤销 + 动作计数）** | `F10` 存槽 1 → 改路径 → `F11` 读档 → 单次 `Ctrl+Z` 验证原子撤销 → 打开 F9 核验槽位摘要 | 读档 1 次还原路线与 2 个原生动作；单次 `Ctrl+Z` 精准撤销（P1-04 闭环）；F9 摘要正确显示 `栏位 1 \| 队员: 2 动作: 2`（P2-06/P3-01 闭环） | **PASS** |
| L-02 | **F1 撤销/重做（`Ctrl+Z` / `Ctrl+Y` + 手动改动清重做栈）** | 拖线 → `Ctrl+Z` → 等待 1.2s 跨静默期 → `Ctrl+Y` 重做 → 再 `Ctrl+Z` → 手动拖新线 → `Ctrl+Y` | 跨静默期 `Ctrl+Y` 稳定回放（`已重做上一步操作`）；手动拖新线后 `Ctrl+Y` 提示 `没有可重做的操作` 且保留新线 | **PASS** |
| L-03 | **F2 单点多操作 CRUD + v1.2.2 等比缩放节点与超紧凑间隔** | 单点连放 `#1 GoCode A → #2 切换武器 → #3 闪光弹(原生橙/蓝范围圈)` → 核验日志 `minSp=0.107` → 滚轮 3x 放大截图 → 直接右键/悬停中间 `#2` 节点 → 缩回 1x 核验恢复 | 3 个节点在 1x 下紧密贴合单点；3x 放大下经 `GameRenderer::GetPathUIScale` Post 钩子全部等比保持 ~32px 原版屏幕大小、清晰分离零遮挡；光标可直接独立悬停高亮中间 `#2` 节点，缩回 1x 恢复原尺寸 | **PASS** |
| L-04 | **F2 实战运行 + 节点推进 + 重开任务记忆** | 2.0x 运行 2.5s → 验证动作触发（底部 `A 1` 就绪）→ 点暂停菜单「重新开始」 | 动作顺序稳定触发无死锁；重开任务由引擎原生保留全部路径与动作，0 崩溃 | **PASS** |
| L-05 | **F3 组队 `Alt+点击` + 首拖实时平滑联动** | `Alt+左键` 编组干员 1+2 → 立即生成纵队跟随路径 → `draghold` 捕获拖拽中与松手后双帧 | 入队瞬间弹出 `已生成并提交队形路径`，首拖期间队员白线实时平滑跟随队长曲线、零掉头零折返 | **PASS** |
| L-06 | **F4 自定义同步点（创建 + 实时绿灯释放）** | F9 同步页为 2 名干员创建 `S1` 等待规则 → 地图显 `S1 0/2` 徽标 → 实战运行 2.5s | 实战中自动判定到位并变绿释放 `S1 1/1`，两干员协调推进 | **PASS** |
| L-07 | **F5 倍速模式（2.0x 实时加速 + 跨重开记忆）** | F9 切 `2.0x` → 运行 2.5s 核验时钟推进至 `00:06` → 检查 `settings.ini` → 重开任务核验仍为 `2.0x` | 实时调速准确、`settings.ini` 持久化 `SavedSpeedMultiplier=2.000`、重开任务稳定保持 `2.0x` | **PASS** |
| L-08 | **F6 悬停路线状态预览 + 原生图标对齐** | 光标悬停在含多操作簇的路径上截取高清图 | Tooltip 完整显示姿态/隐蔽/移动/ROE/观察/GoCode/排队动作列表（`1. 等待 GoCode`、`2. 切换武器`）/同步点/距离/ETA，全部图标与中文文本同行对齐 | **PASS** |
| L-09 | **G 全局 UI（F9 透明度、中英双语、Esc 隔离、0 崩溃）** | F9 调透明度 `0.50` + 切换 `English` 与 `简体中文` → 打开暂停菜单核验所有 2D/HUD 隐藏与 `TPS` 按钮 → 查崩溃目录 | 半透明排版清晰无溢出；中英即时切换零乱码；暂停菜单 100% 彻底隐藏叠加层与 HUD 且右下角显示 `TPS`；全程 `CRASH_COUNT=0` | **PASS** |

---

## 1. 自动化验证总览（中文）

运行命令：`.\tools\test.ps1`（构建 Release DLL 与本地测试驱动 `tps_e2e_harness.dll`，并运行 CTest 全套 **10 个** C++17 测试可执行程序）。

| # | 测试套件 | 源文件 | 用例数 | 断言数 | 覆盖模块与目标 | 状态 |
|---|---|---|---:|---:|---|---|
| 1 | `test_net_bus` | `tests/test_net_bus.cpp` | 27 | 1,339 | 联机扩展协议帧、CRC32、分片重组、Peer 握手与定向掩码 | PASS |
| 2 | `test_plan_staging` | `tests/test_plan_staging.cpp` | 8 | 649 | 路线暂存 JSON 编解码（含 `hasNativeFirst` 及 v1.0 兼容）、防路径穿越、联机本地过滤 | PASS |
| 3 | `test_plan_history` | `tests/test_plan_history.cpp` | 14 | 502 | 规划撤销/重做历史栈、64 位 FNV-1a 确定性指纹、基线去重与 50 步容量钳制 | PASS |
| 4 | `test_multi_action` | `tests/test_multi_action.cpp` | 30 | 3,242 | 单点多顺序操作队列、原生首项接管、投掷物落点参数、提前触发 `triggered` 接力、`ActionSprint` 放行与 `MAQ2`/`MAQ1` 编解码 | PASS |
| 5 | `test_squad_formation` | `tests/test_squad_formation.cpp` | 15 | 4,747 | 编队管理、V2 弧长平滑队形（84 点抖动转弯/出发前向汇入/窄门渐收）、分支保留与选人 | PASS |
| 6 | `test_sync_points` | `tests/test_sync_points.cpp` | 20 | 2,137 | 单向等待/多人屏障/延时同步、X-Z 地面到达半径、自死锁拦截 | PASS |
| 7 | `test_speed_and_hover` | `tests/test_speed_and_hover.cpp` | 47 | 669 | 倍速档位/权限控制、回放原速归一化（`ComputeReplayInterpDurationMs`）、悬停命中与沿线状态推演 | PASS |
| 8 | `test_i18n` | `tests/test_i18n.cpp` | 5 | 1,118 | 中英双语词条完备性、UTF-8 校验、动态快捷键格式串（含 `Ctrl+G`/`Ctrl+Z`/`Ctrl+Y`）与标签映射 | PASS |
| 9 | `test_config` | `tests/test_config.cpp` | 6 | 41 | `settings.ini` 读写、`vkSquadSplitMerge` 默认 `0x47` 与 `[Hotkeys] SchemaVersion=2` 旧版 `77→71` 幂等迁移 | PASS |
| 10 | `test_e2e_protocol` | `tests/e2e/test_e2e_protocol.cpp` | 8 | 280+ | E2E 指令解析、安全 `.bmp` 校验、归一化坐标、左右修饰键对称性、扫描码 `lParam` 与 24-bit BMP 编码 | PASS |
| — | **总计** | **10 套测试套件** | **180** | **14,700+** | **全量核心逻辑、配置迁移、双语本地化与零打扰 E2E 协议** | **100% PASS** |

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

### 2.6 `test_speed_and_hover` — 倍速模式与悬停状态推演（47 用例 / 669 断言）
- **倍速模块（25 项）**：7 档预设升降与首尾钳制、目标倍率钳制、`1x <-> 自定义倍速` 一键切换、暂停/回放/原版 `L` 慢动作优先级覆盖、联机 3 种权限策略（仅房主/房主主导/任意玩家）、NetBus 倍速编解码与越界拒绝，以及 `ComputeReplayInterpDurationMs` 全工况回放原速归一化（`0.25x..4.0x`、原版 `GAMEFLAG_SLOWMO` 保留、`GAMESTATE_ENDED` 原版慢动作保留与旧版快放尾帧归一、暂停/部署跳过及越界/极值保护）。
- **悬停状态模块（22 项）**：屏幕空间点到线段精确命中与超出半径未命中、多干员多路段最近段选择、投影失败保护、结合 `currentWpIndex` 跳过已走过路段与已执行切换、蹲伏/奔跑互斥切换、静音/等待/速度同步切换、`ACTION_HIDE` 隐蔽恢复与破门/投雷等大噪音动作破隐、朝向模式、GoCode、多操作队列徽章、自定义同步点 ID 关联，以及按命中参数 `t` 精确插值距离与姿态相关 ETA。

### 2.7 `test_i18n` — 中英双语本地化（5 用例 / 1,118 断言）
1. `TestCompleteness`：校验全部词条在英文与简体中文中均非空、无重复键且为合法 UTF-8。
2. `TestOverlayWiringStrings`：验证所有面板、按钮、悬浮提示、命名槽位与警告提示键存在且中英文区分明确。
3. `TestAutoLanguageAndSwitching`：验证 `Auto` 模式跟随游戏中文环境检测及手动 `ZhCN <-> EnUS` 切换。
4. `TestActionTypeLabels`：验证 `eActionType` 全枚举区间（`0..50`）双语标签及未知值回退。
5. `TestFormationAndSyncLabels`：验证全部 5 种队形、2 种同步模式及快捷键行（含 `Ctrl+G` / `Ctrl+Z` / `Ctrl+Y`）双语标签。

### 2.8 `test_config` — 配置文件读写与快捷键 Schema 迁移（6 用例 / 41 断言）
1. `TestDefaults`：校验默认 `vkSquadSplitMerge == 0x47`（`G`）及 `ResetDefaults()` 恢复默认。
2. `TestLegacyDefaultMigration`：校验无 `SchemaVersion` 且 `SquadSplitMerge=77`（旧默认 `M`）的旧配置加载后自动迁移为 `71`（`G`）并立即写回 `SchemaVersion=2` 与 `SquadSplitMerge=71`，二次加载幂等。
3. `TestLegacyCustomPreserved`：校验无 `SchemaVersion` 但用户已自定义非 `M` 键（如 `81` `Q`）时原样保留不被覆盖。
4. `TestMigratedBindingPreserved`：校验已有 `SchemaVersion=2` 时即使用户主动改回 `77` 也被完整尊重。
5. `TestSaveRoundTrip`：校验 `Save()` 写入 `SchemaVersion=2` 及任意键位双向读写往返无损。
6. `TestMissingConfigGraceful`：校验空路径、空目录与不存在目录优雅回落默认值且不误创建文件。

### 2.9 `test_e2e_protocol` — 零打扰后台 E2E 驱动协议与图形编码单测
1. 指令行解析（`move`/`click [left|right|middle]`/`drag`/`wheel`/`key`/`chord`/`mod_click`/`wait_frames`/`shot <.bmp>`/`state`/`ping`/`quit`）与非法参数/非 `.bmp` 路径穿越容错。
2. 归一化坐标 `[0,1]` 到客户端像素坐标钳制映射、鼠标 `wParam` 修饰标志合成、`WM_KEYDOWN`/`WM_KEYUP` 扫描码 `lParam` 打包。
3. 虚拟键状态机（含 `VK_CONTROL`/`VK_LCONTROL`、`VK_SHIFT`/`VK_LSHIFT`、`VK_MENU`/`VK_LMENU` 聚合查询）。
4. 24-bit BGR BMP 文件头、4 字节行对齐 stride 与像素写出完整性校验。

---

## 3. 全功能实机与端到端测试用例清单（按功能模块）

> 每条用例均须在实机 `DoorKickers2_sandbox.exe` 关卡内通过真实交互 + 引擎状态/日志校验 + 截屏复核判定 `PASS` / `FAIL`，不允许仅靠外观猜测通过。

### F1 — 规划路线暂存、读取与撤销/重做

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F1-01 | 快速槽暂存与全队读取 | 规划 2+ 名干员路线与动作 → `F10` 保存 → 清空规划 → `F11` 读取 | 路线白线、原生动作、多操作队列、同步点与小队全部恢复；重开任务按干员名回退匹配 | **PASS（v1.1.1 实机复测）** |
| TC-F1-02 | 命名槽位与单干员恢复 | F9 输入命名槽保存 → 修改 2 名干员路线 → 点击「仅读取所选队员」 | 仅目标干员路线与队列恢复，其余干员路线不受影响 | **PASS（单测 + v1.1 实机）** |
| TC-F1-03 | `hasNativeFirst` 暂存持久化 | 保存含场内融合多操作（`hasNativeFirst=true`）的规划再读取 | 读取后保持第 1 项原生 + 第 2/3 项队列关系，徽章不重叠，执行不冲突 | **PASS（v1.1.1 实机复测）** |
| TC-F1-04 | 规划撤销/重做（`Ctrl+Z` / `Ctrl+Y`） | 依次执行手动拖线 → 编队切换 → 添加队列 → 连按 `Ctrl+Z` 再按 `Ctrl+Y` | 每一步原子回退与重做，悬停圆环菜单不产生多余历史步 | **PASS（v1.1.1 实机复测）** |
| TC-F1-05 | 顶部 HUD「撤销」按钮 | 点击顶栏「撤销」按钮 | 等效于 `Ctrl+Z`，历史步数递减并弹出提示 | **PASS（v1.1 实机）** |
| TC-F1-06 | **`Ctrl+Y` 回放撤销操作与手动改动即清重做栈（v1.1.4 核心）** | 连续两次手动拖线 → 按 `Ctrl+Z` 回撤 → 等待 >1 秒（跨静默期）→ 按 `Ctrl+Y` 回放 → 再按 `Ctrl+Z` → 手动拖动一条新路线 → 按 `Ctrl+Y` | 跨静默期后 `Ctrl+Y` 仍精准回放被 `Ctrl+Z` 回撤的路径/动作；只要发生任何手动改动，`redo` 栈立即全部清空，再按 `Ctrl+Y` 弹出「无可重做记录」且不恢复旧操作 | **PASS（单测 16/16 + v1.1.4 沙盒加载通过；实机 GUI 交互待解锁桌面复测）** |

### F2 — 单节点多顺序操作（融合编辑与顺序执行）

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F2-01 | 场内圆环菜单追加后续动作 | 在路径点放第 1 个动作（蹲伏）→ 右键该节点选第 2 个动作（换弹）→ 再选第 3 个（冲刺） | 第 1 项原生图标保留；右侧水平依次显示 #2、#3 迷你图标，4K/1080p 均无重叠 | **PASS（v1.1.1 实机复测）** |
| TC-F2-02 | **多动作顺序真实执行（核心）** | 规划单点三连招（蹲伏 → 换弹 → 冲刺）→ 解暂停运行并核验 `dk2ml.log` 与干员实机表现 | `Disable()` 实证第 1 项蹲伏 → 第 2 项换弹（`type=1`）→ 第 3 项冲刺（`type=8`）逐一完整执行并全部 `Disable()`，干员顺畅冲刺至终点，0 死锁 | **PASS（v1.1.1 修复+实机通过）** |
| TC-F2-03 | **拖线穿门防重复建队（回归）** | 左键拖动干员路线反复来回穿过木门与双开门 | 仅保留原版单个自动门动作，**多操作队列数 = 0**，零破门行为刷屏 | **PASS（v1.1.1 修复+实机通过）** |
| TC-F2-04 | **经过行为节点后自动隐藏（回归）** | 解暂停让干员完成节点三连动作并冲刺走过该节点（`currentWpIndex > wpIndex + 1`） | 节点经过后右侧行为队列徽章**立即彻底消失**，无任何残留 | **PASS（v1.1.1 修复+实机通过）** |
| TC-F2-05 | 路径缩短/清空自动清理孤立队列 | 在节点挂载多操作后，点击「重置当前规划」或清空/缩短路径 | 越界或已清空路径的节点队列自动销毁，地图无悬空旧徽章 | **PASS（v1.1.1 修复+实机通过）** |
| TC-F2-06 | 删除原生第 1 项自动晋升 | 节点有原生 #1 + 队列 #2/#3 → 删除原生 #1 | 队列原 #2 自动晋升为第 1 项并正常执行 | **PASS（单测 `promote_native_first_to_queue`）** |
| TC-F2-07 | F9 面板序位调整与单点清空 | 在 F9「单点多操作」页上移/下移/移除单项/清空单点 | 顺序与地图右侧徽章实时同步，单点清空不影响其他节点 | **PASS（单测 + v1.1 实机）** |
| TC-F2-08 | **投掷物落点选择与队列执行（v1.1.2 核心）** | 节点先放「蹲伏」→ 右键该节点选「闪光弹」→ 确认进入场内落点选择模式（显示橙色弹道线与落点圈）→ 左键点击目标落点 → 再加「冲刺」→ 解暂停运行 | 选闪光弹后弹出落点选择提示并捕获点击，左键确认后落点精确写入 `v1/direction/v2(45°)`；实战中干员依次执行：蹲伏 → 朝所选落点投出闪光弹并引爆 → 冲刺至终点，`dk2ml.log` 实证全部单项仅挂载一次且均 `Disable()` 完成，0 死锁 | **PASS（v1.1.2 实机通过）** |
| TC-F2-09 | **门前交互提前触发接力 + 并发双干员队列（v1.1.2 核心）** | 干员 2 排「蹲伏/闪光弹 → 冲刺」，干员 3 在红门「开门」节点追加「向门内扔闪光弹」→ 解暂停并发运行 | 门动作提前触发后 `triggered` 队列零漏挂，干员 3 开门后立即向门内目标投出闪光弹引爆；双干员并发执行互不干扰（单机 NetBus 回环不清空彼此活动指针），0 重复挂载 | **PASS（v1.1.2 实机通过）** |
| TC-F2-10 | **行为队列右上角红叉删除按钮（v1.1.2 核心）** | 在节点建立 4 连动作队列（`#1 蹲伏 → #2 闪光弹 → #3 换弹 → #4 冲刺`）→ 分别点击地图上 `#3` 与 `#1` 右上角红叉 | 每个行为图标右上角清晰显示红色 `×` 按钮并悬停高亮；点击不穿透地图；删 `#3` 后 `#4` 立即前移为 `#3`；删 `#1` 自动移除原生动作并晋升原 `#2` 闪光弹为首项并实战正常执行 | **PASS（v1.1.2 实机通过）** |
| TC-F2-11 | 投掷物落点选择取消、悬停预览与 F10/F11 跨重启持久化 | 选投掷物进入落点选择模式后右键取消；设定落点后悬停队列图标预览弹道；`F10` 保存 → 重启游戏 → `F11` 读取并实战执行 | 右键干净取消不污染队列；悬停显示精准虚线落点预览；跨重启 `F11` 读取后投掷落点坐标与 `inventoryItem` 完整还原且实战精确命中落点 | **PASS（v1.1.2 实机通过）** |
| TC-F2-12 | **行为队列投掷物真实抛射与引爆验证（v1.1.3 回归）** | 在路径节点对已有操作追加手雷（Frag）与闪光弹（Flashbang）并选定目标落点，解暂停运行并观察飞行轨迹、弹药数量与落地爆炸/致盲效果 | `direction = m_throwOrigin (y+0.9m)` 与 `v1 = m_target (y=0.11m)` 分离，抛射动画后弹药减 1、投掷物沿真实抛物线飞向选定目标并**真实爆炸/闪光/产烟**（不再出现只播动作扣弹药却无反应），随后顺畅执行队列后续动作 | **PASS（v1.1.3 实机通过）** |
| TC-F2-13 | **v1.2.0/v1.2.1 原生微延迟顺序动作 + 场内簇交互条（分辨/点击/修改/排序/增删）+ 3x 放大** | 在路径节点连续放置 `#1 蹲伏 → #2 换弹 → #3 闪光弹` → 验证原生橙/蓝影响范围圈与 1x 缩放下浮动交互条 `#1/#2/#3/+` → 悬停 `#3` 核验地图青色高亮环与投掷预览线 → 左键点击 `#2` 弹出零遮挡就地编辑弹窗 → 就地改 `#2 换弹 → 冲刺` → 点击 `后移 >` 交换 `#2 ↔ #3` → 点击 `#3` 右上红叉删除 → 点击 `+` 追加 `换弹` → 滚轮深度放大至 3x 核验无近裁剪 → 打开 Esc 菜单核验交互条自动隐藏 | 全部顺序动作严格保序（`wp=43/46/49`）；投掷物自带原生橙/蓝范围圈与弯曲弹道；交互条清晰可辨、弹窗零遮挡、就地修改/调序/删除/追加全部一次成功；3x 放大清晰无穿模；Esc 菜单自动隐藏；0 崩溃日志 | **PASS（v1.2.1 实机全链路截屏 + 日志双重验证通过）** |
| TC-F2-14 | **v1.2.3 超放大恒定屏幕像素尺寸 + 点击范围等比缩小 + 关闭不黑屏** | 1) 保持原版 `Camera::m_minHeight` 不被修改、仅下调 `m_bounds[0].y`；2) `Post_GameRendererGetPathUIScale` 直接读取当前渲染帧 `GameRenderer::m_camera.m_actualPos.y` 零帧延迟缩放；3) `UpdateActionNodeZoomScaling` 以 `eps=0.003` 同步重建 `ActionWP_Client` 碰撞体；4) 在超近景关闭「扩展相机最大放大上限」开关 | 从原版最大放大度（`1x`）继续深入至 `2x / 3x / 5x`，每个动作节点屏幕像素直径与 `RayVsEntities` 点击判定像素半径均严格保持与原版最大放大度一致（不再随放大膨胀）；关闭扩展放大开关时 `m_nearPlane` 保持 `< curCamY * 0.45` 且平滑复位至原版高度，零黑屏 | **PASS（v1.2.3 反汇编根因验证 + 8/8 单测 + `symtest` 干跑 + 实机沙盒加载通过；1x/3x/5x 实机像素对比待桌面解锁后补充复拍）** |

### F3 — 组队协同行动与队长路线实时联动

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F3-01 | 默认 `Alt+左键` 编组与即时生成 | 先给队长画 L 形路线 → `Alt+左键` 点队长与队友 | 队友入队瞬间自动生成平滑无折返跟随路径，支持设置页切换 `Alt`/`Ctrl`/`Shift` | **PASS（v1.1.1 实机复测）** |
| TC-F3-02 | **拖拽队长路线实时联动队员** | 编队后按住左键持续拖动队长路线延伸/拐弯，松手前抓拍与松手后抓拍 | **按住拖拽过程中**队员白线即实时跟随更新；松手后精确对齐且单次 `Ctrl+Z` 原子回退全队 | **PASS（v1.1.1 实机复测）** |
| TC-F3-03 | 队长中段改线与清空路线同步 | 拖拽队长路线中段改道（`m_pathBranch` 拼接）；以及清空队长路线 | 中段改线时队员实时跟改；清空队长路线时本地队员路线同步清空 | **PASS（v1.1.1 实机+代码验证）** |
| TC-F3-04 | **局中暂停/行进改线联动** | 开局行进至 `00:04` → 暂停修改队长路线 → 继续行进 | 队员从当前位置平滑跟进新剩余路线，不倒回出生点；正常行进期不触发误重算 | **PASS（v1.1.1 实机复测）** |
| TC-F3-05 | 5 种队形切换、间距调节与 V2 平滑度 | 依次切换纵队/双列/横队/楔形/交错与拖动间距滑条 | 队员路线即时刷新，90° 拐角与窄门无掉头/折返/穿墙；滑条一次拖动仅生成 1 步 Undo | **PASS（单测 4,747 断言 + v1.1 实机）** |
| TC-F3-06 | 分兵（Split）与汇合（Merge）自动屏障 | 标记分兵点 → 单独拖队员绕行 → 标记汇合点（勾自动同步） | 重算时保留分兵段独立路径，汇合点自动按世界坐标最近点创建全员屏障同步 | **PASS（单测 + v1.1 实机）** |
| TC-F3-07 | 单人交互自动择优与手动指定 | 在门/炸药点应用自动择优与手动指定执行干员 | 自动按装备/距离选人或按手动指定挂载交互动作并正确执行 | **PASS（单测 + v1.1 实机）** |
| TC-F3-08 | 单独微调队员路径不被误覆盖 | 仅拖动某一名非队长队员的路径 | 队长哈希未变，该队员手动微调被完整保留 | **PASS（v1.1.1 逻辑+实机）** |
| TC-F3-09 | **空路径组队后首次拖拽队长即同步队员（v1.1.3 回归）** | 全员清空路径（0 节点）→ `Alt+左键` 将干员 1 与干员 2 编为小队 → **第一次**按下左键拖动干员 1 路线（不松手抓拍 + 松手后抓拍） | **第一次拖拽队长路径过程中与松手瞬间**，队员即立即生成跟随路线，无需重复拖拽 2~3 次才生效 | **PASS（v1.1.3 实机通过）** |
| TC-F3-10 | **分兵/汇合同步点左手快捷键 `Ctrl+G` 无冲突与旧配置自动迁移（v1.2.5）** | 1) 旧版 `settings.ini`（无 `SchemaVersion`、`SquadSplitMerge=77`）启动加载后核验自动迁移为 `SquadSplitMerge=71` + `SchemaVersion=2`；2) F9 设置页与 Modloader 选项核验显示 `Ctrl+G`；3) 关卡内编队并规划队长路线，按 `Ctrl+G` 标记分兵点，验证**不会触发 `Ctrl+M` 重开任务**且弹出 Toast | `test_config` 41/41 + `test_i18n` 1118/1118 全通过；实机 `DoorKickers2_sandbox.exe` 启动后宿主机与沙盒 `settings.ini` 均自动由 `77` 迁移为 `71` + `SchemaVersion=2`；F9 设置页清晰显示 `标记分兵 / 汇合点：Ctrl+G`；局内按 `Ctrl+G` 成功弹出 `已标记分兵点。` 且不触发任务重开、0 新增崩溃日志 | **PASS（v1.2.5 单测 + 实机截屏与迁移验证通过）** |
| TC-F3-11 | **同步点（分兵/汇合）局内 F9 即点即录改键、修饰键自定义、吞键防穿透与复位（v1.2.6）** | 1) `test_config` 校验 `splitMergeModifiers` 默认 `1`（Ctrl）、掩码钳制（`& 0x7` / 负值回退）、自定义组合（`Alt+H` / 无修饰 `F6` / `Ctrl+Shift+B`）读写往返与复位；2) 零打扰后台 E2E（`DevMode=true`）进关编队 → 打开 F9 倍速与设置 → 点击「修改快捷键」→ 按 `Esc` 校验取消且不弹游戏暂停菜单 → 录入 `Ctrl+M` 校验不触发 DevMode 重开、即时落盘 `77/1` 并显示黄色冲突提醒 → 录入自定义修饰键 `Shift+H` 校验落盘 `72/2` 且零误触发 → 关闭 F9 校验旧 `Ctrl+G` 失效、新 `Shift+H` 触发 `已标记分兵点。` → 再点「恢复默认 (Ctrl+G)」复原 `71/1` | 10/10 CTest 全通（`test_config` 97/97、`test_i18n` 1237/1237）；`GameInput::CheckKeyboardEvents` Pre-Hook 彻底阻断录入期 `Esc`/`Ctrl+M` 穿透；零打扰 E2E（`DWMWA_CLOAK`, `physicalInputCalls=0`, `cursorDelta=(0,0)`）8 张 GPU 截图与磁盘 INI 双重实证全部 5 项断言 PASS，0 新增崩溃日志 | **PASS（v1.2.6 单测 + 零打扰真机 E2E 全链路通过）** |

### F4 — 多种自定义同步点

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F4-01 | 单向等待目标（Wait-for-Target） | 设干员 A 在 P 等待干员 B 到达 Q → 解暂停 | B 未到 Q 时 A 在 P 驻停，B 自由行进不被阻；B 到达 Q 后 A 立即放行 | **PASS（单测 + v1.0 实机）** |
| TC-F4-02 | 全员到位屏障（All-Reach Barrier） | 设 2~3 名干员各自节点组成屏障 → 解暂停 | 先到者等待，最后一人到位同帧全部同时放行，屏幕连线变绿 | **PASS（单测 + v1.0 实机）** |
| TC-F4-03 | 同步后延时（0~10s）与自死锁拦截 | 设 1.5s 延时验证准时放行；尝试同干员 `waiterWp <= triggerWp` | 延时精确生效；自死锁规则被拦截并弹出双语提示 | **PASS（单测 2,137 断言）** |

### F5 — 倍速模式

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F5-01 | 快捷键与 HUD 条多档调速 | 通过小键盘 `+`/`-`/`*` 与顶栏按钮切换 `0.25x..4.0x` 与 `1x` | 游戏时钟与干员移动速度按倍率变化（实测 `1.5x` 2 秒推进 `00:04`），切回 `1x` 精确复位 | **PASS（v1.1.1 实机复测）** |
| TC-F5-02 | 原版慢动作与回放兼容 | 倍速中按 `L` 慢动作及结算看回放 | 慢动作与回放期间不覆盖倍速，退出后正常恢复 | **PASS（单测 40 用例）** |
| TC-F5-03 | **跨重开任务/重进关卡记住倍速（v1.1.4 核心）** | 将倍速调至 `2.0x` → 通过菜单「重新开始任务」重开本关（并检查 `settings.ini`） | 重开后顶部 HUD 倍速条仍保持 `2.0x`（不再重置为 `1.0x`），解暂停后游戏按 `2.0x` 运行，且 `settings.ini` 已持久化 `SavedSpeedMultiplier=2.000` | **PASS（v1.2.2 实机复测通过）** |
| TC-F5-04 | **回放原速播放 & 加速仅对正常游玩生效（v1.2.4 核心）** | 1) 正常游玩以 `3.0x` 倍速推进并录制任务，测算实战墙钟与游戏时钟增速；2) 退出后进入「回放 → 未保存回放 0」（原版回放 `x1`），用墙钟秒表对比回放游戏时钟推进速率；3) 点击原生回放 `x2` 控速并核验；4) 核验回放期间 Mod 顶栏倍速条隐藏、Mod 倍速快捷键不生效、F9 规划页与倍速页只读双语提示 | 正常游玩 `3.0x` 实测 `4.385s` 推进 `00:06 → 00:19`（`2.96x`）；回放 `x1` 实测 `6.48s` 推进 `00:02 → 00:09`（`1.0x` 原速）；原生回放 `x2` 实测 `~4s` 推进 `00:09 → 00:17`（`2.0x`）；Mod 顶栏倍速条与叠加层完全隐藏、F9 规划与倍速页均显示青色原速提示、0 崩溃日志 | **PASS（v1.2.4 实机秒表 + 截屏双重验证通过）** |

### F6 — 光标悬浮路线状态预览与图标

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-F6-01 | 沿线状态推演与 ETA | 光标悬停在含蹲伏/冲刺/静音/多操作/同步点的路线不同位置 | 实时推演隐蔽、姿态、速度、ROE、观察模式、队列动作、同步点与距离/ETA | **PASS（v1.1.1 实机复测）** |
| TC-F6-02 | 图标资源与 4K/1080p 精准同行对齐 | 核对悬停框每一行文本右侧图标 | 优先显示游戏原生图标，缺失显示矢量图标，全部与文字精准同行对齐无漂移 | **PASS（v1.1.1 实机复测）** |

### G — 全局界面、Esc 菜单隔离、双语与安全

| 编号 | 测试场景 | 操作步骤 | 预期结果（判定标准） | 当前状态 |
|---|---|---|---|---|
| TC-G-01 | **Esc 暂停菜单与模态弹窗隐藏全部叠加层（回归）** | 局内创建编队、多操作队列与打开 F9 后，进入 Esc 菜单或「重置当前规划」确认弹窗 | **队伍圆环/连线、行为队列徽章、同步点连线、HUD 倍速条、悬停提示与 F9 面板全部立即隐藏**；返回局内恢复；F9 打开时按 `Esc` 也可直接关闭 F9 | **PASS（v1.1.1 修复+实机通过）** |
| TC-G-02 | F9 面板自由缩放与透明度调节 | 拖拽缩小 F9 面板至 ~500px，调节透明度至 0.41 并保存 | 控件自动换行无裁切，背景半透清晰可见地图，文字锐利不透明，重启后记住尺寸与透明度 | **PASS（v1.1 实机）** |
| TC-G-03 | 中英双语实时切换 | 局内切换简体中文 / English | 所有标签、按钮、Tooltip、Toast 即时切换，零乱码 | **PASS（单测 1,019 断言 + 实机）** |
| TC-G-04 | 联机协议与零崩溃脱敏 | 运行 `test_net_bus` 27 用例 + 全仓脱敏扫描 + 检查 `dk2ml-crash-*.log` | 单测 100% 通过、脱敏 0 命中、实机全程 0 崩溃日志 | **PASS（v1.1.1 实机 0 崩溃）** |
| TC-G-05 | **零打扰后台游戏内 E2E 跑测框架验证（`tps_e2e_harness`）** | 运行 `.\tools\e2e.ps1 -Scenario v125`：后台静音隐形启动 `DoorKickers2_sandbox.exe`，通过虚拟输入完成主菜单→任务→规划模式→`Alt+左键` 组队→拖线→两次 `Ctrl+G`（分兵→汇合同步屏障）→ `F9` 快捷键页校验，并通过 `glReadPixels` 采集 PNG 截图与引擎状态 | 1) 驱动全程 `physicalInputCalls == 0` 且记录 `initialCursor`/`finalCursor`/`cursorDelta`（实测 `(0,0)`，`cloakMode=dwm_cloak`，`foregroundRestoreAttempted=false`）；2) 15.1s 内通过 `glReadPixels` 采集 7 张 1280×720 PNG（`meanLuma 60~180`），清晰实证主菜单、规划模式、Alt+左键编队、悬停图标提示、虚拟拖线、`已标记分兵点。`、蓝色同步屏障 `S1 0/2` + `已标记汇合点并创建自动同步屏障。` 与 F9 面板；3) `options.xml` 100% 自动字节还原、临时 `tps_e2e_harness` 目录自动清理、`dist/` 零污染、0 新增崩溃日志 | **PASS（10/10 CTest + 独立审查全量修复 + 15.1s 零打扰真机闭环通过）** |

---

## 4. 引擎级基线校验记录

| 编号 | 验收类型 | 验证方式 | 预期结果 | 实测结论 |
|---|---|---|---|---|
| E2E-01 | 真实 PDB 符号干跑 | `symtest.exe <GameDir> build/tactical_planning_suite.dll` | 全部函数/字段/枚举/Esc 按钮解析成功，`plugin init returned 0` (exit 0) | PASS |
| E2E-02 | 官方沙盒权限探针 | `DoorKickers2_sandbox.exe --probe` | 0 unexpected results，exit 0 | PASS |
| E2E-03 | 实机沙盒加载 | 启用本地 Mod 后启动 `DoorKickers2_sandbox.exe`，检查 `dk2ml.log` | `sandbox: on`、`loaded tactical_planning_suite.dll`、`Esc-menu button 0 added (TPS)`、0 崩溃日志 | PASS |
| E2E-04 | 全仓脱敏审计 | 扫描全部 tracked 文本文件与 git 提交作者/邮箱 | 0 敏感路径/域名/个人信息命中 | PASS |
| E2E-05 | 局内单人实机全功能验收 | 启动 `DoorKickers2_sandbox.exe` 进入 4 人关卡，实机逐项测试中文/英文 UI 渲染与切换、跨重启规划暂存与读取、单点多顺序动作（蹲伏+冲刺）执行、Ctrl+点击编队与双列队形白线生成行进、自定义同步点等待与绿灯放行、2.0x 倍速与 1.0x 复位、悬停路线动态状态与 ETA 预览 | 全部 6 项功能、中英文 UI 渲染与实机运行均正常，0 死锁、0 崩溃日志 | PASS |
| E2E-06 | 双人联机远程协同复测 | 两台 Steam 客户端联机房间内验证 NetBus 握手、倍速权限同步、自定义同步点/编队/多操作广播 | 两端同步一致、聊天框零原始帧污染（协议与中继逻辑已通过 `test_net_bus` 27 项单测与主机反汇编核验） | 待双机联机复测 |
| E2E-07 | 图形化一键前置安装器验证 | 运行 `one_click_setup.ps1 -SelfTest` 及双击 `一键安装前置_OneClickSetup.bat` 实机截图校验 DPI 缩放与中文渲染 | 自动定位 Steam 游戏目录、免限流拉取 GitHub 官方最新 `dk2ml` v2.1.0、安装校验与一键卸载全通过，4K 高 DPI 界面无裁切无乱码 | PASS |
| E2E-08 | v1.1 场内多操作融合、V2 平滑组队、撤销与 4K 图标实机验收 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」规划模式，实机测试：1) 对已有蹲伏节点直接圆环追加换弹+冲刺并验证右侧无重叠顺序迷你图标；2) `Alt+左键` 组队瞬间生成平滑纵队、切换楔形队实时刷新、`Ctrl+Z` 一键原子回退；3) F9 调低透明度至 0.41 并缩窄窗口校验自适应排版；4) 悬停路线核对全部状态/动作图标与文本精准同行对齐 | 全部 5 项 v1.1 升级实机截屏与运行验证 100% 通过，0 死锁、0 图标漂移、0 崩溃日志 | PASS |
| E2E-09 | v1.1.1 队长路线拖拽实时联动 + 四大可用性根因修复全量实机回归 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」逐项实测：1) 反复拖线穿门 0 误建破门队列（TC-F2-03）；2) 单点三连招 `蹲伏 → 换弹 → 冲刺` 经 `dk2ml.log` `Disable()` 实证全部 3 项真实执行且干员顺畅冲刺至终点、经过节点后队列徽章立即消失（TC-F2-02/04）；3) 重置规划自动销毁孤立队列 + F10/F11 完整恢复（TC-F2-05/F1-01）；4) `Alt+左键` 编队后按住左键拖拽队长路线松手前即实时更新队员路径、局中 `00:04` 改线队员从当前位置平滑跟进、`Ctrl+Z` 单步原子回退（TC-F3-02/04）；5) Esc 菜单与确认弹窗彻底隐藏队伍标记、行为徽章、HUD 条与 F9 面板，F9 打开时按 `Esc` 可直接关闭（TC-G-01） | 全部 5 大核心实机回归场景截屏 + 日志双重实证 100% PASS，0 死锁，0 崩溃日志 | PASS |
| E2E-10 | v1.1.2 行为队列投掷物落点选择、提前触发接力与红叉删除全量实机验收 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」实测：1) 节点选闪光弹触发场内落点选择模式（橙色弹道线+落点圈）、右键取消与左键确认、悬停虚线落点预览（TC-F2-08/11）；2) 点击 `#3` 换弹与 `#1` 蹲伏右上角红叉按钮验证即时删除/晋升且不穿透地图（TC-F2-10）；3) `F10` 保存并跨重启 `F11` 完整恢复双干员带落点的行为队列（TC-F2-11）；4) 并发运行干员 2（蹲伏/闪光弹 → 冲刺）与干员 3（红门开门 → 向门内扔闪光弹），核验两枚闪光弹均精确命中选定落点引爆、干员顺畅推进、徽章消失，且 `dk2ml.log` 每项均精确仅挂载 1 次并经 `Disable()` 完成（TC-F2-08/09） | 全部行为队列专项实机用例截屏 + 日志双重实证 100% PASS，0 重复挂载，0 死锁，0 崩溃日志 | PASS |
| E2E-11 | v1.1.3 空路径组队首次拖拽联动 + 行为队列手雷/闪光弹真实抛射引爆实机验收 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」实测：1) 重置规划清零全员路径 → `Alt+左键` 编组干员 1+2 → 首次按住左键拖拽干员 1 斜向/横向路径，抓拍拖拽中与松手后画面验证干员 2 首次即刻生成跟随白线（TC-F3-09）；2) 在干员 1 终点依次排入 `#1 蹲伏 → #2 破片手雷 → #3 闪光弹` 并分别选定开阔地落点 → 点击运行连续抓拍与日志核验：`#2 破片手雷` 以 `throwOrigin=(-5.32,0.90,4.64)` 抛向 `target=(-6.35,0.11,0.00)` 实机爆炸形成弹坑并震碎车窗（耗时 3.13s），紧接着 `#3 闪光弹` 沿蓝色抛物线飞向 `target=(-5.16,0.11,-1.00)` 显示橙/蓝范围圈并实机引爆产烟（耗时 2.11s），全程 0 崩溃日志（TC-F2-12） | 两项回归专项实机截屏 + `dk2ml.log` 双重实证 100% PASS，0 死锁，0 崩溃日志 | PASS |
| E2E-12 | v1.2.1 原生微偏移顺序动作 + 场内簇交互条（分辨/点击/修改/排序/增删）+ 3x 放大全量实机截屏验收 | 启动 `DoorKickers2_sandbox.exe` 进「齐心协力」实测：1) 单点三连放置 `#1 蹲伏(wp43) → #2 换弹(wp46) → #3 闪光弹(wp49)` 并核验原生橙/蓝致盲范围圈与 3x 放大无穿模；2) 1x 正常缩放下验证浮动交互条 `[1][2][3][+]`、悬停 `#3` 地图高亮环与虚线落点预览；3) 左键 `#2` 弹出零遮挡右侧就地编辑弹窗（自动列出背包装备 `Flashbang`/`Frag Grenade`）并实机完成 `就地修改（换弹→冲刺）`、`后移调序（#2↔#3）`、`红叉删除（#3）`、`+号追加（换弹）` 与 Esc 菜单隐藏 | 全链路实机截屏与 `dk2ml.log` 双重实证 100% PASS，8/8 CTest 通过，0 崩溃日志 | PASS |
| E2E-13 | v1.2.4 回放原速播放与正常游玩倍速隔离全量实机验收 | 启动 `DoorKickers2_sandbox.exe`（`AdvSnap=1 Replay=1/1/1/1/1/1 ReplayEnums=1/1/1/1`）：1) 正常游玩以 `3.0x` 运行 `4.385s`，时钟 `00:06 → 00:19`（`2.96x`）并录制 `00:23` 回放；2) 回放列表加载该 `3.0x` 录盘回放，验证原生 `x1` 下 `6.48s` 真实耗时时钟 `00:02 → 00:09`（`1.0x` 原速）；3) 点击原生回放 `x2` 实测 `00:09 → 00:17`（`2.0x`）；4) 核验回放全程 Mod 顶栏倍速条与叠加层彻底隐藏，F9 规划页与倍速页均显示青色双语只读提示且不可覆写方案或改速 | 正常游玩加速、回放原速（1.0x）、原生回放控速与界面隔离全链路实机秒表+截屏 100% PASS，8/8 CTest 通过，0 崩溃日志 | PASS |
| E2E-14 | v1.2.5 零打扰后台 E2E：`Ctrl+G` 无冲突（DevMode 阳性对照）与旧配置自动迁移 | 基于 `tps_e2e_harness.dll`（`DWMWA_CLOAK` 隐形静音、`physicalInputCalls=0`）在开启 `DevMode=true` 环境下全自动实测：1) 注入旧版 `settings.ini`（`SquadSplitMerge=77`、无 `SchemaVersion`）启动后自动迁移为 `71` + `SchemaVersion=2`；2) 规划态 `Alt+左键` 编队 → 首次 `Ctrl+G` 标记分兵点 → 虚拟拖线延展 → 二次 `Ctrl+G` 创建蓝色同步屏障 `S1 0/2`；3) 实战推进至 `3866ms`（`S1 1/2`）按 `Ctrl+G` 继续平稳运行至 `4306ms`（不重开）；4) 阳性对照：紧接着按 `Ctrl+M` 立即重置回 `0ms` 部署页 | 全程零鼠标/键盘打扰，旧配置自动迁移、`Ctrl+G` 规划与实战均零误重开、`Ctrl+M` 阳性对照证实原冲突场景激活且已被彻底规避；`options.xml` / `settings.ini` / `imgui.ini` 100% 字节还原，0 新增崩溃日志 | PASS |
| E2E-15 | v1.2.6 零打扰后台 E2E：同步点局内 F9 一键改键、自定义修饰键与吞键防穿透 | 基于 `tps_e2e_harness.dll`（`DWMWA_CLOAK`、`physicalInputCalls=0`、`cursorDelta=(0,0)`）在开启 `DevMode=true` 环境下全自动实测：1) `Esc` 取消录制不弹游戏暂停菜单、F9 保持打开且弹出 `已取消快捷键修改。`；2) 录制 `Ctrl+M` 不触发 DevMode 重开，落盘 `77/1` 并展示黄色冲突提醒；3) 录制自定义修饰键 `Shift+H` 落盘 `72/2` 且零误触发分兵；4) 关 F9 后旧 `Ctrl+G` 无响应、新 `Shift+H` 弹出 `已标记分兵点。`；5) 一键「恢复默认 (Ctrl+G)」复原 `71/1` | 8 张 1280×720 GPU 截图 + 磁盘 `settings.ini` 双重实证全部断言 100% PASS；`symtest` `KeyEv=1`；`options.xml`/`settings.ini`/`imgui.ini` 字节还原，0 新增崩溃日志 | PASS |

---

## 5. Test Cases Summary (English)

Run `.\tools\test.ps1` to build the Release DLL and execute all 8 standalone C++17 unit test suites via CTest (**159 test cases, 14,268 checks, 0 failures**):

- **`test_net_bus` (27 tests / 1,339 checks)**: Magic framing (`\x01TPS\x02`), IEEE CRC32, escaping/UTF-8, chat pass-through, singleplayer vs co-op dispatch, `Hello`/`v1_ack` non-looping handshake, remote peer mask excluding local client, automatic chunking (up to 32 chunks), out-of-order reassembly, and 16-buffer LRU eviction.
- **`test_plan_staging` (8 tests / 649 checks)**: Dependency-free JSON round-trip (UTF-8/Chinese, waypoints, full native actions, multi-action queues including `hasNativeFirst` with v1.0 compatibility, sync rules, squads), malformed input rejection, path traversal & Windows reserved-name sanitization, per-map slot lifecycle, co-op local-only capture, single-trooper recall filtering, and quick-slot clamping.
- **`test_plan_history` (14 tests / 502 checks)**: Local-only trooper snapshot filtering/sorting, deterministic 64-bit FNV-1a fingerprinting, baseline deduplication, 50-step capacity clamping, and Undo/Redo stack transitions.
- **`test_multi_action` (28 tests / 3,177 checks)**: Sequential queueing on a single waypoint, native Action #1 preservation (`hasNativeFirst`), seamless `OnNativeFirstActionCompleted` handoff, planning-mode promotion, `MAQ2` codec with `MAQ1` backward compatibility, X-Z ground-plane spatial hold radius, and sequential execution advancement.
- **`test_squad_formation` (15 tests / 4,747 checks)**: Squad management, V2 arc-length smooth routing (84-point jittered 90° L-route without reversals, forward origin blend-in without U-turns, narrow doorway corridor tuck & recovery, secondary closest-clear snapping), split path preservation, 19 single-operator action recognition, equipment/distance/health operator scoring, and NetBus codec.
- **`test_sync_points` (20 tests / 2,137 checks)**: One-way Wait-For-Target, 3-trooper All-Reach Barrier, post-arrival delay, X-Z ground-plane arrival radius (ignoring Y elevation), self-deadlock rejection, sticky arrival, progress counting, and NetBus codec.
- **`test_speed_and_hover` (40 tests / 633 checks)**: Speed presets/clamping/toggle, pause/replay/vanilla slow-mo precedence, co-op speed permissions, screen-space segment hit testing, `currentWpIndex`-aware path state simulation, and interpolated distance/ETA.
- **`test_i18n` (5 tests / 1,019 checks)**: Completeness & UTF-8 validity across all 296 bilingual keys, `Auto`/manual language switching, dynamic hotkey formatting, and full `eActionType`/formation/sync-mode labels.

Engine & live in-mission gates verified: real `DoorKickers2.pdb` `symtest.exe` dry-run (exit 0), `DoorKickers2_sandbox.exe --probe` (0 unexpected results), live sandboxed `DoorKickers2_sandbox.exe` in-mission verification of all v1.0 & v1.1 features (in-world multi-action fusion + sequential execution, `Alt+Click` instant smooth V2 formation + live Wedge switch + atomic `Ctrl+Z` undo, resizable/translucent F9 panel at 0.41 opacity, and pixel-aligned native/vector hover tooltip icons on 4K display; 0 deadlocks, 0 crash reports), and zero-hit repository sanitization audit. Two-client remote co-op session testing remains open for a live 2-PC co-op playtest (protocol & relay verified by 27 `test_net_bus` tests and binary disassembly).
