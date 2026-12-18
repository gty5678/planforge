# GUI P2 实施与验收报告 — 工作区与整体操作体验

实施基准为 `main` 的 `69a31b2`（GUI P1.1.1-05）。本轮沿用 Qt Widgets、PFL v1、`ProjectDocument` 事务、独立 CLI 进程边界和三图数据契约；视图状态（主页面、子页、列配置、缩放、布局）用 `QSettings` 保存，不写入 PFL；工程修改仍全部走现有文档事务。

## 交付内容

| 任务 | 实现 |
|---|---|
| GUI-P2-01 重组主窗口 Tab | `pfl_layout.cpp` 将主窗口重组为八个一级工作区：任务、进度图、资源、工序库、空间与路径、现场、分析、PFL 源码。旧的任务表/横道图/双代号/单代号/施工资源/工程记录/班组工作区间/现场时间线/排程分析全部映射到对应工作区或内部子页。高级工程记录移到“工具 → 高级工程记录”，保留记录 CRUD 与源码定位。导航统一使用 `activePage/activeSubpage`、`outerPages/subpages/subpagePages` 和 `navigateTo()`；旧 `showPage/currentPageContent` 保留并由路由表驱动。视图菜单直接切换八个工作区，无重复一级菜单；`view_legacy_resources` 仅为兼容测试/旧入口的隐藏动作。 |
| GUI-P2-02 精简任务表与显示单位 | 新增 `src/ui/pfl_display.*`：18 个稳定列标识，默认可见任务名称、工种、工期、开始、完成、状态六列；列设置支持勾选、上移/下移、保存可见性/顺序/宽度、恢复默认，按 `preferenceKey()` 存入 `QSettings`。读取旧配置时过滤未知列、补齐新增列并强制保留名称列。工期/实际历时/预计剩余按工日（480 分钟）、自然日（1440 分钟）、小时、分钟显示；等待/养护自动按自然连续时间格式显示；工程量模式读 `forecastMinutes`，预测失败显示“未计算”，汇总显示“—”，未记录显示“未记录”，不把占位 `durationMinutes` 当预测工期。任务树数据用 `Qt::UserRole+1` 保存数值/日期/文本类型化排序键，`TaskItem::operator<` 按列类型排序。 |
| GUI-P2-03 图表与任务联动 | `GanttWidget` 新增 `rowIndex/hitTaskAt/revealTask`，`NetworkWidget` 新增 `hitTaskAt/revealTask`。图表双击唯一命中任务通过 `editTask(..., overlay=true)` 打开属性并保持图表页；右键菜单提供“在任务树中定位 / 打开任务属性 / 查看前后置 / 排程原因 / 关联资源 / 定位 PFL 源码”。任务树右键提供定位横道图/双代号/单代号（`locateGantt/locateDual/locateSingle`），`locateTaskInChart()` 同步子页、展开层级、必要时打开里程碑显示并保持各图独立缩放。重叠节点命中返回 0 并提示回任务树；表头、空白、失效/过期结果不提供编辑动作；不直接拖动预测条改结果。 |
| GUI-P2-04 统一保存、应用、取消与撤销 | `TaskDialog` 改为“应用”（提交当前未应用修改到内存 PFL 后保持表单打开，可继续编辑）、“应用并关闭”（成功后关闭）和“取消”（丢弃当前未应用修改）。`editTask` 从当前文档 `candidate()` 重放跨分类修改并 `commitCandidate()` 一次提交；`TaskDialog::adoptCommit()` 更新表单基准；无修改或重复应用不产生新事务。保存仍只由“保存/另存为”写盘；撤销/重做区分源码页本地撤销与工程事务撤销。`ManagedDialog` 在关闭时对已提交修改提示“关闭并保留 / 继续编辑”；`BatchDialog` 对未提交批量草稿提示放弃确认。保留 revision、会话、原文摘要核验与外部磁盘修改/源码草稿守卫。 |
| GUI-P2-05 统一实体选择器和跨页定位 | 新增 `src/ui/pfl_navigation.cpp`：`NavigationTarget{kind,id,subpage,section,line,readOnly,sourceTag}` 与 `navigateTo()` 支持任务、事件、资源、材料、工序、空间、原始记录和高级现场记录；按 `T/EV/C/E/S/M` 等命名空间匹配稳定 ID，不以裸整数误配。`openEntitySelector()` 提供类型过滤与编号/名称/详情搜索（“视图 → 定位对象…”，Ctrl+Shift+L），同名对象按 ID 区分。资源“关联任务”对话框列出直接需求/实绩占用并可定位任务、打开属性、跳横道图或资源日历；分析/控制链/瓶颈表可双击定位任务、资源或材料；材料“需求与实耗…”可按任务、截止时刻查询并定位任务；源码记录可映射到业务对象，业务对象可定位源码。历史/归档 `sourceTag`/`readOnly` 被只读拒绝；对象不存在、已删除、被筛选隐藏或源码草稿未处理时给出明确提示，导航不修改 PFL、不触发求解。 |

### 入口对照（P1 → P2）

| P1 入口 | P2 入口 / 子页 |
|---|---|
| 任务 | 任务 → 任务树（属性对话框仍由双击/编辑任务/右键打开） |
| 横道图 / 双代号时标网络图 / 单代号时标网络图 | 进度图 → 横道图 / 双代号 / 单代号（`chartTabs`） |
| 施工资源 / 班组工作区间 | 资源 → 班组 / 设备 / 资源日历 / 班组工作区间 |
| 工序库 / 工序步骤 / 步骤关系 / 工序衔接 / 公共库 | 工序库 → 工序标准 / 步骤模板 / 步骤关系 / 工序衔接 / 现场实例 / 公共库 |
| 路径与空间 / 作业面 / 节点 / 路段 / 路线 / 状态 / 前提 / 效果 | 空间与路径 → 对应七个子页（完整空间工作区仍可打开） |
| 现场实绩 / 材料 / 空间状态 / 时间线与冲突 | 现场 → 施工实绩 / 材料 / 空间状态 / 现场时间线与冲突 |
| 排程分析 / 历史/方案比较 | 分析 → 排程分析 / 控制链 / 资源瓶颈 / 方案比较 / 结果历史（历史只读） |
| 工程记录 | 工具 → 高级工程记录 → 查看工程记录（独立 `advancedRecordsDialog`） |
| 业务管理各旧菜单 | 工具 → 高级业务记录保留快捷入口；工作区内复用 `editBusiness`/`manage` 同一实现 |

### 任务显示单位规则

| 场景 | 显示 |
|---|---|
| 固定工期 / 工作日历 | 工日（480 分钟）、小时、分钟，例如 `3 工日`、`1 小时 15 分钟` |
| 自然连续 / 等待养护 | 自然日（1440 分钟）、小时、分钟，例如 `7 自然日`、`1 自然日 12 小时` |
| 工程量驱动 | 读取领域 `forecastMinutes`，显示友好单位；无有效预测显示“未计算”；提示文本说明占位分钟不作预测 |
| 汇总任务 | 工期“—”，实际历时/预计剩余“—”，不推断叶节点值 |
| 事件/里程碑 | 工期“—”，剩余“—”，实际历时按已记录起止显示或“未记录” |
| 实际历时 / 预计剩余 | 实际起止完整才显示实际历时，否则“未记录”；预计剩余按显式记录→有效排程结果→工程量公式优先，否则“未记录/未计算” |

## 测试与验收证据

环境：macOS 27.2.1 arm64，Qt 6.12.0，Apple Clang 17，Ninja Release；所有窗口测试使用 `QT_QPA_PLATFORM=offscreen`。

```sh
cmake --build --preset macos
QT_QPA_PLATFORM=offscreen ctest --preset macos --output-on-failure
cmake --preset macos -B build/p2-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/p2-cli
ctest --test-dir build/p2-cli --output-on-failure
ctest --test-dir build/macos -R "process_boundary|chart_tests" --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build/macos/pfl_ui_tests \
  p2Workspaces p2TaskColumnsAndUnits p2ChartLinkage p2Transactions p2EntityNavigation p2ConstructionWalkthrough
PFL_MEASURE=1 QT_QPA_PLATFORM=offscreen build/macos/pfl_ui_tests p2InteractionPerformance
```

结果：

- **桌面 CTest：10/10 通过**（含 `process_boundary`、`chart_tests`、`pfl_ui_tests`；`pfl_ui_tests` 27.44 秒，78 个测试槽全部通过）。新增 P2 用例：`p2Workspaces`、`p2TaskColumnsAndUnits`、`p2ChartLinkage`、`p2Transactions`、`p2EntityNavigation`、`p2ConstructionWalkthrough`，以及 `PFL_MEASURE` 下的 `p2InteractionPerformance`。既有 UI 测试按新工作区入口适配后全部通过。
- **纯 CLI CTest：7/7 通过**（`engine_tests`、`core_tests`、`scheduler_parity_tests`、`calendar_tests`、`network_tests`、`text_tests`、`cli_tests`）。
- **process_boundary：Passed**；`chart_tests` 新增 `hitTestingRejectsChromeAndAmbiguousNodes`，覆盖表头/空白返回 0、Gantt 命中与 `revealTask` 展开、最低缩放下同层重叠里程碑返回歧义 0。
- **2 倍缩放离屏：8 passed, 0 failed**（6 个 P2 功能用例加 init/cleanup）。
- **真实示例走查**：`p2ConstructionWalkthrough` 复制 `examples/construction.pfl` 到临时目录，经界面修改 T101 生产率/新增 T102 前置/新增 M302 材料需求/修改完成量 45、修改 T105 养护工期为 36 小时、资源页改名设备 E204、应用保持窗口再“应用并关闭”、验证磁盘字节未变、CLI 计算排程、分析树定位回任务、材料需求与实耗查询、归档快照并打开只读归档查看、保存、CLI `validate`、关闭后重开检查持久化，同时断言仓库示例原文件字节未变。另一既有 `p1ConcretePourWorkflow` 继续使用 `05-concrete-pour.pfl` 临时副本回归。
- **2 倍缩放 / 小窗口**：`p2Workspaces` 在 900×600 窗口下检查八个工作区页签和视图菜单可达，中文任务/资源/材料名称在各列表与图表中正常显示或省略。未在 Windows/Linux 本地运行，未在物理高 DPI 屏幕上人工检查；macOS 系统菜单实际外观、键盘焦点遍历与中文输入法未做人工验收。

### 性能前后对照（同一基准样本、同一操作）

在独立临时 worktree `/tmp/planforge-p2-base`（HEAD `69a31b2`）和当前工作树分别运行同一 `p2InteractionPerformance` 函数：生成 1000/5000 个平级任务的最小 PFL，离屏加载窗口（不计算排程），记录加载、任务↔进度图切页（10 次往返均值）、任务树选择（20 次均值）与打开/取消任务属性（3 次均值）延迟，单位毫秒，单次本机观察，不设通过阈值。

| 任务数 | 版本 | 加载 | 切页 | 选择 | 打开属性 |
|---:|---|---:|---:|---:|---:|
| 1000 | 基线 `69a31b2` | 17.89 | 1.772 | 1.152 | 22.303 |
| 1000 | P2 工作树 | 22.45 | 1.444 | 1.207 | 22.812 |
| 5000 | 基线 `69a31b2` | 49.20 | 1.677 | 1.342 | 72.627 |
| 5000 | P2 工作树 | 57.58 | 1.301 | 1.601 | 73.148 |

说明：P2 默认 18 列并刷新嵌入工作区，加载略增；任务↔进度图切换平均略降；任务选择与属性打开在单次测量中与基线接近。样本为无依赖、未排程的最小任务，不包含真实复杂工程排程、三图绘制或 1000/5000 任务图表交互，不能外推到复杂项目。

## 边界与未完成项

- 通用 P1 单记录表单（资源、材料、关系等较小的业务表单）继续使用“确定/取消”逐条提交语义与 `editBusiness` 校验，本轮在任务属性编辑器实现完整“应用/应用并关闭/取消”，在列表管理器实现“关闭并保留/继续编辑”和批量草稿提示；未给每个小表单单独增加“应用”按钮。
- 任务页可选只读摘要/快捷属性面板未实现；任务属性仍通过双击、编辑任务按钮和右键分类入口打开同一 `TaskDialog`。
- 任务树右键定位三种图表与图表右键动作已实现，但未做物理鼠标拖动/触控板手势人工走查；里程碑显示开关在定位隐藏事件时会自动启用。
- 高级记录选择器未纳入统一实体选择器，仍通过“工具 → 高级工程记录”浏览/编辑；普通对象类型（任务/事件/资源/材料/工序/空间）由统一选择器覆盖。
- Windows/Linux 的构建、菜单栏/快捷键、高 DPI 和平台样式未在本机执行；相关结论仅来自 macOS 离屏测试。没有新增 PFL 字段、数据库、GUI 排程逻辑或构建产物提交。
