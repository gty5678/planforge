# 原生 PFL 桌面版功能对照

分支 `codex/pfl-native-document`，起点 `f264a3d`。旧窗口参照 `f37811b`。本次 Windows 回归通过，完整界面等价验收仍待完成。右栏列出尚未交付或未验证的行为。

## 编辑与保存

- 用“文件”打开或新建 PFL。任务和资源可双击，项目设置、工序模板、路径与空间、现场操作由菜单进入。管理器内每次“确定”提交到内存，取消当前表单不提交。关闭管理器保留先前确认的修改，并合并刷新。每次确认可独立撤销，只有保存才覆盖工程。
- 多记录修改用当前版本和实体键匹配。重复且无法区分的现场记录拒绝更新。改字段只替换字段值，删除整行内容时保留行尾注释。撤销保存修改前后的字节，超大工程仍需评估内存占用。外部冲突以磁盘字节检查为准。
- “项目设置”中班次格式如 `08:00-12:00,13:00-17:00`。工时填 `none` 代表无上限。日期用 `2026-10-01`，现场时刻用 `2026-10-01T08:15:30`。日历先逐日加入批量日期，再设置出勤、备注和容量。未加入日期时只处理当前日。
- 自动排程、任务展开深度按规范路径分开记忆。另存后采用目标路径偏好。图表层级、缩放、控制链和里程碑偏好按工程路径和图种分别记忆。历史归档内嵌 PFL 快照和结果，可在移动归档后只读查看。普通结果文件严格匹配当前规范路径、引擎、输入指纹。另存后需重新导出普通结果。只有“设为基准”写入 PREVIOUS_PLAN。
- 旧加班开关已展开成班次和例外。原始开关、旧偏好、旧备忘和缺少输入快照的排程历史仅可查迁移归档。原生程序不读取旧库，不用 SQLite，也不复制旧版自动保存行为。

## 功能、入口、字段和验证

任务 | 原生入口 | PFL / 存储 | 直接证据 | 状态与边界
---|---|---|---|---
P0-01 | ProjectDocument.applyChanges、changeTrade、moveTask、subtreeRecords | 记录和原字节 | compoundChanges、taskLifecycle、documentTransaction | 原子提交。外部引用可能由终态解析拒绝，未提供全部引用替换向导
P0-02 | 工程工具、任务工具、完工卡、工程记录 | 视图内存 | nativeEditing、nativeGallery | 保持任务选择、折叠和当前页。资源选择按编号恢复，高级记录行未跨刷新定位
P0-03 | TaskDialog、TaskTree、pfl_forms | 共享 Widgets 和原生表单 | nativeBusinessForms、nativeEventForm | 保留旧库适配器。复杂管理器使用独立原生表单，布局有差异
P0-04 | 重新排程、自动排程、取消排程 | solve、fingerprint、ChartData | nativeEditing、nativeGallery | 同指纹可复用当前结果，largeProjectDebounce、crewBatch 验证自动请求合并
P1-01 | 项目 → 项目设置、项目日历 | PROJECT、CALENDAR、CALENDAR_EXCEPTIONS | nativeGallery | 测开工精确时间、none、跨月例外和撤销。无旧加班开关
P1-02 | 项目 → 工种与颜色 | TRADES、trade、skills | compoundChanges、nativeBusinessForms | 颜色、排序、改名和引用保护。没有拖动排序
P1-03 | 施工资源 → 资源日历 | RESOURCES、RESOURCE_AVAILABILITY、RESOURCE_CAPACITY | nativeEditing、nativeBusinessForms | crewBatch 验证跨月出勤、每日容量保留和重排。资源容量与需求保留小数。每日容量遵守现有整数契约。资源分类使用类型选择与搜索
P1-04 | 新增任务、子项、拖放、删除子树 | TASKS、EVENTS、REQUIREMENTS、parent、sort_order、manual_order | nativeEditing、nativeEventForm、taskLifecycle | 删除列出分区计数，禁止无效引用。排程后使用图表层级与顺序，手工拖放写入顺序字段
P1-05 | 项目 → 约束关系、约束总览 | DEPENDENCIES、PROCESS_LINKS、STEP_LINKS | nativeBusinessForms、nativeProject | 显式关系支持批量。生成关系在总览按规则定位。作业面串联支持拖动排序，部分总览项只供查看
P1-06 | 按作业面拆分、作业面流水 | TASKS、REQUIREMENTS、DEPENDENCIES | taskLifecycle、workfaceCommands | 重复跳过、按面补齐。约束关系 → 作业面串联按勾选顺序建立 FS。拒绝作业面不唯一的汇总
P1-07 | 工序模板、应用模板 | PROCESSES、WORK_STEPS、PROCESS_LINKS、STEP_LINKS、process、instance、step | nativeProject、nativeGallery | 可复制其他 PFL 工序库、查询实例、指定父级及最早开始、创建单项或分步实例。删除工序预览解除引用。没有独立公共库服务
P1-08 | 路径与空间、应用模板 | PATH_NODES、PATH_SEGMENTS、RESOURCES、ROUTES、ROUTE_STEPS | compoundChanges、nativeBusinessForms、nativeProject | 通道与路段同时创建，路线预览用文档副本编译。阻止新增断点或从不连通路线生成物流。已有断点可打开修复。删除路线保留已有任务和显式关系
P1-09 | 现场 → 施工实绩、实际工作区间、选中任务的生产率 | ACTUALS、ACTUAL_WORK、TASKS、PROCESSES | nativeBusinessForms | 可批量新增多任务实绩和工作区间，生产率可显式同步。既有实绩逐条编辑
P1-10 | 现场、路径与空间、现场时间线与冲突 | REQUIREMENTS、ACTUAL_OCCUPANCY、SPACE_STATE、SPACE_CONDITIONS、SPACE_EFFECTS、MATERIALS、DELIVERIES、MATERIAL_DEMANDS、ACTUAL_CONSUMPTION | nativeBusinessForms、roundtrip | 分数需求和首段已测试。支持跨类别批量新增，材料定义单独维护。未覆盖全部库存边界
P1-11 | 横道图、双代号、单代号、班组工作区间 | ScheduleResult、WorkCalendar | nativeGallery、chart_tests | 图种独立控制。实际工作来自实绩，排程区间单独标识。横道图有工种图例。旧历史无精确区间时不推算
P2-01 | 文件 → 保存结果、打开结果，结果历史 → 归档、查看 | resultFile/readResult、独立 history.json | nativeEditing、history | 归档只读，旧库历史不重放
P2-02 | 任务层级、自动排程、图表控制、最近 | QSettings | nativeGallery 部分 | 旧偏好不自动导入。验证不同网络图缩放独立、重开恢复
P2-03 | 下表及 ACCEPTANCE.md | 测试临时副本 | Windows Release | 150% 离屏复测通过。macOS/Linux、人工高 DPI、小窗口和全量性能未验收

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
taskDialogEditsIndependentCrew | nativeEditing | 共享表单，验证独立班组与分钟工期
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
taskDurationUnitsPreserveMinutesAndOriginalFormControls | nativeEditing | 共享表单，验证独立班组与分钟工期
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
crewCalendarBatchesAcrossMonthsAndRestoresProjectRules | nativeGallery、crewBatch | 验证项目、班组跨月例外及排程移动，未测每日容量导致的并行度变化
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
