# 渐进排程 P2.1 验证记录

审核和本地起点为 main 的 b535e0f6e8df2e5aa92950c8ffec54390b9156e3。开始时工作区干净，未发现 AGENTS.md。首轮候选为首次加入本报告的提交，后续候选按本报告最后一次修改定位。可用以下命令取得对应版本。文档随代码一起提交，远端状态以该 SHA 对应的 [Actions 作业](https://github.com/gty5678/planforge/actions/workflows/build.yml) 为准。

~~~sh
git log -1 --diff-filter=A --format=%H -- docs/PROGRESSIVE_P2_1_REPORT.md
git log -1 --format=%H -- docs/PROGRESSIVE_P2_1_REPORT.md
~~~

## 七项核对

1. **Windows 等待**。基线 [50270359216](https://github.com/gty5678/planforge/actions/runs/50270359216) 的 Windows 与 macOS 失败，Linux、Headless 成功。任务书记录本次超时在 sharedEquipmentAndRefinement，上次在 releaseInSequence。本机原版单跑分别通过，按 release → shared 连跑 6/6，完整 GUI 115/115，用时 45.817 秒，未复现 300 秒卡死。不能从最后一个用例名推断子进程死锁。代码检查发现 release 的断言早退可跳过 reject，shared 依赖标题轮询且不处理意外窗口。tests/pfl_ui_tests.cpp 改为监听显示事件，按实例、对象名与类型操作，独立 15 秒看门狗报告步骤、活动窗口、消息和细化求解进程信息，拒绝未关闭弹窗。src/ui/pfl_relations.cpp、pfl_window_p.h 增加对象标识和求解诊断。旧 CI 的具体阻塞栈未取得。
2. **完工预览**。本机基线 completionPreview 单跑 3/3，未复现 macOS 的 preview=false。新的测试要求实绩预览属于当前任务编辑器，核对开始、结束、状态和数据日期，点击真实按钮，其他消息输出原文。确认、取消、保存重开、撤销和重做均检查字节或字段及 CLI 日期。原来的双层零延时猜测窗口已移除。.github/workflows/build.yml 在已有双时区高 DPI 复验中包含上述三项。
3. **实绩提交**。原来仅 report 快捷操作触发确认。src/ui/pfl_forms.cpp、pfl_form_p.h、pfl_managers.cpp、pfl_window.cpp、task_dialog.cpp 现按 ACTUALS、ACTUAL_WORK、ACTUAL_OCCUPANCY 记录及日期变化决定确认。任务表与独立表单共用预览，日期和事实在候选中校验后一次提交，返回后核对版本与磁盘。completionPreview 覆盖五个入口，standaloneExecution 验证独立表单及日期回拨拒绝，nativeBusinessForms 覆盖批量入口，p2ConstructionWalkthrough 覆盖二次无变化应用。源码编辑仍使用原完整文档事务。
4. **到货**。原来同材料同来源仅提示。到货管理器可选预计行转实收，清除预计时刻，要求填写实收时刻，保留来源事件和 FS。新增疑似重复时需明确选择更新行或独立批次。receiptBatches 验证取消、原行替换、独立新增、实耗保留、撤销重做、保存重开和真实求解。第一批 2 件只能供一个任务，第二批后两项都可排。无事件来源不推断匹配，独立批次需要人工核实。
5. **解除和变更检查**。原预览只给数量，旧偏移以毫秒显示。task_dialog.cpp 现在展示选定行及保留的任务、共享对象和事实。pfl_analysis.h、pfl_workspaces.cpp 增加编号、名称、基线区间和仅看变化筛选。sharedRemoval 验证两个任务共用 S2、EV3，取消和撤销均保留其他关联。filterCommitments 验证 stable 因最早开工顺延、日期不变、待排、无基线、筛选不产生编辑及旧报告降级。reviewOffsets 覆盖提前、推迟、零和缺值。
6. **范围证据**。src/text/report.cpp 汇总六类约束，桌面读取绑定和冲突，支持从材料冲突编号定位。tests/cli_tests.cpp 的 fieldCoverage 验证 M1 未用、M2 绑定、M3 缺货、M4 充足以及受影响后继。初次使用周日盘点，开工对齐周一首班，实际出现两个绑定。改为上周五盘点以构造明确早于开工的供应条件，未修改绑定规则。tests/fake_cli.cpp 和 compareFailures 覆盖缺少 scope 的旧比较报告。更新 pfl_layout.cpp 帮助和 docs 下 RESULT_SCHEMA、ENGINE_PROCESS_PROTOCOL、SITE_SCHEDULING。沿用 PFL 与 JSON v1，不改变结果归档格式。
7. **连续操作**。progressiveFieldJourney 增加固定日期断言。continuousFieldEdits 只打开一个 progressive-00 副本，使用 GUI 源码页逐次追加 FS、日历、空间和材料记录，在设备绑定、任务估算、完工表单中实际提交，最后在源码页仅替换容量。每步保存并重新载入同一文件，核对 GUI 的 T3、独立 CLI 的 T3 和工程完整完工。2026 年 12 月依次为 7 日 15:00、8 日 15:00、9 日 10:00、9 日 10:00、9 日 15:00、10 日 15:00、10 日 15:00、10 日 15:00。容量比较差 0，检查目录、输入、基线及撤销重做。无历史副本另由 sharedEquipmentAndRefinement 和 refinedSchedule 验证细化及还原。

## 本地复验

Windows 11 x64，Ryzen 5 7500F，MSVC 2022 Release，Qt Test 报告 Qt 6.12.0，offscreen。构建与测试在仓库根目录运行。

~~~sh
cmake --preset msvc-release
cmake --build --preset msvc-release --parallel 5
build/msvc-release/pfl_ui_tests.exe releaseInSequence sharedEquipmentAndRefinement
build/msvc-release/pfl_ui_tests.exe completionPreview fieldDateTransaction progressiveFieldJourney
ctest --preset msvc-release -R "^pfl_ui_tests$" --output-on-failure
ctest --preset msvc-release --output-on-failure
git diff --check
~~~

定向组合 26 通过、0 失败，包含初始化与清理。高 DPI 下连续执行 releaseInSequence、sharedEquipmentAndRefinement、completionPreview，三项共 9 个数据行，连同初始化和清理每轮 11 项。轮次结果如下。

| 轮次 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 通过 / 总计 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 | 11/11 |

### 三阶段证据

| 编号 | 已复验函数 |
| --- | --- |
| A01、A02、A03、A04、A05 | progressive、progressiveCrewPolicies |
| A06、A07、A08、A09 | progressiveEdits、progressiveCreation、progressiveRoundtrip、progressiveCalendar |
| B01、B02、B03 | progressiveResources、sharedEquipmentAndRefinement |
| B04、B05、B06、B07 | installationCrews、independentEstimate、estimateCalendar、progressiveResources。B06 沿用 P1 的 3000 分钟修正值 |
| B08、B09、B10 | ordinaryRefinement、refineBindings、refinedSchedule、independentBindings、releaseInSequence |
| C01 | progressiveActual、completionPreview、fieldDateTransaction、standaloneExecution |
| C02、C03 | spaceCapacityThenHandover、progressiveField |
| C04、C05 | receiptBatches、fieldInventory、inventoryCannotBorrowFutureReservations、inventoryFactsSurviveCancellation、fieldCoverage |
| C06、C07 | fieldEstimate、fieldSuspension、fieldBoundary |
| C08 | processFailures、progressiveSnapshot、sourceScheduleAndReload、p2ConstructionWalkthrough、completedWithBreak |
| C09、C10 | progressiveField、fieldComparisonLimits、progressiveActual、compareFailures |
| C11 | sharedRemoval、undoSiteCondition |
| C12 | progressiveField |

实际 CLI 校验四个示例均返回 0。04-site-constraints、construction、06-three-story-building 求解均返回 0，完工依次为 2026-12-09 14:00、2027-01-19 17:00、2027-02-17 13:00。blocked 返回 10、两项待排、完整完工为空。progressive-05 对 -alt 的差为 −18000000 ms。

海润装修 513 项，设置 BENCH 为原文件绝对路径，在同机交替运行基线 build/p2-release 和本轮 build/msvc-release 的 timing、largeProjectDebounce 各三轮。含开档、编辑、撤销重做、取消和重开，全部通过。两用例合计中位数 2162 → 2156 ms，求解到发布 447.516 → 457.563 ms。分析树 STAGE analysis 为 8.548、8.974、9.096 → 10.320、10.140、10.355 ms。增加集中在新增范围分组、明细和筛选行的构建，未单独量化各项开销，不据此推断长期趋势。

GUI 单组 CTest 1/1，54.09 秒。完整 CTest 10/10，0 失败，57.95 秒，含进程隔离、CLI、引擎、文本、图表和 GUI。开发途中发现原施工演练没有处理新增确认，主动停止该轮并补上交互，再执行全套。最终十轮用时分别为 6008、6010、5019、4688、5050、4535、4211、4579、4668、4533 ms。

## 远端验收边界

首轮候选 140c2a871e6db88f99281ea20d10f4ea9a686870 的 [Actions 50300781228](https://github.com/gty5678/planforge/actions/runs/50300781228) 中 Headless、macOS 和 Linux 成功，Windows 失败。Windows 的 diagnostics-windows-2022 中 LastTest.log 显示 progressiveParallel 耗时 300352 ms，GUI 进程累计 348686 ms。此时设备共享、释放顺序及完工预览所在的早期测试段已执行完毕。并行组在零延时回调中找不到消息框时会直接返回，使预览无人响应。日志没有调用栈，无法断言这是唯一原因。

第二轮修改 tests/pfl_ui_tests.cpp 和 src/ui/pfl_relations.cpp，将并行组及串联、解除串联、派生关系预览切换到有界的窗口事件驱动。按对象名辨识每一步，断言每次并行操作确实触发一次预览。CMakeLists.txt 让 Windows GUI 测试程序保留控制台，便于 CTest 捕获逐项输出。扩展的本地定向测试 30/30 通过。第二轮 GUI 单组 1/1（54.03 秒），完整 CTest 10/10（57.95 秒）。高 DPI 离屏重复运行 progressiveParallel、progressiveDerivedLinks、progressiveCreation、releaseInSequence、sharedEquipmentAndRefinement、completionPreview 共十轮，每轮 15 通过、0 失败、0 跳过。以这次修订对应的完整四平台运行作为验收依据，提交时远端结果待验证。

第二轮 413e402 的 [Actions 50305295936](https://github.com/gty5678/planforge/actions/runs/50305295936) 三项成功，Windows 在 completionPreview 超时（301151 ms）。LastTest.log 仍无逐项输出。该测试有弹窗看门狗，现有信息不足以将不同位置的超时归因于窗口。第三轮在 Windows Actions 将 Qt Test 的 -v2 日志另存到 Testing/Temporary/pfl_ui_trace.txt。GUI 测试独立调用真实 CLI 时使用独立临时文件接收标准输出和错误，关闭不使用的输入，消除同步等待时对后台管道的依赖，保留各调用原超时、退出码和 JSON 检查。产品进程协议不变。没有证据确认旧故障是管道死锁。

本机启用同一日志参数，定向 30/30，GUI 125/125（单组 CTest 49.82 秒），完整 CTest 10/10（55.44 秒）。同上六组高 DPI 十轮各 15 通过、0 失败和跳过，耗时分别为 5621、5382、5565、5319、5204、5277、5345、5233、5222、5224 ms。本机工作区另有并行打包改动，未纳入本次修复，干净检出的结果以本次提交对应的 Actions 为准。

未进行实体显示器人工验收，未复现旧 CI 的具体阻塞位置。