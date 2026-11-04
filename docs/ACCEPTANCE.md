# 本机迁移验收清单

2026-11-04 复核结论：主要业务已有对应实现，但操作细节仍曾发现遗漏；本轮新增回归并修正，最终 Windows Debug/Release 各 9/9、Python 115 项通过。不能据此认定全部功能完全等价。现存差异、15 组参考图与原生/跨平台未验证项见 [PARITY_AUDIT.md](PARITY_AUDIT.md)。

更新：2026-11-03。当前先完成用户要求的本机工作；跨平台最终目标保留。原 MM 仓库及业务数据库未修改。测试只使用合成样本和独立临时库。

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

## Windows 当前证据

- 最新界面补迁移：原版与 C++ 共 12 个主要窗口合成样本图已查看；主窗口、任务单位、模板实例、资源/日历/关系/空间等新交互已覆盖。msvc-debug 9/9（18.54 秒）、msvc-release 9/9（9.81 秒）、原 Python 115 项（17.374 秒）通过。范围见 UI_PARITY.md；早期原生冒烟不替代本次新界面的人工检查。

- MSVC 2022、Qt 6.12.0、C++20、CMake/Ninja：Debug 和 Release 各 9/9 CTest 通过。网络标题修复后日志为 build/network-caption-after-debug.log（13.41 秒）和 build/network-caption-after-release.log（8.41 秒）；此前完整验收日志亦保留。原 Python 115 项再次通过（14.991 秒）。
- 此前应用专用 production 目录独立配置和编译成功，BUILD_TESTING=OFF，CMakeCache 没有 Qt6Test_DIR。当前四项 preset 已移除单独 production 项，可用平台 Release preset 配合 -B build/production -DBUILD_TESTING=OFF。此前部署位于 dist/windows-x64-production，含 qwindows、qsqlite 和 VC++ 运行库安装包；未运行安装器或修改系统运行库。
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

