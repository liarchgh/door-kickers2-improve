# 测试流程与零打扰游戏内 E2E 指南 / Testing & Zero-Disturbance E2E Guide

本文档说明 **战术规划增强套件（Tactical Planning Suite）** 的标准测试流程，涵盖静态分析、C++17 单元测试、PDB 符号干跑，以及**全程不移动用户鼠标、不抢前台焦点、静音隐形**的真实游戏内端到端自动化跑测（`tps_e2e_harness`）。

- 架构与设计文档：[DESIGN.md](./DESIGN.md)
- 测试用例与历史验收记录：[TEST_CASES.md](./TEST_CASES.md)

---

## 1. 四层验证流水线

无头单测与游戏内跑测**职责互补、不可互相替代**：

| 层级 | 验证方式 | 覆盖范围 | 无法覆盖 / 需下层补齐 |
|---|---|---|---|
| **L1 静态检查与脱敏** | 严格编译告警（`-Wall -Wextra -Wshadow -Wnull-dereference -Werror`）、XML 校验、`git grep` 脱敏扫描 | 编译期未定义行为、隐式遮蔽、XML 语法、隐私/密钥零泄露 | 运行期逻辑与引擎交互 |
| **L2 无头单元测试** | `.\tools\test.ps1`（CTest 全套 **10 套** C++17 测试） | 纯算法（编队平滑、同步点、历史栈、倍速/回放公式、配置迁移、双语词条、NetBus 协议、E2E 指令与 BMP 编码） | 真实引擎 Hook、OpenGL/ImGui 排版、对局状态流转 |
| **L3 PDB 符号干跑** | `symtest.exe <GameDir> build\tactical_planning_suite.dll` | 真实 `DoorKickers2.pdb` 下全部函数/字段/枚举/事件/菜单按钮解析 | 运行期画面、点击命中、跨重启与崩溃稳定性 |
| **L4 零打扰后台游戏内 E2E** | `.\tools\e2e.ps1 -Scenario v125`（基于 `tps_e2e_harness.dll`） | **100% 真机运行**：`DoorKickers2_sandbox.exe` 真实渲染、Mod Hook、ImGui 界面、虚拟点击/拖线/热键、显存直采 PNG、引擎遥测断言与崩溃日志零新增 | 仅双机真实联机需两台客户端互连实测 |

---

## 2. 常规构建、单测与符号校验（L1–L3）

在仓库根目录执行（Windows PowerShell 5.1+）：

```powershell
# 1. Release 构建 + 运行全部 10 套 C++17 单元测试（同时构建本地专用 tps_e2e_harness.dll）
.\tools\test.ps1

# 2. 针对真实 DoorKickers2.pdb 运行干跑校验（正式 Mod DLL 与测试驱动 DLL）
.\tools\build.ps1 -RunSymtest -GameDir "<DoorKickers2目录>" -SymtestPath "<symtest.exe路径>"
& "<symtest.exe路径>" "<DoorKickers2目录>" "build\tps_e2e_harness.dll"

# 3. 严格编译告警扫描（确保核心与 E2E 源码 0 警告）
g++ -std=c++17 -O2 -fsyntax-only -Wall -Wextra -Wshadow -Wnull-dereference -Werror `
    -Isrc -Idk2ml -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX `
    src/core/config.cpp src/plugin_main.cpp

# 4. 校验 mod/mod.xml 与一键前置脚本自测
[void][xml](Get-Content -Raw -Encoding UTF8 mod\mod.xml)
powershell -NoProfile -ExecutionPolicy Bypass -File mod\setup\one_click_setup.ps1 -SelfTest

# 5. 打包发布目录并校验 dist/ 不含任何测试驱动文件
.\tools\package.ps1
```

---

## 3. 零打扰后台游戏内 E2E 跑测（L4）

### 3.1 设计原理：为什么不会动你的鼠标、也不会打扰前台工作

传统桌面自动化（`SetCursorPos` / `SendInput` / `SetForegroundWindow`）会抢占用户光标与屏幕焦点；而纯外部 `PostMessageW` 会被《破门而入2》`WndProc` 的 `GetForegroundWindow() == g_hWnd` 拦截且无法触发 `GetAsyncKeyState`。

本工程采用 **本地测试专用驱动插件 `tps_e2e_harness.dll`**（位于 `tests/e2e/`，由 `CMakeLists.txt` 的 `TPS_BUILD_E2E` 独立构建，**绝不被 `tools/package.ps1` 或 `tools/install.ps1` 打包进发布包与创意工坊**，正式 Mod DLL 零改动）：

1. **进程内 PE64 IAT 双向隔离**：仅在当前游戏进程内替换 `DoorKickers2.exe`、`dk2ml.dll`、`tactical_planning_suite.dll` 的指定 Win32 IAT 槽位：
   - `GetForegroundWindow` → 返回游戏窗口句柄 `g_gameHwnd`（使游戏 `WndProc`、`api->IsGameFocused()` 与 ImGui 认为窗口处于聚焦态）；
   - `GetCursorPos` → 返回虚拟测试光标屏幕坐标（绝不读取或移动物理鼠标）；
   - `GetAsyncKeyState` → 仅读取进程内虚拟键表 `g_virtKeys[256]`（用户在其他软件打字与后台测试按键**双向彻底隔离**）；
   - `SetForegroundWindow` / `SetFocus` / `SetCursorPos` / `ClipCursor` → 置为空操作；`ShowWindow` / `SetWindowPos` 强制 `SW_SHOWNOACTIVATE` / `SWP_NOACTIVATE`。
2. **全隐形静音运行**：
   - 宿主启动器 `tools/e2e_driver.py` 自动以窗口化 `1280x720`（`mode="0"`）、`skipLogo="true"`、`muteInBackground="true"`、`lockCursorInBorderless="false"` 启动 `DoorKickers2_sandbox.exe`；
   - 宿主机与进程内双端均给窗口加上 `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` 并优先调用 `DwmSetWindowAttribute(DWMWA_CLOAK, TRUE)` 隐形渲染（若 DWM Cloak 不可用则自动降级至基于 `SM_XVIRTUALSCREEN` / `SM_CYVIRTUALSCREEN` 动态计算的离屏坐标，不暴露在多显示器左侧副屏）。
3. **GPU 显存直采截屏**：IAT Hook `DoorKickers2.exe` 的 `GDI32.dll!SwapBuffers`，在游戏世界与 ImGui 全部绘制完毕、交换缓冲前通过 `glReadPixels(..., GL_BGR_EXT, GL_UNSIGNED_BYTE)` 直接读取帧缓冲写出 24-bit BMP（由 `e2e_driver.py` 自动转为 PNG 并校验 `meanLuma > 5.0` 非黑屏）。
4. **AppContainer 安全通道**：通过 `api->GetConfigDir()` 目录内的原子文件队列（`ready.json`、`cmd_<seq>.txt` → `ack_<seq>.json` + `*.bmp`）通信，完整兼容 `DoorKickers2_sandbox.exe` 的 AppContainer 权限模型。
5. **异常安全自动清理**：`tools/e2e_driver.py` 与 `tools/e2e.ps1` 在 `finally` 块中保证 100% 原始字节还原 `options.xml`、终止残留进程并删除临时 `mods_upload\tps_e2e_harness` 目录。

### 3.2 一键运行命令

```powershell
# 运行完整 v1.2.5 场景（启动 → 主菜单 → 任务 → 规划 → Alt+左键编队 → 拖线 → 两次 Ctrl+G 分兵/汇合同步屏障 → F9 面板 → 遥测与 0 崩溃校验）
.\tools\e2e.ps1 -Scenario v125

# 运行轻量冒烟场景（启动 → 主菜单 → 任务 → 简报 → F9 面板）
.\tools\e2e.ps1 -Scenario smoke

# 已编译且已安装时跳过重新构建，并指定输出目录
.\tools\e2e.ps1 -Scenario v125 -SkipBuild -OutDir "build\e2e_out\manual_run"

# 若 Steam 注册表未自动识别到游戏目录，可显式传入 -GameDir 或设置 $env:DK2_GAME_DIR
.\tools\e2e.ps1 -Scenario v125 -GameDir "<DoorKickers2目录>"
```

若需更细粒度参数（例如无人值守 CI/夜间跑测时开启严格光标零位移断言 `--assert-cursor-still`），可直接调用 `tools/e2e_driver.py`：

```powershell
python tools\e2e_driver.py `
  --game-dir "<DoorKickers2目录>" `
  --harness-mod-dir "$env:LOCALAPPDATA\KillHouseGames\DoorKickers2\mods_upload\tps_e2e_harness" `
  --out-dir "build\e2e_out\strict" `
  --scenario v125 `
  --timeout 60 `
  --ack-timeout 15 `
  --assert-cursor-still
```

### 3.3 产物与报告解读

每次运行结束后，`-OutDir`（默认 `build\e2e_out\<yyyyMMdd_HHmmss>\`）会产出：
- **`e2e_report.json`**：结构化结果报告，重点字段：
  - `passed`：总判定（`true` / `false`）
  - `cloakMode`：`dwm_cloak`（隐形渲染）或 `offscreen`（动态离屏降级）
  - `physicalInputCalls` / `zeroMouseTouch`：恒为 `0` / `true`
  - `initialCursor` / `finalCursor` / `cursorDelta`：记录跑测前后真实光标坐标（不开启 `--assert-cursor-still` 时允许用户自由移动鼠标工作）
  - `optionsRestored`：`true` 表示 `options.xml` 已字节级完整还原
  - `newCrashCount`：相对跑测前基线的新增 `dk2ml-crash-*.log` 数量（必须为 `0`）
  - `finalState`：引擎实时遥测（`frame`、`gameState`、`flags`、`gameTime`、`gameSpeed`、`replaying`、`iatPatched` 等）
  - `shots` / `steps`：每张截图的宽高与 `meanLuma`，以及每步耗时与状态
- **`*.png`**（若本机未装 Pillow 则保留 `.bmp`）：可直接肉眼复核渲染、中文排版、同步屏障、Toast 提示与界面隔离。

---

## 4. Harness 虚拟输入指令协议（扩展自定义场景）

`tests/e2e/e2e_protocol.h` / `e2e_protocol.cpp` 定义了完整的文本指令集，所有坐标均为客户端归一化坐标 `[0.0, 1.0]`，按键支持十进制或 `0x` 十六进制 Windows Virtual-Key（`1..254`）：

| 指令 | 参数格式 | 行为说明 |
|---|---|---|
| `ping` | `ping` | 连通性心跳检测 |
| `state` | `state` | 返回引擎与驱动状态 JSON（`frame`、`gameTime`、`gameSpeed`、`replaying`、`gameState`、`flags`、`iatPatched` 等） |
| `move` | `move <nx> <ny>` | 更新虚拟光标并投递 `WM_MOUSEMOVE` |
| `click` | `click <nx> <ny> [left\|right\|middle]` | 移动至目标，按住 2 帧后释放，保证游戏与 Mod 稳定捕获边沿 |
| `drag` | `drag <nx1> <ny1> <nx2> <ny2> [steps] [left\|right]` | 按住后逐帧插值移动 `steps` 步（默认 `12`，`1..120`）再释放 |
| `wheel` | `wheel <nx> <ny> <notches>` | 移动至目标并按 `ClientToScreen` 屏幕坐标逐帧发送滚轮缩放（`-100..100`） |
| `key` | `key <vk>` | 置位虚拟键表并发送带硬件扫描码 `lParam` 的 `WM_KEYDOWN`/`WM_KEYUP` |
| `chord` | `chord <mod_vk> <key_vk>` | 先按修饰键 2 帧、再按主键 2 帧、逐次释放（例：`chord 0x11 0x47` 为 `Ctrl+G`） |
| `mod_click` | `mod_click <mod_vk> <nx> <ny> [left\|right]` | 按住修饰键后点击并释放（例：`mod_click 0x12 0.71 0.30 left` 为 `Alt+左键` 编队） |
| `wait_frames` | `wait_frames <count>` | 精确等待游戏渲染 `count` 帧（`1..600`） |
| `shot` | `shot <basename.bmp>` | 在下一次 `SwapBuffers` 通过 `glReadPixels` 采集显存（仅允许安全 `.bmp` 基名，拒绝路径穿越） |
| `quit` | `quit` | 应答后向游戏投递 `WM_CLOSE` 优雅退出 |

### 编写高质量新 E2E 场景的建议
1. **避免盲等**：进入主菜单后等待约 30–65 帧待淡入动画结束再点击；关键操作后结合 `state` 遥测字段做数值断言（如 `gameTime` 推进、`gameSpeed` 变化、`replaying` 标志），而不仅依赖截图亮度。
2. **防冲突测试加阳性对照**：验证某快捷键不冲突时（如 `Ctrl+G` 不触发 `Ctrl+M` 快速重开），可在同一局中先断言新热键运行中 `gameTime` 持续递增，再按旧冲突键断言 `gameTime` 归零重开，排除假阴性。
3. **不污染用户配置**：若专项测试临时修改 `settings.ini`、`imgui.ini` 或 `DevMode`，必须用 `try/finally` 做原始字节备份并在退出时 100% 还原。

---

## 5. 发版前完整验收清单

每次准备提交或更新 Steam 创意工坊前，按序执行并确认全部通过：

1. **设计先行**：更新 [DESIGN.md](./DESIGN.md) 与 [TEST_CASES.md](./TEST_CASES.md)。
2. **构建与 10/10 单测**：`.\tools\test.ps1` 零警告、100% 通过。
3. **PDB 符号干跑**：`symtest.exe` 对正式 DLL 返回 `0`。
4. **零打扰后台游戏内 E2E**：`.\tools\e2e.ps1 -Scenario v125` 返回 `0`，核查 `e2e_report.json`（`passed=true`、`optionsRestored=true`、`newCrashCount=0`）并目视抽检产出 PNG。
5. **脱敏与发行隔离**：`git grep` 确认 0 个人路径/私网域名/密钥命中；`.\tools\package.ps1` 产出 `dist\tactical_planning_suite\` 不含任何 `e2e` 文件且包含 `LICENSE`。

---

## Testing & Zero-Disturbance In-Game E2E Workflow (English Summary)

This repository uses a **four-layer testing workflow** because headless unit tests cannot replace live engine hooks, OpenGL/ImGui layout, or runtime state transitions:

1. **Static & Sanitization**: Strict GCC `-Wall -Wextra -Wshadow -Wnull-dereference -Werror`, XML validation for `mod/mod.xml`, and zero-hit repository sanitization.
2. **Headless C++17 Unit Tests**: `.\tools\test.ps1` builds Release binaries and runs all **10 CTest suites** (`test_net_bus`, `test_plan_staging`, `test_plan_history`, `test_multi_action`, `test_squad_formation`, `test_sync_points`, `test_speed_and_hover`, `test_i18n`, `test_config`, and `test_e2e_protocol`).
3. **PDB Symbol Dry-Run**: `symtest.exe` validates all required and optional hooks/fields/enums against the real `DoorKickers2.pdb`.
4. **Zero-Disturbance Background In-Game E2E (`.\tools\e2e.ps1`)**:
   - Builds a **local-only** `dk2ml` test plugin (`tests/e2e/tps_e2e_harness.cpp` → `build/tps_e2e_harness.dll`, strictly excluded from `dist/` and Steam Workshop; production `tactical_planning_suite.dll` is completely untouched).
   - Isolates `GetForegroundWindow`, `GetCursorPos`, `GetAsyncKeyState`, `SetForegroundWindow`, `SetFocus`, `SetCursorPos`, `ClipCursor`, `ShowWindow`, `SetWindowPos`, and `GDI32!SwapBuffers` via process-local PE64 IAT patching across `DoorKickers2.exe`, `dk2ml.dll`, and `tactical_planning_suite.dll`.
   - Cloaks the muted windowed game via `DWMWA_CLOAK` (with dynamic multi-monitor off-screen fallback), injects virtual Win32 mouse/keyboard messages over an AppContainer-safe file channel in `api->GetConfigDir()`, and captures real GPU frames directly via `glReadPixels` before `SwapBuffers`—never touching the user's physical mouse, keyboard, or foreground focus.
   - Guarantees byte-exact `options.xml` restoration and temporary harness cleanup inside `finally`.

```powershell
# Run full zero-disturbance in-game E2E scenario (v125)
.\tools\e2e.ps1 -Scenario v125

# Run lightweight main-menu & F9 panel smoke scenario
.\tools\e2e.ps1 -Scenario smoke
```
