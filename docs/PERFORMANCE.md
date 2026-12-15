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
