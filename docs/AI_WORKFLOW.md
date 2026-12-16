# 用文件比较施工方案

使用 planforge-cli --capabilities --json 检查构建。solve 和 present 请使用新的输出路径。分析已有结果可调用 present 跳过求解，见[命令示例与退出码](ENGINE_PROCESS_PROTOCOL.md)。

GUI 和 CLI 可打开同一份 PFL。外部工具先在副本执行 validate、solve、compare，检查实绩和基准变化，经用户确认后替换工程。窗口同时监视文件和父目录，磁盘文本无效时保留最后有效版本。出现本地冲突可另存为新文件。使用原生保存可保留原注释位置。

从仓库根目录运行。Windows 开发者命令行使用以下命令。Linux 用 linux，macOS 用 macos 替换 preset，使用构建目录下的 planforge-cli。安装后 Windows 和 Linux 在 bin，macOS 在 planforge.app/Contents/MacOS。

```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
ctest --preset msvc-release
$cli = ".\build\msvc-release\planforge-cli.exe"
& $cli --help
& $cli validate examples/construction.pf --json
& $cli solve examples/construction.pf --output build/baseline.json
& $cli format examples/construction.pf --output build/baseline.pf
Copy-Item build/baseline.pf build/alternative.pf
```

保留原始文件。在副本中仅将 EV107 的预计到货时间从 2026-12-16T08:00 改为 2026-12-23T08:00。以下 PowerShell 7 脚本可复现。不要改动已发生事件、实绩、空间确认、实收实耗或盘点。

```powershell
$text = Get-Content build/alternative.pf -Raw -Encoding utf8
$text.Replace('status=planned time=2026-12-16T08:00','status=planned time=2026-12-23T08:00') |
    Set-Content build/alternative.pf -Encoding utf8NoBOM -NoNewline
& $cli validate build/alternative.pf --json
& $cli solve build/alternative.pf --output build/alternative.json
& $cli compare build/baseline.pf build/alternative.pf --json
& $cli explain build/alternative.pf --task T103 --json
```

每一步先看退出码。输入错误按 diagnostics 的文件、行、列和 code 修正。求解非零时保留 JSON。先看两侧 status、pending_task_ids、impossible、violations 和 historical_conflicts，再看 fact_changes 与 comparison_limits。核对预留、工作时段、占用和预计到货后由人确认采用。earliest 为启发式比较。模型可行不代表现场就绪。不要把文件求解结果写成实际事实。

## 与 GUI 工程交换

以下命令同样接受 .pfl。GUI 的“文件 → 导入 PFL…”可在确认后将模板等生成关系转为手工 FS，并将历史偏好保留至首次发布。以下 CLI 命令默认严格拒绝这两类输入。

```powershell
& $cli export-db project.planforge --output build/snapshot.pf
& $cli import-db examples/construction.pf --output build/new.planforge --dry-run
& $cli import-db examples/construction.pf --output build/new.planforge
```

- 按 SQLite 只读连接执行 VACUUM INTO，包含已提交 WAL。在临时副本迁移、展开模板关系、读取当前历史偏好，输出带 source_db 和可选 source_run 的求解快照。要求可识别的 schedule_settings。若旧库不支持，请用兼容版本检查副本。连接活动 WAL 需要 SQLite 允许读取共享内存。
- 快照不含模板和路径作者数据、完整历史或 UI 配置。GUI 工程保留原库，文件情景单独维护。导出文件和其他显式 --output 文件会原子替换同名输出，禁止指向输入。不要将其他工程作为输出。
- 导入只创建新工程，沿用整数 ID。预检同样在目标目录的临时库中运行事务和读回检查，不创建目标。正式导入以硬链接发布，要求目标目录支持硬链接且目标及辅助文件不存在。新库自动重排关闭，不写历史版本。打开后可手动重排。
- PREVIOUS_PLAN、非 manual 关系来源、推导池、无每日工时上限、路径启停与复合作业面、非班组日历、缺同日可用性的每日容量、自定义班组需求、一般 resource 或零容量，以及无法由数据库推导的 crew_required 均拒绝导入。工程起点和 earliest 须在首班起点。SQLite 要求同类资源名唯一，汇总时长按子任务合计，旧名字清理等造成的读回差异也会拒绝。不要为导入擅自删除事实或偏好。此类快照仍可按文件求解。

## 读取 P1 解释

先读取 status、termination_reason 和 search.selected_candidate。对于已排任务，沿 driving_constraints[].blocking_tasks 及 event_id 回溯。例如 `planforge-cli explain tests/fixtures/engine/release.pf --task T4 --json` 返回占用者 T1 和释放事件 EV3。需要区分早已满足的限制时看 constraints。对于未排任务，先查 pending_roots 和 conflicts，再按 downstream 确认影响范围。不要把 search.attempt_conflicts 混入当前预测。

比较两份方案时先检查 comparison_limits 和 objective_limits。工期相同也可能存在不同的班组变更、基准偏差、空闲时间和转场代价。location_proxy 为真时说明代理口径。finish_cost_ms 只比较一次搜索里观察到的完整方案。耗时不用于重现性断言。纯文本构建不支持工程转换，需启用 PLANFORGE_BUILD_STORAGE。
