# P2 双路验收收尾

以 aa326e8 为修改基线。Legacy 仍为默认，ALNS 仍需显式启用。两个限时档中，四个标准样本只有 j30 的完工时间改善，全部样本参考差距中位数仍为零。固定和自适应权重的工期持平，额外搜索耗时明显增加。没有证据支持推广为默认档。

## 邻域与正确性

- SerialPass 直接返回就绪队列的选择顺序。仅 ALNS 保留当选方案的顺序、分组、临时依赖和修复信息，方式仍使用原获胜分配。重插按真实依赖和临时排序边限定位置。Continuity 中已保留的就绪任务按原相对序竞争，移动项仍可参与分组选择。信息提示、实际和外部事件的合法排程优先。临时边只供重放使用。
- 随机种子 42 的十任务互斥反例中，初序为 10 到 1，T3 换位后剩余九项的 36 对中零反转。另测真实 FS、两组连续作业、共享设备和锁定方式。联合方式算子从可变项中抽锚点，优先考虑真实前后继和同设备占用，无关联时随机回退。
- 新增精确子域含五个连续时间作业、一个零工期汇合点，两个前驱经汇合点释放两个后继。三支班组分别具备 A、B、A+B 技能，设备容量 2。独立递归枚举允许方式、技能匹配班组和整数开始分钟，用半开区间检查每分钟负载。固定资源顺序后以整数时长和零 lag 向左紧排仍有整数最优解。每个合法方式若单项需求不超容，按拓扑序串行可在 9 分钟内完成，故该上界足够。里程碑不消耗资源，取两个前驱的最晚完工即可。
- 解锁、锁定长方式、单项需求 3 的三个案例，枚举和 P1、ALNS 结果分别为 4 分钟、5 分钟、不可行。两档全部再次调用原 validator，检查汇合端点或超容证据。该结论仅限上述小域。

## 配对与异常处理

[旧质量清单](quality.manifest.jsonl.gz) 从原始 PSPLIB ZIP 和 OPT/HRS 表按 P1 等距规则独立生成。未改写原始 880 行和 663 行归档。旧质量数据重算仍为 400 对，自适应较 P1 为 149 胜、251 平，自适应较固定为 29 胜、342 平、29 负。这是旧版本的复核数据。

新运行先写清单再启动子进程。每个键含实例、目标、候选数、限时、算法、权重策略、搜索种子和排除算子。核对来源与参考摘要、输入一致性、全批构建、缺失、重复和意外行。非零退出、无 JSON、进程超时均保留记录并使批次失败。外部超时为求解限时加 10 秒，未限时为 300 秒。求解器限时另计，有合法方案时按实际状态统计。没有已验证方案时单列，不进入工期比较。

基准工具的 solve_ok 表示有经校验可发布的方案，expectation_ok 表示符合场景预期，roundtrip_ok 表示回读成功。已知 fixture 保留预期；stdin 可以返回合法部分解。生产 CLI 未变。完整率分母使用预声明行数。比较方向为基线到待测档，完整对完整比较 finish，同一待排集合的部分解比较 subset_finish。范围改变只计转换。工期胜负不代表 Stable 或 Continuity 的完整词典序胜负。

## 同机限时实测

Windows 11 x64、Ryzen 9 9950X、MSVC 19.44、Qt 6.12.0 Release。每次一个进程，求解单线程，无并行编译。每批固定 j3010_1、j6010_1、j9010_1、j12010_1 和 12 任务 mixed_modes 的三个目标。每档每例 P1 一次，固定、自适应、消融各跑种子 1–5。标准例去掉容量算子，混合例去掉方式算子。候选上限 100000，允许提前结束。

| 批次 | 完整 / 计划 | 合法 / 已校验候选 | 求解限时 | 停滞结束 | 正常结束 |
|---|---:|---:|---:|---:|---:|
| [默认停滞 128](wall.jsonl.gz) · [清单](wall.manifest.jsonl.gz) | 224/224 | 31284/31284 | 0 | 210 | 14 |
| [实验停滞 512](extended.jsonl.gz) · [清单](extended.manifest.jsonl.gz) | 224/224 | 103493/103493 | 30 | 180 | 14 |

全部回读成功。两批的部分、不可行、无已验证方案、进程失败和缺失均为零。30 次求解限时全部来自 1 秒档的 j90、j120，固定、自适应、去容量各 10 次，全部保留完整解。收尾时间允许略超限时，不要求跨机限时轨迹相同。

下表为默认停滞档，单元格依次为 p50 / p95 毫秒及最大进程 RSS MiB。Earliest 包含四个标准例与混合例，其他两个目标各只有一个混合例，P1 各只有一次观测。

| 目标与限时 | P1 | 固定权重 | 自适应 |
|---|---|---|---|
| Earliest 1 s | 22.10 / 35.67 · 14.24 | 212.04 / 353.70 · 14.89 | 209.56 / 357.07 · 14.85 |
| Earliest 5 s | 22.40 / 34.55 · 14.37 | 211.85 / 351.23 · 14.84 | 212.48 / 352.03 · 14.95 |
| Stable 1 s | 8.83 / 8.83 · 12.39 | 31.87 / 32.12 · 12.60 | 32.77 / 34.19 · 12.79 |
| Stable 5 s | 8.61 / 8.61 · 12.44 | 31.36 / 32.52 · 12.62 | 32.59 / 34.30 · 12.61 |
| Continuity 1 s | 9.51 / 9.51 · 12.26 | 31.97 / 33.26 · 12.53 | 34.69 / 36.28 · 12.53 |
| Continuity 5 s | 9.73 / 9.73 · 12.29 | 32.60 / 33.68 · 12.53 | 35.28 / 36.66 · 12.55 |

实验停滞档 Earliest 自适应 1 秒为 761.12 / 1000.92 · 15.73，5 秒为 764.36 / 1282.69 · 16.05。提高停滞上限未改善这些实例的完工时间。

两批各 40 组标准例限时配对，自适应和固定相对 P1 均为 10 胜 30 平，j30 从 44 到 42 分钟，去掉容量算子也达到 42。其余三个样本与 HRS 参考值相同，只有 j30 对应 OPT。混合例 Earliest、Continuity 的完工时刻从 10:25 提前至 10:20，去掉方式算子则仍为 10:25，Continuity 转场均为零。Stable 均于 14:05 完工，起止偏差共 255 分钟，班组变更 3 次。

## 复现及范围

按 [原报告](README.md) 准备构建和 DATA。以下新实验输出到 build，保留已提交归档。

~~~powershell
$env:PLANFORGE_BENCH="build/p1-close/planforge_engine_benchmark.exe"
python tests/alns_tests.py
python tools/alns_summary.py
python tools/alns_bench.py $env:PLANFORGE_BENCH DATA --quality --samples 20 --manifest-only --output build/quality.jsonl.gz
python tools/alns_summary.py docs/p2/quality.jsonl.gz --manifest build/quality.manifest.jsonl.gz
python tools/alns_bench.py $env:PLANFORGE_BENCH DATA --wall --samples 1 --output build/wall.jsonl.gz
python tools/alns_bench.py $env:PLANFORGE_BENCH DATA --wall --samples 1 --stagnation 512 --output build/extended.jsonl.gz
python tools/alns_summary.py docs/p2/wall.jsonl.gz --manifest docs/p2/wall.manifest.jsonl.gz
python tools/alns_summary.py docs/p2/extended.jsonl.gz --manifest docs/p2/extended.manifest.jsonl.gz
~~~

本机 CTest 10 组通过，含 39 项引擎测试。Python 新门禁 6 项、原配对 5 项、原基准 1 项通过。L3–L5 十个示例的 Legacy、Portfolio 共 20 行与旧归档的输入、语义摘要、状态、工期、待排、候选数、校验数及回读一致。legacy-work.pfl 三档均为合法部分解，待排 [1]。未重跑新版本 80 例全矩阵、30/120 秒档、Linux/macOS、人工桌面操作或现场项目。未引入 CP-SAT 或 MMLIB。
