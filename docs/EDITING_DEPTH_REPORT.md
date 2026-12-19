# Planforge 六档编辑深度滑条与自定义模块｜修复收尾执行报告

日期：2026-12-19
审查基线：`9f224b3`；本次开始工作基线：`b5c2749`（分支 `main`，工作区干净，已保留此前“编辑深度并入主工具栏左侧”的调整）
最终状态：未提交工作区改动（17 个源码/测试文件 + 本报告）

## 1. 交付目标与实现

- **主标签 / 菜单 / 回落统一路由（P0-01）**：新增 `resolveSubpage()`（`editing_depth.cpp`），`PflWindow::navigate()` 统一计算合法目标页/子页，优先保留当前仍在 `visibleSubpages()` 内的子页或最近合法子页，否则取首个可见子页；工作区隐藏时普通导航回任务页，不再把隐藏子页或隐藏工作区强行显示。`contentTabs` 及进度图/资源/工序库/空间/现场/分析子页回调全部改用同一 `navigate()`/`setActiveState()` 路径，移除原 `setCurrentIndex(0)` 重置；批量更新用 `routing` / `applyingEditingDepth` 阻断重入，完成后同步内容、活动 ID、资源类别筛选、工具栏/动作、焦点与查找快捷键。
- **按功能统一控制入口（P0-02）**：`PflWindow::registerActionGate()/applyFeatureGating()` 以功能集合统一决定菜单/工具栏/右键动作的可见与可用，`updateActions()` 每次刷新后重新执行，避免刷新后重新放开隐藏入口。L0 收起类型转换、串联/并行组、新增事件/里程碑入口与组织菜单；L2 开放项目日历与时间条件；L3 开放工种、资源/工序库、班组驱动生产率与按需“管理作业面容量”；L4 开放材料/到货、空间状态与路径；L5 开放实际进度/实耗；诊断、控制链、历史只读证据、方案比较与已有结果解释保持可达。`TaskDialog` 按功能隐藏页签/行并禁用隐藏模式项与类型转换，隐藏字段仍在提交的完整 `Activity` 中保留原值。
- **隔离与真实往返（P0-03）**：重写/补充 `editingDepthIsolationRoundTrip`：隔离 QSettings、显式开启并断言自动排程、先产生有效结果并排空防抖/求解、对照编辑验证计数器能检测事务与求解、撤销恢复后重新建基线，再执行 3 轮 `4,3,2,1,0,1,2,3,4,5` 共 30 次有效切档；断言内存/磁盘字节、修订号、脏标记、撤销/重做索引、当前结果有效性与业务签名、六类运行计数器（求解启动/取消/失效取消/保存/事务/撤销/重做）增量均为 0。新增字段保留测试：`04-site-constraints.pfl` 在 L4→L1 与 `coverage.pfl`（补充 `ACTUAL_CONSUMPTION` 并先断言含实绩、实际工作区间、实际占用、基线与剩余量）在 L5→L0 只改 T1 名称，保存重开后除名称外记录逐字段一致；已有实绩任务在 L0 类型转换被禁用、删除尝试取消后字节/修订/撤销栈不变。真实 CLI 覆盖 D06/D08/D22，假 CLI 覆盖求解中切档与外部真实编辑导致的旧结果拒绝。
- **条件来源与摘要（P1-01）**：重写 `updateProjectUsageSummary()`，按稳定 ID 去重并区分“工程已使用 / 已定义未绑定 / 已设置 / 本次限制”；“本次限制”只来自当前有效结果（过期/缺失/无证据时明确给出“结果已过期…不推断限制原因”），按修订号与结果代号缓存，纯切档不重新解析或调用 CLI。`TaskDialog::taskUsageSummary` 改为按 `setConditionSummary()` 更新的简短摘要，优先显示待排原因、工期锁定原因与隐藏约束，空摘要不占位。
- **临时展开、定位与返回（P1-02）**：新增 `beginTemporaryView()/endTemporaryView()`、`temporaryViewBar` 横幅（“临时展开 · 返回原视图”及“返回原视图”按钮）。显式对象定位（如 L1 定位仅设备/材料/空间对象、待排原因相关对象）只临时加入目标所需功能并只打开目标父页/子页，写 `editingDepth.temporary` 而非偏好；返回/关闭后恢复原页、子页、选中任务与焦点；对象不存在、被筛选或只读历史时明确提示且不跳相邻行、不残留临时状态。L3 起任务页提供“管理作业面容量”，仅展开 `space/workfaces` 容量管理子页，关闭后回原任务。滑条/紧凑入口复用同一状态与选中集合，不写长期偏好。
- **滑条说明与取消路径（P1-03）**：`EditingDepthSlider` 增加 `setMouseTracking`、逐刻度悬停命中（`hovered` 信号、`hoveredValue()`、刻度强调与 `QToolTip` 显示名称/用途/新增能力，不改变已应用状态）；窗口失活、失去抓取、焦点丢失、隐藏、Esc、工程切换均取消手势并清除预览，迟到释放不提交；`load()` 切工程前主动取消手势/清预览/清临时展开。紧凑弹层复用同一六档滑条与自定义操作。
- **兼容与持久化（P2）**：偏好仍按工程路径哈希隔离保存预设/最近预设/自定义模块/源码固定；未命名工程不写空路径；多工程交替打开、重启恢复与自定义组合已测。未知预设回退 L1、未知模块键忽略。列宽/顺序、用户隐藏列、树层级/展开保持；图表缩放不随切档重置（沿用既有图表测试）。README 与内置“快速入门”帮助已更新。

## 2. 改动文件

修改：

- `src/ui/editing_depth.{h,cpp}`：`resolveSubpage()`；`space` 工作区子页在工作面容量开启时可按需可见。
- `src/ui/pfl_window_p.h`：路由/临时展开/动作门控状态、运行时计数器、只读检查访问器（`documentBytes/Revision/Dirty`、`undoDepth/canRedo/lastOperation`、`runtimeCounters`、`currentResultSignature`、`taskConditionSummaryFor` 等）、新信号（`solveCancelled/projectSaved/documentTransaction/undoCommand/redoCommand`）。
- `src/ui/pfl_workspaces.cpp`：统一 `setActiveState()/navigate()`、`syncOuterTabVisibility()`、子页信号走统一路由、资源类别筛选同步。
- `src/ui/pfl_layout.cpp`：横幅、动作门控注册、`editingDepth`/组织/记录/任务动作统一门控、任务页“管理作业面容量”、兼容“施工资源”显式临时展开、撤销/重做与取消计数、帮助文本更新。
- `src/ui/pfl_editing_depth.cpp`：`applyEditingDepthUi()` 临时/隐藏安全回落、`beginTemporaryView()/endTemporaryView()/openWorkfaceCapacityManager()`、用量索引与分级摘要、任务摘要、滑条/紧凑弹层同步。
- `src/ui/pfl_navigation.cpp`：`navigateTo()` 临时展开隐藏功能/页面/子页；缺失对象/只读历史保护；对话框关闭后恢复。
- `src/ui/pfl_actions.cpp`：任务/右键动作门控注册与按功能判断。
- `src/ui/pfl_results.cpp`：发布结果后刷新用量索引、`solveStarts` 计数、结果签名/结果代号。
- `src/ui/pfl_window.cpp`：刷新时统计事务/失效取消、切工程取消手势与清临时状态、保存计数/信号、撤销重做事务屏蔽。
- `src/ui/task_dialog.{h,cpp}`：`setConditionSummary()`、按功能隐藏/禁用页签与行、隐藏字段保值、模式项按功能禁用。
- `src/ui/editing_depth_slider.{h,cpp}`：逐刻度悬停提示与强调。
- `tests/fake_cli.cpp`：新增 `# solveHold=` 求解暂停标记，用于确定性的求解中切档/编辑拒绝测试。
- `tests/pfl_ui_tests.cpp`：新增 8 个编辑深度专项测试；旧功能测试通过 `ProgressiveWindow` / `createLegacyWindow` 显式选择 L5 预设，并更新与新路由规则（保留合法子页）一致的旧断言。
- `README.md`、`docs/EDITING_DEPTH_REPORT.md`：文档与帮助更新。

## 3. 验证命令与结果

环境：Windows 11（win32）、MSVC 14.44.35207、Windows SDK 10.0.26100.0、Qt 6.12.0 msvc2022_64、CMake/Ninja（`CMakePresets.json` 的 `msvc-release` 预设）。
命令通过 `build/build.ps1` 初始化 VS 环境后执行。

```powershell
# 构建全部目标（CLI、桌面程序、测试）
.\build\build.ps1                      # exit 0（成功）

# 编辑深度专项 15 个测试函数
$env:QT_QPA_PLATFORM='offscreen'
Set-Location build\msvc-release
.\pfl_ui_tests.exe editingDepthPolicyMatrix editingDepthDefaultVisibilityAndMenus `
  editingDepthToolbarReplacesFileButtons editingDepthSliderDragPreviewCommitCancel `
  editingDepthCustomModulesAndColumnIsolation editingDepthSolverAndDocumentIsolation `
  editingDepthTaskPagesAndSourcePin editingDepthTabAndMenuRouting `
  editingDepthFeatureGatingAcrossModules editingDepthIsolationRoundTrip `
  editingDepthFieldPreservation editingDepthUsageAndTemporaryNavigation `
  editingDepthSliderHoverCancelAndCompact editingDepthSourceDraftAndSolverSwitch `
  editingDepthMultipleProjectsAndRealCli -o depth-final.txt,txt
# Totals: 17 passed, 0 failed, 0 skipped, 0 blacklisted (12058 ms), exit 0
# （含 initTestCase/cleanupTestCase 共 17 项）

# 相关套件
.\build\build.ps1 -Test -Filter "process_boundary|chart_tests"
# 2/2 passed, exit 0

# 全量 UI 测试
.\pfl_ui_tests.exe -o full-latest.txt,txt
# Totals: 142 passed, 0 failed, 0 skipped, 0 blacklisted (59585 ms), exit 0

git diff --check                         # exit 0
```

说明：全量运行在离屏模态对话框计时下曾出现既有不稳定用例（详见 §5），最终完整一次为 142 passed / 0 failed；专项与实际 CLI 用例均有独立复跑证据。

## 4. 验收矩阵状态

图例：通过 = 有自动化/真实 CLI 证据；部分 = 机制已实现但缺独立端到端断言；未验证 = 未执行（含多 DPI/读屏/人工场景）。

| 编号 | 状态 | 证据/说明 |
|---|---|---|
| D01 | 通过 | `editingDepthDefaultVisibilityAndMenus`：默认 L1，常驻工作区 3/3/3/5/7/7，菜单勾选同步 |
| D02 | 通过 | `editingDepthPolicyMatrix` + `editingDepthFeatureGatingAcrossModules`：预设累加、按功能隐藏入口 |
| D03 | 部分 | `editingDepthFeatureGatingAcrossModules` 检查 L0 任务表单仅基本/工期页、类型与工程量模式受限；L0 新建后直接排程未单独自动化 |
| D04 | 部分 | L0/L1 前后置/网络图入口与组织动作门控已逐档断言；`progressive-01.pfl` 关系生效未单独 CLI 复测 |
| D05 | 未验证 | 纯切档不改文档已由隔离测试保证；L2 补班降到 L0 的日历例外定位未单独自动化 |
| D06 | 通过 | `editingDepthMultipleProjectsAndRealCli`：`progressive-03.pfl` L3→L1 真实 CLI 结果日期/待排/占用一致（含 2026-12-07T17:00）；`editingDepthUsageAndTemporaryNavigation` 验证 L1 临时定位 E1 并返回 |
| D07 | 部分 | L0 独立估算模式可用且字段保留由 `editingDepthFeatureGatingAcrossModules`/`TaskDialog` 隐藏保值验证；`progressive-04.pfl` 逐字段往返未单独自动化 |
| D08 | 通过 | `editingDepthFieldPreservation`：`04-site-constraints.pfl` L4→L1 只改 T1 名称，记录逐字段一致；真实 CLI 业务结果前后一致 |
| D09 | 通过 | `editingDepthIsolationRoundTrip`：`progressive-05.pfl` 纯切档磁盘/内存字节一致；`editingDepthFieldPreservation`：`coverage.pfl`（先断言行存在）实绩、实际工作区间、实际占用、基线、剩余量、材料实耗逐字段保留 |
| D10 | 通过 | `editingDepthMultipleProjectsAndRealCli`：`blocked.pfl` L0 求解摘要含“待排”，定位 EV2，保持 L0 且未自动确认事件 |
| D11 | 通过 | `editingDepthTabAndMenuRouting`：L5 查看实绩 → L4 进入 `site/materials` → L1 回 `tasks/tree` |
| D12 | 通过 | `editingDepthTabAndMenuRouting`：仅设备点击资源直达 `equipment`；仅材料/仅实绩点击现场分别落 `materials`/`actuals`；`editingDepthCustomModulesAndColumnIsolation` 覆盖自定义设备+实绩 |
| D13 | 部分 | `editingDepthMultipleProjectsAndRealCli` 多工程隔离/重启恢复；`editingDepthCustomModulesAndColumnIsolation`/`editingDepthSliderHoverCancelAndCompact` 取消与恢复自定义；另存为继承未通过系统文件对话框自动化 |
| D14 | 通过 | `editingDepthCustomModulesAndColumnIsolation`：列宽/顺序、任务树层级/展开跨档保持；图表缩放由既有图表测试覆盖 |
| D15 | 部分 | `editingDepthSourceDraftAndSolverSwitch`：源码草稿、光标、选区、修改标记跨切档保持；未提交表单跨档取消的专项未单独断言 |
| D16 | 通过 | `editingDepthIsolationRoundTrip`：自动排程开启、30 次有效切档后求解/取消/保存/事务/撤销重做增量均为 0 |
| D17 | 通过 | `editingDepthSourceDraftAndSolverSwitch`：假 CLI 暂停时切档不取消原求解、释放后正常发布；真实编辑导致旧求解 stale 取消、旧结果不发布 |
| D18 | 部分 | 临时展开只读定位/返回与一次应用、撤销机制已有；低档经临时入口实际修改并核对一笔撤销的专项未单独自动化 |
| D19 | 部分 | `editingDepthUsageAndTemporaryNavigation`：缺失对象/只读历史提示且不跳转、不残留临时态；隐藏页签错误定位沿用 `focusError` 临时展开，逐字段低档错误定位未单独断言 |
| D20 | 部分 | 源码页各档可达/固定由既有测试覆盖；任意档打开方案比较未新增专项断言 |
| D21 | 部分 | `editingDepthUsageAndTemporaryNavigation`：未绑定→绑定→求解→编辑失效→撤销摘要来源变化；失效快照不显示为当前证据；重新加载同路径后的专项断言未单独编写 |
| D22 | 通过 | `editingDepthMultipleProjectsAndRealCli`：`progressive-05.pfl` L0 与 L5 真实 CLI 结果签名（日期、待排、班组分配、占用、预留、剩余）一致 |

| 编号 | 状态 | 证据/说明 |
|---|---|---|
| S01 | 通过 | `editingDepthSliderHoverCancelAndCompact`：悬停六刻度发出 `hovered`、逐刻度提示、无提交/无应用/无偏好写入；默认 L1 与刻度等距由策略/滑条实现与既有测试覆盖 |
| S02 | 通过 | `editingDepthSliderDragPreviewCommitCancel`：L0 拖过五档预览计数 ≥5、松开一次提交、界面 3→7 |
| S03 | 通过 | 同测试：点击刻度/端点一次有效提交 |
| S04 | 通过 | 同测试：L1→L5→L1 松开后档位/偏好不变；提交请求虽到但 window 无界面应用 |
| S05 | 通过 | `editingDepthSliderHoverCancelAndCompact`：失活、丢失抓取、切工程取消并清除预览、迟到释放 0 提交；Esc 由既有测试覆盖 |
| S06 | 通过 | `editingDepthSliderDragPreviewCommitCancel`：左右/Home/End 边界不循环、滚轮忽略、菜单勾选一致 |
| S07 | 通过 | `editingDepthCustomModulesAndColumnIsolation`：取消保持 L1，确认只开启所选模块 |
| S08 | 通过 | 同测试 + `editingDepthSliderHoverCancelAndCompact`：自定义点击最近预设同刻度退出自定义，再打开保留组合 |
| S09 | 通过 | 同测试：自定义拖动后 Esc 保留自定义，Enter 恢复最近预设 |
| S10 | 通过 | 视图/菜单切档、重启恢复、多工程切换已测；任务树层级独立 |
| S11 | 未验证 | 常规/窄窗口与紧凑入口已自动化；100%/150%/200% 系统缩放、读屏人工验收未执行 |
| S12 | 通过 | `editingDepthSourceDraftAndSolverSwitch`：源码草稿/选区/修改标记保持，求解中连续切档不新增求解、不中断原求解 |

## 5. 全量失败与单测复跑记录

- 最终全量（`full-latest.txt`）：**142 passed / 0 failed / 0 skipped**，exit 0。
- 过程中完整运行曾出现既有离屏模态对话框计时不稳定用例，均已单测复跑并通过，未通过弱化断言或延长等待消除：
  - `sharedEquipmentAndRefinement` 全量失败（模态预览窗口时序）；单独复跑 3 次均通过（PASS）。
  - `sourceGuiLinks` 全量失败（`doc.save().empty()` 临时文件）；单独复跑通过（PASS）。
  - `releaseInSequence` 在全量中曾超时；单独复跑 5 项全部通过（PASS）。
  - `editingDepthFieldPreservation` 在全量中曾因测试自身模态交互阻塞超时；已改为 `ModalSteps` 安全交互，随后专项与最终全量均通过。
- 本轮修复中还更新了依赖旧默认全功能的既有测试：`ProgressiveWindow`/`createLegacyWindow` 显式选择 L5，`p2Workspaces`、`resourceTabDefaultsToCrew` 改为断言“保留当前合法子页”的新路由规则，`p01CommandContext`/`crewBatch`/`nativeBusinessForms`/`catalogAndCalendar`/`p21PathSelector` 等通过兼容入口或显式预设通过。

## 6. 已知差异、限制与未验证项

- 未生成屏幕截图/人工截图；多 DPI（100/150/200%）、读屏、macOS/Linux 实机人工验收未执行，标“未验证”。
- 任务表单校验错误的字段级临时展开仍沿用既有页签级临时展开（隐藏高级字段所在页签会被展开并聚焦）；隐藏行内部逐字段错误定位未单独自动化。
- 另存为通过系统文件对话框继承偏好的流程、L4→L1 未提交表单取消、低档临时入口实际修改并撤销的端到端专项未自动化，报告标“部分”。
- 全量测试在离屏模态对话框计时下仍有偶发既有不稳定用例；最终完整运行已 0 失败，并保留单测复跑结果。
- 未修改 PFL 格式、CLI 协议、排程算法、业务默认值或历史只读保护；所有纯切档均不调用求解器、不写文档、不写当前结果。
