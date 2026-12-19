# 功能迁移收尾核对

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

2026-11-04 的再次功能核查与修正见 [PARITY_AUDIT.md](PARITY_AUDIT.md)。下表的覆盖映射不代表所有操作已完全等价；本轮确实发现并修正了关系保护和模板层级等此前未覆盖的 UI 行为。

依据原 MM README 的产品范围及 MIGRATION.md 七个阶段核对。以下为 Windows 本地证据，不代表 macOS/Linux 已通过；测试名称指源码中的实际 QtTest 用例，排程样本编号见 SCHEDULER_PARITY.md，数据库逐项断言见 DATABASE_PARITY.md。

| 原版范围 | 实现入口 | 本机证据与范围 |
| --- | --- | --- |
| 层级任务、同级/子任务、取消选择、拖放、排序和展开状态 | window.cpp、ui/task_tree.cpp、task_repository.cpp | ui_tests 的手动模式、层级状态、任务排序；数据库层级移动/父级保护契约；原生拖出/拖回和展开/收起 |
| 施工、物流、验收、等待和零工期事件；预计/实际/待发生状态 | model.cpp、scheduler.cpp、ui/task_dialog.cpp | domain/API/core 回归，事件编辑 GUI 测试，事件/关系元数据存储契约；待发生事件阻断样本 |
| 分钟工期、细分施工段、汇总工期重新分配、关系迁移、无内部串行边 | task_repository.cpp、project_queries.cpp | 原数据库分段/工期/继承/进入首段离开末段/旧内部链清理契约及完整共有字段快照 |
| 汇总日期与自然跨度、混合工种、任务表详情 | scheduler.cpp、window.cpp、charts/chart_data.cpp | partialSummaryHasNoDerivedDates、taskTreeShowsOriginalTaskDetails、原汇总日期调用样本；事件汇总编辑回归 |
| FS/SS/FF/SF、自然日/工作日及小数间隔、业务类别 | scheduler.cpp、calendar.cpp、ui/relations_dialog.cpp | 四关系及日历间隔的原调用精确日期对照，typed relation 读取；GUI 关系搜索和存储元数据契约 |
| 关系编辑/双击、批量删除、流水整组查找/删除、搜索循环跳转 | ui/relations_dialog.cpp、task_repository.cpp、project_queries.cpp | 控件处理器调用正式存储 API；关系编辑及整组删除的数据库结果断言，搜索过滤 GUI 回归；全部原生编辑操作尚未逐个执行 |
| 全局/独立最早起点、后代继承、基准日前冻结、要求完工显示 | project_settings.cpp、scheduler.cpp、window.cpp | 早于全局起点、基准日冻结原调用对照；嵌套日期传播/清空契约、冻结后精确时段回归，原生完成/延期显示 |
| 多班次、午休/夜间/周末/节假日加班、例外工作日 | calendar.cpp、project_settings.cpp、ui/project_dialog.cpp（旧实现已退役，现行 PFL 项目表单见 ui/pfl_forms.cpp）、ui/resource_dialogs.cpp | 原版 11 个日历测试、项目设置映射、额外班次/加班 API 测试；月历控件 GUI 回归 |
| 工作/自然连续时间、噪音限制及忽略开关 | calendar.cpp、scheduler.cpp、charts/chart_data.cpp | 原噪音/自然时间排程精确对照；工作时段留白/连续汇总及等待横道绘图回归 |
| 自动派班、多个能力、无匹配待排、并行、软连续偏好 | crew_assignment.cpp、scheduler.cpp | 原能力、并行、最早结束、同作业面连续调用对照；无能力候选和保存班组契约 |
| 班组逐日出勤、每天工时、连续工作上限、实际排班 | resource_allocation.cpp、ui/crew_calendar.cpp、ui/resource_dialogs.cpp | 原班组日历/实际排班对照；跨月多选与批量保存/恢复 GUI 回归；精确工作时段版本化/旧记录标识/前插休息回归 |
| 多资源容量、顺延/超负荷、稳定原资源顺序 | scheduler.cpp、resource_allocation.cpp | 原容量、并行、顺延、警告、工艺优先及稳定顺序调用对照；原生千项项目容量/工艺约束独立只读检查 |
| stable、earliest、continuity 目标及目标权衡 | scheduler.cpp、crew_assignment.cpp | SCHEDULER_PARITY.md 的逐项对应；千项三策略约束验证和原生连续策略样本；资源顺序未写成工艺边 |
| 空间与运营资源分开、工种和颜色可编辑 | resource_repository.cpp、project_repository.cpp、ui/resource_dialogs.cpp | 分区集合、能力和级联契约；工种改名/颜色快照、已使用工种删除保护，资源能力 GUI 保存回归 |
| 节点、有向/双向路径、空间共享/折减/封闭 | path_repository.cpp、scheduler.cpp、ui/path_network.cpp | 连通性/方向/失败回滚、路径日历和动态元数据契约、共享/封闭原调用对照 |
| 固定/事件启停、逐日通行日历、替代路线、分段物流 | path_repository.cpp、resource_allocation.cpp、ui/path_network.cpp | 开放事件/停用/固定可用日期和备用路线测试；GUI 创建路线及分段运输，正式服务验证顺序及占用 |
| 作业模板、步骤、事件步骤、内部规则、跨模板规则、实例同步 | template_repository.cpp、ui/template_library.cpp、application.cpp | 完整步骤链/规则重建/同范围逐段对应/手工优先/模板删除保留实例契约；GUI 实例创建及阻断/发生后解除回归 |
| 自动/手动重排、管理操作合并一次计算、失败保留当前版本 | application.cpp、window.cpp | 服务成功/失败原断言、手动模式及关闭管理器只发布一次 GUI 回归；原生千项项目忙碌状态和恢复 |
| 横道冻结栏、独立层级/展开、缩放、滚轮、滚动及中键平移 | charts/gantt_widget.cpp、charts/chart_view.cpp | chart_tests 的冻结栏/锚点/滚轮/中键双轴及释放回归；原生滚轮缩放、横纵滚动和层级检查，中键真实按住手势未检查 |
| 工种颜色、工作留白、自然连续横道、名称、关键路径 | charts/chart_data.cpp、charts/gantt_widget.cpp、critical_path.cpp | 颜色/汇总/精确工作时段/关键开关绘图回归，原控制链对照；原生 PNG 及视口观察 |
| 单代号时标网络、分段归并、避让、刻度、起止及资源/事件控制链 | network_data.cpp、charts/network_widget.cpp、critical_path.cpp | 原版 4 个网络数据测试，四类端点/归并/驱动映射绘图回归；千项跨月原生检查和长活动名称图像回归 |
| 完整范围 PNG、按当前层级导出、失败保留原文件 | charts/png_export.cpp、两图共用绘制入口 | 条带边界像素/完整尺寸/失败原子性测试；千项三策略 6 图及原生导出 CRC、完整解压和 SHA256 检查 |
| SQLite 自动保存、输入/结果分离、历史选择、原地升级及事务 | database.cpp、各 repository、application.cpp | 42 项数据库契约、新旧库/完整工作流共有字段快照、6 类旧结果共存和失败回滚、历史隔离及可空精确时段升级测试 |
| 约束总览 | project_queries.cpp、window.cpp | constraintOverviewCombinesStateCapabilityAndSpace 覆盖时间、事件/状态、能力、空间和资源信息 |
| C++20、Qt 6.12.0、CMake/Ninja、三平台工程和部署 | CMakeLists.txt、CMakePresets.json、.github/workflows/build.yml | Windows Debug/Release 9/9，独立 production 应用构建及部署；部署程序在不含 Qt 开发目录的 PATH 下加载成功；macOS/Linux 实际构建缺少环境 |

原业务库未作为验收输入；真实业务数据迁移只能先使用副本。新增精确工作时段属于 task_schedule_results 输出扩展，tasks 未新增派生排程字段。没有扩展成本、基线和多项目管理。

尚缺的证据是各管理操作的完整原生走查、实际中键拖动、干净 Windows 系统，以及 macOS/Linux 实机构建/运行/部署。已有自动化与已完成的原生场景不能代替这些未执行项。签名和正式安装包也未完成。
