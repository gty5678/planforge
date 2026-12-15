# Python 界面对照迁移

下文记录旧窗口迁移。当前无存储版的入口、测试和剩余差异见[原生 GUI 对照](NATIVE_GUI_PARITY.md)。

2026-11-04 继续核查细节窗口及操作处理器，新增实际排班、班组日历和步骤编辑三组参考图，现为 15 组。发现的行为差异、修正和剩余差异详见 [PARITY_AUDIT.md](PARITY_AUDIT.md)；下文 12 图及测试数字为上一轮记录。

以 MM 的 main_window.py、dialogs.py、icons.py 为界面与操作入口参考。2026-11-03 按用户指出的界面差异，重新对照原版源码及实际渲染图，恢复主要布局并补齐遗漏的交互。排程和存储继续使用原有 C++ 服务与 Repository。

| 范围 | 本次迁移 | 证据 |
| --- | --- | --- |
| 主窗口 | 原版样式、48px 矢量图标、logo、项目工具顺序、页内任务操作、1320×820 默认尺寸、最大化启动 | pythonMainWindowLayoutAndControlsArePreserved、两版 tasks/gantt/network 截图 |
| 完成显示 | 双行完成卡片、提前/延期颜色、待排提示、手动保存后的待重排标记、状态栏完工提示 | 窗口及后台重排回归、完成日期合成样本截图 |
| 层级与图表 | 任务表初始收起及展开状态保留、原版层级文字与图例、三页签、缩放/冻结栏；网络首行位置和完整高度恢复为原版 | 原层级/滚动/导出回归、networkLaneGeometryMatchesPythonView |
| 任务编辑 | 原版字段顺序和空间/资源列表、三种工期单位保持分钟数、班组能力提示、模板默认工种、事件状态和路径占用联动 | taskDurationUnitsPreserveMinutesAndOriginalFormControls、事件及零工期汇总回归 |
| 项目设置 | 原版三页、工作制度和策略说明、连续工作开关、自动/手动模式选择 | originalProjectSettingsControlsKeepTheirValues |
| 模板库 | 五页结构、当前模板选择、步骤/实例联动、实例继承数量与日期 | templateSelectorAndInheritedInstancePageFollowTheSelectedTemplate、原实例生成和删除保留回归 |
| 施工资源 | 人员/班组与设备分类、上方操作、班组日历/实际排班入口与选择状态 | resourceCategoriesAndInlineTradesMatchThePythonWorkflow、能力保存及关闭管理器只重排一次回归 |
| 日历 | 月历加右侧编辑、已修改日期表和双击定位、原版颜色；班组多选保持原行为 | 日历保存、跨月班组日历及表格定位回归、calendar 截图 |
| 关系与总览 | 页内新增/编辑、批量操作、查询及循环定位；总览按文字/类型过滤 | relationEditorAddsAndEditsInline、constraintOverviewFiltersByKindAndText |
| 工种 | 页内新增/编辑、改名、颜色按钮及原版表格布局 | 工种新增与改名界面回归、原存储级联/删除保护测试 |
| 现场空间 | 原版四页、表格上方操作、直接空间 CRUD、路线与步骤分区 | spatialPageCreatesAndEditsSpaceDirectly、原路线/物流及空间保护回归 |

保留 C++ 已有的排程历史选择，放在状态栏；模板库保留生成实例的按钮。任务编辑长表单使用滚动区域，以便较小屏幕也能访问全部字段。项目设置保留计划名称。这些扩展不改变原版排程语义。

## 图像复现

Python 参考图直接调用原版 PySide6 窗口，使用独立合成数据库，不打开原业务库。用原项目的 Python 环境运行：

```powershell
C:/Users/yin/Desktop/MM/.venv/Scripts/python.exe tools/render_python_ui_reference.py --python-source ../MM
```

可用 --output 指定输出目录。默认图像位于 build/ui-parity/python：任务表、横道、网络、任务编辑、项目设置、模板、关系、资源、日历、工种、空间与约束总览共 12 张。

C++ 的 pythonUiRenderGallery 使用相同三任务合成计划，图像位于 build/msvc-debug/ui-renders/parity 和 build/msvc-release/ui-renders/parity。两版主要窗口已查看对比；图像包含不同临时路径及排程历史时间，不作为整图逐像素相等测试。

## 验证范围

最终 Debug 9/9（18.54 秒）、Release 9/9（9.81 秒）通过；原 Python 115 项（17.374 秒）通过，原仓库无源码改动。主窗口文字工具栏差异和网络图 30px 偏移均有先失败、后通过的回归记录。完整日志为 build/python-ui-final-debug.log、build/python-ui-final-release.log 和原库 build/python-ui-source-tests.log。

本轮原生桌面检查调用 computer-use 时仍报 native pipe unavailable / os error 2，未能执行新的人工冒烟。离屏测试覆盖启动、重排、展开/收起、滚动与 PNG，但这些结果不等同于原生人工检查。macOS/Linux 本轮未实际运行。此前性能记录中的 PNG 为当时构建输出，本轮网络图纵向空白调整后的正确性由 chart_tests 验证。
