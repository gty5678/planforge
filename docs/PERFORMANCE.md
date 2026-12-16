# 本机性能与较大计划验证

## 原生 PFL 单次测量

macOS arm64 Qt 6.12.0 Release。10,000 个固定 10 分钟任务，无关系，UTF-8 中文名称，进程启动到退出，validate 为 44.4 ms，format 写新文件为 101.2 ms。引擎 chain_1k 为 12.4 ms，chain_10k 为 75.1 ms，dense_equipment 为 21.5 ms，event_stock_space 为 8.6 ms。文档命令提交前全量解析，大工程交互耗时需另测。

2026-11-02，Windows 11 25H2 / MSVC 19.44 / Qt 6.12.0 / Ninja / Release。以下为本机单次运行，未隔离其他桌面应用，不是跨平台性能承诺或统计基准。

`planforge_benchmark` 生成合成计划，不读写数据库，也不打开原生桌面窗口。它使用 3 个工种、12 个班组、4 个容量为 2 的作业面，每 20 个末级活动组成一个有 FS 链的汇总组。工期在 30/60/120/240 分钟间变化，班组每天最多 6 小时、连续最多 3 天，另有班组逐日休息。

只有检查全部任务完成、FS、班组能力、资源及班组容量、项目/班组休息日、每项实际工时合计、每日工时及连续工作天数之后，报告才写入 `validated: true`。失败会写入 `validated: false` 及原因，并以非零退出码结束，不能用旧成功报告掩盖失败。

| 末级活动 / 总行数 / 关系数 | 策略 | 排程 | 图表准备 | 横道预览 | 网络预览 | 完整横道 PNG | 完整网络 PNG |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1000 / 1050 / 950 | 保持原计划 | 251 ms | 7 ms | 10 ms | 11 ms | 1375 ms | 148 ms |
| 1000 / 1050 / 950 | 最早完成 | 759 ms | 6 ms | 11 ms | 10 ms | 1375 ms | 142 ms |
| 1000 / 1050 / 950 | 减少班组切换 | 5025 ms | 6 ms | 12 ms | 8 ms | 1432 ms | 148 ms |
| 5000 / 5250 / 4750 | 保持原计划 | 20902 ms | 40 ms | 18 ms | 12 ms | 26745 ms | 1728 ms |
| 5000 / 5250 / 4750 | 最早完成 | 60008 ms | 36 ms | 16 ms | 21 ms | 26995 ms | 1757 ms |
| 5000 / 5250 / 4750 | 减少班组切换 | 594436 ms | 36 ms | 15 ms | 13 ms | 27637 ms | 2069 ms |

三种 1000 活动样本均实际导出完整 PNG；横道图为 2050×29454，解压数据约 242 MB。按块检查所有 PNG chunk CRC、zlib 流结束标记及解压总字节数，6 张图全部通过；预览已查看。导出器的图像条带最多 128 行且不超过 16 MiB，这不是整个进程峰值内存的测量。

2026-11-03 补齐 5000 活动三种策略及完整导出，全部八类约束通过。六张 PNG 的尺寸、逐块 CRC、完整 zlib 流及解压总字节通过。稳定/最早完成横道为 8170×147054、网络为 8054×8730；连续策略横道为 8242×147054、网络为 8126×9946。横道解压数据约 4.8 GB，校验分块进行，未一次分配整图。记录分别位于 build/benchmarks/5000-stable-export、5000-earliest、5000-continuity，旧的 5000-stable 无导出报告仍保留。

连续策略在此样本约需 9.9 分钟，比较组间屏障方案的代价明显；不能将千项测试耗时外推到大型项目。主程序排程运行在后台，表中的排程耗时不等于 UI 阻塞时间，也未证明 5000 活动的原生交互响应。

2026-11-03 补查 Release 原生临时项目：1000 个新增活动、50 个汇总，加原冒烟的 3 行，共 1053 行及 951 条关系；12 个班组、4 个容量为 2 的作业面，6 小时/天和连续 3 天限制，采用减少班组切换策略。检查重排时编辑禁用及状态、完成恢复、图表切换/收起/缩放和原生保存。只读库复核完成/FS/间隔/工作量/能力/容量/每日及连续工时全部通过。横道以收起后的 51 个汇总行导出，7450×1482；网络导出 1034×3106，均逐块 CRC 和完整解压核验。此原生样本不等于 5000 活动交互测量，也不是精确响应耗时统计。记录见 build/native-project-validation-20261103.json。

复现（Qt bin 可用，已配置 msvc-release preset（其他系统使用 macos/linux））：

```sh
cmake --build --preset msvc-release --target planforge_benchmark
build/msvc-release/planforge_benchmark --tasks 1000 --goal stable --export --output build/benchmarks/1000-stable/report.json
build/msvc-release/planforge_benchmark --tasks 1000 --goal earliest --export --output build/benchmarks/1000-earliest/report.json
build/msvc-release/planforge_benchmark --tasks 1000 --goal continuity --export --output build/benchmarks/1000-continuity/report.json
build/msvc-release/planforge_benchmark --tasks 5000 --goal stable --export --output build/benchmarks/5000-stable-export/report.json
build/msvc-release/planforge_benchmark --tasks 5000 --goal earliest --export --output build/benchmarks/5000-earliest/report.json
build/msvc-release/planforge_benchmark --tasks 5000 --goal continuity --export --output build/benchmarks/5000-continuity/report.json
python tools/verify_benchmark_png.py --directories build/benchmarks/5000-stable-export build/benchmarks/5000-earliest build/benchmarks/5000-continuity
```

可用 `python tools/verify_benchmark_png.py` 对三种 1000 活动导出逐块验证 CRC、格式/尺寸、完整 zlib 流和 SHA256；上面的 --directories 命令检查三种 5000 活动导出。报告写到 build/benchmarks/png-validation.json，每次覆盖为本次检查的图片集合，无需分配整张解压图片。此脚本只用于开发验证，应用运行不依赖 Python。

Windows 可执行文件加 `.exe`。报告、视口图、完整导出及 `png-validation.json` 位于已忽略的 `build/benchmarks`。这些验证不代替四类关系、事件、日历、历史升级等独立 CTest 回归，也不证明 macOS/Linux 已通过。

## P1 纯引擎与桌面抽测（2026-12-15）

macOS 27.2.1 arm64，Apple M6，AppleClang 21.0.0，Qt 6.12.0，Ninja Release。按 [构建说明](ENGINE.md) 运行 build/headless/planforge_engine_benchmark。每行一个 JSON 对象。QCoreApplication 下单次计时只覆盖 calculate，含规范化、求解、校验和分析。默认 stable 无基准，首个候选使用 earliest 顺序。所有场景均构造并校验 1 个候选，feasible、completed、待排 0、违规 0。

| 合成场景 | 末级数量 | 耗时 ms | 完成时刻 |
| --- | ---: | ---: | --- |
| 30 分钟 FS 链 | 1000 | 11.85 | 2027-01-27 12:00 |
| 同一工序链 | 10000 | 68.04 | 2029-03-23 17:00 |
| 同时就绪，独占同一设备 | 200 | 19.27 | 2026-11-18 12:00 |
| 预计事件触发到货及空间开放，逐项预留 | 301 | 7.45 | 2026-11-27 15:00 |

原桌面基准另运行 build/macos/planforge_benchmark --tasks 1000 --goal stable --output ui-final.json。1050 行、950 条依赖，validated=true，排程 170 ms，图表准备 1 ms，横道预览 15 ms，网络预览 26 ms。本次未启用完整 PNG 导出。链式场景的就绪集合很小，不能外推为一万个竞争任务的耗时。以上均为本机单次观察。

## 2026-12-16 独立进程稳定化实测

Windows x64，Ryzen 5 7500F，MSVC 2022、Qt 6.12.0、Ninja Release，offscreen，1200 × 800 横道图页。仓库根目录运行 `./tools/measure-process.ps1 -Build build/stable-native -Rounds 10 | Export-Csv build/measure.csv -NoTypeInformation`。测试用例 timing 每轮复制原件，启动新 GUI 进程，重新排程到 scheduleFinished 计为发布，随后 grab 窗口。1 ms 定时器记录发布前相邻采样的最长间隔，含系统调度，不能等同于某一函数的 CPU 时间。峰值为 grab 后 Windows PeakWorkingSetSize，仅 GUI 进程。每列给出十次升序第 5 / 第 10 个值（最近秩 P50 / P95），小样本的 P95 即最大值。未隔离其他桌面负载。

基线为 89c49d8 加 ffa8f04 测量入口。中间值 d60ec41 已含 P1、两张网络图保持按时间和事件键取最小值的有序集合、树控件批量插入。最终测量为 93ef80c。合成 1000 项为同一起点、无依赖的 2 小时 elapsed 等待任务。表内时间为毫秒，内存为 MiB。

|样本|基线发布|中间发布|最终发布|最长间隔 前 → 后|峰值 前 → 后|grab 前 → 后|
|---|---|---|---|---|---|---|
|native|41.48/125.18|41.30/47.38|43.48/90.58|5.43/24.20 → 6.21/13.39|53.96/54.17 → 54.03/54.21|7.64/30.10 → 7.07/35.87|
|coverage|44.72/87.10|44.56/51.67|45.73/51.04|5.70/6.94 → 6.10/7.15|53.73/53.87 → 53.88/53.94|7.49/9.53 → 7.33/9.03|
|blocked|39.99/42.92|40.20/42.61|41.94/47.77|5.46/6.46 → 5.58/6.14|53.46/53.63 → 53.57/53.64|6.71/9.00 → 6.50/10.68|
|海润装修|480.84/541.98|470.96/666.82|452.43/499.99|152.45/162.59 → 61.38/65.94|84.33/84.64 → 81.49/81.84|10.04/13.78 → 10.19/12.27|
|1000 项|1482.04/1795.54|339.52/551.55|325.81/359.04|1244.90/1568.28 → 61.14/68.22|75.30/75.74 → 75.63/76.56|6.92/7.92 → 6.90/8.19|

中间版本千项间隔 109.39/222.05，海润 141.82/260.90。引入后台验证、单次编码和进度后两者间隔均下降。千项主要收益来自避免每次选择下一个网络图事件时全量排序。小样本中位耗时增加约 1–2 ms，千项峰值略增。未引入延迟图表、紧凑报告或不同的传输协议。

### 报告编码拆分

另用本地 Release 探针链接同一套静态库，临时副本 parse、solve 一次，每次用 QElapsedTimer 分段测量 report（包含控制链）、QJsonDocument 默认缩进编码、sha256、再编码同一对象、readResult 和报告 JSON 解析。校验两次编码字节相同。下表为十次 P50，时间单位 ms。重复编码列模拟旧版 view 摘要后再次输出的成本，最终路径直接复用首份字节。报告长度含 elapsed_ms，可能相差数个字节。

|样本|报告字节|v1 → v2 结果字节|report|编码|摘要|可省的重复编码|readResult|报告解析|
|---|---:|---|---:|---:|---:|---:|---:|---:|
|native|9869|1597 → 1963|0.178|0.079|0.050|0.076|0.151|0.054|
|coverage|33069|6965 → 7331|0.332|0.142|0.141|0.137|0.280|0.097|
|blocked|7319|1696 → 2062|0.089|0.035|0.031|0.032|0.076|0.023|
|海润装修|5438250|903167 → 903533|61.600|26.755|23.547|26.857|25.799|17.423|
|1000 项|3224278|351404 → 351770|26.216|14.100|13.944|15.045|13.878|9.933|

端到端样本包含文件读写与进程通信。未独立采集系统管道、文件 I/O、各图表及各树控件的单项耗时，未测 CLI 与 GUI 合计峰值。另用 Windows Release 独立探针读取海润装修临时归档，进程起始峰值 10536 KiB，持有一份后 22408 KiB，两份后 26256 KiB。释放两份后连续读取同一文件 20 次，每次只保留 archiveSummary，累计峰值仍为 26256 KiB。此数不包含窗口和列表控件。不同阶段的分位数不可相加。

## 发布准备阶段的十轮对照

2026-12-16，Windows 11 x64、MSVC Release、Qt 6.12.0、offscreen、1200×800，横道图可见。使用 tools/measure-process.ps1 -Rounds 10，在同机工作区分别测量加入分段计时后的即时加载版本和 11bd1ae 的按需加载实现。两次运行间还加入了进程故障诊断和测试，不能把全部波动归因于图表。[前测 CSV](verification/2026-12-16/stages.csv) 和 [后测 CSV](verification/2026-12-16/after-rr.csv) 保存原始微秒数据及峰值 KiB。P50 取中间两项平均，P95 用最近秩法，十次中即最大值。

| 样本 | 发布 P50/P95 前 → 后，ms | 最长采样间隔 P50/最大，ms | 峰值内存最大，MiB | 首切双代号 P50，ms | 首次 PNG P50，ms |
|---|---|---|---|---|---|
| native | 42.91/45.94 → 43.37/45.29 | 6.12/6.41 → 5.71/5.88 | 55.26 → 55.97 | 5.08 → 5.07 | 11.28 → 11.39 |
| coverage | 45.12/51.83 → 45.50/47.36 | 5.97/7.12 → 5.89/6.31 | 56.91 → 57.56 | 5.66 → 5.50 | 35.72 → 35.74 |
| blocked | 42.97/46.83 → 42.69/45.00 | 5.66/6.39 → 5.77/6.23 | 53.85 → 54.48 | 3.75 → 4.08 | 无活动 |
| 海润装修 | 457.25/524.47 → 449.48/542.23 | 64.10/81.72 → 57.86/67.92 | 84.14 → 83.35 | 7.22 → 9.04 | 3750.49 → 3777.11 |
| 1000 项等待任务 | 321.09/363.81 → 300.25/340.12 | 63.81/73.60 → 40.83/54.89 | 76.41 → 76.68 | 225.67 → 230.07 | 超出尺寸限制 |

前测千项分析树 P50 为 28.58 ms，两个网络图各约 5 ms。限制列宽测量样本、统一行高后分析树为 15.38 ms，隐藏网络图延至首次访问。横道图首次抓取千项 7.56 → 6.88 ms，海润装修 10.70 → 10.28 ms。计时中的 tasks+crew 合并任务与班组填充，timeline+sort 含排序及筛选，switch 含处理待办事件。采样间隔只覆盖发布阶段。CSV 的 export=0 表示拒绝导出，不能算零耗时成功。

千项发布间隔下降，首次切图仍约 230 ms。海润装修发布 P95 增大，首次切图增加约 1.8 ms，导出仍需约 3.8 秒。小样本中位变化不足 0.5 ms，不推断普遍加速。没有达到每帧 16.7 ms。随后脚本增加带资源竞争和依赖的 03-crew-leveling.pfl，单轮冒烟发布 47.13 ms、首切 5.72 ms、PNG 13.73 ms，未做该样本十轮前后对照。未测 5000 项。未将简单等待任务外推到复杂排程。
