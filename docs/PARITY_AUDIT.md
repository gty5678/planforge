# Python / C++ 功能复核（2026-11-04）

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

后续逐行检查又发现并修复了小数间隔、舍入、关键路径精度、日期约束等问题；最新为 85 个 Python 调用样例，结果和具体代码分支见 [LINE_REVIEW.md](LINE_REVIEW.md)。下文记录前一轮界面功能复核，不能视为最终完整等价声明。

结论：主要业务功能已有 C++ 实现，已知排程与数据库样本对照通过，但不能认定“各种功能及操作细节完全一样”。本次从原版操作处理器继续核查，确实发现上一轮截图和测试没有覆盖的差异，已添加回归并修正。界面仍保留明确的 C++ 扩展；原生桌面和非 Windows 平台的证据仍不完整。

## 核查依据和边界

- 参考项目是 `../MM` 当前源码，核对 README、主窗口全部操作入口、dialogs.py 的全部对话框类别、任务树、两图、数据库公开操作及排程测试映射。
- 原版 `tests/test_scheduler.py` SHA256 为 `274197edc3d114100bead65decc2903bb2fe002505bb47c572d6e509521e744f`，与既有排程映射记录相同。
- 原版 `construction_manager/database.py` SHA256 为 `9b57bfaa35ad2fdefcb7cef62caad634cde6f949d5da2fc154a20260f3aa2bc1`，与 schema.inc 的参考版本相同。
- 核查时不打开用户业务库做编辑；自动化和新增参考图均使用独立合成数据库。原 Python 源码未修改。
- “实现入口存在”“样例结果相同”“原生操作验收完成”是不同证据，不互相替代。既有 69 个排程调用和 42 项数据库契约覆盖已知范围，不能证明任意输入都等价。

## 本次发现并修正

| 差异 | 原版行为和本次修正 | 新增回归 |
| --- | --- | --- |
| 从模板创建作业的位置 | 使用当前选中任务作为父级；此前 C++ 误用了选中任务的父级 | templateCreationUsesSelectedParentAndSkipsEmptyTemplates（手动、自动两模式） |
| 空模板可被选择 | 只列出包含步骤的模板；空白实例名取消创建；参与关系的任务不能直接作为父级 | 同上覆盖列表过滤和正确父级；父级保护沿用原版规则 |
| 实例创建后没有展开步骤 | 在刷新后展开实例及父级、选中实例；支持后台自动重排后的刷新 | 同上 |
| 关系循环直到重排才报错 | 新增和编辑关系均在写入前遍历依赖图；编辑时排除旧关系，拒绝循环且不修改数据 | relationEditorRejectsCyclesBeforeSaving |
| 关系搜索匹配了类型等其他列 | 只按前置/后续任务名称匹配，去除查询首尾空白，恢复名称包含补全 | relationSearchUsesTaskNamesAndOffersCompletion |
| 多选关系仍进入单条编辑 | 要求恰好选择一行 | relationBulkActionsProtectTemplateRulesAndRequireSingleEdit |
| 可从关系窗口批量删除模板继承关系 | 批量删除含继承关系时整体拒绝；流水删除也保护模板关系；仍从模板库修改规则 | 同上覆盖手工/继承混选不删除 |
| 重复选择同一展开层级无效 | 用户再次选择已有层级也重新应用，手动展开后可再次收起到指定层级 | treeDepthCanBeAppliedAgainAfterManualExpansion |
| 空间列表双击没有编辑入口 | 双击空间进入同一个正式资源编辑器 | spaceDoubleClickOpensTheResourceEditor |
| 模板步骤编辑工期单位不同 | 恢复小时输入、步骤字段名称、事件联动；内部继续保存整数分钟 | templateStepEditorUsesHoursAndPreservesMinutePrecision、既有模板工作流 |
| 实际排班缺少原版信息和筛选行为 | 恢复第一工作日初始定位、按日筛选、查看全部按钮、总工时/日工时/任务数、星期及完整时段列、原版图例；保留精确记录来源说明 | crewWorkInitiallyShowsFirstWorkingDayAndTracksCalendarSelection、既有历史时段测试 |
| 删除确认的默认选择不同 | 各删除确认明确默认“否”，避免回车直接删除，保留原版确认语义 | deleteConfirmationDefaultsToKeepingTheTask |

模板继承保护放在 UI 操作边界，与原版相同；Repository 的模板同步/删除规则继续由原有事务维护。排程算法与数据库结构本轮未改动。

## 功能范围逐项核查

| 范围 | 原版入口 / C++ 对应 | 当前证据及限制 |
| --- | --- | --- |
| 同级/子任务、编辑、删除、分段、流水、模板创建 | MainWindow / Window、task_repository | 树与窗口操作回归、分段/工期分配/关系迁移数据库契约；本轮补齐模板创建层级 |
| 拖放层级、空白/Esc 清选、展开、定位、排序 | DraggableTaskTree / TaskTree、Window | 存储移动契约与现有树测试；本轮补齐重复选择展开深度；当前构建未做原生拖放走查 |
| 任务、工期单位、资源、噪音、日期、事件、模板工种 | TaskDialog / ui/task_dialog | 单位精度、事件零工期、汇总、资源保存及继承测试；C++ 长表单带滚动区 |
| 项目设置三页、工作制度、策略和自动/手动模式 | ProjectSettingsDialog / ProjectDialog（现行 PFL 项目表单见 ui/pfl_forms.cpp） | 设置读取/写回、日历、重排回归；C++ 额外提供计划名称 |
| 模板及步骤编辑、内部/跨模板规则、实例列表 | ProcessLibraryDialog、ProcessTemplateEditDialog、WorkTemplateStepEditDialog、TemplateRelationEditDialog / TemplateLibraryDialog | 完整模板工作流、规则重建、手工优先、删除保留实例契约；本轮恢复步骤小时输入 |
| 工种新增、颜色、改名、删除保护 | TradeManagerDialog / manageTrades | GUI 新增改名、存储级联及在用删除保护测试 |
| 班组/人员、设备、能力、容量、启停 | ResourceManagerDialog、ResourceEditDialog / manageResources、editResource | 分组、能力保存及资源契约；主窗口在管理器关闭后统一重排 |
| 项目工作日/休息日、说明、例外表定位 | WorkCalendarDialog / manageCalendar | 月历保存、默认规则、工作时段和例外测试 |
| 班组跨月多选、批量出勤、恢复默认 | CrewCalendarDialog / CrewCalendarDialog | 跨月批量保存/恢复回归，原项目日历限制；本轮补对照图和样式 |
| 班组实际排班、日期筛选、汇总 | CrewActualScheduleDialog / showCrewWork | 原排班调用对照、精确/旧版推算记录回归；本轮补齐原版界面行为 |
| 关系四类型、间隔单位、类别、搜索、编辑和删除 | RelationsDialog / RelationsDialog | 日期/存储对照和 GUI 操作回归；本轮补齐循环、补全、多选及继承保护 |
| 约束总览 | ConstraintOverviewDialog / Window::showConstraints | 时间、状态、能力、资源、空间、日历数据及种类/文字过滤回归 |
| 空间、节点、路径、路线四页 | PathNetworkDialog / PathNetworkDialog | CRUD、路段角色/容量/启停、空间保护和物流工作流测试；本轮补齐空间双击 |
| 节点/路段/路线/步骤编辑 | PathNodeEditDialog、PathSegmentEditDialog、RouteEditDialog、RouteStepEditDialog / PathNetworkDialog 各编辑器 | 连接方向、路线顺序、反向、替代路线、事件门槛与失败回滚契约；弹窗布局及部分默认文字仍有差别 |
| 路段通行日历 | PathSegmentCalendarDialog / manageCalendar(segmentId) | 默认每天可通行、逐日开关和说明保存测试；C++ 复用通用日历窗口，尺寸和列组织并非逐像素相同 |
| FS/SS/FF/SF、工作/自然间隔、日历、事件阻断 | scheduling/、work_calendar.py / scheduler、calendar | 69 个实际原版调用对照，含关键路径及排班；详见 SCHEDULER_PARITY.md |
| 自动派班、容量、连续工时/天数、空间/路径、三策略 | 同上 / resource_allocation、crew_assignment、scheduler | 原样本及额外边界回归；大规模性能记录属于此前版本，非本轮重新跑完整性能样本 |
| 汇总、关键路径、基准日前冻结、稳定资源顺序 | 同上 / scheduler、critical_path | 精确日期、原因、分配、控制边与冻结工作时段回归；不能外推任意复杂计划完全等价 |
| 横道图层级、颜色、工作留白、冻结栏、缩放和滚动 | GanttWidget / GanttWidget、ChartView | chart_tests、层级 GUI 回归、既有原生证据；当前构建未做新的原生手势验收 |
| 时标网络图归并、避让、真实刻度、关键链 | network_data、TimeScaledNetworkWidget / network_data、NetworkWidget | 原网络数据用例、控制边映射、几何与长名称绘图测试 |
| 完整 PNG 导出 | 两图 export_full_image / exportFullImage、png_export | 完整尺寸/像素/条带/原子写入回归；新增窗口没有改变导出实现 |
| SQLite、历史、旧库升级、输入/派生结果分离 | Database、SchedulingService / Database、Repositories、SchedulingService | 42 项原数据库契约、共有字段快照及额外迁移矩阵；本轮重新运行全套 |

## 明确保留的差异

- C++ 增加排程历史选择、计划名称、模板库内生成实例按钮、精确工作时段存储；后台计算期间暂时禁用编辑。旧工作时段缺失时明确标为推算。
- 任务长表单增加滚动区；部分弹窗尺寸、字段排列、提示文字、默认名称、表格自适应列宽和可输入上限仍有差别。不能把 15 张参考图的主要结构对照表述为所有弹窗逐像素一致。
- 模板步骤小时保留 6 位小数，原版为 2 位；显示精度更高，内部仍转换成整数分钟。关系的小数间隔也继续保留 C++ 已有支持。
- C++ 对“只有事件的零合计汇总”和“旧列与历史版本共存时保留旧结果”已有明确修复，未复刻原 Python 在这些边界的拒绝/丢弃行为，详见 VALIDATION.md、DATABASE_PARITY.md。
- 默认数据位置与原版不同：原版默认项目 data/schedule.db，C++ 无参数使用系统应用目录；VS 已通过 --data-dir 指向本项目 data。复制 data 后须确认使用此启动参数，不能只比较文件是否存在。

## 验证记录

最终 Windows Debug 9/9（26.08 秒）、Release 9/9（13.62 秒）通过；原 Python 115 项（18.904 秒）通过，原仓库 git status 干净。测试日志：`build/parity-audit-debug-final.log`、`build/parity-audit-release-final.log`；原 Python 为 `../MM/build/parity-audit-python.log`。9/9 指 CTest 测试程序数，不能与原 Python 的单个用例数直接比较。

新增或扩展 9 个 GUI 回归函数（模板创建含手动、自动两行数据），涵盖上述差异；原有核心、数据库、日历、网络、图表和窗口回归继续执行。失败复现记录包括 `build/parity-audit-before.log`、`build/parity-audit-relation-protection-before.txt`、`build/parity-audit-delete-before.log`。

参考图工具现在生成 15 个窗口：原来的 12 个，加实际排班、班组日历、模板步骤编辑。原图在 `build/ui-parity/python`，C++ 图在各构建目录 `ui-renders/parity`。本轮新增三组图已查看对比，分钟显示精度和精确时段来源说明属于上述保留差异。

2026-11-04 调用 computer-use/sky.list_windows 仍返回 `Computer Use native pipe is unavailable / os error 2`，本轮没有执行原生桌面输入。此前原生检查对应旧构建，不能用于证明本轮所有操作已验收。macOS/Linux 实际构建与桌面运行、干净 Windows 部署仍无可用环境；本轮没有更新旧 dist 候选包。
