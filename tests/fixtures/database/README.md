# 数据库对照样本

这些 SQL/JSON 文件包含自动生成的合成任务，不来自业务数据库。SQL 是升级前输入，JSON 是 Python 参考实现升级后的期望结果。包含当前结构、旧派生字段/缺少新列、早期关系及设置结构三种情形。测试逐表比较原版共有列的列名、类型、默认值、非空与主键定义和业务行，并验证再次初始化结果不变。

`created_at`、`updated_at` 不参与行比较，因为升级运行时间不同。SQL 在临时库中恢复，恢复期间延迟外键检查；被测初始化和正常 CRUD 始终启用外键。

在参考项目的 Python 环境重新生成（只使用临时数据库）：

```sh
python tools/extract_schema.py /path/to/MM
python tools/database_fixtures.py /path/to/MM
python tools/workflow_fixture.py /path/to/MM
```

生成脚本不参与 C++ 的构建或运行。`src/schema.inc` 中保存参考源文件的 SHA256，便于发现参考版本变化；更新样本时必须人工检查差异，不能仅更新期望值来掩盖回归。

`workflow.json` 是独立合成工作流的最终期望：包含项目设置、日历、自定义工种和班组、两套多步骤模板、实例、模板规则重建和手工覆盖、跨模板关系、路径及分段物流，最后对工种改名。C++ 通过公开存储 API 执行同样的操作后逐表比较，而非直接导入期望结果。

C++ 增加可空输出列 `task_schedule_results.productive_intervals`，记录每次排程确定的工作时段。新建库 DDL 与旧库增列迁移均包含它；SQL/JSON 参考对照只显式投影排除这一列，不改动期望样本，其 NULL/空数组/精确时间、版本隔离、错误回滚与重开读取由 database_contract_tests、project_tests 单独验证。输入 tasks 表不保存工作时段。
