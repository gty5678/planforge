# 渐进排程 P2 执行报告

起点 main ad49e4ace2a3017f275ee4a9fd0da73710ea59b7，工作区干净。未发现 AGENTS.md。按已合入实现和 P0、P1 报告复查，未回退到 fde7026。下载目录仅有 P2 任务书。

## 交付与复用

| 条目 | 实施和现有能力 |
| --- | --- |
| 01 空间 | src/site_conditions.cpp 细分未知、未满足、同刻冲突和区间内失效。确认优先，预测冲突进历史诊断。src/ui/task_dialog.cpp、pfl_window.cpp 增加移除预览、默认前提、占用时段和来源证据。沿用资源容量、释放、路径和事件。 |
| 02 材料 | src/ui/pfl_forms.cpp 显示保留的 FS 和重复批次提示。任务材料页按同种材料和单位合计实耗和剩余量，显示 CLI 可供或缺口证据。沿用库存盘点和预留。 |
| 03 实绩 | src/ui/pfl_actions.cpp、task_dialog.*、pfl_window.cpp、pfl_forms.cpp 支持任务表直接填报、勾选数据日期、预览和一次提交，状态切换保留冲突时间供用户处理。分析摘要显示 PREVIOUS_PLAN 变更检查。未新增硬冻结。 |
| 04 解释 | src/text/report.cpp、src/ui/pfl_results.cpp、pfl_analysis.h 展示末级范围、生成关系、供料、空间前提、待排根因和后继。复用分析、控制链、进程校验和历史机制。新增字段见 [JSON 契约](RESULT_SCHEMA.md) 和 [进程协议](ENGINE_PROCESS_PROTOCOL.md)，PFL、结果版本及退出码不变。 |
| 05 比较 | src/text/compare.cpp、src/ui/pfl_comparison.cpp、pfl_compare_dialog.* 显示保留 ID、绑定变化和双击可查的输入行，检查限制和差值。tools/capacity-study.mjs 在临时目录试算。 |
| 06 工作流 | docs/AI_WORKFLOW.md、LANGUAGE_SPEC.md、SITE_SCHEDULING.md、examples/README.md、CMakeLists.txt、pfl_language_help.cpp、pfl_layout.cpp 更新说明与离线帮助。原 P1 示例移至 progressive-05-refined.pfl，新 progressive-05 与 -alt 只差 E1 容量。 |
| 07 回归 | tests 下 engine_tests、text_tests、cli_tests、pfl_ui_tests、chart_tests 和 fake_cli 增加验证。 |

## 验证环境和结果

Windows 11 x64，Ryzen 5 7500F，MSVC 2022 Release，Qt 6.12.0，offscreen。用户正在运行默认目录的 planforge.exe，链接时文件被占用。临时改名无法通过进程门禁，已恢复默认目录配置。最终单独构建，未改门禁。

~~~sh
cmake --preset msvc-release -B build/p2-release
cmake --build build/p2-release --parallel 4
ctest --test-dir build/p2-release --output-on-failure
git diff --check
~~~

最终 10/10 通过，0 失败，50.95 秒，包含 process_boundary。另跑真实 CLI 测试 23/23，桌面定向 completionPreview、progressiveFieldJourney、fieldDateTransaction 三项通过。初次图表测试误走旧数据准备入口，改测桌面 setPreparedProject。变更检查归入方案摘要后保留四个顶层分析分组。

| 编号 | 结果和证据 |
| --- | --- |
| A01–A05 | 复验 CliTests::progressive、EngineTests::progressiveCrewPolicies，覆盖并行、串联、汇入、日历及缺班组。 |
| A06–A09 | 复验 progressiveEdits、progressiveCreation、progressiveCalendar、progressiveRoundtrip，覆盖事务、旧值、撤销、跨日。 |
| B01–B04 | 复验 progressiveResources、installationCrews、progressiveCrewPolicies，覆盖设备容量与班组。 |
| B05–B07 | 复验 independentEstimate、estimateCalendar、progressiveResources。B06 延续 P1 算术修正，3000 分钟为 12 月 15 日 10:00。 |
| B08–B10 | 复验 ordinaryRefinement、refineBindings、refinedSchedule、independentBindings，覆盖无实绩副本细化、外部关系、撤销和独立绑定。 |
| C01 | 新增 progressiveActual、completionPreview、fieldDateTransaction，核对取消、确认、保存、撤销和真实后继。 |
| C02 | 新增 spaceCapacityThenHandover，容量单独可排，未知受阻，移交后可排，同刻冲突和中途失效均受阻。 |
| C03 | 新增 progressiveField，12 月 9 日 08:00 开始，M1 的 MATERIAL_READY 绑定。 |
| C04 | 新增 fieldInventory，预计、实收两种输入都只允许一个任务预留。复验 inventoryCannotBorrowFutureReservations 和 inventoryFactsSurviveCancellation。 |
| C05 | fieldInventory 无供货时三个待排，独立任务可排，完整日期为空。 |
| C06 | fieldEstimate 独立估算 1440 → 600 → 1440 分钟。 |
| C07 | fieldSuspension、fieldBoundary 覆盖暂停、复工、完成及休息日边界、午休、回拨。 |
| C08 | 复验 processFailures、progressiveSnapshot、sourceScheduleAndReload、p2ConstructionWalkthrough，含归档查看。新增 completedWithBreak，确认工作区间分开。 |
| C09 | progressiveField 和真实 compare 验证 17:00 → 12:00，差 −18000000 ms。node tools/capacity-study.mjs 1 2 3 得到 2、3 并列最早，仅限这三个候选。 |
| C10 | progressiveActual、fieldComparisonLimits 和假 CLI badLimits 覆盖事实、范围、日历、部分计划与协议异常。另对 progressive-00 临时副本将 T1 拆成 T4、T5，真实 compare 返回 scope_changed、空差值并保留 T1–T3。 |
| C11 | undoSiteCondition 逐项解除空间前提、预测需求，再撤销重做，保留实绩、实耗、关系与事件效果。 |
| C12 | progressiveField 重复求解，剔除 search.elapsed_ms 后整份业务报告相等。 |

### 保存与重开

progressiveFieldJourney 用固定 PFL 快照逐步加入下列差异，每步打开桌面、保存、重开文档，并用真实 CLI 复核 T3 完工。日期均在 2026 年 12 月。

| 变化 | 完工 |
| --- | --- |
| T1、T2 并行汇入 T3 | 7 日 15:00 |
| 7 日休息 | 8 日 15:00 |
| 共用 E1 | 9 日 10:00 |
| T1 采用 20 ÷ 5 的独立估算 | 9 日 10:00 |
| 9 日 08:00 移交 | 9 日 15:00 |
| 10 日 08:00 供料 | 10 日 15:00 |
| T2 实际完工并设置数据日期 | 10 日 15:00 |
| 容量增至 2 | 10 日 15:00，比较差 0 |

在 build/p2-release 使用 schema、validate、solve、explain、compare。现场约束、construction、三层楼完整完工分别为 2026-12-09 14:00、2027-01-19 17:00、2027-02-17 13:00。blocked 返回 10，待排 2，完整完工为空。四份校验均为 0。仓库实际后缀均为 .pfl，文档所写两个 .pf 文件不存在。原 P1 细化示例重命名后仍于 12 月 8 日 09:00 完工。

### 大工程与边界

从起点 git archive 独立构建对照组。BENCH 指向 examples/海润装修.pfl（513 项），交替运行两版 pfl_ui_tests timing largeProjectDebounce 各三轮，均通过。包含开档、内存编辑、撤销重做、求解、取消和重开。两用例合计中位数 2244 → 2242 ms，求解到发布中位数 510.900 → 501.688 ms。STAGE analysis 中位数 6.587 → 9.149 ms，增加集中在分析树构建阶段，此处新增了范围和基线行。未单独计时每个按钮，未证明长期性能趋势。

- [ ] 未在 Linux、macOS 或实体显示器上人工验收。贯通测试按快照输入，未逐步模拟所有表单点击。
- [ ] 未逐个试验复杂工程中所有设备、路线、空间及材料组合。移除预览按类别计数，具体历史仍需查台账。重复到货给出提示，未自动合并批次。
- [ ] 未新增独立承诺清单。变更检查针对已选入 PREVIOUS_PLAN 的记录，未做日期范围筛选。保留 ID 的窗口摘要截取前 240 个字符，完整列表见 CLI JSON。
