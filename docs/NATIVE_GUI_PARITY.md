# 原生 PFL 桌面版功能对照

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

原生窗口、结果导入和历史只读窗口均使用[独立进程协议](ENGINE_PROCESS_PROTOCOL.md)。三图共享已验证的日期和控制链，缺少实绩区间时注明未记录。分析页读取 CLI 报告，批准基准仍须显式操作。

本轮入口调整及 macOS 测试见 [GUI P0 报告](GUI_P0_REPORT.md)。对象级业务编辑（GUI P1）见下节及 [GUI P1 报告](GUI_P1_REPORT.md)。以下为历史验收记录。

## 2026-12-17 工作区与整体操作体验（GUI P2，当前入口）

当前主窗口固定为八个一级工作区，导航统一使用 `page/subpage` 标识与 `PflWindow::navigateTo()`，不再依赖页签索引或 `tabs->currentWidget()` 判断业务对象。以下为当前版本入口；其后 P0/P1 章节保留为历史验收记录。

| 一级工作区 | 子页 / 内容 | 主要组件与入口 |
|---|---|---|
| 任务 | 任务树、任务属性、关系、施工组织 | `taskTree` 默认六列（名称、工种、工期、开始、完成、状态），其余列由“列设置…”按稳定标识配置；双击、编辑任务、右键分类直接进入同一 `TaskDialog`（8 分类）。右键可定位横道图/双代号/单代号并保留缩放。 |
| 进度图 | 横道图、双代号时标网络图、单代号时标网络图 | `chartTabs` 内部切换，三图独立缩放/筛选/导出 PNG。图表右键定位任务树、打开属性、前后置、排程原因、关联资源、PFL 源码；双击唯一命中任务打开属性且留在图表页；重叠节点、空白/表头和失效结果不执行编辑动作。 |
| 资源 | 班组、设备、资源日历、班组工作区间 | 前两页共享 `resourceTree` 按类别过滤；资源日历提供汇总与编辑；班组工作区间复用原日历与过滤控件；资源“关联任务”列出直接需求与实绩占用并可定位任务/打开属性/横道图/资源日历。 |
| 工序库 | 工序标准、步骤模板、步骤关系、工序衔接、现场实例、公共库 | `catalogTabs` 内嵌 `SectionView`，复用 `editBusiness`/`manage`；实例页可定位任务、打开完整工序工作区或生成任务；公共库入口保留。 |
| 空间与路径 | 作业面/通道、路径节点、通行路段、运输路线、空间状态、空间前提、完成效果 | `spaceTabs` 按真实 `servesAsWorkface()`/通道语义过滤资源；作业面提供资源日历、空间状态、关联任务入口；完整空间工作区（含路线预览/草稿）仍可打开。 |
| 现场 | 施工实绩、材料、空间状态、现场时间线与冲突 | `siteTabs` 内嵌实绩/材料/空间列表并保留新增表单、批量与台账动作；材料页“需求与实耗…”按任务汇总计划、实耗与差额并定位任务；时间线/冲突保留筛选。 |
| 分析 | 排程分析、控制链、资源瓶颈、方案比较、结果历史 | `analysisTabs` 读取当前 CLI 报告；分析/控制链/瓶颈双击可定位任务、资源或材料；历史页只读入口与当前结果隔离。 |
| PFL 源码 | 源码编辑、校验、引用、差异 | 复用 `SourceEditor`；记录导航映射到任务、事件、资源、材料、工序、空间与高级现场记录，保留草稿守卫与本地撤销。 |

高级工程记录不再占用主工作区。“工具 → 高级工程记录 → 查看工程记录”打开独立 `advancedRecordsDialog`，保留全记录浏览、新增/编辑/删除及源码定位；“工具 → 高级业务记录”保留原管理器的快捷入口，但对象级编辑与工作区复用同一实现。

| GUI-P2 关键合同 | 实现与验证 |
|---|---|
| 精简任务表与显示单位 | `src/ui/pfl_display.*` 定义稳定列 key、默认可见列、`QSettings` 持久化与恢复默认（名称列强制保留、旧配置补列/安全回退）；工期按工日 480/自然日 1440/小时/分钟显示；等待养护自动按自然连续时间显示；工程量读取 `forecastMinutes`，汇总显示“—”，实际历时/预计剩余只在记录或有效结果存在时显示，否则“未记录/未计算”；树列按数值、日期或文本类型化排序，不按格式化文本排序。 |
| 统一应用/保存/取消/撤销 | `TaskDialog` 提供“应用”（提交到内存并保持窗口）、“应用并关闭”（成功后关闭）和“取消”（丢弃未应用修改）；`editTask` 通过 `candidate()` + `commitCandidate()` 一次提交跨分类修改，成功后 `adoptCommit()` 更新表单基准，无修改时不产生空事务。`ProjectDocument` 外部磁盘修改和源码草稿检查阻止陈旧提交；“保存”才写盘，“撤销”回退上一工程事务。列表管理器关闭时对已提交修改提示“关闭并保留/继续编辑”，批量表单对未提交草稿提示放弃确认。 |
| 图表联动 | `GanttWidget::hitTaskAt/rowIndex/revealTask` 与 `NetworkWidget::hitTaskAt/revealTask`；图表双击/右键经 `eventFilter` 处理；重叠节点返回歧义且不猜测；`locateTaskInChart()` 在三个图表间定位并保留各自缩放。 |
| 统一实体选择器与跨页定位 | “视图 → 定位对象…”（Ctrl+Shift+L）/ `openEntitySelector()` 提供任务、事件、资源、材料、工序、空间类型过滤与编号/名称/详情搜索；`navigateTo(NavigationTarget)` 校验工程、草稿、只读来源和对象存在/可见后导航。分析→任务/资源/材料、资源→关联任务→属性/横道图/日历、材料→需求与实耗、工序→实例→任务、源码↔业务对象均可闭环；历史/归档 `sourceTag` 或 `readOnly` 被拒绝，不会修改 PFL 或触发求解。 |

新增自动化覆盖见 [GUI P2 报告](GUI_P2_REPORT.md)：`p2Workspaces`、`p2TaskColumnsAndUnits`、`p2ChartLinkage`、`p2Transactions`、`p2EntityNavigation`、`p2ConstructionWalkthrough`（真实 `construction.pf` 临时副本，覆盖工期/生产率/设备/前置/材料/实绩、排程、分析定位、材料查询、归档只读与保存重开）以及 `chart_tests` 的图表命中/重叠用例。性能对照同样记录在报告中。

## 2026-12-17 任务事务与对象编辑（GUI P1.1）

任务属性从当前有效工程重放暂存修改，一次保存可同时修改实绩时间、工作区间和实际占用。单独新增的资源保留独立撤销步骤。新任务的附属记录支持保存前增删改。来源规则仅供查看，调整规则请先结束任务编辑。右键“施工实绩”进入任务分类，业务管理的“施工实绩台账”保留批量操作。空间表格区分肯定与否定条件，材料查询提供按任务汇总的计划、实耗及差额。类型能力与测试边界见 [GUI P1.1 验收报告](GUI_P1_1_REPORT.md)。

## 2026-12-17 对象级业务编辑（GUI P1）

| 编号 | 操作与合同 | 验证与边界 |
|---|---|---|
| P1-01 分类任务属性 | 双击任务或右键进入 `TaskDialog` 的 8 个分类页：基本、工期与生产率、班组与资源、作业面与空间、前后置、材料需求、施工实绩、排程结果。显示当前任务名称与编号；修改跨分类合并为一次 `ProjectDocument` 事务与一次撤销；取消、校验失败不修改工程。 | `p1TaskCategories` 验证六类修改一次撤销、注释保留、窗格名称与 ID、实际工作区间增删及 CLI validate。资源占用参数仅写被修改资源行。新增任务附属记录在 `p1NewTaskCrossCategoryTransaction` 验证单事务、临时 ID 重映射与非法引用保持原字节。 |
| P1-02 活动类型适配 | 施工/物流显示工期、生产率、班组与资源；等待/养护按自然连续时间，不显示班组生产率，允许工日 480 / 自然日 1440 单位，单位切换不改变分钟；验收保留工期与检查资源；事件隐藏可编辑工期与不适用资源字段；汇总保留子项汇总与批量工种，不显示普通叶节点排程输入。自然日仅自然连续/等待模式可用。 | `p1TypeAdaptationAndResources` 验证养护 7 自然日=10080 分钟、7/21/168/10080 单位往返、事件隐藏工期、类型转换失败（带资源转事件）原文不变、取消不改变字节、占用参数保真。 |
| P1-03 任务依赖 | 任务属性“前后置关系”列出前置/后继，可按名称/编号筛选，新增前置/后继、编辑间隔/日历/类别、删除；显式记录可编辑，工序/步骤继承派生边只读并可定位来源规则。全局仍保留全部约束、一对多/多对一与作业面串联。 | `p1TaskCategories` 新增前置；`p1DerivedDependencyReadOnly` 验证步骤继承只读且可定位 `STEP_LINKS`；`processDeleteDialogKeepsOrDropsDerived` 继续覆盖规则删除。 |
| P1-04 工序库入口 | 工序步骤、步骤关系、工序衔接菜单统一定位 `catalogWorkspace` 的对应子页并保留子页选中；搜索、属性、标准生产率、步骤、步骤关系、衔接、实例、PFL 复制、公共库与生成任务复用原组件。 | `catalogAndCalendar`、`publicLibraryTransfer` 继续通过；工作区页签保持筛选与选择。 |
| P1-05 空间与路径 | 现场空间工作区按真实 `servesAsWorkface()`/通道语义过滤空间资源并新增路径节点、空间状态、空间前提、完成效果页签；作业面与资源复用同一 `RESOURCES` 编辑器和 ID；新增资源日历、空间状态、关联任务入口；路线草稿与步骤表联动保留。 | `p1SpatialFilterAndDerived` 验证班组/非空间设备不进入空间列表，`is_workface` 通道出现；`catalogAndCalendar` 验证路线预览、日历与撤销。 |
| P1-06 现场对象入口 | 任务属性“施工实绩”直接维护状态、实际起止、完成量、剩余工期、实际班组、工作区间表与实际占用；材料管理器提供“到货记录”“需求与实耗”，计划到货记录编辑复用原状态机，不重复增加库存；作业面页“空间状态”按资源筛选；批量新增、全工程台账与时间线/冲突保留。 | `p1TaskCategories`、`p1NewTaskCrossCategoryTransaction` 覆盖任务实绩/区间与撤销；`nativeBusinessForms` 覆盖批量实绩、资源需求；未合并为单一“现场”Dock 窗口。 |
| P1-07 输入控件 | 业务表单时刻字段使用带可选“记录”勾选的 `QDateTimeEdit`（民用时钟 date/time 分量）；任务工期/占用参数使用数值控件并动态启用阶段/释放字段；自然日与工日区分；材料单位默认继承材料定义；工种颜色提供预览；实际工作区间为可增删表格；错误提示定位到分类页与字段。 | `p01TaskScope`、`nativeBusinessForms`、`p1TaskCategories`、`p1TypeAdaptationAndResources` 覆盖空值、精度、单位与校验。工种技能仍保留英文逗号文本框，未改为多选控件。 |

### 验证命令

```sh
cmake --build --preset macos
ctest --preset macos --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build/macos/pfl_ui_tests p1TaskCategories p1TypeAdaptationAndResources p1NewTaskCrossCategoryTransaction p1DerivedDependencyReadOnly p1SpatialFilterAndDerived
cmake --preset macos -B build/gui-p1-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/gui-p1-cli
ctest --test-dir build/gui-p1-cli --output-on-failure
```

macOS 27.2.1 arm64 / Qt 6.12.0 / Apple Clang 17 / Ninja Release：桌面 CTest 10/10（`pfl_ui_tests` 60 passed，含 `process_boundary`），无 GUI CTest 7/7，2 倍缩放 5 项新测试通过。未在 Windows/Linux 本地运行，未人工检查物理高 DPI 屏幕。

分支 `codex/pfl-native-document`，起点 `f264a3d`。旧窗口参照 `f37811b`。本次 Windows 回归通过，完整界面等价验收仍待完成。右栏列出尚未交付或未验证的行为。

## 源码辅助操作

任务、资源、工程记录的右键菜单和工序库、依赖管理窗口可定位 PFL。源码可反向选择任务和资源，或打开只读工序、依赖列表。横道图任务行和网络图单一命中节点可右键定位，重叠时通过任务树中转。工程记录仍有独立页签。拆分、实例化、工序复制、解除继承、批量新增关系及历史基准导入可在确认窗口查看候选差异。详见 [P1 实现与验证](PFL_SOURCE_EDITOR_P1_REPORT.md)。

## 编辑与保存

“PFL 源码”与“工程记录”并存。源码草稿独立校验，应用后与业务表单共享 ProjectDocument 历史和 CLI 快照。窗口标题标识未应用和未保存状态。应用草稿时会取消已失效的选中目标操作，自动排程会在草稿处理后恢复仍有效的待排请求。非法草稿可单独导出。详见[源码编辑、外部冲突与修复](PFL_SOURCE_EDITOR.md)。

- 用“文件”打开或新建 PFL。任务和资源可双击，工序模板、路径与空间和现场操作集中在“业务管理”。管理器内每次“确定”提交到内存，取消当前表单不提交。关闭管理器保留先前确认的修改，并合并刷新。每次确认可独立撤销，只有保存才覆盖工程。
- 多记录修改用当前版本和实体键匹配。重复且无法区分的现场记录拒绝更新。改字段只替换字段值，删除整行内容时保留行尾注释。撤销保存修改前后的字节，超大工程仍需评估内存占用。外部冲突以磁盘字节检查为准。
- “项目日历”按起止时间编辑班次，仍写入如 `08:00-12:00,13:00-17:00` 的字符串。“排程设置”中每日工时上限调到最小值显示“无限制”，保存为 `none`。日期用 `2026-10-01`，现场时刻用 `2026-10-01T08:15:30`。日历逐日或按范围加入批量日期，再分别设置出勤、容量与备注的“保持不变 / 设置 / 恢复默认（或清空）”意图；未加入日期时不修改例外，常规班次仍可单独提交。容量控件只对资源日历显示；只改备注需要目标日期已有例外记录，否则拒绝并列出日期。
- 自动排程、任务展开深度按规范路径分开记忆。另存后采用目标路径偏好。图表层级、缩放、控制链和里程碑偏好按工程路径和图种分别记忆。历史归档内嵌 PFL 快照和结果，可在移动归档后只读查看。普通结果文件严格匹配当前规范路径、引擎、输入指纹。另存后需重新导出普通结果。仅显式“将当前排程设为计划基线”或历史浏览器的“设为计划基线”写入 PREVIOUS_PLAN。
- 旧加班开关已展开成班次和例外。原始开关、旧偏好、旧备忘和缺少输入快照的排程历史仅可查迁移归档。原生程序不读取旧库，不用 SQLite，也不复制旧版自动保存行为。

## 2026-12-16 GUI 增强清单

本节编号对应 GUI 增强清单。下方原对照表保留旧编号。

| 项目 | 操作与合同 | 验证及边界 |
|---|---|---|
| P1-01 工序库 | 从工序模板进入，搜索编号、名称或工种，切换步骤、FS 规则、工序衔接和实例。属性与实例创建复用原表单。选中多条可预览删除，排序一次提交，双击实例定位任务。 | catalogAndCalendar、processDeleteDialogKeepsOrDropsDerived。实例属性按原合同复制，删除继续提供保留施工逻辑的选项。 |
| P1-02 现场空间 | 业务管理 → 路径与空间 → 现场空间。四页共享工程记录。通道容量和日历来自资源。蓝线为所选路线，橙线为所选步骤。草稿支持追加、移除、拖动排序和双击反向，副本校验后统一提交。 | catalogAndCalendar、nativeBusinessForms。节点按编号环形排列，复杂网络可能重叠，可查有序表。单步工期和需求在步骤表编辑。 |
| P1-03 工作制度 | 班次表按时间排序、汇总并检查重叠。午间、夜间快捷键加入可调整的时段。跨月范围可只加入周末，须选择出勤意图才会写入日期例外。双击已修改日期定位。 | catalogAndCalendar、nativeGallery、calendarIndependentFields。保留工作日或全周模型，禁止跨午夜班次。 |
| P1-04 排程分析 | 用共享 report 显示完整或部分完工、目标、候选、待排主因和冲突。控制链取引擎证据，无 CPM 时差。双击任务行或资源列定位，历史分析只读。 | partialAnalysis、nativeGallery、nativeEditing。按引擎末级计数，另列活动、事件和汇总数量。 |
| P1-05 结果历史 | 排程 → 历史浏览器，扫描工程路径追加 .results 的目录。重命名改变文件名。归档保留原信封和内存快照，拒绝覆盖。旧归档或移动后的归档用“查看只读归档”。 | nativeGallery、nativeEditing、selectedLibraryAndMappedHistory。比较要求相同源路径，编号、名称、类型、父级冲突不作日期匹配。输入一致时用 approve，输入变化后按活动属性、模板、班组和区间筛选，跳过汇总与不兼容项，预览确认后仅写基准。PFL v1 无永久活动标识，同路径同属性的编号重用无法完全识别。 |
| P1-06 公共库 | 工具 → 公共工序库 → 新建或打开公共库。默认 AppDataLocation/libraries，也可选其他目录。独立 PFL 可编辑、保存、另存副本。双向复制预览跨工序依赖，可取消勾选跳过外部衔接。重映射编号，保留目标工种颜色。 | publicLibraryTransfer、selectedLibraryAndMappedHistory。导入后无外部依赖。缺少必需工程设置的旧数据库不支持直接打开，须先迁移为合法 PFL。 |

## 原功能、入口、字段和验证

任务 | 原生入口 | PFL / 存储 | 直接证据 | 状态与边界
---|---|---|---|---
P0-01 | ProjectDocument.applyChanges、changeTrade、moveTask、subtreeRecords | 记录和原字节 | compoundChanges、taskLifecycle、documentTransaction | 原子提交。外部引用可能由终态解析拒绝，未提供全部引用替换向导
P0-02 | 工程工具、任务工具、完工卡、工程记录 | 视图内存 | nativeEditing、nativeGallery | 保持任务选择、折叠和当前页。资源选择按编号恢复，高级记录行未跨刷新定位
P0-03 | TaskDialog、TaskTree、pfl_forms | 共享 Widgets 和原生表单 | nativeBusinessForms、nativeEventForm | 保留旧库适配器。复杂管理器使用独立原生表单，布局有差异
P0-04 | 计算排程、自动排程、取消排程 | solve、fingerprint、ChartData | nativeEditing、nativeGallery | 同指纹可复用当前结果，largeProjectDebounce、crewBatch 验证自动请求合并
P1-01 | 项目 → 项目基本信息、项目日历，排程 → 排程设置 | PROJECT、CALENDAR、CALENDAR_EXCEPTIONS | nativeGallery | 测开工精确时间、none、跨月例外和撤销。无旧加班开关
P1-02 | 项目 → 工种管理 | TRADES、trade、skills | compoundChanges、nativeBusinessForms | 颜色、排序、改名和引用保护。没有拖动排序
P1-03 | 施工资源 → 资源日历 | RESOURCES、RESOURCE_AVAILABILITY、RESOURCE_CAPACITY | crewBatch、calendarIndependentFields、projectCalendarHidesCapacityAndKeepsNotes | 出勤、容量、备注独立 Keep/Set/Clear；跨月日期混合修改互不覆盖，清空/恢复不串改其他字段；项目日历隐藏容量；非法容量、缺例外备注拒绝且可纠正再提交；一次原子提交与一次重排。每日容量遵守正整数契约
P1-04 | 新增同级任务、新增子任务、拖放、删除任务及其子任务 | TASKS、EVENTS、REQUIREMENTS、parent、sort_order、manual_order | nativeEditing、nativeEventForm、taskLifecycle | 删除列出分区计数，禁止无效引用。排程后使用图表层级与顺序，手工拖放写入顺序字段
P1-05 | 业务管理 → 任务依赖关系、全部排程约束 | DEPENDENCIES、PROCESS_LINKS、STEP_LINKS | nativeBusinessForms、nativeProject | 显式关系支持批量。生成关系在总览按规则定位。作业面串联支持拖动排序，部分总览项只供查看
P1-06 | 按作业面拆分、作业面流水 | TASKS、REQUIREMENTS、DEPENDENCIES | taskLifecycle、workfaceCommands、splitWholeConstraints、splitEventAndRejections、splitSupplementConflict、splitPreviewAndUndo | 默认整体继承：原任务每条显式 FS 入边传播到所有子任务、出边从所有子任务接回原后继，保留间隔/日历/类别，来源为显式 manual。补建时有非流水外部关系须显式选择复制共同关系或仅新增作业面，参数冲突时拒绝复制。拆分前 GUI 预览新增/移除边与受影响任务。拒绝实绩、基准、模板/路线、非固定工期和父级作业面绑定；同一文档事务、一次撤销。不提供首尾继承模式
P1-07 | 工序模板、从工序或路线生成任务 | PROCESSES、WORK_STEPS、PROCESS_LINKS、STEP_LINKS、process、instance、step | nativeProject、nativeGallery、detachProcessKeepsEffectiveEdges、processDeleteDialogKeepsOrDropsDerived | 可复制其他 PFL 工序库、查询实例、指定父级及最早开始、创建单项或分步实例。删除工序默认“解除继承，保留施工逻辑”：预演解除引用与规则删除后，将即将消失的有效 FS 固化为显式 manual 边，保留仍有规则支撑的边与显式覆盖且不重复；语义冲突时拒绝默认模式。可选“同时删除派生约束”破坏性模式并二次确认，列出将消失的边与受影响任务。没有独立公共库服务
P1-08 | 路径与空间、从工序或路线生成任务 | PATH_NODES、PATH_SEGMENTS、RESOURCES、ROUTES、ROUTE_STEPS | compoundChanges、nativeBusinessForms、nativeProject | 通道与路段同时创建，路线预览用文档副本编译。阻止新增断点或从不连通路线生成物流。已有断点可打开修复。删除路线保留已有任务和显式关系
P1-09 | 业务管理 → 现场 → 施工实绩、实际工作区间、工期与生产率（打开统一任务编辑对话框） | ACTUALS、ACTUAL_WORK、TASKS、PROCESSES | nativeBusinessForms、taskWorkloadEditing、editTaskProduction | 可批量新增多任务实绩和工作区间；任务编辑对话框直接设置工期模式（固定/工程量驱动/物理时间）、工程量、单位、单位/班组小时、效率与班组占用，实时预览预计工期，并可显式同步至所属工序标准。既有实绩逐条编辑
P1-10 | 现场、路径与空间、现场时间线与冲突 | REQUIREMENTS、ACTUAL_OCCUPANCY、SPACE_STATE、SPACE_CONDITIONS、SPACE_EFFECTS、MATERIALS、DELIVERIES、MATERIAL_DEMANDS、ACTUAL_CONSUMPTION | nativeBusinessForms、roundtrip | 分数需求和首段已测试。支持跨类别批量新增，材料定义单独维护。未覆盖全部库存边界
P1-11 | 横道图、双代号、单代号、班组工作区间 | ScheduleResult、WorkCalendar | nativeGallery、chart_tests | 图种独立控制。实际工作来自实绩，排程区间单独标识。横道图有工种图例。旧历史无精确区间时不推算
P2-01 | 排程 → 保存结果、打开结果、归档、查看 | resultFile/readResult、独立 history.json | nativeEditing、history | 归档只读，旧库历史不重放
P2-02 | 任务层级、自动排程、图表控制、最近、启动时默认打开上次工程 | QSettings（recentPfl / lastPfl / lastPflFile） | nativeGallery 部分 | 旧偏好不自动导入。验证不同网络图缩放独立、重开恢复。显式路径优先。无参数启动优先恢复最近仍存在的 .pfl 工程，没有时回退到 .pf 工程，无法解析时空白启动并提示
P2-03 | 下表及 ACCEPTANCE.md | 测试临时副本 | Windows Release | 150% 离屏复测通过。macOS/Linux、人工高 DPI、小窗口和全量性能未验收

## P0 正确性修复：拆分、工序解除继承与批量日历

- **作业面拆分（P0-01）**：`ProjectDocument::split()` 默认 `SplitPolicy::Whole` 将原任务每条显式 FS 入边复制到全部执行子任务，每条显式出边从全部执行子任务接回原后继；保留 `lag_days`、自然日/工作日、业务类别和适用的显式来源，生成边不写模板规则编号，旧展开的模板来源归一为 `manual`。汇总任务不再作为 FS 端点；原边转换与子任务/需求新增在同一 `applyChanges()` 事务内完成，一次撤销、一次刷新/重排。
- **补建作业面**：已有非流水外部关系时须明确选择。复制共同关系会复制所有已有子任务共有且间隔、日历、类别和显式来源一致的关系，可能包含手工边。仅有一个子任务时尤其需要核对预览。部分子任务独有的边和 `workface_flow` 不复制。同端点参数冲突时拒绝复制，仍可选择“仅新增作业面，不继承外部约束”。已有子任务、边和实绩不重建。
- **拆分拒绝边界**：父任务已有实绩、基准/历史区间、模板实例、步骤/路线引用、非固定工期或已有作业面资源绑定时拒绝并无损；关联实绩/现场/基准记录、无唯一作业面的已有子任务、无效作业面或不足 5 分钟、编号/顺序溢出均在完整候选文档校验前拒绝。拆分只拒绝模板/路线生成关系，不擅自解除。本轮不提供“仅首项承接/末项接续”模式。
- **工序解除继承（P0-02）**：删除工序默认先编译前态 `Input.model.dependencies`，在独立候选文档预演解除任务引用与删除工序/步骤/规则，收集将消失的有效边；将没有规则继续支撑的边固化为显式 `DEPENDENCIES`（`source=manual`，保留端点、间隔、日历、类别），其余仍由规则生成的边不固化。显式同端点覆盖优先且不重复；若删除后同端点约束变化或出现新有效边，默认模式给出冲突诊断并拒绝提交。破坏性模式显式跳过固化，并在二次确认中列出消失的边与受影响任务。任务工期、资源绑定、实绩、生产率和独立手工关系保留；整个操作是一笔文档事务。
- **批量日历（P0-03）**：选择日期、查看当前日期属性、批量应用意图三者分离；单日属性加载只更新只读摘要，不改变批量意图，切换日期/月份不重置已选意图。出勤、容量、备注分别维护 Keep / Set / Clear：出勤区分未设置、上班/可用、休息/不可用；恢复出勤默认删除出勤例外，恢复容量默认仅删除 `RESOURCE_CAPACITY`；清空备注只移除 `name`，保留出勤与容量；项目日历隐藏容量控件。仅设置备注要求目标日期已有例外或同一批次同时设置出勤，否则列出缺失日期拒绝整批。提交前摘要显示日期数与各字段操作及受影响日期；所有日期一次 `applyChanges()`，失败可纠正后重试，全部 Keep/空选为空操作不增加 revision 或触发重排。

## 代码与回归定位

- 文档事务、作业面和实例命令见 [project_document.cpp](../src/text/project_document.cpp)。跨工程复制、解除引用和串联命令见 [document_catalog.cpp](../src/text/document_catalog.cpp)。
- [窗口](../src/ui/pfl_window.cpp)、[布局](../src/ui/pfl_layout.cpp)、[发布](../src/ui/pfl_results.cpp)、[图表](../src/ui/pfl_charts.h)、[历史](../src/ui/pfl_history.h) 通过文档和共享求解入口通信。
- [业务表单](../src/ui/pfl_forms.cpp)、[管理器](../src/ui/pfl_managers.cpp) 和 [关系与作业面](../src/ui/pfl_relations.cpp) 只接收 PFL 数据。工序库复制保留目标同名工种的颜色，重分配所有导入工序、步骤和规则的编号。
- [原生交互测试](../tests/pfl_ui_tests.cpp) 和 [文档测试](../tests/text_tests.cpp) 使用临时副本。窗口实际导出的结果经 readResult 还原，和 CLI 报告用 businessResult 对比。示例覆盖 native.pfl、coverage.pf 和海润装修.pfl。

## 旧测试逐项追踪

下表的证据仅覆盖右栏描述的部分。未复用的旧数据库断言仍只在 STORAGE=ON 下运行。带 _data 的行为沿用对应测试的状态。


旧测试 | 原生测试 | 差异与状态
---|---|---
siteFormsSaveAndCancelWithoutPublishing | nativeBusinessForms、nativeGallery | 实绩提交与取消，生产率和库存取消仅有旧测试
taskDragRequiresLeftButton_data | ui_tests 原用例 | 共享 TaskTree，未重复模拟鼠标
taskDragRequiresLeftButton | ui_tests 原用例 | 共享 TaskTree，未重复模拟鼠标
bothNetworkTabsKeepIndependentControlsAndShareHistory | nativeGallery、nativeEditing | 双图缩放独立、归档含两图，未逐项测筛选
taskDialogEditsIndependentCrew | nativeEditing | 共享表单，验证“不参与共享班组调度”与分钟工期
fractionalMinuteInputUsesPythonTiesToEven | ui_tests 原用例 | 沿用 TaskDialog 的舍入实现
routeGeneratedRelationRemainsEditable | nativeProject | 验证路线实例，未模拟编辑 route_template 显式关系
transportNameDefaultsToRouteAndBlankCancels | — | 默认使用路线名，未自动操作名称弹窗
operationPickerCreatesOneTaskEvenForLegacyTemplates_data | nativeProject | 可选择只建单项，未经过旧版的二次 TaskDialog
operationPickerCreatesOneTaskEvenForLegacyTemplates | nativeProject | 可选择只建单项，未经过旧版的二次 TaskDialog
relationEditorRejectsCyclesBeforeSaving | workfaceCommands | 验证成环失败，未模拟单条关系警告
relationSearchUsesTaskNamesAndOffersCompletion | — | 端点使用可搜索下拉框，未自动测试补全
relationEndpointsCanBeChosenFromTaskSearch | — | 端点使用可搜索下拉框，未自动测试补全
batchSuccessorsPreviewAndSaveOnlySelectedNewRelations | nativeBusinessForms | 只保存勾选的新后继，已重开验证
relationBulkActionsProtectTemplateRulesAndRequireSingleEdit | nativeProject | 生成边为只读行，由来源规则编辑。未测试多选删除的全部保护
taskSearchJumpsThroughCollapsedMatchesAndUpdatesAfterRefresh | nativeGallery | 验证折叠后按名称定位和自动展开，未测同名循环
treeDepthCanBeAppliedAgainAfterManualExpansion | nativeGallery | 验证刷新保留折叠，跨路径偏好与层级按钮未单测
expansionDepthsAreRestoredPerProject | nativeGallery | 验证刷新保留折叠，跨路径偏好与层级按钮未单测
deleteConfirmationDefaultsToKeepingTheTask | taskLifecycle | 删除默认取消，测试覆盖字节撤销，未操作确认框
spaceDoubleClickOpensTheResourceEditor | nativeEditing | 双击设备，空间共用资源表单
crewWorkInitiallyShowsFirstWorkingDayAndTracksCalendarSelection | — | 日期筛选与真实区间分列，未还原历史推算
workfaceFlowPairsSixteenWorkfacesFromRelationsMenu | taskLifecycle、workfaceCommands | 16 面拆分、补面、串联、双面流水、防环。未覆盖 16 面流水 UI
workfaceFlowSkipsDuplicatesAndBlocksConflictingSaves | taskLifecycle、workfaceCommands | 16 面拆分、补面、串联、双面流水、防环。未覆盖 16 面流水 UI
splitDialogCreatesOnlyCheckedWorkfacesAndAddsSequenceFromRelations | taskLifecycle、workfaceCommands | 16 面拆分、补面、串联、双面流水、防环。未覆盖 16 面流水 UI
manyToOneAddsSelectedPredecessorsAndSkipsCycles | nativeBusinessForms | 与一对多共用图遍历，逆向勾选未单测
pythonMainWindowLayoutAndControlsArePreserved | nativeGallery | 离屏截图。业务管理器和菜单布局有差异
taskDurationUnitsPreserveMinutesAndOriginalFormControls | nativeEditing | 共享表单，验证“不参与共享班组调度”与分钟工期
templateSelectorAndInheritedInstancePageFollowTheSelectedTemplate | nativeProject | 实例查询按工序、步骤、路线打开，未自动操作筛选
originalProjectSettingsControlsKeepTheirValues | nativeGallery | 验证有效设置和开工时刻，旧制度开关只留归档
relationEditorAddsAndEditsInline | nativeBusinessForms | 批量新增后重开，单条编辑使用弹窗
resourceCategoriesAndInlineTradesMatchThePythonWorkflow | nativeBusinessForms | 工种改名联动已有班组技能，未测全部分类
materialDeliveriesCanBeManagedByBatch | roundtrip | 支持混合批量新增，未自动测试到货组合
spatialPageCreatesAndEditsSpaceDirectly | nativeBusinessForms | 验证通道创建，空间经资源表单维护
constraintOverviewFiltersByKindAndText | — | 总览按类型与文本过滤，未模拟筛选
pythonUiRenderGallery | nativeGallery | 离屏截图。业务管理器和菜单布局有差异
independentPflProjectKeepsPreferencesUntilPublication | nativeGallery | 按路径记忆，原生编辑无需旧发布流程
pflGuiRoundTrip | nativeEditing、documentTransaction | 直接读写 PFL，验证保存重开、外部替换和冲突
projectFilesRoundTripAndFailedOpenPreservesCurrentProject | nativeEditing、documentTransaction | 直接读写 PFL，验证保存重开、外部替换和冲突
dataDirectorySelectsItsOwnDatabaseAndCanBeReopened | ui_tests 原用例 | 旧数据库启动选项仅用于 legacy
startupPathsPreserveDatabaseOptionAndRejectAmbiguity | ui_tests 原用例 | 旧数据库启动选项仅用于 legacy
sameNameWorkfaceSummarySplitsTotalDuration | workfaceCommands | 同名汇总重新分配总分钟
eventOnlySummaryCanBeRenamedWithoutChangingEvents | nativeEventForm | 验证事件零工期和状态，未测纯事件汇总改名
crewWorkLabelsInferredAndRecordedHistoricalIntervals | — | 日期筛选与真实区间分列，未还原历史推算
initTestCase | — | 旧测试套件初始化，原生测试逐例隔离
manualModePersistsAndRetainsHierarchyState | nativeGallery | 验证刷新保留折叠，跨路径偏好与层级按钮未单测
backgroundRecalculationPublishesOneVersion | crewBatch、largeProjectDebounce、nativeEditing | 管理器关闭后只启动一次求解，取消的请求不发布
eventEditorKeepsZeroDurationAndExplicitState | nativeEventForm | 显式事件时刻和状态重开
ganttMilestonesAreOptionalInViewAndExport | chart_tests、nativeGallery | 共享图表，离屏验证双图及 PNG，未逐个测试工具栏操作
rendersScheduledTreeAndScrollableChart | chart_tests、nativeGallery | 共享图表，离屏验证双图及 PNG，未逐个测试工具栏操作
resourceManagerPersistsCrewCapabilities | nativeBusinessForms | 工种改名联动已有班组技能，未测全部分类
newProjectCanAddFirstCrewAndFinishRecalculation | nativeBusinessForms | 使用已存在班组，首次创建班组流程未单测
calendarAndRelationshipSearchUseStoredData | nativeGallery、crewBatch | 验证项目、班组跨月例外及排程移动，未测每日容量导致的并行度变化
crewCalendarBatchesAcrossMonthsAndRestoresProjectRules | nativeGallery、crewBatch、calendarIndependentFields | 验证项目、班组跨月例外、独立字段意图及排程移动；每日容量对并行度的影响由引擎测试覆盖
crewCalendarCapacityRecalculatesPreviouslySerialWorkfaces | nativeGallery、crewBatch | 验证项目、班组跨月例外及排程移动，未测每日容量导致的并行度变化
taskTreeShowsOriginalTaskDetails | nativeGallery、nativeEditing | 截图及显示日期断言，未逐列断言
taskAndGanttRowsSortWithinHierarchyWithUndatedLast | chart_tests、nativeGallery | 发布后树与横道图共用排序，未复刻所有同日汇总组合
equalStartRowsPutPrerequisitesBeforeDependentSummaries_data | chart_tests、nativeGallery | 发布后树与横道图共用排序，未复刻所有同日汇总组合
equalStartRowsPutPrerequisitesBeforeDependentSummaries | chart_tests、nativeGallery | 发布后树与横道图共用排序，未复刻所有同日汇总组合
taskMoveUpdatesScheduledRowsImmediately_data | taskLifecycle | 父级变化、防环和撤销，未模拟拖放后重新排程
taskMoveUpdatesScheduledRowsImmediately | taskLifecycle | 父级变化、防环和撤销，未模拟拖放后重新排程
operationWithoutStepsCreatesOneWorkfaceTask | nativeProject | 可选择只建单项，未经过旧版的二次 TaskDialog
templateLibraryPreservesLegacyInstancesOnDelete | nativeProject | 工序删除确认后解除引用，保留任务与显式关系，验证一次撤销
pathNetworkCreatesRouteAndSegmentedTransport | nativeProject、nativeBusinessForms | 路段绑定和运输实例分别验证，未贯穿完整路线弹窗
managerPublishesOneRecalculationWhenClosed | crewBatch、largeProjectDebounce、nativeEditing | 管理器关闭后只启动一次求解，取消的请求不发布
crewCalendarChangesPublishOnceAfterResourceManagerCloses | crewBatch、largeProjectDebounce、nativeEditing | 管理器关闭后只启动一次求解，取消的请求不发布
