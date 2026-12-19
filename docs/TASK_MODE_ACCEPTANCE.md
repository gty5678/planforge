# 任务级施工方式验收报告

2026-12-19 · Windows x64 · MSVC 19.44 · Qt 6.12.0 · Release

## 二次收尾验收（P1-01 / P1-02）

本轮在 `main@98b8b202b7c68f196b8e1af5bb1f90b252c820ff` 上实施，代码与回归测试提交为 `2dcc0e52b7917018bdc326db039eeb82126408c5`。仅在 macOS arm64（Qt 6.12.0 Release，offscreen）本机验证；Windows 与 Linux 本轮未运行，标为「未验证」。未推送、未触发远端 CI。工作区中 `README.md`、`examples/README.md` 与 `examples/levels/` 为并行产生的无关改动，未纳入本次提交。

| 项目 | 验证命令与结果 |
|---|---|
| P1-01 / A12 | `methodConversionShortDuration` 在真实任务窗口确认转换并保存 1、2、4 分钟：取消转换及转换后取消表单均保持文档、磁盘字节、修订与撤销深度不变；确认后单次提交，关闭重开保留对应分钟数，`EXECUTION_MODES`/`MODE_REQUIREMENTS`/`MODE_SELECTION` 已移除，E3/E4 各物化一次，撤销与重做逐字节一致。真实 CLI 对同一文件转换前后 `forecast.remaining_minutes` 为 1/2/4，且 `occupancy` 完全一致。转换后手动改为 3 分钟仍按普通表单 5 分钟下限拒绝；新建普通任务 0 与 1 分钟均被 5 分钟下限拒绝。 |
| P1-02 / A11 | `methodQuantityImpact` 在自定义仅「班组」、关闭「施工方式」配置下保存 80→160 m²：预览列出 XM1/XM2、工程量 80→160、有效工时估算 480→960 与 240→480，并注明不含设备、冲突与日历等待且不等同排程完工时间。显式产率覆盖与继承产率两种输入均通过。真实 CLI 锁定 XM1/XM2 的 `effective_minutes` 转换前为 480/240、保存后为 960/480。取消后文档、磁盘字节、修订与撤销深度不变且草稿可继续编辑；确认保存重开保留方式 ID、参数、资源与自定义档位，撤销逐字节还原。仅改单位 m²→m³ 时只展示 `单位 m2 → m3`，不换算输入工程量 80；仅改名不弹新增提示。 |
| 定向回归 | `pfl_ui_tests` 定向运行 `methodOldCli`、`methodCli`、`methodInheritance`、`methodMaterialization`、`methodTransaction`、`methodDepth`、`methodConversionShortDuration`、`methodQuantityImpact`、`editingDepthCustomModulesAndColumnIsolation` 全部通过。Qt 6.12/macOS 的 `QMessageBox::windowTitle()` 恒为空，因此 `methodInheritance` 仅在 macOS 接受空标题，其余平台保留原标题断言。 |
| 全量 CTest | `ninja -C build/gui-p21 -j 8` 后执行 `ctest --test-dir build/gui-p21 --output-on-failure --no-tests=error -j 3`：10/10 通过，其中 `pfl_ui_tests` 58.50 秒。`git diff --check` 通过。 |

## 合并后增量验收

本轮在合并提交 `021aa6c` 上修复 F01–F05。任务书基准为 `e27ec009`，合并的两个父提交依次为 `1821ca9` 与 `3ed401c`。下方原报告只记录早期实现。合并版的 A9、A11、A12 原来覆盖不全，以下补测以代码提交 `6c0fed99bc1066a7d875c6440bf01fc4100d3f88` 为准。

| 项目 | Windows 本机验证 |
|---|---|
| F01 / A12 | `methodMaterialization` 在仅开启施工方式时保留 B 班组，在 L3 保留效率 0.00005。保存重开后 E3、E4 各一次。取消时原文字节、修订、撤销深度不变，确认只增加一次，撤销和重做逐字节一致。负对照为 A 班组及 6 分钟。CLI 分别求得 12 和 6 分钟。 |
| F02 / A11 | `methodInheritance` 在实际窗口从 L3 切到 L2，取消后保留草稿，临时展开后表格获得焦点。仅 XM1 提示 360 → 120 分钟，确认后仍为 L2。保存重开一致，撤销还原原文。只改名及全部显式覆盖均无提示。CLI 对照为 XM2 12:00 和 XM1 10:00。 |
| F03 | `stepCalendarDraft` 核对取消重进、重开和实例化。work 切 wait 再切回、旧 wait 改名均保留 working，周五 15:00 起算 180 分钟后于周一 09:00 完工。显式转 wait 为 elapsed，周五 18:00 完工。新建 wait 由原披露测试覆盖。 |
| F04 / A9 | `actualMethodLocation` 覆盖工作及占用明细。两份缺字段输入经 CLI validate 均退出 4，指向 ACTUALS 第 33 行第 1 列。锁定冲突指到字段，非法明细指到第 36 行。合法 XM1 保留剩余 10 分钟。 |
| F05 | Qt offscreen 先定向运行上述测试和原有事务、档位、真实 CLI、completionPreview、表单披露用例。随后同一提交跑两轮 CTest，每轮无界面 7/7、Qt 10/10。QtTest 单函数限时 40 秒。 |

[历史合并版 Windows 作业](https://github.com/gty5678/planforge/actions/runs/50495957430/job/155808674387) 的 Test、Repeat Windows suite 及自动高 DPI 回归均已成功。该记录只对应 `021aa6c`。本次未另行触发远程验收，未人工验证高 DPI 和输入法，未在本机验证 Linux 与 macOS。

## 原实施记录

工作分支 `fix/audit-scheduling-572540a`。起始 HEAD 为 `1d3349ea912eaba1a606b3bb179d64d997e60d85`，初始工作区干净。它与任务书核对版本 `e27ec009717dc38435cc2a4a396657ad30af4eda` 从 `572540a` 分叉。本分支原先没有编辑深度模块，故从本机 origin 的该核对版本移植六档界面、表单披露和对应回归测试，合并保留当前分支已有修复。未切换分支、未推送。

- `91cb85b` 包含模型、PFL、求解与校验、结果协议、示例和非界面测试。
- `6472fc26fb7e7edf8c50379738ca5b4421eff71c` 为验收时的代码 HEAD，包含界面及测试。后续仅提交文档。
- 工作记录与验收数据以本报告为准。另两份界面报告中的原有测试记录来自核对版本。

## 实测结果

[原始样例](../examples/07-task-modes.pfl)采用 PFL v1。旧 CLI 在第 21 行 EXECUTION_MODES 返回 PFL100。M 是材料，XM 是施工方式。锁定实验仅把选择行替换为 `T1 policy=locked method=XM1`。以下时刻均为工程民用时间。

| 策略 | T1 | T2 | 完工 | 组合 | 候选 / 校验 | 状态与终止 |
|---|---|---|---|---:|---:|---|
| auto | XM2，E2 6 h，12 月 7 日 08:00–15:00 | E1 8 h，12 月 7 日 08:00–17:00 | 2026-12-07 17:00 | 2 | 6 / 6 | feasible，completed |
| locked XM1 | XM1，E1 2 h，12 月 7 日 08:00–10:00 | E1 8 h，12 月 7 日 10:00 至 8 日 10:00 | 2026-12-08 10:00 | 1 | 3 / 3 | feasible，completed |

自动方案的 E2 占用为 08:00–12:00、13:00–15:00，E1 为 08:00–12:00、13:00–17:00。锁定方案的 E1 由 T1 占 08:00–10:00，T2 占 10:00–12:00、13:00–17:00 和次日 08:00–10:00，合计 10 个有效小时，E2 无占用。自动方案中 XM1 的三次完整候选最早也要次日 10:00 完工。没有将自然时间差解释为工作时长。

## 自动验收矩阵

| 编号 | 结果 | 核验内容 |
|---|---|---|
| A1 | 通过 | TextTests 与 CliTests 的 executionModes 核对 XM2、开完工时刻和占用 |
| A2 | 通过 | 锁定 XM1，吊机 10 h，车辆无占用，次工作日 10:00 完工 |
| A3 | 通过 | methodSearch 检查偏好不能压过项目目标，同分采用偏好，锁定不可用不替换 |
| A4 | 通过 | 容量不足时切换。全超限为 task_capacity_gap，1 候选为 partial、candidate_limit |
| A5 | 通过 | 错误 ID 配占用、缺专属占用、额外选择均不能发布 |
| A6 | 通过 | methodProduction 检查 80 m² 在两个工种下为 480 / 240 分钟，快班组晚到时使用慢班组 |
| A7 | 通过 | 实际慢方式完成 30 后剩 300 分钟，手填 120 优先，暂停复工固定，完工无预测 |
| A8 | 通过 | methodSharedSite 覆盖 4 个组合、共同作业面、起始阶段和释放事件，各任务只预留 1 t。另跑 CLI 的控制链为 T2、T3，12 月 8 日 09:00 完工 |
| A9 | 原覆盖部分通过 | 重号、空集合选择、重复设备、非法字段、缺实际方式均拒绝，CLI 退出码均为 4。缺字段定位到所属记录行首 |
| A10 | 通过 | 原样例全量业务 JSON 对比、规范往返、未选方式改动、归档重载、旧 CLI 未知节、methodOldCli 能力拒绝 |
| A11 | 原覆盖部分通过 | methodDepth 断言 L0–L5，L2 只读摘要及临时展开、L3 双行草稿、单开模块、L5 实际 XM2 不可改。methodCli 通过真实子进程求解 |
| A12 | 原覆盖部分通过 | methodTransaction 将原吊机移至 XM1，XM2 绑定车辆，转普通任务后保留 120 分钟与生产时段吊机，撤销重做还原字节，禁止损坏实绩 |
| A13 | 通过 | methodBudget 使用 20×3，32 和 1 候选上限均按限停止，重复求解选择一致，验证预取消与超时 |
| A14 | 通过 | methodPreferenceScope 检查待排集合、稳定和连续目标及基准优先级。CLI 对比检查方法差异，归档校验拒绝过期摘要。未对所有目标与全部界面状态做排列组合测试 |

## 基线与性能

初始生成 03、05 的 JSON 并在最终构建复测。忽略 search.elapsed_ms 后，完整报告逐字段相等，包括状态、日期、班组、占用、库存、待排集合、候选与控制链。两者均为 feasible、3 候选，03 于 12 月 8 日 11:00 完工，05 于 12 月 21 日 10:00 完工。

每组先预热 1 次再执行 11 次，取中位数。旧程序为初始 build/win，新程序为 build/mode-core。墙钟包含 Windows 进程启动和输出，不能据此推断大工程性能。

| 输入 | 原 CLI 墙钟 ms | 新 CLI 墙钟 ms | 新引擎 elapsed_ms |
|---|---:|---:|---:|
| 03 | 16.26 | 16.44 | 0 |
| 05 | 18.84 | 18.90 | 1 |
| 07 自动 | 不支持 | 16.20 | 0 |
| 07 锁定 | 不支持 | 16.46 | 0 |

## 环境和复现

原 build/win 发现 10 个目标，沙箱内 8 通过。text_tests 和 pfl_ui_tests 失败，文本项中 29 处临时工程写入失败。最终验证在获准的沙箱外执行，使用工作区 build 作为 TEMP 和 TMP。初次调试配置探测遇到 MSVC C1902，改用 Release 探测。早期 GUI 目录的旧测试在取消确认后反复进入对话框，超时后可执行文件被占用。合入同版本的界面回归用例后改用 mode-qt 重新配置。A1、A2、A5 先写成测试，最初执行在 A1 处失败，接入引擎后完整通过。

在 VS 2022 x64 Native Tools 终端、Qt bin 与 Ninja 可用时，仓库根目录执行以下等价命令。

```powershell
$env:QT_QPA_PLATFORM='offscreen'
$env:PATH='C:\Qt\6.12.0\msvc2022_64\bin;'+$env:PATH
$env:TEMP=$env:TMP=(Resolve-Path build).Path
cmake -S . -B build/mode-core -G Ninja -DCMAKE_TRY_COMPILE_CONFIGURATION=Release -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64 -DPLANFORGE_BUILD_GUI=OFF -DBUILD_TESTING=ON
cmake --build build/mode-core -j 8
ctest --test-dir build/mode-core --output-on-failure --no-tests=error -j 3
build/mode-core/planforge-cli.exe solve examples/07-task-modes.pfl --json
cmake -S . -B build/mode-qt -G Ninja -DCMAKE_TRY_COMPILE_CONFIGURATION=Release -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64 -DPLANFORGE_BUILD_GUI=ON -DBUILD_TESTING=ON -DPLANFORGE_DEPLOY_BUILD_RUNTIME=OFF
cmake --build build/mode-qt -j 8
ctest --test-dir build/mode-qt --output-on-failure --no-tests=error -j 3
git diff --check
git diff 1d3349e HEAD --check
```

最终核心 7/7，3.73 秒。GUI 10/10，67.30 秒。两个差异检查均通过。GUI 测试采用自动断言，未制作截图。未打包分发，未做 Windows 以外的构建和真实显示器检查。

## 边界

- 组合搜索有预算限制。不同待排集合沿用原比较规则，不保证全局最优。候选证据设上限，截断后显示未记录。
- 表格采用行内编辑，选择行后单独编辑设备。已有实绩时整个方式表只读。基准引用存在时先处理基准。受限操作会拒绝或要求用户显式转换，不自动迁移至新任务。
- 无历史快照的外部文本只能检查当前一致性。首版不包含按方式切换工期算法、材料、空间状态、动态班组、成本优化或情景模拟。

## 最终样例

```ini
[FORMAT]
version=1

[PROJECT]
name="共用吊机的运输与安装"
start=2026-12-07T08:00
objective=earliest
resource_leveling=delay

[RESOURCES]
E1 type=equipment name="吊机" capacity=1
E2 type=equipment name="运输车" capacity=1

[TASKS]
T1 name="运输" mode=fixed duration=6h crew_required=false
T2 name="安装" mode=fixed duration=8h crew_required=false

[REQUIREMENTS]
T2 E1 demand=1 occupancy=productive

[EXECUTION_MODES]
XM1 task=T1 name="吊机运输" duration=2h
XM2 task=T1 name="车辆运输" duration=6h

[MODE_REQUIREMENTS]
XM1 E1 demand=1 occupancy=productive
XM2 E2 demand=1 occupancy=productive

[MODE_SELECTION]
T1 policy=auto
```

## 修改文件

- `CMakeLists.txt`
- `docs/EDITING_DEPTH_REPORT.md`
- `docs/ENGINE.md`
- `docs/ENGINE_PROCESS_PROTOCOL.md`
- `docs/FORM_DISCLOSURE_REPORT.md`
- `docs/LANGUAGE_SPEC.md`
- `docs/RESULT_SCHEMA.md`
- `docs/SITE_SCHEDULING.md`
- `docs/TASK_MODE_ACCEPTANCE.md`
- `examples/07-task-modes.pfl`
- `examples/README.md`
- `include/planforge/model.h`
- `src/model_validation.cpp`
- `src/objective.cpp`
- `src/result_codec.cpp`
- `src/schedule_validation.cpp`
- `src/scheduler.cpp`
- `src/text/compare.cpp`
- `src/text/completion.cpp`
- `src/text/conversion.cpp`
- `src/text/document_baseline.cpp`
- `src/text/language_schema.cpp`
- `src/text/parser.cpp`
- `src/text/project_document.cpp`
- `src/text/protocol.cpp`
- `src/text/report.cpp`
- `src/text/result.cpp`
- `src/text/writer.cpp`
- `src/ui/editing_depth.cpp`
- `src/ui/editing_depth.h`
- `src/ui/editing_depth_slider.cpp`
- `src/ui/editing_depth_slider.h`
- `src/ui/navigation_target.h`
- `src/ui/pfl_actions.cpp`
- `src/ui/pfl_calendar.cpp`
- `src/ui/pfl_display.cpp`
- `src/ui/pfl_display.h`
- `src/ui/pfl_editing_depth.cpp`
- `src/ui/pfl_form_p.h`
- `src/ui/pfl_forms.cpp`
- `src/ui/pfl_forms.h`
- `src/ui/pfl_layout.cpp`
- `src/ui/pfl_managers.cpp`
- `src/ui/pfl_navigation.cpp`
- `src/ui/pfl_relations.cpp`
- `src/ui/pfl_results.cpp`
- `src/ui/pfl_solver_process.cpp`
- `src/ui/pfl_solver_process.h`
- `src/ui/pfl_window.cpp`
- `src/ui/pfl_window_p.h`
- `src/ui/pfl_workspaces.cpp`
- `src/ui/task_dialog.cpp`
- `src/ui/task_dialog.h`
- `src/ui/task_methods.cpp`
- `tests/cli_tests.cpp`
- `tests/engine_tests.cpp`
- `tests/fake_cli.cpp`
- `tests/pfl_ui_tests.cpp`
- `tests/text_tests.cpp`
