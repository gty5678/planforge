# 用文件比较施工方案

## 只知道名称和工期时

从 [三项并行施工](../examples/progressive-00.pfl) 开始。新建普通固定工期任务时显式写出两个班组字段。修改旧任务时保留原值和省略状态，避免改变共享班组约束。

```ini
[FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[TASKS]
T1 name="一层安装" duration=4h crew_required=false independent_crew=false
T2 name="二层安装" duration=4h crew_required=false independent_crew=false
T3 name="联合检查" duration=2h crew_required=false independent_crew=false
```

```sh
planforge-cli validate examples/progressive-00.pfl --json
planforge-cli solve examples/progressive-00.pfl --json
planforge-cli solve examples/progressive-01.pfl --json
```

核对 pending_task_ids 为空，两次 summary.forecast_finish 应分别为 2026-12-07T12:00 和 2026-12-08T10:00。仅在用户明确先后关系时添加 FS。若 T1、T2 共同完成后检查，从并行示例添加 T1 → T3 和 T2 → T3。共享班组缺失时报告任务 ID 和工种，保留原约束。

## 比较工程副本

使用 planforge-cli --capabilities --json 检查构建。solve 和 present 请使用新的输出路径。分析已有结果可调用 present 跳过求解，见[命令示例与退出码](ENGINE_PROCESS_PROTOCOL.md)。

GUI 和 CLI 可打开同一份 PFL。外部工具先在副本执行 validate、solve、compare，检查实绩和基准变化，经用户确认后替换工程。窗口同时监视文件和父目录，磁盘文本无效时保留最后有效版本。出现本地冲突可另存为新文件。使用原生保存可保留原注释位置。

从仓库根目录运行。Windows 开发者命令行使用以下命令。Linux 用 linux，macOS 用 macos 替换 preset，使用构建目录下的 planforge-cli。安装后 Windows 和 Linux 在 bin，macOS 在 planforge.app/Contents/MacOS。

```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
ctest --preset msvc-release
$cli = ".\build\msvc-release\planforge-cli.exe"
& $cli --help
& $cli validate examples/construction.pfl --json
& $cli solve examples/construction.pfl --output build/baseline.json
& $cli format examples/construction.pfl --output build/baseline.pfl
Copy-Item build/baseline.pfl build/alternative.pfl
```

保留原始文件。在副本中仅将 EV107 的预计到货时间从 2026-12-16T08:00 改为 2026-12-23T08:00。以下 PowerShell 7 脚本可复现。不要改动已发生事件、实绩、空间确认、实收实耗或盘点。

```powershell
$text = Get-Content build/alternative.pfl -Raw -Encoding utf8
$text.Replace('status=planned time=2026-12-16T08:00','status=planned time=2026-12-23T08:00') |
    Set-Content build/alternative.pfl -Encoding utf8NoBOM -NoNewline
& $cli validate build/alternative.pfl --json
& $cli solve build/alternative.pfl --output build/alternative.json
& $cli compare build/baseline.pfl build/alternative.pfl --json
& $cli explain build/alternative.pfl --task T103 --json
```

每一步先看退出码。输入错误按 diagnostics 的文件、行、列和 code 修正。求解非零时保留 JSON。先看两侧 status、pending_task_ids、impossible、violations 和 historical_conflicts，再看 fact_changes 与 comparison_limits。核对预留、工作时段、占用和预计到货后由人确认采用。earliest 为启发式比较。模型可行不代表现场就绪。不要把文件求解结果写成实际事实。

## 与桌面端共用工程

桌面端和 CLI 直接读写同一份 UTF-8 PFL 文件。用 `--output` 写入独立文件，避免覆盖工程。

## 读取 P1 解释

先读取 status、termination_reason 和 search.selected_candidate。对于已排任务，沿 driving_constraints[].blocking_tasks 及 event_id 回溯。例如 `planforge-cli explain tests/fixtures/engine/release.pfl --task T4 --json` 返回占用者 T1 和释放事件 EV3。需要区分早已满足的限制时看 constraints。对于未排任务，先查 pending_roots 和 conflicts，再按 downstream 确认影响范围。不要把 search.attempt_conflicts 混入当前预测。

比较两份方案时先检查 comparison_limits 和 objective_limits。工期相同也可能存在不同的班组变更、基准偏差、空闲时间和转场代价。location_proxy 为真时说明代理口径。finish_cost_ms 只比较一次搜索里观察到的完整方案。耗时不用于重现性断言。

## 在外部编辑器协作

合作式外部工具应遵守与桌面端相同的文件协议：写入前获取 `<工程>.lock`（QLockFile），基于已读取的版本生成新文本，写到同目录临时文件后原子替换目标，避免原地截断或部分写入。桌面端保存保持协作锁、同目录临时文件与 `QSaveFile` 原子替换，不回退到直接写。暂存完成后、提交前会重新核对目标路径的字节和可用文件身份（POSIX 为设备号/inode，Windows 为卷序列号/文件索引；平台或文件系统不提供身份时退化为仅比对字节），路径被外部删除、重建、替换、不可读或内容变化都会中止保存并保留窗口内本地修改。已捕获的旧文件句柄只作为原位写入的额外检测，不证明路径身份。若提交期间捕获到原位写入的外部版本，程序不会覆盖工程路径去恢复旧内容，而是在同目录生成唯一命名、排他创建的独立副本 `<工程名>.external-<UTC时间>-<随机标识>.pfl`，返回明确冲突并保持本地文档未保存、脏状态不变；恢复副本写入失败或超出 16 MiB 上限时明确报错且不宣称保存成功。恢复副本可用只读方式打开，或将其另存/与本地窗口内容比较；窗口中的本地修改需另存为新文件。该机制仍不能消除不遵守锁协议且使用原子替换的外部编辑器在“最后核对”和“提交”之间的 TOCTOU 竞争窗口，Windows 在原子替换期间不保留旧 inode 句柄，该窗口下的原位写入检测有限；仍需通过文件监视、重新加载和比较合并确认。

1. 在副本上运行 `planforge-cli schema --json` 查询字段和引用。它不读取用户工程。修改后依次执行 validate、solve、compare，检查业务状态、待排原因与 comparison_limits。
2. 将确认过的副本替换到工作路径。若原生窗口有草稿或未保存修改，选择“比较与合并”。未收到文件通知时用“文件 → 检查外部修改”。外部异常时先导出草稿或另存工程，再修复磁盘文件。
3. 核对基线到两端的差异。应用只更新有效工程及磁盘基线，保存仍需显式操作。外部再次改动时重新比较。归档不会随改名更新。
4. “排程 → 方案比较”用当前有效版本和选择的另一份文件各自的配置运行同包 CLI。对照 SHA-256、搜索预算、策略、目标适用性及资源使用量。v1 同号不能证明身份相同。

[VS Code 扩展与安装](../tools/vscode-pfl/README.md)仅提供本地着色。外部 AI 工具由用户自行选择与运行。

### 使用 P2.1 条件与方案比较

先查 [Schema v1 条件字段](LANGUAGE_SPEC.md#schema-v1-条件字段)，用 byStatus、exactlyOne、activeWhen 和 requiresByValue 选择适用字段。不要把默认表达式当成布尔字面量。生成后必须执行 `planforge-cli validate FILE --json`，并检查退出码和 diagnostics。通过校验后仍可能部分可排。

桌面比较使用两份私有输入快照，外部文件变更后应重新比较。差值方向为外部减当前。只引用 CLI 返回的差值，保留 null 和限制原因。现场事实、数据日期或任务范围有变化时，不能将完工差直接解释为优化收益。大文件比较可取消，取消不会应用另一方案或改写历史。

## 渐进排程 P1

先核对 schema 的 TASKS.mode 枚举。用户只给出工程量和综合效率时还需确认单位与产量。独立估算使用 estimate，按每工日 8 小时换算成小时产量，普通新任务写明两个班组开关为 false。保留原有共享需求。改成 quantity 前确认单班组产量和工种。不要根据班组数量缩短工期。

只对指定任务增加 REQUIREMENTS。先检查已有需求、资源编号、占用和历史引用。新增设备默认 capacity=1，需求 demand=1 occupancy=productive。不要把班组写成固定需求，也不要把资源顺延写成依赖。拆分先列出字段去向和资源归属，无法迁移的实绩、材料或派生关系应保留原文。用 validate、solve、explain 和 compare 检查变化，区分汇总跨度与子项工时合计。

## 从两项独立任务到现场快照

在仓库根目录运行，先把构建目录加入 PATH。AI 可以提出缺少的验收步骤、可能的 FS 和待核实的效率。现场负责人确认前，请把这些内容留在建议清单，不能填入实绩、实收、实耗或空间确认。

1. 查询 schema，复制 examples/progressive-00.pfl，在副本中只增加一条 T1 → T2 的 FS。校验后求解，查看 T2 的绑定证据，再比较两份文件。以下以已保存的副本 trial.pfl 为例。

~~~sh
planforge-cli schema --json
planforge-cli validate trial.pfl --json
planforge-cli solve trial.pfl --json
planforge-cli explain trial.pfl --task T2 --json
planforge-cli compare examples/progressive-00.pfl trial.pfl --json
~~~

2. 对现场快照重复上述步骤。下面两份文件已准备好，两项任务均已确认未开工，数据日期相同，副本仅把 E1 容量从 1 改成 2。

~~~sh
planforge-cli schema --json
planforge-cli validate examples/progressive-05.pfl --json
planforge-cli solve examples/progressive-05.pfl --json
planforge-cli explain examples/progressive-05.pfl --task T1 --json
planforge-cli compare examples/progressive-05.pfl examples/progressive-05-alt.pfl --json
~~~

3. 退出 10 时从 pending_task_ids 选取待排任务重新 explain。核对 pending_roots、conflicts 和 downstream。退出 11 查固定容量缺口，12 查 termination_reason，13 只用于超载诊断，14 表示取消。比较退出 0 仅代表完成比较。两侧完整且 comparison_limits 为空时才解读 finish_delta_ms。此例为 −18000000，提前五个自然小时，工作量仍为八小时。最后由用户决定是否采用副本。

### 试算单台设备的几个容量

使用 Node.js 执行 `node tools/capacity-study.mjs 1 2 3`。脚本只处理上述示例中的 E1，接受 1 至 8 个 1–99 的整数容量。它在临时副本上执行 validate、solve、compare，列出失败原因及可比结果，标出已评估完整可比集合中最早完工的并列候选。它不替换工程，不改变求解目标，也不估计成本。
