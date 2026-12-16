# Python → C++ 分模块对比

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

领域边界与三策略已有后续专项实测：新增 72 个调用中 65 个一致、7 个不一致，非法策略枚举漏验已修复。最新结论见 [STRATEGY_PARITY.md](STRATEGY_PARITY.md)，三策略尚未完全对齐。

更新：2026-11-04。按业务职责拆分，避免将某个模块的测试通过外推为全项目等价。本表汇总此前核查和修复，本轮另外复查领域枚举、默认值、输入输出模型及公开入口；未修改运行代码。

状态含义：**样例对齐**表示列出的回归和参考调用已通过；**部分对齐**表示已有实现，但仍有明确差异或分支未充分核查；**待环境验证**表示缺少实际运行环境。这里没有“全部功能完全相同”的状态。

## 模块总表

| 编号 / 模块 | Python 入口 | C++ 对应 | 当前结论 | 后续重点 |
| --- | --- | --- | --- | --- |
| 01 领域模型与公开契约 | domain/model.py、scheduling/options.py、result.py | include/planforge/model.h、scheduler.h、src/model.cpp | 部分对齐：实体/枚举/默认策略和结果完整性已有对应；构造验证方式不同 | typed 输入的枚举、非有限数值和边界拒绝路径 |
| 02 工作日历与时间 | work_calendar.py、scheduling/timing.py | calendar.cpp、project_settings.cpp | 样例对齐：工作/自然时间、多班次、加班、例外、小数间隔及倒推 | 微秒与毫秒精度差异；极端日期边界 |
| 03 任务树与任务存储 | database.py 任务 CRUD、task_tree.py | task_repository.cpp、project_queries.cpp、ui/task_tree.cpp | 样例对齐：层级、继承、分段、排序和工期分配 | 任意深层汇总与异常历史数据；当前构建原生拖放 |
| 04 关系与流水 | database.py 关系操作、RelationsDialog | task_repository.cpp、ui/relations_dialog.cpp | 样例对齐：四类关系、间隔、来源、循环、编辑、批量/流水删除 | 复杂混合来源关系的完整原生操作 |
| 05 排程与三种目标 | scheduling/engine.py、ordering.py | scheduler.cpp、application.cpp | 部分对齐：已知调用对照通过；完整搜索分支未穷尽 | earliest 候选比较、continuity 分组屏障、stable 历史顺序冲突 |
| 06 班组与资源平衡 | scheduling/resource_allocation.py、crew_assignment.py | resource_allocation.cpp、crew_assignment.cpp | 样例对齐：能力、容量、出勤、连续天数、工时和实际排班 | 多班组、多设备、多空间组合的新增交叉样例 |
| 07 关键路径 | scheduling/critical_path.py | critical_path.cpp | 样例对齐：工艺/资源/开放事件/终点；60 秒边界已修正 | 多重同时驱动、较大网络的全部控制边 |
| 08 作业模板 | database.py 模板操作、ProcessLibraryDialog 等 | template_repository.cpp、ui/template_library.cpp | 样例对齐：步骤、事件、规则、实例、同步和删除保留 | 不同作用域、部分实例、手工覆盖组合；部分弹窗差异 |
| 09 空间、路径与物流 | database.py 路径操作、PathNetworkDialog 等 | path_repository.cpp、ui/path_network.cpp | 样例对齐：方向、连接、容量、启停、替代路线、物流实例 | 长替代链、路线编辑后既有实例行为；原生走查 |
| 10 数据库升级与历史 | database.py 初始化、session、schedule_runs | database.cpp、schema.inc、各 Repository | 样例对齐：原 42 项数据库契约及额外升级矩阵 | 更早版本或手工损坏数据库；历史显示的完整交互 |
| 11 主窗口与管理界面 | main_window.py、dialogs.py、icons.py | window.cpp、window_layout.cpp、ui/ | 部分对齐：主要布局和已知操作已补齐 | 所有次级弹窗的字段/默认值/提示及原生检查 |
| 12 横道图 | gantt.py | charts/chart_data.cpp、gantt_widget.cpp、chart_view.cpp | 部分对齐：层级、颜色、工作留白、冻结、缩放、滚动有回归 | 全部绘制/命中分支；当前构建真实中键拖动 |
| 13 时标网络图与导出 | network_data.py、time_scaled_network.py、两图导出 | network_data.cpp、charts/network_widget.cpp、png_export.cpp | 部分对齐：归并、避让、控制边、完整 PNG 已验证样例 | 拥挤图的线/标签碰撞及原生导出走查 |
| 14 启动、构建与部署 | main.py、pyproject.toml | main.cpp、startup_options.h、CMakePresets.json、cmake/ | Windows 构建已验证；macOS/Linux 待环境验证 | 三平台实际构建/运行、干净 Windows 部署 |

## 01：领域模型与公开契约

Activity 的五种类型、两种日历、四种事件状态、四种关系、两种间隔单位、资源类型、三种优化目标及两种资源平衡方式已有对应 token。工期默认 480 分钟，工种默认杂工，优先级 50，策略默认 stable，超负荷策略默认 delay，结果完成性均以待排末级任务集合为空判定。

不能按字段个数认定等价：Python 使用不可变 dataclass、timedelta 和兼容字典适配；C++ 使用可变 struct、整数分钟、显式字段与 Qt 容器。Python 构造时校验；C++ 在 Repository、排程入口和 token 转换处校验。C++ 的空班组池标志、crewRequired 和通用 Resource 默认值需要连同调用入口解释，不能单独推断业务语义。

证据：core_tests 的 publicModelAndConvenienceEntryHaveTheSameContract、validationAndSummary、pendingAndElapsed；数据库 typed 解码回归。C++ 额外 productiveIntervals 是输出扩展；仅事件零工期汇总属于已记录的修复差异。

## 02—04：日历、任务与关系

核对顺序为输入单位 → 保存值 → 继承/迁移 → 实际计算 → 展示。日历已补齐小数工作日间隔的毫秒累计，避免等待在多条关系中被逐段舍弃；跨午休正向和反向有独立断言。自然日期跨度首尾均计入；工作日时段与自然连续任务保持不同。

任务侧已修正半分钟舍入和原始输入不少于五分钟的校验。最早开始约束按日期保存，修改首班时刻后重新解释；旧 C++ 日期时间值也按日期语义读取。分段迁移进入首段、离开末段，不增加同工序内部串行边。关系窗口保护模板规则，同时允许编辑 route_template 生成的关系。

证据：calendar_tests；database_tests / database_contract_tests 的任务生命周期、日期继承、分段、流水与关系元数据；ui_tests 的工期输入、循环校验、来源保护和路线关系编辑；新增 8 个小数关系链参考调用。修复细节见 LINE_REVIEW.md。

## 05—07：排程、资源与关键路径

排程仍区分硬工艺关系和计算得到的资源顺序，待发生事件阻断后续，无匹配班组时保留待排，汇总日期来自后代。stable、earliest、continuity 的已知原版调用对照通过，但候选枚举和组合分支仍不能称已穷尽审查。

资源核对包含能力匹配、多班组并行、容量竞争、空间占道、逐日出勤、每天工时、连续工作限制及旧记录推算。精确工作时段按版本保存，实际工时不再截掉不足一秒的部分。关键路径已修复 60.9 秒被截成 60 秒的问题，四种驱动的 59.9/60.9 秒边界均有实际 Python 对照。

证据：scheduler_parity_tests 共 85 个调用，分别为 70 排程、14 关键路径、1 实际排班；core_tests 另有班组前插/休息日和精确时段回归。数目是调用数，不代表 85 个独立功能，也不等于完整 Python 测试套件。

## 08—10：模板、空间与数据库

模板核对定义与实例的分离、内部规则重建、同作用域跨模板衔接、逐段对应、手工关系优先及删除模板保留实例。实例创建已恢复选中任务作为父级、过滤空模板和自动模式刷新后的展开。C++ 将实例创建与关系同步放在同一事务中，保留这一原子性改进。

路径核对节点引用、单双向、路线连接、反向通行、需求量、固定与事件启停、替代路线和逐段物流。资源与空间分别维护，复合路段通过同一资源参与容量计算。运输默认名称恢复为路线名称，空白输入取消。

存储核对建库和原地升级、事务回滚、外键、历史版本隔离、当前版本选择及旧派生字段归档。tasks 不保存计算日期、计算班组或精确工作时段。旧列与历史共存时，C++ 保留旧结果的改进有独立测试；不能据此保证任意损坏库均能升级。

证据：DATABASE_PARITY.md 的 42 项原契约、共有字段快照、六类旧结果共存矩阵及失败回滚；project_tests 的完整工作流、方向与路线、事件门槛、日期变更与实例继承。

## 11—13：界面、图表与 PNG

目前有 15 组两版合成计划参考图，覆盖主窗口三页和主要管理窗口。已补齐图标布局、完成卡片、单位切换、模板实例页、资源分类、日历例外表、关系搜索补全、空间双击及实际排班汇总。

保留的差异包括历史选择、计划名称、长表单滚动、精确时段来源说明、部分次级弹窗布局/文字/默认值/上限；不能把主要截图近似当成所有交互一致。横道与网络图有冻结、层级、缩放、避让和控制边回归；PNG 有完整范围、条带像素和原子写入测试。此前原生和大图记录对应当时构建，不能代替当前版本的原生验收。

证据：UI_PARITY.md、PARITY_AUDIT.md、chart_tests、network_tests、ui_tests；历史大样本记录见 PERFORMANCE.md。

## 14：启动与三平台工程

VS 使用 msvc-debug / msvc-release，macOS、Linux 各一个 Ninja preset。Windows 构建会部署对应 Qt DLL 和插件。--data-dir 指向目录中的 schedule.db，VS 启动已配置本项目 data；C++ 不传参数的默认位置与 Python 项目内 data 不同。

macOS/Linux 仅有工程配置和 CI 定义，未实际运行；干净 Windows 部署及当前全部原生操作仍缺证据。旧 dist 包未随最近修正更新，当前运行目标为 build/msvc-debug、build/msvc-release。

## 证据版本与后续顺序

沿用最近一次完整验证：Windows Debug 9/9、Release 9/9；原 Python 115 项通过。日志为 build/line-review-debug-final.log、build/line-review-release-final.log 和 ../MM/build/line-review-python.log。本轮只整理模块清单及复查模型对应，未重新运行测试，也未把旧结果写成一次新验证。

后续逐行检查按 01 领域输入边界 → 05 三策略搜索 → 06 资源组合 → 12/13 图表完整分支 → 11 次级弹窗 → 14 平台验收推进。每个模块记录明确输入、预期输出、差异复现、修正及剩余范围；发现差异先加失败用例，再修改实现。所有验证继续使用临时合成数据库。
