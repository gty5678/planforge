# GUI P2.1 本地修复记录

审核基线为 `a2e9d4c`，与执行时远端 main 一致。下列十项均已在本地修改，未发现基线之后已修复的项目。跨平台验收仍待执行。

## 变更与回归用例

UI 实现文件位于 `src/ui/`，图表实现位于 `src/charts/`。用例位于 `tests/chart_tests.cpp` 和 `tests/pfl_ui_tests.cpp`。

| 清单项 | 文件和入口 | 行为与验证 |
| --- | --- | --- |
| P0-01 | `CMakeLists.txt` 的 Windows 编译定义 | 已检索 src、tests、tools 中的标准库 min/max 调用。所有 Windows 目标统一定义 NOMINMAX，保留原测试与编译选项。MSVC 编译和实际测试仍待验证。 |
| P1-01 | `gantt_widget.cpp` 的 hitTaskAt、mousePressEvent、mouseMoveEvent | 左侧标签按行操作，时间轴按绘制的圆角矩形命中。每行只有一个任务，同任务多个区间可重叠。新增 ganttSplitBarHitGeometry，扩展 hitTestingRejectsChromeAndAmbiguousNodes、p2ChartLinkage，检查横道前后、区间间隙、行间、空行、标签、缩放、滚动和空白处双击及右键。 |
| P1-02 | `pfl_window_p.h`、`pfl_window.cpp` 的 refresh、`pfl_layout.cpp` 的源码导航、`pfl_navigation.cpp` 的 navigationKey 和 navigateTo、`pfl_workspaces.cpp` 的 openAdvancedRecords | 列表按区段、位置参数以及重复记录的时间字段匹配。没有独立 ID 且键重复时，仅用当前文档行号消歧。删除或改动键后旧目标失效。新增 p21AdvancedRecords 验证 ACTUALS、REQUIREMENTS、ACTUAL_OCCUPANCY 双向定位、重排、编辑、删除和错误目标。 |
| P1-03 | `pfl_workspaces.cpp` 的 buildResourcesWorkspace、refreshWorkspaceViews 和 `pfl_calendar.cpp` 的 calendarDialog | 从总览选中行读取资源 ID，空选提示。新增 p21CalendarAndBottlenecks 验证隐藏页选 C1、总览编辑 E5 后容量与选择保持正确。 |
| P2-01 | `pfl_analysis.h`、`pfl_results.cpp`、`pfl_workspaces.cpp` 的 populateAnalysisPanels 和 buildAnalysisWorkspace | 冲突的任务、资源、空间、材料各占一列。p21CalendarAndBottlenecks 检查多对象、纯材料、空单元格和提示行。 |
| P2-02 | `pfl_navigation.cpp` 的 collectEntities、navigateTo | 空间类型下按区段和 ID 区分节点、路段、路线。新增 p21PathSelector 检查同名节点、跨区段相同编号、失效 ID 和目标子页。 |
| P2-03 | `network_widget.h/.cpp`、`gantt_widget.h/.cpp` 的 revealTask 和 `pfl_charts.h` 的 chartControls | 定位被层级隐藏的任务时切换为全部层级，工具栏和工程偏好同步，直到用户再修改。扩展 networkDepthProjectsCrossBranchLinksAndExportsBothStyles 和 p2ChartLinkage，验证两种网络图实际节点、层级值及再次设置。 |
| P2-04 | `pfl_workspaces.cpp` 的 buildSiteWorkspace、`pfl_window_p.h`、`pfl_navigation.cpp` 的 navigateTo | 材料查询返回任务后打开实绩分类。扩展 p2ConstructionWalkthrough 验证实际任务和属性分类，p21CalendarAndBottlenecks 检查未知子页失败。 |
| P2-05 | `pfl_window_p.h` 的 TaskItem、`pfl_window.cpp` 的 refresh、`pfl_results.cpp` 的 publish、`pfl_layout.cpp` 的表头操作 | 升序先事件后任务，组内按数值编号，次级键为计划顺序和名称。计划顺序独立成列，默认隐藏。p2TaskColumnsAndUnits 验证 EV8、T2、T10、名称关联与计划顺序。 |
| P2-06 | `pfl_display.cpp` 的 defaultTaskColumns、configureTaskColumns、persistTaskColumns、`pfl_layout.cpp` 快速入门和 `README.md` | 帮助按默认列定义生成。恢复默认并应用后，名称列宽 240，其他列 120，末列可拉伸。p2TaskColumnsAndUnits 检查帮助、可见性、真实移动列、重开持久化和重置。 |

## 验证范围

本地 macOS arm64、Apple Clang 17、Qt 6.12.0，Release 构建。执行 `ctest --test-dir build/gui-p21 --output-on-failure -j 4 --timeout 150`，GUI 使用 offscreen 平台。10 组测试全部通过，耗时 28.48 秒。GUI 83 项、图表 22 项通过，均无跳过。排程对照测试按原规则跳过 9 个已停用依赖类型的参考用例。未推送，GitHub Actions 的 Windows 2022、Ubuntu 24.04 和 macOS 15 三项均未运行。

未修改 PFL 格式、排程引擎、撤销与重做事务或工程存储。图表层级和任务列仍使用现有 QSettings 工程偏好。没有独立 ID 的重复记录无法保证跨文档版本的行号稳定，重新定位应使用当前源码记录。
