# 普通施工任务渐进排程 P0 验收

2026-12-18，macOS arm64，Qt 6.12.0。起点为 main 的 fde70262909bd99681fc8a62e5aa5af4c99c811e。根目录 README.md 已有未提交改动，未纳入本次提交。

## 交付范围

| 条目 | 文件及行为 |
| --- | --- |
| P0-01 | tests/fixtures/legacy-work.pfl 复现旧文件。保留 examples/minimal.pf 的连续养护和原解析、模板生成、求解规则。 |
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
