# 逐行语义对照记录（2026-11-04）

本轮继续从实际 Python 语句和 C++ 对应分支检查，不把同名函数存在当作迁移完成。重点核对时间换算、日期语义、关系来源判断、输入校验和生成实例的事务。发现 8 类行为差异，均有失败复现和修正；现有对照样例通过仍不代表所有输入和界面细节完全等价。

## 已定位和修正的差异

| Python 原语句/分支 | C++ 原实现的问题 | 修正和回归 |
| --- | --- | --- |
| timing._raw_lagged_event：小数工作日间隔通过浮点工时累计 | 把 lagDays × dailyMinutes 先舍入成整数分钟；0.001 工作日的 28.8 秒被舍弃，链上误差累积 | WorkCalendar 增加毫秒累计/倒推，排程与关键路径使用同一精度；新增四类关系 × 两种单位的 8 个原版调用对照 |
| TaskDialog.data → Database.add_task/update_task：Python round | qRound 在恰好半分钟时采用不同规则，例如 6.5 被存成 7，原版为 6 | 任务输入按原版换算及就近偶数规则转换，fractionalMinuteInputUsesPythonTiesToEven 覆盖 5.5/6.5/7.5/8.5 |
| TaskDialog._accept：舍入前检查输入不少于 5 分钟 | C++ 检查已舍入的整数，4.9 分钟被变成 5 后接受 | 与原版相同，在输入精度上验证 5 分钟下限；同一回归验证 4.9 被拒绝 |
| critical_path：total_seconds 与 60 比较 | secsTo 截去不足一秒，60.9 秒被当成 60 秒；误计工艺、资源、开放事件或项目终点的关键控制 | 使用毫秒与 60000 比较；新增四种控制情形 × 59.9/60.9 秒的 8 个实际 Python 对照 |
| crew_actual_work_intervals：total_seconds / 3600 | 实际排班工时丢掉不足一秒的部分 | 工时按毫秒差计算；recordedCrewHoursKeepFractionalSeconds 覆盖精确输出时段 |
| RelationsDialog._load_selected：仅锁 process_template/work_template | C++ 锁住所有非 manual 来源，路线生成关系也无法编辑 | 允许 route_template 按原版编辑并保留来源；routeGeneratedRelationRemainsEditable 使用真实路线实例验证 |
| PathNetworkDialog._create_transport：默认路线名称，空白输入返回 | 固定默认“材料运输”；空白名进入存储层报错 | 使用所选路线名称并在空白时取消；transportNameDefaultsToRouteAndBlankCancels 验证未产生任务及更改标记 |
| Database 的 constraint_start 是日期；engine 按当日首班时间组合 | C++ 写成录入时刻；改工作制度后旧 08:00 约束仍阻止 06:00 开工 | 普通任务、后代、模板和运输实例写入日期；读取旧 C++ 日期时间时仍按其日期组合当前首班时间；startDateConstraintFollowsChangedWorkSessions 覆盖改班次、重开及两类实例继承 |

失败记录包括 build/line-review-scheduler-before.txt、line-review-ui-before.txt、line-review-critical-before.txt、line-review-hours-before.txt、line-review-minimum-before.txt 和 line-review-date-before.txt。不是通过修改原有 69 个样例的期望来消除差异。

## 对照范围

| 参考范围 | C++ 对应 | 逐句核对内容 |
| --- | --- | --- |
| database.py 的任务增改、读取和继承 | task_repository.cpp、project_queries.cpp | 输入/输出字段、日期、后代传播、分段工期、资源绑定与事务 |
| database.py 的资源与能力维护 | resource_repository.cpp | 能力去重、未知工种拒绝、类型切换清理、已分配班组保护 |
| database.py 的模板增改、步骤、实例和关系同步 | template_repository.cpp | 校验、事件零工期、默认状态、继承来源、手工优先、删除保留实例、同步事务 |
| database.py 的路径节点/路段/路线/实例操作 | path_repository.cpp | 端点、方向、容量、固定/事件启停、替代路线、路段连接、分段资源需求、实例日期 |
| WorkCalendar 工时加减、timing 关系间隔 | calendar.cpp、scheduler.cpp、resource_allocation.cpp | 正向/倒向跨班次、自然与工作时间、噪音、最早开始日期、间隔精度 |
| critical_path 和实际排班时间差 | critical_path.cpp、crew_assignment.cpp | 秒差判定、工艺/资源/开放事件驱动、终点种子、工时汇总 |
| 任务输入、关系加载、运输创建处理器 | ui/task_dialog.cpp、ui/relations_dialog.cpp、ui/path_network.cpp | 原始输入与舍入后值、来源枚举、取消分支、默认名称 |

参考文件 SHA256 与相关函数原始行号保存于 build/line-review-source-map.json；新增排程/关键路径样例的源码版本保存在 tests/fixtures/line_review_provenance.json。未把整个仓库标成逐行审查 100% 完成；三策略完整搜索、所有绘图分支和平台实现的现有证据仍主要来自既有回归与此前记录。

模板实例创建时，C++ 在同一事务中保存实例与同步关系；原版分两次事务。保留 C++ 这一原子性改进，没有为了字面一致改回可能留下不完整实例的行为。未新增业务范围或数据库列，未将计算结果写回 tasks。

## 可复现验证

```powershell
C:/Users/yin/Desktop/MM/.venv/Scripts/python.exe tools/line_review_fixtures.py --python-source ../MM
cmake --build --preset msvc-debug
ctest --preset msvc-debug
cmake --build --preset msvc-release
ctest --preset msvc-release
```

原有 scheduler.json 的 69 个调用保持不变；新增 line_review_scheduler.json 的 16 个调用，总计 85 个（排程 70、关键路径 14、实际排班 1）。全部由 scheduler_parity_tests 执行，比较日期、原因、分配和控制边。排程日期对照仍使用原版输出的分钟格式；毫秒跨午休、倒推和精确工时另有独立断言，避免分钟格式掩盖内部丢失。

新毫秒日历 API 的 Qt 时间精度为毫秒，Python datetime 可以表示微秒；不宣称小于一毫秒的任意 API 输入完全等价。当前关系窗口三位小数的日间隔在常见整数分钟班次下可精确表示。既有整数分钟 API 继续可用。原版最早开始约束按日期保存；直接使用 C++ ScheduleModel 的显式 QDateTime 仍保留原 API 行为。

最终 Windows Debug 9/9（26.47 秒）、Release 9/9（14.25 秒）通过；原 Python 115 项（27.109 秒）通过。日志为 build/line-review-debug-final.log、build/line-review-release-final.log、../MM/build/line-review-python.log；9/9 为测试程序数，包含 85 个调用样例和其他单项回归。

验证使用临时合成库，原 Python 源码和用户 data 未修改。本轮未做原生桌面及 macOS/Linux 实测，旧 dist 候选包未更新；最新应用在 build/msvc-debug、build/msvc-release。
