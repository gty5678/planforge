# 普通施工任务渐进排程 P0 验收

2026-12-18，macOS arm64，Qt 6.12.0。起点为 main 的 fde70262909bd99681fc8a62e5aa5af4c99c811e。根目录 README.md 已有未提交改动，未纳入本次提交。

## 交付范围

| 条目 | 文件及行为 |
| --- | --- |
| P0-01 | tests/fixtures/legacy-work.pfl 复现旧文件。保留 examples/minimal.pfl 的连续养护和原解析、模板生成、求解规则。 |
| P0-02 | include/planforge/model.h、include/planforge/text/project_document.h、src/text/project_document.cpp、src/text/language_schema.cpp 统一班组选择，修复固定工期写入及同名拆分任务的联动。旧 work 和 logistics 缺省仍要求共享班组。无新增 PFL 或结果字段。schema 增加 newFixedWorkValue 字符串提示。 |
| P0-03 | src/ui/task_dialog.h、task_dialog.cpp、pfl_window.cpp 提供常驻名称和工期、可选前置、高级属性、关联入口及工程时段。保留应用、独立资源提交和撤销流程。 |
| P0-04 | src/ui/pfl_form_p.h、pfl_layout.cpp、pfl_relations.cpp 和文档事务提供可见末级任务串联、逐边解除、并行组及预览。解除仅识别明确写出的 source=manual，来源不明的旧边仍可在关系页单独编辑。 |
| P0-05 | examples/progressive-00.pfl、progressive-01.pfl、examples/README.md、docs/AI_WORKFLOW.md、LANGUAGE_SPEC.md、SITE_SCHEDULING.md、RESULT_SCHEMA.md 和快速入门说明新建及兼容规则。复用现有日历、事件及延期评价。 |
| P0-06 | tests/cli_tests.cpp、text_tests.cpp、engine_tests.cpp、calendar_tests.cpp、pfl_ui_tests.cpp 增加下列自动验证。 |

## 验收证据

| 场景 | 测试与结果 |
| --- | --- |
| A01–A03 | CliTests::progressive 实际调用 CLI。并行同为周一 08:00 开始，最晚 12:00 完成。两条 FS 分别连接三项，完成于周一 12:00、17:00 和周二 10:00。共同后继周一 13:00–15:00。 |
| A04 | CliTests::progressive 修改周二出勤后重算，周三 10:00 完成。文档撤销后再次求解恢复周二 10:00。 |
| A05 | CliTests::progressive 和 EngineTests::progressiveCrewPolicies 确认仅 T1 待排，空池返回 10，完整完工日期为空。 |
| A06 | TextTests::progressiveEdits 检查重复、整批成环、修订与过期预览。PflUiTests::progressiveCreation 通过桌面新增、保存、重开、取消预览、串联、仅删除一条边并两次撤销。 |
| A07 | TextTests::progressiveEdits 对旧省略、三种选择及旧 false/true 组合改名、保存、重开和规范化后检查原始字段与语义。 |
| A08 | 上述文档及桌面测试覆盖无关班组、表格排序、撤销重做和源文件字节一致性。 |
| A09 | CalendarTests::progressiveCalendar 和 CliTests::progressive 覆盖周五 16:00 开始的两小时工作及显式 calendar=elapsed 养护，分别于周一 09:00 和周五 18:00 完成。 |

## 复验

在仓库根目录运行 `cmake --preset macos`、`cmake --build --preset macos`、`ctest --preset macos --output-on-failure` 和 `git diff --check`。桌面测试使用现有 offscreen 配置。完整 CTest 10 项通过、0 项失败，包含 process_boundary。未在 Linux 或 Windows 构建，未用实体鼠标人工验收拖动交互。

用 `build/macos/planforge-cli validate FILE --json` 和 `build/macos/planforge-cli solve FILE --json` 分别重放三份输入。三份校验均返回 0。旧夹具求解返回 10，T1 缺少杂工班组。两个新示例求解均返回 0，待排数均为 0，完整完工时间分别为 2026-12-07T12:00 和 2026-12-08T10:00。

## P0.1 收尾验收

2026-12-18 在 main 的 `6bf4b3e5fcc923b1d6c1ca2a044a1019f9edba04` 上开始执行。通过 `git rev-parse HEAD` 和 `git status --short` 确认起始状态，只有根目录 README.md 有本地修改，保留且不提交。未发现适用的 AGENTS.md。

### 复现与修复

| 条目 | 修复前复现或核对 | 改动文件和结果 |
| --- | --- | --- |
| 01 | progressiveSnapshot 将 T1 从 4h 改成 8h 后点应用，状态仍为“有效”。 | src/ui/pfl_window.cpp、src/ui/pfl_window_p.h、src/ui/task_dialog.cpp、src/ui/task_dialog.h 在主窗口刷新后重建状态和详情。旧预测清除，新的 CLI 结果发布后再按摘要核对。无快照显示“未计算”。 |
| 02 | progressiveParallel 两个方向都只落盘 1 条关系。 | src/ui/pfl_relations.cpp 按勾选的可用 ID 生成变更，列出筛选外数量、被移除的选择、预览端点和保留的组内关系。串联的可见范围不变。 |
| 03 | progressivePolicies 复现等待转物流未要求共享班组。旧字段读写、工程量锁定、同名拆分及失败回滚已有实现。 | src/ui/task_dialog.cpp 在可转换的非施工、非物流任务上显示目标默认策略。复用 CrewPolicy。未改 PFL v1、求解器、文档事务和结果协议，未新增持久化字段。 |
| 04 | 核对折叠逻辑发现下级工种同步项单独设置显隐。 | src/ui/task_dialog.cpp 按展开状态、任务类型和汇总方式统一控制。共享班组占用在工期页直接标明适用对象，工种、班组和工序错误定位会展开高级属性。 |
| 05 | progressiveShortcuts、p11PendingRelatedCrud 复现首次勾选资源或新增材料时没有对应摘要。 | src/ui/task_dialog.cpp、src/ui/task_dialog.h 复用快捷按钮，依据勾选、暂存关系、材料、作业面和实绩更新数量与入口。资源库新增不会自动绑定。 |
| 帮助 | 旧说明仍提到已替换的独立班组复选框。 | src/ui/pfl_layout.cpp、docs/LANGUAGE_SPEC.md、docs/SITE_SCHEDULING.md 更新快速入门、班组策略、筛选和预测说明。 |

### 自动回归

以下名称分别对应 tests/cli_tests.cpp、tests/text_tests.cpp 和 tests/pfl_ui_tests.cpp 中的 Qt 测试。P0 的引擎和日历测试也随完整套件重跑。

| 场景 | 已执行的验证 |
| --- | --- |
| A01–A06、A09 | CliTests::progressive、TextTests::progressiveEdits、PflUiTests::progressiveCreation、EngineTests::progressiveCrewPolicies、CalendarTests::progressiveCalendar 通过。 |
| A07 | CliTests::progressiveRoundtrip 对改名、日期及备注修改后重开的文件和规范化副本各运行一次 solve。两次均返回 10，待排 T1、T4、T6。普通保存路径保留旧施工和物流的字段省略。 |
| A08 | progressiveCreation 先验证倒序后首行从 T1 变为 T3，再核对文件字节。progressiveEdits、p01InlineResourceCreation 覆盖无关班组增删及撤销重做。progressiveSnapshot、progressiveRoundtrip 验证求解未回写工程。 |
| A10 | progressiveSnapshot 验证周一 12:00 的预测在无变化应用及失败提交后仍有效。修改后原窗口显示已过期，清除旧时间，保存重开后 CLI 重算为 17:00。p01InlineResourceCreation 验证资源独立提交、取消及撤销。 |
| A11 | progressivePolicies、progressiveConversion、progressiveQuantity 的三个策略用例、progressiveRoundtrip 覆盖类型转换、工程量切回与取消、应用后继续编辑、重开和旧 false/true 组合。 |
| A12 | progressiveParallel 的共同前置与共同后继两组用例覆盖跨筛选、清空、换端点、取消、预览、两条边落盘和单次撤销。真实 CLI 得到 T3 周一 13:00–15:00。 |
| A13–A14 | progressiveDerivedLinks 以 PROCESS_LINKS 生成 T1 → T2，反向串联整批回滚，核对 ID、字节、修订、脏状态和撤销深度。解除 T1 → T3 时保留派生边、省略来源的 T2 → T3 和外部边，显示间接路径，撤销恢复原文。 |
| A15 | progressiveChild、progressiveSplit、progressiveShortcuts、p11PendingRelatedCrud、p11ActivityTypeCapabilities 和 progressiveConversion 覆盖子任务两个 false、混合策略改工种、拆分同步与不兼容回滚、折叠及跨页定位、摘要增删和筛选。 |

### 本地执行记录

macOS arm64，Qt 6.12.0，GUI 使用 offscreen。修复前运行 `QT_QPA_PLATFORM=offscreen build/macos/pfl_ui_tests progressiveSnapshot progressiveParallel progressivePolicies` 得到 4 个失败用例。最终依次执行 `cmake --preset macos`、`cmake --build --preset macos`、`ctest --preset macos --output-on-failure`、`git diff --check`。

完整 CTest 10/10 通过，0 失败，包含 process_boundary。Qt 输出汇总为 329 通过、0 失败、9 跳过，含初始化和清理。9 项均为 scheduler_parity_tests 中依赖已停用关系类型的旧对照用例，按仓库现有 FS 范围跳过。A01–A15 无跳过。

对下表每份输入分别执行 `build/macos/planforge-cli validate FILE --json` 和 `build/macos/planforge-cli solve FILE --json`，核对运行前后文件字节未变。

| 输入 | validate | solve | 待排 | 完整完工 |
| --- | --- | --- | --- | --- |
| tests/fixtures/legacy-work.pfl | 0 | 10 | T1，NO_SKILLED_CREW，缺少杂工班组 | null |
| examples/progressive-00.pfl | 0 | 0 | 0 项 | 2026-12-07T12:00 |
| examples/progressive-01.pfl | 0 | 0 | 0 项 | 2026-12-08T10:00 |

以上为本机证据。未在 Linux 或 Windows 构建，未核实远程 CI 结果。无头测试覆盖操作与数据，原生窗口在不同显示缩放下的布局仍需人工查看。
