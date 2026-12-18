# 渐进排程 P1.1 执行报告

2026-12-18，main，起点 b164e75035acc4d1dded57acf650b34c571277ca。未发现适用的 AGENTS.md。开始时已有 38 个跟踪文件变动和 9 个未跟踪文件，包含示例与测试夹具扩展名迁移、文档和界面修改。本次按差异单独暂存，在暂存树导出的干净目录中独立构建和测试。沿用 PFL v1，未增加工程字段、求解器或结果格式。

## 复现与修复

| 项目 | 修复前实测或检查 | 修改和回归 |
| --- | --- | --- |
| 01 | 同一细化工程的文档事务中，属性路径报“该执行任务必须保留一个作业面”，批量路径可删除 T2 S2，甚至在 workface_flow 存在时也放行。 | include/planforge/text/project_document.h、src/text/project_document.cpp 在完整候选解析后统一检查流水和历史占用。普通解绑只清除目标行，保留空行及其他原文。document_refactor.cpp 区分整体重编号。bindingParity、mixedHistoryRemoval、inferredLastBinding 覆盖两入口、保护引用、重编号和推导池。 |
| 02 | 同名普通子项随汇总改名。 | src/ui/pfl_window.cpp、task_dialog.h/.cpp 和文档层复用末级任务清单。工期均分、同步班组方式、传播设备增删由用户勾选并预览。summaryRename、ordinarySummaryRename 验证 120 和 360 分钟不变。renamedFaceSupplement 验证改名后按编号补建且重复执行不新增。 |
| 03 | fixed → estimate → fixed 在表单预估 3000 分钟后退回 480。 | TaskDialog 采用当前有效值，保留恢复手填值的入口。estimateAdoption 和 convertEstimate 覆盖两种起点、无效产量、取消、单班组确认、设备与共享需求、重开和撤销。 |
| 04 | 静态检查确认原设置和日历入口均调用 form.reject()。 | src/ui/pfl_relations.cpp 以独立候选提交设置，重载容量和例外后保留选择。bindingReturn、bindingConflict 验证日历取消、容量保存、分步撤销、原参数保护、重复操作及磁盘冲突。 |
| 05 | 补上同一文档连续变更及真实 CLI 测试。 | tests/cli_tests.cpp、text_tests.cpp、pfl_ui_tests.cpp。B08a/b 验证并行汇总 12:00、检查 13:00–14:00，串行汇总 17:00、检查次日 08:00–09:00。B08c 验证外部入边、日历和间隔。B09 覆盖实绩、基线、材料、释放、模板及派生边，拒绝后保留历史。B10a/b 逐步核对 E1、S2、C3、手工 FS、旧结果失效、撤销重做及重读。B10c 验证四种占用的保留与替换。B10d 核对混合选择整体拒绝和旧结果仍有效。 |
| 06 | 原入口仅支持逗号分隔文本。 | pfl_relations.cpp、pfl_layout.cpp、docs/SITE_SCHEDULING.md 增加细化表格、单位换算、资源勾选、增删排序、批量追加与帮助。sharedEquipmentAndRefinement 验证带逗号名称、小时和工日、排序、粘贴及 CLI 预览。 |

## 本地验证

- macOS arm64、Qt 6.12.0。运行 `cmake --preset macos` 和 `cmake --build --preset macos` 成功。
- 先运行 text_tests、cli_tests 和 offscreen 的 pfl_ui_tests 定向用例。最终运行 `QT_QPA_PLATFORM=offscreen ctest --preset macos --output-on-failure -j4`，暂存快照 10/10 套件通过，0 失败，含 process_boundary 和 P0 至 P1 回归。Qt Test 中 9 条旧关系参考用例按既有规则跳过，原因是当前只支持 FS。B06 保留 3000 分钟、2026-12-15 周二 10:00。
- 以 build/macos/planforge-cli 对 progressive-03、04、05、海润装修及 construction 运行 validate、solve、format --output、再次 validate 和 solve、compare。5/5 可行。逐个比较格式化前后任务 JSON 均一致，新增、移除、任务变化、假设变化、事实变化数组均为空。
- `git diff --check` 和 `git diff --cached --check` 通过。未运行远程 CI、Linux、Windows 或人工视觉验收。本轮验证覆盖本机无头交互，未穷举大规模表格粘贴。包含逗号的名称请使用表格或制表符粘贴。
