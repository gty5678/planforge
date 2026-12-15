# 原生 PFL 桌面版功能对照

分支 `codex/pfl-native-document`，起点 `f264a3d`。旧窗口参照 `f37811b`。本次 Windows 回归通过，完整界面等价验收仍待完成。表内“部分”表示已有可使用的入口或底层能力，右栏列出尚未交付或未验证的行为。

## 编辑与保存

- 用“文件”打开或新建 PFL。任务和资源可双击，项目设置、工序模板、路径与空间、现场操作由菜单进入。管理器内每次“确定”提交到内存，取消当前表单不提交。关闭管理器保留先前确认的修改，并合并刷新。每次确认可独立撤销，只有保存才覆盖工程。
- 多记录修改用当前版本和实体键匹配。重复且无法区分的现场记录拒绝更新。改字段只替换字段值，删除整行内容时保留行尾注释。撤销保存修改前后的字节，超大工程仍需评估内存占用。外部冲突以磁盘字节检查为准。
- “项目设置”中班次格式如 `08:00-12:00,13:00-17:00`。工时填 `none` 代表无上限。日期用 `2026-10-01`，现场时刻用 `2026-10-01T08:15:30`。日历先逐日加入批量日期，再设置出勤、备注和容量。未加入日期时只处理当前日。
- 自动排程、任务展开深度按规范路径分开记忆。另存后采用目标路径偏好。图表显示选项按图种在应用内共享。历史归档内嵌 PFL 快照和结果，可在移动归档后只读查看。普通结果文件严格匹配当前规范路径、引擎、输入指纹。另存后需重新导出普通结果。只有“设为基准”写入 PREVIOUS_PLAN。
- 旧加班开关已展开成班次和例外。原始开关、旧偏好、旧备忘和缺少输入快照的排程历史仅可查迁移归档。原生程序不读取旧库，不用 SQLite，也不复制旧版自动保存行为。

## 功能、入口、字段和验证

任务 | 原生入口 | PFL / 存储 | 直接证据 | 状态与边界
---|---|---|---|---
P0-01 | ProjectDocument.applyChanges、changeTrade、moveTask、subtreeRecords | 记录和原字节 | compoundChanges、taskLifecycle、documentTransaction | 原子提交。外部引用可能由终态解析拒绝，未提供全部引用替换向导
P0-02 | 工程工具、任务工具、完工卡、工程记录 | 视图内存 | nativeEditing、nativeGallery | 保持任务选择、折叠和当前页。资源与高级记录的选中行还未持久化
P0-03 | TaskDialog、TaskTree、pfl_forms | 共享 Widgets 和原生表单 | nativeBusinessForms、nativeEventForm | 保留旧库适配器。复杂管理器使用独立原生表单，布局有差异
P0-04 | 重新排程、自动排程、取消排程 | solve、fingerprint、ChartData | nativeEditing、nativeGallery | 同指纹可复用当前结果，自动请求合并。未量化大工程响应时间
P1-01 | 项目 → 项目设置、项目日历 | PROJECT、CALENDAR、CALENDAR_EXCEPTIONS | nativeGallery | 测开工精确时间、none、跨月例外和撤销。无旧加班开关
P1-02 | 项目 → 工种与颜色 | TRADES、trade、skills | compoundChanges、nativeBusinessForms | 颜色、排序、改名和引用保护。没有拖动排序
P1-03 | 施工资源 → 资源日历 | RESOURCES、RESOURCE_AVAILABILITY、RESOURCE_CAPACITY | nativeEditing、nativeBusinessForms | 资源容量与需求保留小数。每日容量遵守现有整数契约。资源分类使用类型选择与搜索
P1-04 | 新增任务、子项、拖放、删除子树 | TASKS、EVENTS、REQUIREMENTS、parent、sort_order、manual_order | nativeEditing、nativeEventForm、taskLifecycle | 删除列出分区计数，禁止无效引用。树按手工顺序展示
P1-05 | 项目 → 约束关系、约束总览 | DEPENDENCIES、PROCESS_LINKS、STEP_LINKS | nativeBusinessForms、nativeProject | 显式关系支持批量。生成关系在总览按规则定位。未恢复同工序作业面顺序向导和全部跳转
P1-06 | 按作业面拆分、作业面流水 | TASKS、REQUIREMENTS、DEPENDENCIES | taskLifecycle、workfaceCommands | 重复跳过、按面补齐。复杂汇总拒绝。未恢复单独的拆分顺序向导
P1-07 | 工序模板、应用模板 | PROCESSES、WORK_STEPS、PROCESS_LINKS、STEP_LINKS、process、instance、step | nativeProject、nativeGallery | 项目内编辑与实例预览。无跨项目库、解除引用向导、实例专页和实例父级参数
P1-08 | 路径与空间、应用模板 | PATH_NODES、PATH_SEGMENTS、RESOURCES、ROUTES、ROUTE_STEPS | compoundChanges、nativeBusinessForms、nativeProject | 通道与路段同时创建，路线预览用文档副本编译。无可视路径编辑画布
P1-09 | 现场 → 施工实绩、实际工作区间、选中任务的生产率 | ACTUALS、ACTUAL_WORK、TASKS、PROCESSES | nativeBusinessForms | 实绩与工作区间分别提交，生产率可显式同步。未实现多任务实绩一次提交
P1-10 | 现场、路径与空间、现场时间线与冲突 | REQUIREMENTS、ACTUAL_OCCUPANCY、SPACE_STATE、SPACE_CONDITIONS、SPACE_EFFECTS、MATERIALS、DELIVERIES、MATERIAL_DEMANDS、ACTUAL_CONSUMPTION | nativeBusinessForms、roundtrip | 分数需求和首段已测试。库存与实耗逐条编辑，多行批量和全套边界未覆盖
P1-11 | 横道图、双代号、单代号、班组工作区间 | ScheduleResult、WorkCalendar | nativeGallery、chart_tests | 图种独立控制。实际工作来自实绩，排程区间单独标识。未恢复历史推算标签和独立工种图例
P2-01 | 文件 → 保存结果、打开结果，结果历史 → 归档、查看 | resultFile/readResult、独立 history.json | nativeEditing、history | 归档只读，旧库历史不重放
P2-02 | 任务层级、自动排程、图表控制、最近 | QSettings | nativeGallery 部分 | 旧偏好不自动导入，图表按图种共享
P2-03 | 下表及 ACCEPTANCE.md | 测试临时副本 | Windows Release | macOS/Linux、人工高 DPI、小窗口和全量性能未验收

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
operationPickerCreatesOneTaskEvenForLegacyTemplates_data | — | 无步骤工序创建默认 480 分钟任务，未迁移旧单工序选择器
operationPickerCreatesOneTaskEvenForLegacyTemplates | — | 无步骤工序创建默认 480 分钟任务，未迁移旧单工序选择器
relationEditorRejectsCyclesBeforeSaving | workfaceCommands | 验证成环失败，未模拟单条关系警告
relationSearchUsesTaskNamesAndOffersCompletion | — | 端点使用可搜索下拉框，未自动测试补全
relationEndpointsCanBeChosenFromTaskSearch | — | 端点使用可搜索下拉框，未自动测试补全
batchSuccessorsPreviewAndSaveOnlySelectedNewRelations | nativeBusinessForms | 只保存勾选的新后继，已重开验证
relationBulkActionsProtectTemplateRulesAndRequireSingleEdit | nativeProject | 生成边由规则编辑，未测试多选删除的全部保护
taskSearchJumpsThroughCollapsedMatchesAndUpdatesAfterRefresh | — | 已实现循环查找，未模拟折叠后定位
treeDepthCanBeAppliedAgainAfterManualExpansion | nativeGallery | 验证刷新保留折叠，跨路径偏好与层级按钮未单测
expansionDepthsAreRestoredPerProject | nativeGallery | 验证刷新保留折叠，跨路径偏好与层级按钮未单测
deleteConfirmationDefaultsToKeepingTheTask | taskLifecycle | 删除默认取消，测试覆盖字节撤销，未操作确认框
spaceDoubleClickOpensTheResourceEditor | nativeEditing | 双击设备，空间共用资源表单
crewWorkInitiallyShowsFirstWorkingDayAndTracksCalendarSelection | — | 日期筛选与真实区间分列，未还原历史推算
workfaceFlowPairsSixteenWorkfacesFromRelationsMenu | taskLifecycle、workfaceCommands | 16 面拆分、补面、双面流水、防环。未覆盖 16 面流水 UI
workfaceFlowSkipsDuplicatesAndBlocksConflictingSaves | taskLifecycle、workfaceCommands | 16 面拆分、补面、双面流水、防环。未覆盖 16 面流水 UI
splitDialogCreatesOnlyCheckedWorkfacesAndAddsSequenceFromRelations | taskLifecycle、workfaceCommands | 16 面拆分、补面、双面流水、防环。未覆盖 16 面流水 UI
manyToOneAddsSelectedPredecessorsAndSkipsCycles | nativeBusinessForms | 与一对多共用图遍历，逆向勾选未单测
pythonMainWindowLayoutAndControlsArePreserved | nativeGallery | 离屏截图。业务管理器和菜单布局有差异
taskDurationUnitsPreserveMinutesAndOriginalFormControls | nativeEditing | 共享表单，验证独立班组与分钟工期
templateSelectorAndInheritedInstancePageFollowTheSelectedTemplate | — | 当前项目库分菜单，无继承实例专页
originalProjectSettingsControlsKeepTheirValues | nativeGallery | 验证有效设置和开工时刻，旧制度开关只留归档
relationEditorAddsAndEditsInline | nativeBusinessForms | 批量新增后重开，单条编辑使用弹窗
resourceCategoriesAndInlineTradesMatchThePythonWorkflow | nativeBusinessForms | 工种改名联动已有班组技能，未测全部分类
materialDeliveriesCanBeManagedByBatch | roundtrip | 库存按条编辑，批量到货未迁移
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
backgroundRecalculationPublishesOneVersion | nativeEditing | 验证取消后重算，未统计管理器关闭后的求解次数
eventEditorKeepsZeroDurationAndExplicitState | nativeEventForm | 显式事件时刻和状态重开
ganttMilestonesAreOptionalInViewAndExport | chart_tests、nativeGallery | 共享图表，离屏验证双图及 PNG，未逐个测试工具栏操作
rendersScheduledTreeAndScrollableChart | chart_tests、nativeGallery | 共享图表，离屏验证双图及 PNG，未逐个测试工具栏操作
resourceManagerPersistsCrewCapabilities | nativeBusinessForms | 工种改名联动已有班组技能，未测全部分类
newProjectCanAddFirstCrewAndFinishRecalculation | nativeBusinessForms | 使用已存在班组，首次创建班组流程未单测
calendarAndRelationshipSearchUseStoredData | nativeGallery | 项目跨月批量有测试，班组日容量与排程联动未单测
crewCalendarBatchesAcrossMonthsAndRestoresProjectRules | nativeGallery | 项目跨月批量有测试，班组日容量与排程联动未单测
crewCalendarCapacityRecalculatesPreviouslySerialWorkfaces | nativeGallery | 项目跨月批量有测试，班组日容量与排程联动未单测
taskTreeShowsOriginalTaskDetails | nativeGallery、nativeEditing | 截图及显示日期断言，未逐列断言
taskAndGanttRowsSortWithinHierarchyWithUndatedLast | chart_tests | 任务按手工顺序，图表按图表排序规则，两者未完全统一
equalStartRowsPutPrerequisitesBeforeDependentSummaries_data | chart_tests | 任务按手工顺序，图表按图表排序规则，两者未完全统一
equalStartRowsPutPrerequisitesBeforeDependentSummaries | chart_tests | 任务按手工顺序，图表按图表排序规则，两者未完全统一
taskMoveUpdatesScheduledRowsImmediately_data | taskLifecycle | 父级变化、防环和撤销，未模拟拖放后重新排程
taskMoveUpdatesScheduledRowsImmediately | taskLifecycle | 父级变化、防环和撤销，未模拟拖放后重新排程
operationWithoutStepsCreatesOneWorkfaceTask | — | 无步骤工序创建默认 480 分钟任务，未迁移旧单工序选择器
templateLibraryPreservesLegacyInstancesOnDelete | nativeProject | 引用由编译器保护，无自动解除引用流程
pathNetworkCreatesRouteAndSegmentedTransport | nativeProject、nativeBusinessForms | 路段绑定和运输实例分别验证，未贯穿完整路线弹窗
managerPublishesOneRecalculationWhenClosed | nativeEditing | 验证取消后重算，未统计管理器关闭后的求解次数
crewCalendarChangesPublishOnceAfterResourceManagerCloses | nativeEditing | 验证取消后重算，未统计管理器关闭后的求解次数
