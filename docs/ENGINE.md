# 排程引擎 P1

原生 GUI 通过独立 CLI 完成求解与控制链分析。编辑校验和规范写出共享模型库。详见[进程与链接边界](ENGINE_PROCESS_PROTOCOL.md)。

## 构建与复现

CMake 3.24+、Ninja、C++20 和 Qt 6.12.0。纯文本构建只需 QtCore 和编译工具，测试另需 QtTest。Qt 已在搜索路径上时，可直接运行以下命令。

```sh
cmake -S . -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DPLANFORGE_BUILD_GUI=OFF -DBUILD_TESTING=ON
cmake --build build/headless
ctest --test-dir build/headless --output-on-failure
build/headless/planforge-cli solve examples/construction.pfl --json
build/headless/planforge_engine_benchmark
```

本机用仓库 macos preset 设置工具链和 Qt 路径。两组配置的复现命令如下。

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos -j4
cmake --preset macos -B build/headless -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/headless
ctest --test-dir build/headless --output-on-failure -j4
```

GUI 专用的 Widgets、图形插件、PNG、zlib 和应用打包只随桌面配置启用。无 GUI 版本将 CLI 安装到 bin，运行环境需提供对应 Qt 库。

## 阶段与依赖

1. `SchedulingEngine::calculate` 保持公开重载。model_validation 规范化私有输入副本，检查标识、需求和事实。serial_solver 中的 Compiled 固定真实工序图、资源池、库存需求与空间规则。内部入口见 src/engine_internal.h。
2. scheduler 驱动候选预算、策略、回滚和修复。每次 serial 建立独立 SerialPass，产生顺序、回放事实、枚举班组，调用 resource_allocation、inventory、site_conditions 查找窗口，再提交占用、解析释放、汇总 WBS。撤销以丢弃整次候选并从原始事实重放实现。临时排序关系只保留在该次搜索中。
3. schedule_validation 从输入及结果独立重建所需占用，扫描负载、日历与库存。共享模型合法性、日历运算和现场规则，独立校验不读取搜索队列、候选分数或占用缓存。
4. objective 评价完成校验的候选。analysis 对选定结果组织限制、时间线、资源用量和待排影响。critical_path 根据绑定证据回溯，未计算 CPM 时差。仅向旧 API 传递裸日期且没有求解记录的调用保留历史近似算法。
5. 核心只依赖 QtCore。planforge_text 处理 PFL 和 [JSON](RESULT_SCHEMA.md)。原生 GUI 和 CLI 使用 text::solve。文档快照按值传入后台，窗口按 revision、取消令牌和输入摘要核对完成的结果。

## 选择政策

同一次搜索依次比较校验状态、待排数、待排优先级之和。完整可行方案优先，非法候选仅供错误诊断。若数量和惩罚相等但待排集合不同，保留先验收的方案，避免跨范围比较工期。相同集合才比较下列目标，部分结果只比较同一已排子集。无法共同计算的指标跳过，完全相同保留生成顺序中的首项。

| 策略 | 字典序 |
| --- | --- |
| earliest | 完工、转场、班组空闲 |
| stable | 开始和完成的绝对偏差之和、班组变更数、完工、转场、空闲 |
| continuity | 转场、完工、空闲 |

Stable 有基准时，历史顺序与原班组候选同最早窗口候选一起验证。旧日期只供评分，不强制留空等待。无可用历史偏好时采用 earliest 顺序生成首个候选。Continuity 可按物理作业面调整就绪队列，仍可用 WBS 分组生成候选。选择时优先使用物理地点，无地点的代理规则见结果契约。搜索均为有限启发式，finish_cost_ms 只相对已见完整候选。没有全局最优或全局不可行证明。

## 施工方式搜索

无方式工程保留既有搜索。含方式时先校验原模型，再按任务编号和 XM 编号建立允许集合。实绩和锁定约束先缩小集合，偏好和可用基准决定首选顺序。生成器依次尝试首选、单任务替换和更大范围替换。双任务替换优先覆盖首轮冲突涉及的任务和最晚完成的任务。没有计算或预存组合总数。

每次按选择合并工期、生产率、工种和设备后编译图，串行排程从原始事实重放。每次串行调用计一次候选，组合共享迭代、超时、取消和候选预算。首轮之后再尝试调序和冲突修复。评价沿用原目标和待排范围，只有可比且同分时才按已排任务满足偏好的数量决胜。校验器以原模型重建已选方式，核对工时、技能、占用和实绩，检查容量证明是否有其他允许方式可以避开。分析取入选组合。搜索受限时只能报告预算内最佳已验证方案，不保证全局最优。

## P0 搜索预算与测量

`SearchBudget` 从规范化开始共享检查点。候选在进入串行回放前计数，未解析释放导致的回滚也占一次。通过 `CandidateSpec` 传入的临时边、方式、策略和修复只在本次回放生效。`CandidateEvaluator` 在校验前补全实绩、有效工时和方式来源，按原模型校验。verified 统计校验完成数，valid 只计 Feasible 与 Partial。unique 是实测的不同候选规格数，当前保留重复回放，duplicates_skipped 恒为零。遍历完方式组合不代表穷举班组和顺序。独立校验器按单任务允许方式检查固定设备需求。若所有允许方式都超量，即使其他任务尚有未尝试的组合，也保留 impossible 并禁止发布。termination 仅解释停止原因。

超时、迭代或日期界限触发后保留已校验候选。若正在为已验收候选评分，先完成本次比较。无已验收候选时用 Invalid 和 termination 表达预算耗尽。报告阶段单独计时，仍响应显式取消，取消结果不携带中间排程。超时为协作式检查，评分、排序和最终报告可能使总用时超过设置。增加检查点后，相同的极小迭代上限可能更早触发。

历史冲突默认最多 8,192 条、估算 4 MiB，按结构、文本、阻塞编号和容器开销计费。入选方案的 conflicts、causes 等独立保留。内存中的 SearchInfo 和 benchmark 提供丢弃数，CLI 直接求解时若有截断会附带 search.dropped_conflicts。二进制 v3 保存冲突截断计数及其是否已知，不写入运行时剖析。方式历史另保留原有组合数上限，两类截断分别判断。校验器每 128 个占用片段或容量聚合步骤检查一次预算及取消。

### 基准复现

无参仍输出四行。单次运行可用以下命令，repeat 大于 1 时额外预热一次。完整对照请在仓库根目录运行，Qt 路径按平台设置。

```sh
build/headless/planforge_engine_benchmark --scenario overlap --size 300 --seed 42 --candidates 32 --timeout-ms 0 --repeat 5
build/headless/planforge_engine_benchmark --scenario mixed_modes --seed 73 --dump-input > build/mixed.pfl
python3 tools/run_engine_bench.py --seed 42 73 > build/multiseed.jsonl

# 在临时副本恢复两处旧算法，保留相同的预算、校验和计时逻辑
ref=$(mktemp -d)
cp -R CMakeLists.txt include src tools cmake "$ref/"
(cd "$ref" && patch -p1 < "$OLDPWD/docs/benchmarks/reference.patch")
cmake -S "$ref" -B "$ref/out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DPLANFORGE_BUILD_GUI=OFF -DBUILD_TESTING=OFF
cmake --build "$ref/out" --target planforge_engine_benchmark
bin="$ref/out/planforge_engine_benchmark"
python3 tools/run_engine_bench.py --paired "$bin" build/before.jsonl build/after.jsonl
python3 tools/run_engine_bench.py --compare build/before.jsonl build/after.jsonl
python3 tools/run_engine_bench.py --timeout-ms 10 --paired "$bin" build/before-timed.jsonl build/after-timed.jsonl
python3 tools/run_engine_bench.py --compare build/before-timed.jsonl build/after-timed.jsonl
```

算例由版本化配方、规模和 seed 确定。fixture_version=2 时 input_digest 是 --dump-input 对应的规范 PFL 字节的 SHA-256，包含 lag、日容量例外、实绩和方式。build_id 由引擎协议源文件摘要和基准程序源文件摘要生成。chain、wide、dag 和 layered 为纯图，分别覆盖链、无边、随机稀疏图和每层 32 个节点的多前置图。其余算例覆盖互斥设备、分数需求重叠、不同合格班组数、长工期日历例外、事件库存空间、逆序等待、待定事件和每任务三种方式。reverse 为单事件扇出。reverse_chain 由最后的到货事件开启首个作业面，任务 i+1 完工后任务 i 才能开工，32 项任务应需 33 轮。mixed_modes 同时含历史班组、基准日期、旧方式、偏好与锁定。pending 应为 Partial，其余无超时样本应完整。单独使用 --timeout-ms 时允许尚无候选的超时。

仅 benchmark 在线程内启用 Profile。elapsed_ms 为 calculate 墙钟耗时，serialization_ms 包括编码、解码和持久化字段比对，solve_ok 与 roundtrip_ok 独立记录。search_ms 与 finalize_ms 分开，compile、order 等是各阶段累计值，validation 包含独立规范化，最终方式分析会重新编译，不能将所有列相加。peak_rss_bytes 为进程高水位，无法测量时为 -1。质量签名对所有持久化字段编码，排除运行耗时并将无序集合排序，包含精确阻塞证据。--paired 自动比较。固定预算下输入或质量失配、组内不稳定、保存回读失败会导致非零退出。限时模式另列完整、部分、未知的迁移次数。可用 --scenario reverse_chain mixed_modes 选择子集。

静态优先级使用最小堆，Continuity 动态分组仍扫描就绪队列。容量查询扫描 A 条占用后，按时刻合并 K 条重叠区间的起止变化，首个超载段按原分配顺序返回全部阻塞者。通常耗时 O(A + K log K)。过滤空占用，以补偿求和（double-double）扫描端点载荷：已释放的历史占用在相同位值上精确抵消，不保留会掩盖后续小额超载的累计尺度；同一时刻大额释放与小额进入分别累加后合并。比较容差只取当前活跃负载与容量的若干机器 ulp（约 `16 × 2^-52` 相对量级），零容量不设绝对容差。接近阈值时按原分配顺序复算活跃项并返回完整阻塞者；活跃集合很大且反复贴近边界时仍可能退化到二次。求和溢出或非有限值保守报告超载，诊断中的可用容量保持有限值（无法表示时按 0 报告）。独立校验器对实际与预测占用分别扫描，`present` 复验同样复核容量；未改日历、库存索引和重试机制。见[实测与限制](benchmarks/README.md)。
