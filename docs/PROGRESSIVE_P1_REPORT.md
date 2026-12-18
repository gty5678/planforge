# 渐进排程 P1 执行报告

2026-12-18，macOS arm64，Qt 6.12.0。起点 main 的 962d6c1b8ba961fba0b690bd37a2c9506b0ca06c，已包含 P0 和 P0.1。根目录 README.md 原有 23 行新增内容保持未提交。仓库中未发现适用的 AGENTS.md。

## 交付及验证

| 条目 | 实现文件与复用范围 | 测试证据 |
| --- | --- | --- |
| P1-01 | src/resource_allocation.cpp、serial_solver.cpp 按资源 ID 识别固定缺口，检查基础和日期容量最大值。沿用 model_validation.cpp、schedule_validation.cpp 的独立校验及诊断发布限制。 | CliTests::progressiveResources 覆盖 B01–B03，含容量 1→2→1、解绑、零容量、日期覆盖、缺引用返回 4 和确定缺口返回 11。 |
| P1-02 | src/ui/pfl_layout.cpp、pfl_relations.cpp、pfl_form_p.h、task_dialog.* 提供批量绑定、解除和冲突预览。复用资源管理、例外、删除引用检查。 | PflUiTests::sharedEquipmentAndRefinement 验证新设备与需求一次撤销。CliTests::independentBindings 验证 B10 各组合的占用、班组及 FS 后继。 |
| P1-03 | src/ui/pfl_forms.cpp、pfl_window.cpp、task_dialog.* 支持沿用工种、匹配说明、技能编辑与分配查询。沿用原排程偏好和班组限制。 | EngineTests::progressiveCrewPolicies、installationCrews 验证 B04、停用、错开和双班组并行。 |
| P1-04 | include/planforge/model.h、src/model.cpp、src/text/{common.h,conversion.cpp,writer.cpp,language_schema.cpp,completion.cpp,project_document.cpp}、src/ui/{task_dialog.cpp,pfl_display.cpp,pfl_results.cpp,pfl_window.cpp}。compare 复用规范化计划记录。 | CoreTests::independentEstimate、estimateCalendar、CliTests::progressiveResources、PflUiTests::estimateEntry 覆盖 B05、B06，原语言和引擎回归覆盖 B07。 |
| P1-05 | include/planforge/text/project_document.h、src/text/project_document.cpp 和 src/ui/pfl_relations.cpp 复用拆分及事务，独立 CLI 预览。 | TextTests::ordinaryRefinement、refineBindings 及 GUI 事务覆盖 B08、B09。并行和按序分别到 12:00、17:00，检验外部关系、资源归属、取消、撤销重做、保存重读和实绩拒绝。 |
| P1-06 | src/text/report.cpp、src/ui/pfl_window.cpp、pfl_language_help.cpp、CMakeLists.txt、examples/README.md、docs/{LANGUAGE_SPEC,SITE_SCHEDULING,RESULT_SCHEMA,AI_WORKFLOW}.md。 | 六个测试源文件均已扩充。完整 CTest 包含 P0、模板及 process_boundary 回归。 |

PFL v1 仅增加 mode 枚举值 estimate，适用于施工和物流。旧解析器会拒绝未知枚举。沿用 quantity、unit、productivity、efficiency，duration 为总工时派生快照。旧任务的缺省班组语义保持不变。分析 JSON 新增 summary.defined_resource_ids、任务的 bound_resource_ids、shared_crew_required 和 duration_mode。结果快照版本不变。

## 命令和结果

- `cmake --preset macos`、`cmake --build --preset macos` 成功。
- `QT_QPA_PLATFORM=offscreen ctest --preset macos --output-on-failure -j4` 最终 10/10 通过，0 失败，28.61 秒。最初沙箱运行中三个外部文件变更测试未收到通知，沙箱外重跑通过。首次 B06 断言因验收日期与公式冲突失败，已按下文校正。
- `build/macos/planforge-cli schema --json` 包含 estimate。对 examples/progressive-03.pfl、progressive-04.pfl、progressive-05.pfl 逐一运行 validate、solve、explain --task T1、format --output，再对输出 validate、solve，并 compare 原件与输出。3/3 成功，任务 JSON 一致，任务和假设差异均为空。三个项目分别于 12 月 7 日 17:00、11 日 17:00、8 日 09:00 完成。
- `git diff --check` 通过。未在 Linux 或 Windows 上运行。

## 验收差异与边界

B06 原定“次周一 10:00”与指定的 3000 分钟不相容。200 ÷ (5 × 0.8) = 50 小时。默认周一至周五每天 8 小时，首周完成 40 小时，次周一 10:00 只累计 42 小时。实测次周二 2026-12-15 10:00 完成。保留公式及默认日历，未按原日期判通过。

普通细化首版限无保护引用的固定工期施工末级任务。子项按行输入，英文逗号为分隔符。估算转固定工期会移除产量假设，有实绩时拒绝转换。资源设置和资源日历单独提交。自动测试采用无头平台，未做交互式视觉验收。
