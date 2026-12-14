# CLI JSON 契约 v1

--json 时标准输出恰为一份 UTF-8 JSON，错误也如此。未指定时错误 JSON 发往 stderr。solve、validate、explain、compare 成功或返回业务状态时默认输出 JSON，--output 指向结果文件，附带 --json 会再向 stdout 输出同一结果。format 默认输出规范文本，--json 时封装为 pfl 字符串，指定 --output 仍写纯文本。--help 和 --version 的 JSON 含 message。

|退出码|status 和含义|
|---|---|
|0|valid、feasible、compared、exported、dry_run 或 imported，格式化成功亦为 0|
|10|partial，保留部分计划和待排原因|
|11|infeasible，引擎确认的容量缺口|
|12|invalid，最终硬约束校验失败|
|13|diagnostic，允许超额分析|
|14|cancelled，引擎检查点响应 SIGINT，平台控制台转发取决于宿主|
|2 / 3 / 4 / 5|error，依次为参数、I/O 或编码、输入、存储或运行异常|

## 求解

- result_schema_version 和 input_format_version 为整数 1。status 为上表英文小写。publishable 仅 feasible、partial 为真，不触发保存。complete 取引擎 isComplete。project 含 name、start、data_date、objective。时间字符串遵循 PFL，缺值 null。site_timeline 保留引擎的原始文本数组，文本内时间可能带 UTC 容器标识。
- summary 含 scheduled_leaf_count、pending_leaf_count（均含事件，不含汇总），scheduled_subset_finish 为所有已有日期的末级项最晚完成时间，含事实，空集为 null。forecast_finish 仅在 complete 时取该值。取消任务本身无预测。
- tasks 按活动整数编号排序。每项有 id、name、kind（activity/event/summary）、execution_status、event_status、actual、forecast、summary_span、crew_id、productive_intervals、occupancy、material_reservations、pending、pending_reason、reason、historical_conflicts、violations。后两项为消息数组。无原因时空串。explain 只返回选中项，附 predecessors 数组，记录直接 FS 前序、lag_days、calendar 与 category；全局统计不变。
- 普通活动 actual 含 start、finish、completed_quantity、crew_id、work_intervals、occupancy，未知状态保留 unknown 和空值。已发生事件 actual 仅含 time。其他事件和汇总 actual 为 null。forecast 只来自引擎 forecast，含 start、finish、remaining_minutes；无预测为 null。summary_span 仅汇总有日期时有效。crew_id 为预测班组。
- 区间为 {start,finish}，占用为 {resource_id,intervals} 数组，预留为 {material_id,quantity} 数组，单位沿用输入材料。空数组表示无记录。实际占用与预测占用独立。pending_task_ids 和 impossible 为编号数组。全局 violations、historical_conflicts 为 {task,message} 数组，task 为 null 表示工程级。
- diagnostics 为 {code,severity,message,file,line,column,length,section,entity_id} 数组，详见 [语言规范](LANGUAGE_SPEC.md)。输入错误无 tasks，不输出部分解。数据库成功返回状态和 warning，导入还返回 tasks、resources、materials、dependencies 计数。

## 比较

成功比较退出 0，即使某侧不可发布。baseline 与 alternative 含各自状态、统计、待排及异常。added、removed 按稳定 ID。task_changes 每项含 id 和 changes，各变化字段列出 before、after。fact_changes 按实体和记录列出变更，重复账本保留 count。assumption_changes 含去除现场事实和来源元数据后的规范字段记录 record 与次数变化 count_delta，含名称等展示设置，不能据此推断因果。

finish_delta_ms 为备选减基准的自然毫秒，正值代表较晚。任一侧无完整日期、任务范围、工程起点、基准日、项目日历或事实不同均返回 null，comparison_limits 给出原因代码。事实不一致另有 warning。无变化返回空数组。
