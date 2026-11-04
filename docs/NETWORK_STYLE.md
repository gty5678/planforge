# 双代号时标网络图

后续已按用户要求额外增加“单代号时标网络图”，现有双代号页保留。主窗口为任务表、横道图、双代号时标网络图、单代号时标网络图四页。单代号使用方框及任务 ID 表示活动，St/Fin 方框表示虚拟起终节点，关系箭线连接正确的 FS/SS/FF/SF 端点；名称在上、工期在下。两页共用排程数据、实际时标及绘制基础，各自保持缩放与关键路径开关，并导出各自样式的完整 PNG，默认文件名明确区分单/双代号。

新增 singleNodeViewSharesScheduleButRendersAndExportsItsOwnStyle 和 bothNetworkTabsKeepIndependentControlsAndShareHistory，检查同数据/同日期、不同渲染、关键路径切换、PNG 完整尺寸以及两页缩放互不影响。参考图为 build/msvc-release/ui-renders/network-single.png，完整图为 network-single-full.png；主窗口单代号图另在 ui-renders/parity/network-single.png。

2026-11-04 用户明确选择双代号时标图，替换此前单代号长条节点样式。本次是图式与展示层变更，不修改排程、依赖、任务或历史结果。

图类参考《工程网络计划技术规程》JGJ/T 121-2015 的“双代号时标网络计划”分类（[出版方目录](https://ebook.chinabuilding.com.cn/zbooklib/bookpdf/probation?SiteID=1&bookID=59516)）。本实现保留业务中的四类搭接约束，属于带搭接关系标注的展示；不宣称已完成规程逐条符合性审查。

- 圆圈表示事件，实箭线表示工作。项目开始事件为 1，工作事件按依赖拓扑及时间排序编号，项目完成事件最后编号；零工期事件共用一个编号。
- 显示已排程的末级工作，不再把施工段自动折叠成一道汇总长条；汇总数据和原网络数据辅助函数不变。
- 月/日两层真实日期刻度；工作名称在箭线上方，工期及时间类型在下方。浅灰色标识非工作日。
- FS/SS/FF/SF 分别连接开始/完成的正确端点，虚线表示逻辑/搭接约束，标注类型和时距；资源和开放事件驱动仍单独注明来源。不能把有正时距的虚线简单解释为标准零工期虚工作。
- 普通工作深灰线、关键工作粗红线，文字保持深灰；项目边界为辅助参考线。
- 未计算自由时差时，不凭空绘制表示自由时差的波形线。关系时距、非工作日和自由时差不是同一概念。
- 增加事件及名称留白，默认缩放 160px/日；日期范围围绕实际已排工作。缩放、滚动、命中提示和完整 PNG 共用正式绘图入口。

chart_tests 新增双代号编号/真实时标/完整导出回归，以及四种关系端点和零工期事件回归。原自动折叠断言已按用户要求改为保留末级工作；原数据辅助函数的折叠测试仍保留于 network_tests。

参考图：build/msvc-release/ui-renders/network-professional.png；完整导出为同目录 network-professional-full.png。主窗口截图由 ui_tests 另生成。测试均使用合成数据，未修改用户 data。

本轮没有新的原生人工操作验收；macOS/Linux 未实测。此前三策略专项的 7 个不一致仍保留，不能以图式改动或常规测试通过声明已解决。最新构建位于 build/msvc-debug 与 build/msvc-release，旧 dist 包未更新。
