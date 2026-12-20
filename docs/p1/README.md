# P1 混合快速搜索验收

在 Windows 11 x64、MSVC 19.44、Qt 6.12.0 Release 上，80 个 PSPLIB 样本中有 53 个工期缩短、27 个持平，三个预算档的结论一致。资源竞争场景的额外候选增加了耗时，保留默认 Legacy。无竞争宽图的单次生成减少了重复工作。

## 配置和实现

- 通过 `ScheduleOptions::profile = SearchProfile::Portfolio` 或基准程序的 `--portfolio` 启用。原 PFL、GUI、CLI 和结果归档格式保持兼容。输入指纹在启用时追加档位，基准记录另存 config_digest。--stdin 使用原项目设置，--earliest 显式覆盖目标。
- src/search_rules.h 在真实叶任务 DAG 上做正反向计算。无竞争 Earliest 使用一次原始串行解码，保留工作日历、两类 lag、里程碑和 WBS。工序下界仅覆盖固定连续时间和自然日 lag，保留根节点的最早开始语义。有资源时忽略竞争，Mode 取允许方案中最短工期。实绩、现场、噪声及复杂日历等不报告下界。仅对无资源的固定连续时间图报告总时差。路由、下界、时差及获胜规则属于运行统计，不随二进制结果持久化。原控制链不变。
- src/serial_solver.cpp 只调整就绪队列中的软排序。逆拓扑尾长、松弛时差、出度、需求与容量之比、可用技能人数、短工期和长工期均为启发式。有限窗口提高稀缺度，所有可行性仍由原解码和校验决定。
- src/scheduler.cpp 保留首个旧候选，按配置、施工方式、排序规则、班组回避、修复和临时边去重。每次实际重放都计入同一预算。优先探索临近窗口的冲突、可替代班组及长尾任务。方式组合不超过 8 时先枚举，超过时从偏好、最短、低资源压力和历史分配出发，围绕获胜方案尝试瓶颈单换与双换。缓存只读有效任务，不缓存占用。没有按单任务速度剪枝，也没有全局最优保证。
- tests/engine_tests.cpp 覆盖 7 分钟工序图和 1 分钟时差、资源 13→12、班组 4→2、关闭窗口、方式 8→6、锁定与实绩、超时和取消。五任务双换反例中，原方式在 6 分钟内可行，穷举两项各两个方式和所有完工不超过 6 的非负整数开始时间，最优为 4。此证明只覆盖该例。

## 结果

[原始记录](benchmark.jsonl) 含 636 行，32、128、512 分别为候选上限，未设墙钟上限。两种档位使用相同输入，每种组合测一次。时间是本次运行的观测值，可能受并行测试和系统负载影响。表中为各组 20 个实例、三个预算档合并后的中位数。差距按工期除以参考值再减 1 计算。

|组别|参考|Legacy 差距|Portfolio 差距|Legacy 毫秒|Portfolio 毫秒|
|---|---|---:|---:|---:|---:|
|j30|OPT|3.26%|0.00%|1.95|7.64|
|j60|HRS|6.61%|0.00%|3.69|15.37|
|j90|HRS|4.00%|0.00%|5.74|24.86|
|j120|HRS|23.25%|14.17%|11.22|46.75|

j30 命中已证最优的样本从 8 个增至 14 个。HRS 是可行参考值，差距为零不证明最优。标准算例在规则用尽后停止，典型候选数从 3 增至 14。预算相同并不代表实际工作量相同。

- 工程和合成对照包含 construction、L3.1–L5.3、progressive 系列、三层流水 30/100/300/1000、未确认到货、事件库存空间、混合方式和宽图。只有 pending 场景的 6 行为预期部分解，两档待排集合相同。其余 630 行完整，全部回读成功，所有 6190 次已校验候选均可发布。无超时或失败记录。仅对完整 Earliest 比较完工时间，所有匹配样本无退化。
- 预算 32 时，mixed_modes 从 13:50 提前至 11:55，每档独立重复 5 次，同档业务摘要一致。1000 任务宽图从 3 次生成降到 1 次，完工时间相同，耗时从 80.22 降到 10.29 毫秒。固定候选前缀下，预算增加时未观察到完整 Earliest 工期变差。
- 每行包含首次完整可行时间、最终时间、待排编号与优先级、转场、闲置、偏差、峰值工作集和校验计数。可选值缺失表示不适用。

## 修订与复核

本次代码提交为 `7a078091545426a284ad2bec134e31acddc0ae89`，比较基线为 `f15ade4`。本机 Windows 11 x64、MSVC 19.44、Qt 6.12.0 Release。Legacy 保持默认，Portfolio 继续由 API 或基准参数启用。Linux、macOS、全量 PSPLIB 和人工 GUI 点选尚未验证。

- 预算为 2 时，两个档位均先试两个方式，验证 1 个完整结果，选择 XM2。E4 由 A 持有至 C，B 未占用。Portfolio 将需要回滚的首轮决策连同 unresolved 集合递延，续算仍占用真实重放名额。预算 1 不发布，3 和 32 均完成。锁定 XM1 时仍待排，取消后可按原输入重试。
- 小组合各自保留已验证的班组和冲突记录，换工种后按本组合探索。Prefer 反例选中 XM11、R3，08:29 完工。锁定 XM10 的负控及既有实绩测试均通过。
- 工作日历派生事件仍落在下一工作时段。周五案例将 C 推迟一天后，项目仍于周一 08:00 结束，两次均不发布精确浮时。周一设为例外休息日后，事件落在周二。连续时间事件不再产生零长度生产区间。验证器未放宽。
- 联合穷举例有五项任务。第一项的快方式仅可用一队，慢方式可用一队或二队，第二项仅可用一队。串行快方式给出 6 分钟可行上界。枚举所有合法绑定及此上界内的整数开始时间，覆盖两种先后顺序与并行，显式排除同队重叠。最优为 5 分钟，仅适用于该例。
- 真实 CLI 完成 EV42 的求解、归档、present。旧版本机 CLI（引擎标识前缀 `57fa2e35`）生成的 07-task-modes 归档由当前 CLI 成功回读，业务报告一致，视图差异仅为协议与校验和。Qt 离屏测试使用真实 CLI，修改并保存 PFL，重新打开窗口求解并验证 18:00 的事件。首轮 GUI 夹具遗漏了无需班组声明，导致无技能班组而待排，补全夹具后通过。

## 修订前后工期

[原始版本的归档](https://github.com/gty5678/planforge/blob/f15ade4077a5975e83e502c1dc24f632861eeaaf/docs/p1/benchmark.jsonl) 使用工作日历虚拟汇点，原统计作废。修订后首尾均为 elapsed 派生事件，重新求解并断言实际活动最晚结束等于项目完工。80 个实例的 ZIP、原文件和参考表摘要与旧记录一致。下表为预算 32 的分钟数。

|实例|旧 Legacy|旧 Portfolio|新 Legacy|新 Portfolio|
|---|---:|---:|---:|---:|
|j12016_1|300|237|243|237|
|j12046_1|300|300|261|243|
|j12051_1|300|300|265|249|

## 相同墙钟上限

[限时记录](wall.jsonl) 包含 318 对。每次上限 3000 毫秒，各档 106 个输入，均未超时，无失败行。表中为实际候选总数和单次求解毫秒数，P50 用中位数，P95 取升序第 101 项。各组混合了不同规模，不能据此推断单一工程的耗时。

|预算|档位|实际候选|P50|P95|
|---:|---|---:|---:|---:|
|32|Legacy|365|3.82|26.69|
|32|Portfolio|1391|15.47|79.55|
|128|Legacy|532|3.78|35.55|
|128|Portfolio|1493|15.37|81.20|
|512|Legacy|916|3.94|32.16|
|512|Portfolio|1493|15.37|92.22|

另有 [Continuity 对照](continuity.jsonl) 3 对。construction 的两档均为 1 次转场、闲置 0。未与 Earliest 工期混比。双路脚本检查退出码、档位、输入、目标、预算、时限、待排编号和优先级、实绩日期、校验与回读，失败对保留原始字段及 pair_error 并非零退出。若脚本中断，保留输出以便排查。

## 数据与复现

2026-12-20 从 [PSPLIB 单模式下载页](https://www.om-db.wi.tum.de/psplib/getdata.php?mode=sm) 取得四组 ZIP、j30 OPT 和其余三组 HRS。保留原文件在本地，未随仓库发布。每行记录实例名、原文件、压缩包及参考表 SHA256。将每组 .sm 文件名排序，按等间隔取 20 个。每个单位映射为 1 分钟连续时间，起点在工作时段，零工期首尾作为 elapsed 派生事件，四种可再生资源保持原始容量与需求，FS 零延迟。离线脚本不联网。

|输入能力|处理|
|---|---|
|单模式可再生资源|校验作业、需求、容量和后继数量后映射|
|可表示为基本需求加额外设备的多模式|使用合成算例验证，未引用外部最优值|
|任意替换需求、非可再生预算、双重约束|未映射，跳过 MM 和 MMLIB 比较|

从仓库根目录执行，确保 Qt 运行库和基准程序可用。将数据目录内文件命名为 j30.zip、j30.opt、j60.zip、j60.hrs 等。在 Windows 的 VS 开发者环境中执行以下命令，替换 DATA 为数据目录。SM 脚本可加 --all 代替抽样。CTest 10 组、配对测试 5 项、P0 基准测试 1 项全部通过。

```powershell
cmake -S . -B build/p1-close -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64 -DPLANFORGE_DEPLOY_BUILD_RUNTIME=OFF
cmake --build build/p1-close -j 8
$env:QT_QPA_PLATFORM="offscreen"
ctest --test-dir build/p1-close --output-on-failure -j 4
$env:PLANFORGE_BENCH="build/p1-close/planforge_engine_benchmark.exe"
$env:PYTHONUTF8="1"
python tests/paired_tests.py
python tests/engine_benchmark_tests.py
python tools/paired_sm.py $env:PLANFORGE_BENCH DATA > benchmark.jsonl
python tools/paired_engineering.py $env:PLANFORGE_BENCH >> benchmark.jsonl
python tools/paired_sm.py $env:PLANFORGE_BENCH DATA --timeout-ms 3000 > wall.jsonl
python tools/paired_engineering.py $env:PLANFORGE_BENCH --timeout-ms 3000 >> wall.jsonl
python tools/paired_engineering.py $env:PLANFORGE_BENCH --continuity > continuity.jsonl
& $env:PLANFORGE_BENCH --portfolio --earliest --scenario mixed_modes --repeat 5
```
