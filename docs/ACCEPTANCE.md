# 本机迁移验收清单

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

## 2026-12-16 原生 GUI 增强回归

Windows 11 x64，MSVC 2022、Qt 6.12.0、Ninja Release。使用临时工程和离屏 Qt，中文字体目录由 QT_QPA_FONTDIR 指定。构建目录沿用已有的 native-parity、cli-parity 和 legacy-parity。

- 原生 GUI 9/9、纯 CLI 7/7、兼容构建 13/13。日志在 `build/p1-native.log`、`build/p1-cli.log`、`build/p1-legacy.log`。原生程序的 dumpbin 直接依赖中 Qt 模块为 Widgets、Gui、Core，见 `build/p1-deps.log`，原生目录未找到 QSQLITE。
- `catalogAndCalendar` 覆盖工序搜索、切换关系、排序和重开、实例定位、路段耗时与通道容量同事务撤销、路线断点拒绝及反向后一次提交和撤销、夜间班次重开求解。日历字段独立性和跨月修改仍由 crewBatch 和 calendarIndependentFields 验证。
- `publicLibraryTransfer` 在两个独立文档间双向复制并撤销。`selectedLibraryAndMappedHistory` 检查选择范围、编号重映射、颜色冲突、移除库后独立求解、工期变化后的基准导入和撤销。
- `partialAnalysis` 使用 blocked.pfl 对照共享报告的末级计数和部分状态。`nativeGallery` 创建两份历史并打开对比。`nativeEditing` 核对 GUI 和 CLI 结果、归档拒绝覆盖、来源检查、只读打开及批准撤销。
- `build/p1-smoke.log` 记录三份示例临时副本。native.pfl 和海润装修.pfl 得到完整方案，coverage.pfl 得到部分方案，退出码为 10。三份 validate 均返回 0，运行后副本与示例哈希一致。单次校验加求解含命令启动及 JSON 输出分别用时 71、543、62 毫秒，只作本机样本。
- 100% 和 150% 的离屏图分别在 `build/native-parity/ui-renders/native/` 和 `native-hidpi/`。重点文件为 templates、site、project、calendar、analysis、history、library 的 PNG。150% 用 QT_SCALE_FACTOR=1.5 和 PF_TEST_HIDPI=1 运行 pfl_ui_tests，15 项通过，日志为 `build/p1-hidpi.log`。
- 850×600 大项目连续撤销重做仍合并为一次求解请求，1320×820 示例可切换图表与分析页。未做对照版本性能基准，未完成人工键盘、复杂网络密集布局或 macOS、Linux 验收。离屏图只作布局证据。

## 原生 PFL · Windows 本轮

Windows 11，Visual Studio 2022 x64、Qt 6.12.0、Ninja Release、BUILD_TESTING=ON。GUI/STORAGE 为 ON/OFF、ON/ON、OFF/OFF 的 CTest 分别通过 9/9、13/13、7/7。构建目录为 build/native-parity、build/legacy-parity、build/cli-parity。dumpbin /dependents 和打开 native.pfl 的离屏进程均未发现 QtSql，默认部署目录无 QSQLITE。

新旧界面截图由 pfl_ui_tests 的 nativeGallery 和 ui_tests 的 pythonUiRenderGallery 生成，分别位于构建目录的 ui-renders/native 与 ui-renders/parity。离屏运行需指定具有中文字体的 QT_QPA_FONTDIR。运行 [tools/compare-native-gui.ps1](../tools/compare-native-gui.ps1) 可将 14 组截图打包为 build/native-parity-comparison.html。截图采用不同工程数据，只用于查看入口与布局。nativeBusinessForms 验证工种引用、通道容量、后继选择、实绩、分数需求和首段分钟保存重开。nativeEditing 在文件对话框中保存窗口求解结果，解码后与 CLI 报告对比，并通过窗口加载 CLI 的结果文件。largeProjectDebounce 在 850×600 窗口和海润装修临时副本上验证连续修改合并请求和不自动保存。crewBatch 验证跨月出勤、每日容量保留和关闭管理器后只求解一次。QT_SCALE_FACTOR=1.5 的原生离屏测试通过，仍待人工及其他平台验收。详见[逐项对照](NATIVE_GUI_PARITY.md)。

## 2026-12-16 P0 补充回归

- `splitSupplementNeedsChoice` 在修补前复现了单作业面手工边在保存重开后被默认复制的问题。修补后未选择策略时拒绝补建，字节、版本与撤销历史保持不变。显式仅新增模式保留原边、BOM 和 CRLF 注释。
- `splitWholeConstraints` 验证多前驱和多后继、共同关系显式复制和局部边排除。`splitPreviewAndUndo` 验证主窗口确认拆分后仅触发一次自动排程，以及保存重开后的工作日间隔。
- `detachProcessKeepsEffectiveEdges` 对删除前、固化后和重开后的求解日期逐边核验 FS 间隔。预演失败时只返回诊断与预览信息，变更集为空。
- `calendarIndependentFields` 增加跨月出勤、容量、备注同时提交，验证单次撤销、重做、保存重开及 CLI 与文档求解报告一致。

## 2026-12-15 原生 PFL 正确性修复（P0-01 / P0-02 / P0-03）

Windows 11、Visual Studio 2022 x64、Qt 6.12.0、Ninja Release、BUILD_TESTING=ON。`build/msvc-release`（`PLANFORGE_BUILD_GUI=ON`、`PLANFORGE_BUILD_STORAGE=OFF`）构建后 CTest 9/9 通过；独立目录 `build/p0-cli`（`PLANFORGE_BUILD_GUI=OFF`、`PLANFORGE_BUILD_STORAGE=OFF`）配置、构建后 CTest 7/7 通过（运行时将 Qt 6.12.0 `bin` 加入 PATH）。本轮未重跑 `PLANFORGE_BUILD_STORAGE=ON` 旧适配器配置，也未在 macOS/Linux 实机验证。

| 项目 | 回归证据与边界 |
|---|---|
| P0-01 作业面拆分 | `text_tests.splitWholeConstraints`、`splitEventAndRejections`、`splitSupplementConflict` 覆盖 A/B 多前驱后继、三并行作业面、不等长工期、自然日/工作日混合 lag、事件前驱、共享资源需求与阶段参数保留、补建作业面整体继承、局部手工边不传播、参数冲突拒绝与显式 AddOnly、实绩/作业面绑定/模板/非固定工期拒绝、重复拆分为空操作及求解日期核验。`pfl_ui_tests.splitPreviewAndUndo` 验证预览取消不修改、确认后一次事务一次撤销及关系结果。 |
| P0-02 工序解除继承 | `text_tests.detachProcessKeepsEffectiveEdges` 覆盖多实例步骤规则、跨工序衔接、删除参与跨工序的工序、其余规则保持生成来源、消失边固化为显式 manual、端点/间隔/日历/类别保留、实绩与任务字段保留、显式覆盖去重、冲突/破坏性模式及保存重开、撤销/重做。`pfl_ui_tests.processDeleteDialogKeepsOrDropsDerived` 验证管理器默认保留模式与破坏性二次确认。 |
| P0-03 批量日历 | `pfl_ui_tests.calendarIndependentFields` 覆盖跨月混合日期只改容量/只改出勤/只清除容量/只清除出勤/只改备注/清除备注/缺例外备注拒绝并纠正再提交/非法容量拒绝并纠正/空选与无变化无 revision/切换月份保留意图与取消；`projectCalendarHidesCapacityAndKeepsNotes` 覆盖项目日历隐藏容量。`crewBatch` 保留跨月出勤、容量保留、关闭管理器后一次自动重排与保存/撤销/重开验证。 |

所有回归使用 `QTemporaryDir` 或测试临时副本，不改仓库示例文件；`nativeEditing` 仍验证窗口导出结果与 CLI 报告一致。

## 原生 PFL · 既有记录

macOS arm64、Qt 6.12.0。GUI/STORAGE 分别为 OFF/OFF、ON/OFF、OFF/ON、ON/ON 的 CTest 分别通过 7、9、10、13 组。pfl_ui_tests 离屏执行 GUI 修改工期、保存、外部替换、重新排程、跨进程 CLI 报告比对、删除结果后取消并重算、批准基准、关闭重开。旧窗口测试单独运行。原生部署检查通过，otool -L 未发现 QtSql。Windows、Linux 尚待 CI。

当前原生界面以工程记录表编辑关系、资源、日历及现场事实。兼容版的专用对话框、复杂批量预览、拖动排序、完整历史浏览和部分图表交互尚未全部移植。

## 2026-12-15 排程引擎 P1

基于 a2b3bda。P0 原始桌面配置 11 组通过。P1 在 macOS arm64 上通过桌面 12 组、纯文本 7 组和无 GUI 存储版 10 组 CTest。复现命令见 [引擎分层](ENGINE.md)。保留原有 scheduler_parity_tests 的 9 个退役关系样例跳过，未修改期望快照。未在本机运行 Windows 或 Linux。

| 项目 | 验收证据 |
| --- | --- |
| P1-01 | engine_tests 直接检查编译图、候选、资源窗口、WBS 和评价。预算不足、取消后再算不留预留。P0 反例及原有对照继续通过。 |
| P1-02 | selectedConstraints、spaceAndCalendar、capacityAndIdle 检查分时满足、多容量、无预填班组、日历及相邻但不控制的反例。CLI 断言尾段占用、跨任务释放、修复历史和待排根因。 |
| P1-03 | strategies、realLocations 及 CLI 场景比较覆盖基准、空档、截止日期、作业面和无效候选。历史日期不构成人为等待下界。 |
| P1-04 | CLI 与 API、服务发布和窗口读取接口按业务 JSON 对比，仅移除 elapsed_ms。数据库覆盖旧库、部分结果、重开、输入变化、损坏和事务回滚。图表及离屏 UI 回归通过。 |

examples 下 construction、minimal 返回 0，blocked、coverage 返回 10，invalid 返回 4。另配置关闭测试的纯文本版本并求解 construction。使用 otool 检查纯文本 CLI 与纯引擎基准的 Qt 依赖均仅含 QtCore。数据见 [性能记录](PERFORMANCE.md)。

## 2026-12-15 排程引擎 P0

验收基线为 `5530ea0`。回归入口与复现命令见 [验证记录](VALIDATION.md)。本轮不涉及 P1 的构建分层、目标函数或完整结果存储。

| 范围 | 行为与验证入口 |
|---|---|
| P0-01 资源 | `requireSingleDefinition` 和 `resolvedRequirementsFollowPool` 验证显式缺项、重复、冲突、需求非有限和改动公共容量。CLI 的 `engineRegressions` 覆盖实绩数量及 SQLite 往返。 |
| P0-02 约束 | `downstreamRelease` 验证后继释放与真实自锁。`[开始,结束)`的边界规则为含开始、不含结束。`releaseAndCloseOnActualIntervals` 检查有效期和提前释放。`supplyAndStateAreNotProcessEdges` 与已有账本用例覆盖多批供货、保留未来预留、重复移交与冲突后重开。 |
| P0-03 校验 | `verifyOtherHardRulesInDiagnostic`、`invalidEarlierCandidateCannotReplaceValid`、`historicalQuantityAndSummaryAudit` 和 `repairCrewWithInventoryAndSpace` 检查非法投影、事实、工期、班组、预留、占用和汇总。`cancellationAndBadDemandPreservePublishedRun` 验证原版本未被替换。 |
| P0-04 修复 | `repairScarceMorning`、`crewWindowWithSameSkills`、`phaseWindows`、`boundedSearch` 及 `smallWindowOracle` 验证限时窗口、替代班组、尾段倒推、预算停止与 27 组整数小时穷举。 |

### 求解边界

- 约束图首先只检查真实 FS。资源事件和关闭状态可以提示计算顺序，材料和空间按当前账本判断。待排项仅在本轮增加日期后重试。未解析的释放预留在候选内生效，最终无法闭合时撤回预测并重算，未确认的资源保守阻塞。
- 每个候选按原始约束独立核验。合法方案优先，待排集合只能保持或严格缩小。相同集合保留原策略的工期或连续性偏好，平分时保留先生成的方案。修复优先处理较早关闭的窗口，再看优先级和 ID。可提前处理受限任务及其前序，或排除阻塞者的原班组。每次从原始事实重新生成候选，临时顺序和班组历史不会写回输入。
- ScheduleOptions 默认 maxCandidates 为 32，repairDepth 为 2（0 禁用局部回溯，上限 128），maxIterations 为 10 亿个检查点，horizonDays 为 36600 天（从项目开始与基准日中较晚者起算），timeoutMs 为 0（不设墙钟超时）。日历、资源、库存、空间与候选搜索共用停止检查。停止原因见 [JSON 契约](RESULT_SCHEMA.md)。
- 有限启发式允许漏解。多项连锁释放、未解析的空间变化和不可比较的不同待排集合可能保留部分结果。没有求解最优性或全局不可行性证明。实际占用量支持每个任务资源组合一个值，不能按区间改变数量。

## 历史迁移验收

2026-11-04 复核结论：主要业务已有对应实现，但操作细节仍曾发现遗漏；本轮新增回归并修正，最终 Windows Debug/Release 各 9/9、Python 115 项通过。不能据此认定全部功能完全等价。现存差异、15 组参考图与原生/跨平台未验证项见 [PARITY_AUDIT.md](PARITY_AUDIT.md)。

以下为 2026-11-03 至 2026-11-04 的迁移验收记录。现行开发、构建、打包步骤和平台状态见 [README](../README.md)。本轮迁移测试使用合成样本和独立临时库，原 MM 仓库及业务数据库保持原状。

## 原版测试对应关系

原版完整 unittest 共 115 项。下表按模块记录覆盖入口，不能把 69 个调用样本误称为 115 项测试全部逐行移植。

排程 49 项逐一对应见 [SCHEDULER_PARITY.md](SCHEDULER_PARITY.md)；原 README 功能范围与实现/验证入口见 [FEATURE_PARITY.md](FEATURE_PARITY.md)。

| 原测试 | 项数 | C++ 验证入口 |
| --- | ---: | --- |
| scheduler | 49 | scheduler_parity_tests 比较实际采集的 62 次排程、6 次关键路径、1 次实际排班；core_tests 补边界，任务排序由 ui_tests 核对 |
| database | 42 | database_tests、database_contract_tests、project_tests；逐项映射见 DATABASE_PARITY.md |
| work_calendar | 11 | calendar_tests；工作/自然时间和班次边界另由 core_tests 覆盖 |
| domain_model | 4 | core_tests 的枚举/工期/事件输入拒绝；database_contract_tests 的旧任务行和 SS 工作日关系类型化读取 |
| scheduling_engine_api | 3 | core_tests 的 ScheduleModel 与便利入口一致性、空输入、类型化输出及原调用样本 |
| application_service | 2 | project_tests 和 ui_tests 的版本发布、失败回滚、自动/手动重排 |
| time_scaled_network | 4 | network_tests 的筛选、分段归并、关系和泳道；chart_tests 覆盖绘制输入 |

## Windows 历史验收证据

- 最新界面补迁移：原版与 C++ 共 12 个主要窗口合成样本图已查看；主窗口、任务单位、模板实例、资源/日历/关系/空间等新交互已覆盖。msvc-debug 9/9（18.54 秒）、msvc-release 9/9（9.81 秒）、原 Python 115 项（17.374 秒）通过。范围见 UI_PARITY.md；早期原生冒烟不替代本次新界面的人工检查。

- MSVC 2022、Qt 6.12.0、C++20、CMake/Ninja：Debug 和 Release 各 9/9 CTest 通过。网络标题修复后日志为 build/network-caption-after-debug.log（13.41 秒）和 build/network-caption-after-release.log（8.41 秒）；此前完整验收日志亦保留。原 Python 115 项再次通过（14.991 秒）。
- 此前应用专用 production 目录独立配置和编译成功，BUILD_TESTING=OFF，CMakeCache 没有 Qt6Test_DIR。应用专用构建的现行命令见 [README](../README.md)。此前部署位于 dist/windows-x64-production，含 qwindows、qsqlite 和 VC++ 运行库安装包；未运行安装器或修改系统运行库。
- 部署主程序在 PATH 仅含 Windows 系统目录时，使用 Windows 平台插件执行 --version 和 --help，退出码均为 0；报告为 build/production-cli-validation.json。这是当前主机的依赖加载验证，不能替代干净系统验证。
- 数据库共有字段快照、旧架构升级、历史和旧任务结果共存、失败事务回滚、输出精确工作时段及冻结均有测试。差异与修复见 VALIDATION.md。
- 三种排程策略、资源能力/容量、工艺关系、日历、每日工时和连续天数通过大样本约束检查。1000 和 5000 活动三种策略及完整 PNG 均通过；5000 连续策略排程约 594 秒。测量范围见 PERFORMANCE.md。
- Windows 原生基础检查已覆盖启动、重排、历史、树展开/收起、横向滚动、滚轮缩放、层级拖放和两图 PNG 保存；独立临时库及 PNG 核验记录见 build/native-validation-20261102.json 和 build/native-ledger-validation-20261102.json。
- 2026-11-03 08:30 左右使用 planforge_large_smoke（83 项任务）原生检查任务表纵向滚动、横道图和网络图纵向滚动及日期栏固定；横道图滚到验收点 42、网络图滚到验收点 50 后中文和任务仍显示。关闭后临时项目清理。
- 中键平移双轴和释放停止、Ctrl+Shift 滚轮优先纵向处理通过 chart_tests 的真实 Qt 事件测试；不等同于原生按住中键的手势检查。
- 千项任务 Release 原生样本：1053 行、1002 个末级任务、951 条关系、12 个班组和 4 个作业面。确认重排期间状态及编辑禁用、重排后恢复、图表页切换、横道全部收起、网络跨月缩放及两图完整 PNG 原生保存。只读复核两个历史版本、唯一当前版本、全部任务完成、FS/自然日间隔、工作时段合计、班组能力、容量、每日工时和连续天数。记录为 build/native-project-validation-20261103.json；窗口关闭后临时项目清理。
- 原生查看发现网络长活动标题被固定的日宽上限过度省略。chart_tests 的图像回归先失败，再改为按活动横道实际宽度提供标题空间，短活动继续省略。再次原生检查缩小视图和导出；1034×3106 PNG 的 CRC/完整解压校验通过，记录为 build/native-network-caption-validation.json。
- 仅含零工期事件的汇总可通过 TaskDialog 保存重命名：此前存储边界拒绝零分钟，现按实际子任务识别汇总例外；禁止在该汇总中批量修改事件工期。ui_tests 验证保存接受、数据库读取的名称/零工期、原待发生事件状态及重排继续阻断。

## 剩余验证

部署检查脚本 `cmake/verify_deployment.cmake` 在当前 Windows production 目录通过平台/SQLite 插件检查，以及清理开发环境后的版本/帮助启动检查，日志为 build/deployment-validation.log。缺主程序、缺平台插件两种不完整部署均以非零状态拒绝，记录为 build/deployment-negative-validation.json。CI 已接入同一脚本，Linux 使用 Xvfb；其他系统分支尚未执行。SQLite 在此仅检查插件存在，实际读写另由数据库测试覆盖。

用户已明确同意现在继续桌面检查，先前的延期安排解除。但 computer-use 的 list_windows 报本地 native pipe 不可用（os error 2）；等待后重试、重置 JS 会话并重新初始化后仍失败，未向窗口发送任何输入。目前需先恢复桌面工具连接。此前打开的独立临时项目 session-WfbwQc 未确认关闭或清理；恢复检查时先确认窗口状态。

macOS/Linux 暂无可用机器，三平台 CI 未实际执行。干净 Windows 系统的运行库安装与启动、平台签名/正式安装包、更多复杂业务项目的全部原生管理操作尚未验收。5000 活动尚未进行原生交互检查。当前结果不应宣称三平台正式认证或直接替换原业务库。

## 2026-12-16 独立进程验收

Windows 11 x64，MSVC 2022、Qt 6.12.0、Ninja Release。基线 2cbc845，协议 20af053，进程、展示和链接拆分 fff931e，协议校验与 Windows 偏好 09a2788，启动信号和窗口回归 b784487。详见[进程协议](ENGINE_PROCESS_PROTOCOL.md)。

| 构建目录 | GUI / STORAGE | CTest |
|---|---|---|
| build/native-parity | ON / OFF | 10/10 |
| build/cli-parity | OFF / OFF | 7/7 |
| build/legacy-parity | ON / ON | 14/14 |
| build/native-parity，QT_SCALE_FACTOR=1.5 | 离屏 pfl_ui_tests 和 chart_tests | 2/2 |

以下命令对前三个已配置的目录分别执行。开发环境设置 QT_QPA_PLATFORM=offscreen，字体目录为 C:/Windows/Fonts。

~~~powershell
foreach ($variant in 'native','cli','legacy') {
    $dir = "build/$variant-parity"
    cmake --build $dir -j 5
    ctest --test-dir $dir --output-on-failure --timeout 120
}
cmake --install build/native-parity --prefix build/isopack
cmake -S . -B build/native-parity --graphviz=build/after.dot
~~~

首次全量发现 coverage.pfl 应为 partial，修正了新增用例的预期。兼容版一次拆分预览测试因 10 ms 定时器提前触发而超时，已改在表单确认后排队检查预览，原断言保留。新增 processFailures、windowIsolation 覆盖故障进程、超时、异常退出、输出超限、来源和协议损坏、连续提交、切换、关闭与恢复。nativeEditing 在保存前核验 93 分钟工期、脏标志和磁盘未变。largeProjectDebounce 的编辑、撤销、重做合并为一次启动，crewBatch 保留一次初始求解和一次批量提交后的重排。

在临时安装目录内以系统目录为唯一 PATH，移除 Qt 插件环境变量，使用海润装修临时副本和自动排程偏好启动 GUI。Windows 进程记录显示 GUI PID 12028，子进程 PID 20476，程序为 build/isopack/bin/planforge-cli.exe。命令如下，D 代表本次临时目录 %TEMP%/Planforge-SglOJP/Planforge-KjaIeh。

~~~text
planforge-cli.exe solve D/input.pfl --json --result D/result.json --view D/view.json
~~~

观察到独立输入、903175 字节结果和展示文件，随后目录消失，GUI 仍运行并可正常退出。默认安装树未发现 QtSql 或 qsqlite，Ninja 原生链接行无 planforge_core、planforge_text、legacy 图表库或 QtConcurrent。CLI 是构建依赖。Windows 原生设置使用 Software/Planforge/Planforge，避免无组织名造成的 AccessError。

同机编译 2cbc845，逐一比较 native.pfl、coverage.pfl、blocked.pfl、海润装修.pfl。四份新旧 solve 报告去除 search.elapsed_ms 后一致。对四份旧版结果执行新版 present 也一致。分别为完整、部分、部分、完整。GUI 对直接 CLI 的对照见 nativeEditing。macOS、Linux 本轮未运行。未进行人工逐项交互验收，也未覆盖全部长路径与平台特有信号组合。

### 性能采样

同机临时副本，旧版 2cbc845 和本轮进程实现分别加入临时计时点，交替启动新测试进程，每个样本每版 10 次。海润装修用原文字节副本，合成样本取 minimal.pfl 头部加 1000 个独立的 2 小时 elapsed 等待活动。窗口 1200×800，离屏显示。未清空系统文件缓存。下表为 P50/P95，最近秩第 5、10 项。耗时单位 ms，内存为各进程峰值工作集 MiB，两个峰值未必同时出现。端到端从触发重算到 scheduleFinished，不含打开窗口及后续抓图。采样用于观察量级，不设 CI 阈值。

| 样本 | 旧版端到端 | 新版端到端 | 旧 GUI MiB | 新 GUI MiB | CLI MiB |
|---|---|---|---|---|---|
| native.pfl | 5.91/7.04 | 39.61/59.12 | 53.75/53.87 | 53.76/53.93 | 11.46/11.51 |
| coverage.pfl | 6.75/8.64 | 43.45/45.61 | 53.55/53.68 | 53.60/53.71 | 11.75/11.76 |
| blocked.pfl | 5.72/7.83 | 39.42/65.32 | 53.20/53.35 | 53.31/53.38 | 11.33/11.39 |
| 海润装修.pfl | 208.67/260.75 | 483.37/515.43 | 79.71/80.08 | 84.25/84.49 | 38.19/38.33 |
| 合成 1000 项 | 1270.83/1440.80 | 1493.37/1549.92 | 70.82/71.17 | 75.07/75.35 | 24.45/24.63 |

启动只计 start 至 started，快照计文件写入和刷新。解析包括输入读取，求解包括业务指纹，输出包括报告、v1 编码、投影和写入。校验计退出后读回和解码，界面填充包括三图数据和分析树，绘制为随后抓取窗口。进程加载、退出、事件循环和部分身份检查未单独拆计，各列分位数不可直接相加。

| 样本 | 启动 | 快照 | 解析 | 求解 | 输出 | 校验 |
|---|---|---|---|---|---|---|
| native.pfl | 3.86/21.46 | 0.26/0.32 | 0.82/1.10 | 0.24/0.32 | 6.87/7.16 | 0.82/1.31 |
| coverage.pfl | 3.71/4.04 | 0.25/0.37 | 1.08/1.51 | 0.75/1.04 | 7.68/10.97 | 1.44/1.74 |
| blocked.pfl | 3.79/4.26 | 0.24/0.34 | 0.76/0.95 | 0.20/0.29 | 6.81/31.85 | 0.76/1.42 |
| 海润装修.pfl | 3.89/4.21 | 0.30/0.41 | 27.96/32.01 | 78.33/82.91 | 170.28/192.72 | 83.15/84.78 |
| 合成 1000 项 | 3.86/4.02 | 0.25/0.32 | 12.32/16.11 | 84.04/113.10 | 87.87/93.17 | 48.84/69.70 |

| 样本 | 旧版填充 | 新版填充 | 旧版绘制 | 新版绘制 |
|---|---|---|---|---|
| native.pfl | 2.22/2.72 | 1.98/2.34 | 7.00/7.72 | 7.01/8.12 |
| coverage.pfl | 2.82/3.98 | 2.58/3.73 | 7.04/8.85 | 7.13/8.13 |
| blocked.pfl | 1.99/2.51 | 2.34/2.91 | 6.18/6.75 | 6.59/7.81 |
| 海润装修.pfl | 128.26/179.64 | 60.85/70.66 | 9.91/13.91 | 9.92/10.63 |
| 合成 1000 项 | 1184.76/1352.90 | 1207.71/1228.90 | 7.10/11.24 | 7.21/7.81 |

小工程有固定进程及文件开销。海润装修的报告生成和传输成本明显，合成千行项目主要耗时在 GUI 填充。首次采样发现按最大上限读取小文件增加内存，已改为按文件大小与上限较小者读取，表中为调整后数据。下一步可测量批量更新树控件和缩减重复 JSON 序列化的收益。

## 2026-12-16 独立计算进程稳定化

基线 89c49d8，Windows x64，MSVC 2022、Qt 6.12.0、Ninja Release，最终代码 93ef80c。保留 PFL v1、分析报告 v1、view v1 与原 schedule_v1 二进制顺序。另见 [协议](ENGINE_PROCESS_PROTOCOL.md)、[结果兼容性](RESULT_SCHEMA.md)、[同机十轮对照](PERFORMANCE.md)。

|任务|状态与提交|实现和验证入口|
|---|---|---|
|P1-01|实现，f1d14db、7c268e2|pfl_solver_process.cpp、pfl_layout.cpp、pfl_results.cpp。processFailures、windowIsolation 覆盖缺失、故障、外部超时、无限运行取消、替换、切换和关闭。启动限时 15 秒，未稳定模拟 OS 启动超时和同毫秒竞争。|
|P1-02|实现，12e0554|text/result.cpp、solve.cpp、protocol.cpp、pfl_analysis.h。text_tests、cli_tests、pfl_ui_tests 验证旧版、构建差异、篡改、部分方案、GUI 导出、重绑定和归档。|
|P1-03|实现，34ca48b、8cfa848、663338e|result_codec.cpp、text/result.cpp、pfl_history.h。boundedReads、engine_tests、processFailures 覆盖限额、无效编码、截断、异常声明及输出洪泛。未做文件并发改写压力测试。|
|P1-04|部分，378628b、93ef80c|CMakeLists.txt、build.yml、process_boundary.cmake、verify_deployment.cmake、pfl_window.cpp。Windows 验收结果见下。macOS 和 Linux 均为发布阻塞。|
|P2-01|实现，ffa8f04、d60ec41、e6a74d0、663338e、7c268e2|pfl_solver_process.cpp、pfl_results.cpp、pfl_history.h、network_widget.cpp。单个后台校验任务和最新候选，历史摘要逐项读取。历史打开、比较、批准的单次归档重读仍同步。取消使回调失效，关闭会等待正在进行的单份解码完成。|
|P2-02|实现，1fed3cd、7c268e2|cli/main.cpp、pfl_solver_process.cpp。presentation 比较精确输出字节、退出码和报告。已测重复编码收益，未改变传输格式。|
|P2-03|实现，d565cc7|cli/main.cpp、scheduler.cpp、pfl_solver_process.cpp、pfl_layout.cpp。presentation 与 processFailures 覆盖真实/模拟事件、分片、噪声、超长和未知版本。计数按实际候选及验证回调发送，进度不触发发布。|

### Windows 复核

从 VS x64 开发环境运行，Qt bin、CMake、Ninja 在 PATH，指定 CMAKE_PREFIX_PATH。每行配置均执行 cmake --build 和 ctest --test-dir 对应目录，带 --output-on-failure。

|目录|PLANFORGE_BUILD_GUI|PLANFORGE_BUILD_STORAGE|结果|
|---|---|---|---|
|build/stable-native|ON|OFF|10/10|
|build/stable-cli|OFF|OFF|7/7|
|build/stable-storage|ON|ON|14/14，另以 --repeat until-fail:3 重跑 pfl_ui_tests 三次通过|

兼容构建首次编译时公共头仍在编辑，windowIsolation 曾在窗口析构时崩溃。固定源码重编后未复现，不能确认根因。没有删除或跳过测试。

```powershell
cmake -S . -B build/stable-native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DPLANFORGE_BUILD_GUI=ON -DPLANFORGE_BUILD_STORAGE=OFF
cmake --build build/stable-native --parallel
ctest --test-dir build/stable-native --output-on-failure
cmake --install build/stable-native --prefix build/stable-install
cmake -DPLANFORGE_INSTALL_PREFIX=build/stable-install -P cmake/verify_deployment.cmake
cmake --graphviz=build/stable.dot build/stable-native
dumpbin /dependents build/stable-install/bin/planforge.exe
```

清理 PATH 和 Qt 开发环境变量后的 --version、--help、--check-engine 通过。自检使用临时中文空格工程，显示真实窗口、检查同目录程序、独立 PID、结果发布和目录清理。另复制到中文空格安装路径，移走 CLI、换用基线 CLI 均返回自检失败 6，恢复同包程序返回 0。未做 ACL 拒绝执行、只读安装目录实测。原生 GUI 链接行及 planforge_pfl_ui 依赖子图没有 planforge_core、planforge_text、QtSql、QtConcurrent。planforge 对 CLI 有构建顺序依赖，dumpbin 的直接 Qt 依赖为 Core、Gui、Widgets。

macOS 与 Linux 仅更新 CI，尚无本轮真实运行结果。需复核 bundle 增量更新、otool、签名和权限，以及 Linux 的 ldd、RPATH 和插件。未交付签名、安装器或 AppImage。

### 业务回放

在相同临时副本上对照基线 CLI solve、当前 CLI solve 和当前 CLI present 读取基线 v1 结果。仅移除 search.elapsed_ms 后深比较整个报告和退出码，六组一致。非法输入在解析阶段退出。运行前后原件与临时副本 SHA-256 相同。solve 与 present 分支通过源码检查和候选事件测试复核，未插桩统计函数调用次数。

|样本|退出码|SHA-256|
|---|---|---|
|native.pfl|0|b8f21483dd3b27d68ad9525c183015ae406bc398735bb92e90c65be1c213ccb1|
|coverage.pfl|10|1ebd4f0064cf8bd520bba9f8dde0bc29ab352fa0258dc762104b071f89d94de8|
|blocked.pfl|10|656161614012eceec8ebec00531440604cca4f7c05b27a70ab2903f2a155fd62|
|海润装修.pfl|0|9b7b29b735868d883d58708b2530bcc77a35fd67d20058a9e9a0e2169fc335a6|
|1000 项|0|dadf8147097cff6a3d413ed7226f96a0571fd32db1799be7ad1e624ad09fa504|
|invalid.pfl|4|377adbae83474409825e56c50195adf91a051c42f327ee5c7e0213c93f52b822|

## 2026-12-16 发布准备复核

代码版本 dead63ffdab3d34229665bf4efd9dba2b9453924，起点 23589d0，分支 codex/pfl-native-document。Windows 11 x64、VS 2022 17.14.39、Qt 6.12.0、Ninja Release。**发布门槛尚未达到**。以下结论仅覆盖本地测试。未签名、未公证，未做干净系统或真实交互验收。

| 任务 | 状态 | 提交与证据 |
|---|---|---|
| P1-01 | 部分完成，阻塞发布 | dead63f、11bd1ae。工作流、MSVC 安装脚本、部署检查及窗口失败信号。Windows 安装树通过，三平台同提交 CI 待跑。 |
| P1-02 | 部分完成 | 2699da9、11bd1ae。SolverProcess、fake_cli、pfl_ui_tests。30 轮通过，历史析构崩溃未复现，未定位根因。 |
| P1-03 | 已实施，部分场景待验 | 84b0381、11bd1ae。document_baseline、project_document、pfl_history、text_tests。共享匹配分类，冲突跳过并保留原基准，日期、区间、班组和汇总资格另查。已测改名、父级、模板、工种、工期、失效班组、非法区间、撤销重做、保存重开、v1 移动读取。部分方案跨版本批准及确认中替换归档未做端到端验证。 |
| P1-04 | 完成 | 894a958。pfl_calendar、pfl_forms、CMakeLists、pfl_ui_tests。原实现 A/B 都列 4 天，修复后分别为 2/3 天。重叠日期、项目隔离、跨月修改、B 的出勤容量备注、撤销重做、重开及 CLI 校验通过。 |
| P2-01 | 部分完成 | 11bd1ae。pfl_history.cpp 扫描线程只发送摘要，主线程核对代次。只读打开、对比、批准预读在后台进行，最多两份对比记录。打开仅调用 present。批准确认后复核 revision、路径及完整归档哈希。测试含损坏、超限、旧版、移动、快速关闭。重命名、删除前读取及最后哈希仍同步。归档被替换、刷新竞争、长时间内存和历史操作耗时尚未完整测量。 |
| P2-02 | 部分完成 | 11bd1ae。pfl_charts、pfl_analysis、窗口布局、结果、历史、计时脚本。每次发布替换待加载数据，刷新时清空，切页及导出前确保初始化。[实测与限制](PERFORMANCE.md#发布准备阶段的十轮对照)。 |
| P2-03 | 完成选定拆分 | 894a958、84b0381、11bd1ae。ProjectDocument 从 1070 行左右缩至 1000 行，批准和导入移至 document_baseline.cpp，原字节编辑、校验和事务仍由 writeBaseline/apply 统一完成。pfl_forms 从 833 行降至 443 行，独立资源日历。历史头从约 240 行收至 17 行，窗口布局不再间接编译整套历史交互。任务拆分和关系编辑继续共用现有内部记录操作，未再加转发层。 |
| P2-04 | 评估完成，迁移未放行 | dead63f 所在版本。保留兼容路径，见下文。 |

### 回归和安装复现

在 VS x64 开发终端将 Qt bin 加入 PATH，设置 QT_QPA_PLATFORM=offscreen、QT_QPA_FONTDIR=C:/Windows/Fonts。三个已有构建目录依次为 stable-native（ON/OFF）、stable-cli（OFF/OFF）、stable-storage（ON/ON）。对每个目录执行下列命令。

```powershell
cmake --build build/stable-native -j 8
ctest --test-dir build/stable-native --timeout 120 --output-on-failure
cmake --install build/stable-native --prefix build/rr-deploy
cmake -DPLANFORGE_INSTALL_PREFIX=build/rr-deploy -DPLANFORGE_CHECK_FAILURES=ON -P cmake/verify_deployment.cmake
```

[CTest 日志](verification/2026-12-16/ctest.txt) 分别为 10/10、7/7、14/14。首次兼容验证与链接重叠，旧测试程序锁定导致 LNK1104，终止该次测试后重新链接、串行重跑通过。Ninja process_boundary 通过，未验证其他生成器的链接检查。QT_SCALE_FACTOR=1.5 下单独运行 pfl_ui_tests 和 chart_tests，各 20 项通过（含初始化和清理）。

安装树自检清理开发 PATH 后，版本、帮助、正常求解均通过，含 qwindows 和 vc_redist.x64.exe，无 qsqlite。中文空格临时安装副本缺 CLI 返回 7，替换为 where.exe 返回 7，恢复返回 0。自检核对原件、独立 PID、目录清理。未验证 ACL 禁执行及只读安装目录。

[协议记录](verification/2026-12-16/protocol.json) 按 validate、solve、present 排列。native、海润装修和千项等待任务为 0/0/0，coverage、blocked 为 0/10/10，非法文本为 4/4/4。临时副本 SHA-256 不变。有效结果来源、producer.build、输入指纹与 view 快照哈希符合预期，solve/present 报告和 view 一致。

### 远端证据

[基线 Actions 49751706480](https://github.com/gty5678/planforge/actions/runs/49751706480) 的 Linux 桌面成功。Windows 作业 153264454406 在 aqtinstall 报 Failed to locate XML data for Qt version '6.12.0'，未进入编译。原 qt6_6120/qt6_6120/Updates.xml 实测 404，编译器专用目录 qt6_6120_msvc2022_64 的 XML 包含 win64_msvc2022_64。Windows 固定 aqtinstall 3.3.0，进程内调整其目录后缀，最多重试一次，不复用旧缓存。该适配依赖私有方法，升级时需复核。本机 pip 拉取元数据时 TLS EOF，未验证整套下载。macOS 注解为 macos-14-arm64-us-default is not supported，改用 macos-15。Headless 作业 153264454598 的兼容 chart_tests 在 longNetworkActivityKeepsItsNameWhenZoomedOut 比较两张中文图时失败，补齐 CJK 字体，原断言保留。修复效果、Linux ldd、macOS otool、增量 bundle、RPATH 均待新 CI 确认。

### 生命周期与历史身份

固定原生测试程序重复运行 pfl_ui_tests processFailures windowIsolation 30 次，每轮 4 passed、0 failed。覆盖启动及运行关闭、分片后临近退出取消、导入校验中替换请求、最新候选、工程切换及故障恢复。析构断开回调、回收子进程、请求线程协作中断后等待退出，临时目录保留至线程结束。后续增加的 closeLargeImport 使用海润装修有效结果，150% DPI 下进入 Validating 后立即析构 5 次，耗时 1.050–1.374 ms。无法证明每次均已进入解码，单次 Qt 解析仍不可中断，无严格最坏等待上界。未运行 ASan/UBSan。

PFL v1 只能核对可见字段。同编号、同属性重建仍无法区分，跨版本确认默认取消。若批准永久身份设计，建议新版本可选稳定 ID，旧文件只在显式升级时生成，复制或实例化生成新 ID，移动和撤销重做保持 ID，模板实例与步骤分开标识。格式化保留标识，指纹按版本定义，禁止旧档自动猜配。本次未改变语法。

### SQLite 保留评估

| 模块 | 依赖与处置 |
|---|---|
| planforge-legacy / planforge_ui | 依赖 application、旧图表适配器、Concurrent、snapshot。若单独打包迁移工具，可先从分发包排除旧窗口，保留源码和 UI 测试。 |
| planforge_snapshot → application → storage | 支撑 migrate-db、export-db、import-db 及 SQLite，依赖 QtSql/QSQLITE。仅移除窗口不会消除迁移工具的 SQL 依赖。 |
| planforge_model、document、charts | 原生共享实现，必须保留。legacy_charts 同时用于图表测试和基准。PFL 和 v1/v2 结果读取独立于旧库。 |

兼容 cli_tests 构造库完成 dry-run、实际迁移、旧历史旁档、源字节不变、已有目标拒写及导入导出。另对 data 下两个本机库执行 migrate-db --output build/rr-migration-check --dry-run --json。命令以只读连接通过 VACUUM INTO 建立临时副本。construction.db 缺少工程设置，schedule.db 迁移前后排程不一致，两者均以 PFL600、退出码 5 拒绝，源 SHA-256 不变。未导出用户库内容。缺少可确认匿名且成功的真实库，尚未定位排程差异。

迁移器核对往返文本、输入指纹及排程编码，仅将搜索 elapsedMs 归零。任务、FS、资源班组、日历、实绩、现场、工序模板、路线及当前基准需要保真，失效外键、非 FS、读回或排程不一致应拒绝。当前参考计划进入 PREVIOUS_PLAN，旧历史、到货备忘、原表字段旁存 legacy.json，缺原始输入的运行不能复现。不能只保存 project.pfl 后丢弃原库。建议先保留兼容包，解决真实库差异后再单独分发迁移工具，最后经批准退休旧 GUI。本次删除兼容模块 0 个、兼容代码 0 行。
