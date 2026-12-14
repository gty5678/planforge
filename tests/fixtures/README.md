# 排程参考结果

2026-12-14 起保留原用例名，但 `scheduler.json` 有两处有意偏离 Python 的断言。`test_status_date_freezes_prior_work_and_floors_remaining_work` 的两个任务均无实绩，从 9 月 8 日重新预测并标记未知，不冻结旧计划。`test_resource_overload_mode_keeps_parallel_tasks_and_warns` 的资源是物理作业面，即使诊断也不能突破容量 1，第二项顺延。重新采集后需保留这两条领域修正。历史名称中的“实际排班”指预计工作时段，不是出勤事实。

专项探索文件 `strategy_scheduler.json` 包含 24 组计划 × 3 策略的 72 次原版调用，目前有 7 次与 C++ 不一致；它通过测试程序的 `PLANFORGE_PARITY_FIXTURE` 环境变量单独运行，不包含在常规 85 个回归样例中。失败结果及边界说明见 docs/STRATEGY_PARITY.md，不应把常规 CTest 通过表述为该专项通过。

新增 `line_review_scheduler.json` 由 `tools/line_review_fixtures.py --python-source /path/to/MM` 直接调用参考实现生成，包含 8 个小数间隔链与 8 个关键路径秒差边界；源码哈希见 `line_review_provenance.json`。测试同时加载该文件和原 `scheduler.json`，合计 85 个调用（70 排程、14 关键路径、1 实际排班）。此脚本只使用合成输入，不修改原 69 个样例。

`scheduler.json` 由 `tools/scheduler_fixtures.py` 在原 Python 项目完整 unittest 套件执行期间采集实际调用输入及输出。所有任务和数据库为测试构造数据，不读取业务数据库。

当前 69 个场景：62 个排程调用、6 个关键路径调用、1 个实际排班调用。保留原测试名以追溯来源。C++ 对照验证日期、班组分配、原因文字、关键任务/关系及实际排班行；参考实现拒绝的输入要求 C++ 也拒绝。

重新生成：在原版 Python 环境运行 `python tools/scheduler_fixtures.py /path/to/MM`。生成必须以原 115 项测试全部通过为前提。采集脚本只在测试进程替换函数，不修改参考代码。原版函数的输出参数和递归行为保持一致。

这些调用样本不是整个原版测试套件的替代品。独立日历 API、领域验证、数据库 API 和网络图数据的断言仍需对应的 C++ 测试。禁止只修改期望结果来消除迁移差异。
