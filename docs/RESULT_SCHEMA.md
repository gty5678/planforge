# CLI JSON 契约 v1

报告与展示协议仍为 v1。新求解写入 v2 结果信封。可选 --view 把 stdout 报告、结果原始字节和 PFL 快照绑定到同一份[展示投影](ENGINE_PROCESS_PROTOCOL.md)。计算使用快照规范路径，导出由客户端核验后重新封装为真实工程来源。

## 完整结果文件

`solve FILE --result project.result.json` 对可发布的 feasible 或 partial 结果额外保存 JSON。新信封 result_schema_version 为 2，engine 为 planforge，source 是来源工程规范路径，status 为引擎状态。schedule_v1 是 encodeSchedule 产物的标准 Base64，包含 SHA-256 校验、版本及完整 ScheduleResult。字段顺序见 src/result_codec.cpp。readResult 核对版本、来源、摘要、状态和载荷。常规 --output 仍是下文的分析报告。

新信封包含上述字段、input_sha256、producer、checksum。producer 包含 build（64 位小写十六进制源码摘要）、pfl_version（1）、max_candidates、repair_depth、horizon_days、timeout_ms、max_iterations。预算必须与载荷 search 相符。checksum 是删除该字段后 Qt 6.12 Compact JSON 的 SHA-256 小写十六进制。摘要可发现损坏，不能证明二进制身份或真实性。绑定新路径时仅变更 source 并重算 checksum。

旧版严格六字段信封 result_schema_version=1、engine=planforge-0.1.0-pfl1，没有 producer 和 checksum。可读取、归档与重新展示，来源显示「未知（旧版）」，再导出保持 v1。旧客户端无法打开 v2。历史的 producer 不随 present 改变，展示构建来自当前已核验的 view.protocol.engine_build。当前 GUI 要求同包 CLI 协议完全相符。历史求解构建不同或未知不单独阻止查看和批准，当前结果仍须匹配工程路径、业务输入与合法状态，基准仍走 importBaseline 的来源、活动匹配和确认流程。

input_sha256 为去除注释、工程名称、来源、编辑目录的规范 PFL（含展开关系与基准）加 maxCandidates、repairDepth、maxIterations、horizonDays、timeoutMs 的斜杠分隔十进制串的 SHA-256 小写十六进制。原文件字节用于保存冲突检查。删除结果后可直接从 PFL 重算。

--json 时标准输出恰为一份 UTF-8 JSON，错误也如此。未指定时错误 JSON 发往 stderr。solve、validate、explain、compare 成功或返回业务状态时默认输出 JSON，--output 指向结果文件，附带 --json 会再向 stdout 输出同一结果。format 默认输出规范文本，--json 时封装为 pfl 字符串，指定 --output 仍写纯文本。--help 和 --version 的 JSON 含 message。

|退出码|status 和含义|
|---|---|
|0|valid、feasible 或 compared，格式化成功亦为 0|
|10|partial，保留部分计划和待排原因|
|11|infeasible，至少一项固定需求超过所有已知容量上限，证据仅针对该任务|
|12|invalid，硬约束校验失败或预算内尚无可用候选，查看 termination_reason|
|13|diagnostic，允许超额分析|
|14|cancelled，引擎检查点响应 SIGINT，平台控制台转发取决于宿主|
|2 / 3 / 4 / 5|error，依次为参数、I/O 或编码、输入、运行异常|

## 求解

普通施工示例沿用结果契约 v1。无需共享班组或独立施工时，任务 crew_id 可为空，仍可有完整 forecast。旧 work 省略班组字段且空池时 validate 成功，solve 返回 10。检查 pending_task_ids、任务 pending_reason 和 NO_SKILLED_CREW。部分排程的 summary.forecast_finish 为 null，scheduled_subset_finish 只描述已排子集。新建策略不增加求解输出字段。

- result_schema_version 和 input_format_version 为整数 1。status 为上表英文小写。publishable 仅 feasible、partial 为真，不触发保存。complete 取引擎 isComplete。project 含 name、start、data_date、objective。时间字符串遵循 PFL，缺值 null。site_timeline 保留引擎的原始文本数组，文本内时间可能带 UTC 容器标识。
- summary 含 scheduled_leaf_count、pending_leaf_count（均含事件，不含汇总），scheduled_subset_finish 为所有已有日期的末级项最晚完成时间，含事实，空集为 null。forecast_finish 仅在 complete 时取该值。取消任务本身无预测。
- tasks 按活动整数编号排序。每项有 id、name、kind（activity/event/summary）、execution_status、event_status、actual、forecast、summary_span、crew_id、productive_intervals、occupancy、material_reservations、pending、pending_reason、reason、historical_conflicts、violations。后两项为消息数组。无原因时空串。explain 只返回选中项，附 predecessors 数组，记录直接 FS 前序、lag_days、calendar 与 category；全局统计不变。
- 普通活动 actual 含 start、finish、completed_quantity、crew_id、work_intervals、occupancy，未知状态保留 unknown 和空值。已发生事件 actual 仅含 time。其他事件和汇总 actual 为 null。forecast 只来自引擎 forecast，含 start、finish、remaining_minutes；无预测为 null。summary_span 仅汇总有日期时有效。crew_id 为预测班组。
- 区间为 {start,finish}，占用为 {resource_id,intervals} 数组，预留为 {material_id,quantity} 数组，单位沿用输入材料。空数组表示无记录。实际占用与预测占用独立。pending_task_ids 和 impossible 为编号数组。全局 violations、historical_conflicts 为 {task,message} 数组，task 为 null 表示工程级。
- diagnostics 为 {code,severity,message,file,line,column,length,section,entity_id} 数组，详见 [语言规范](LANGUAGE_SPEC.md)。输入错误无 tasks，不输出部分解。

### 搜索终止与冲突

v1 增量字段保留既有退出码。candidate_count 为开始构造的候选数，verified_count 为完成独立校验的次数，包含被拒绝的候选。提前回滚或中断的尝试不计入后者。超载模式仅放宽非通道、非作业面的容量上限，其他硬约束违规优先返回 invalid。历史异常与预测违规独立。实际占用对象新增 demand，旧输入默认 1。

| termination_reason | 含义 |
|---|---|
| completed | 已完成预定启发式搜索，状态仍以 status 为准，无最优性证明 |
| unresolved | 有未满足的前置、材料、空间、班组或现场条件 |
| search_exhausted | 已尝试的顺序和窗口仍有任务无法安排，无全局不可行证明 |
| task_capacity_gap | 见 impossible 数组中的任务 |
| no_valid_candidate | 没有通过硬约束校验的候选 |
| candidate_limit / iteration_limit / horizon_limit / timeout | 达到候选、检查点、日期范围或墙钟上限，保留预算内已验证的最佳结果 |
| cancelled | 取消并放弃候选，不发布 |

任务的 conflicts 数组记录本次保留候选中的未排冲突。code 可为 CAPACITY、DEMAND_EXCEEDS_CAPACITY、RESOURCE_WINDOW、RELEASE_PENDING、OPEN_HOLD、UNRESOLVED_RELEASE、RELEASE_TOO_EARLY、RETAINED_RESOURCE、CREW_CONTINUOUS_WINDOW、ACTIVATION_PENDING、NO_SKILLED_CREW、MATERIAL_SHORTAGE、SPACE_WINDOW、EVENT_PENDING、PREDECESSOR_PENDING 或 CONDITION_UNRESOLVED。resource_id、material_id 及 window 的 start、finish 可空。blocking_tasks 含相关活动或事件编号，可用于重试定位，不构成全局证明。已排任务不携带其他候选的冲突。

## 比较

成功比较退出 0，即使某侧不可发布。baseline 与 alternative 含各自状态、统计、待排及异常。added、removed 按稳定 ID。task_changes 每项含 id 和 changes，各变化字段列出 before、after。fact_changes 按实体和记录列出变更，重复账本保留 count。assumption_changes 含去除现场事实和来源元数据后的规范字段记录 record 与次数变化 count_delta，含名称等展示设置，不能据此推断因果。

finish_delta_ms 为备选减基准的自然毫秒，正值代表较晚。任一侧无完整日期、任务范围、工程起点、基准日、项目日历或事实不同均返回 null，comparison_limits 给出原因代码。事实不一致另有 warning。无变化返回空数组。

## P1 增量字段

沿用 v1 的 ID、时间和退出码。上面的文件位置诊断用于输入错误。求解结果中的 diagnostics 是结构化校验记录，历史异常用 warning，预测违规用 error。原有 violations、historical_conflicts、reason、pending_reason 和 site_timeline 仍可供显示。

### 从限制到控制链

- tasks[].constraints 列出所选排程的限制。driving_constraints 只含其中 binding=true 的项。绑定表示该限制给出的可开工时刻与实际选中的预测开始相同。可以有多个同时绑定的条件。DRIVER_UNKNOWN 表示现有证据不足，不能推定零时差。
- code 包括 FS、PROJECT_START、EARLIEST_START、DATA_DATE、RESUME、PLANNED_EVENT、MATERIAL_READY、SPACE_READY、RESOURCE_AVAILABLE、ACTIVATION、CAPACITY、WORK_CALENDAR、RESOURCE_CALENDAR、CREW_CALENDAR、CREW_REST。新增待排码含 RESOURCE_DISABLED、RESUME_UNKNOWN、DATA_DATE_REQUIRED、REMAINING_UNKNOWN、PLANNED_BEFORE_BOUND。
- 每项含 task_id、severity、resource_id、space_id、material_id、flag、state、blocking_tasks、event_id、window、required、available、source、binding。source 取 fact、forecast、mixed 或 unknown。release_at 是释放或原始边界，ready_at 是考虑阶段偏移和工作日历后的开工边界。缺失的值为 null。各约束可能重叠，未做反事实重算，delay_minutes 固定为 null。
- conflicts 是保留候选的未排冲突。pending_roots 按冲突阻塞关系回溯待排根任务，downstream 列出受影响的待排后继。无可识别根的环返回空数组。search.attempt_conflicts 按 candidate 和任务编号保存尝试记录，不能据此给已排任务连控制边。
- control_chain.task_ids 从最晚结束的末级项沿绑定证据回溯，含父级。部分计划仅针对已排子集。method 为 binding_constraints，float_calculated 为 false，未证明 CPM 关键路径、总时差或自由时差。
- timeline 按时间、实体编号、任务编号、种类稳定排列，未定时间在前。材料种类为 opening、received、consumed、expected、pending、demand、reserved。quantity 是该行原始数量，正负方向由 kind 决定。demand 只记录需求，不重复扣减预留。space 行记录 flag、state。task_id 表示来源任务或事件。预计到货仍属预测。
- resource_usage 以每个资源首段至末段预测占用为窗口，含实绩延续至未来的占用。peak 为同时占用量峰值。load_hours 和 capacity_hours 分别是需求量与名义容量对自然小时的积分，按逐日容量切分。utilization 为前者除以后者，无窗口或分母为零返回 null。这个口径含非工作时段，不能当作工人出勤率。binding_count 是该资源绑定条件的出现次数，供筛查瓶颈。

例如执行 `planforge-cli explain tests/fixtures/engine/phase.pfl --task T2 --json`，下列字段来自 driving_constraints 第一项。T2 只在末尾一小时需要吊车，09:00 即可开始准备。

```json
{
  "task_id": "T2",
  "code": "CAPACITY",
  "resource_id": "E1",
  "blocking_tasks": ["T1"],
  "window": {"start": "2026-11-02T11:00", "finish": "2026-11-02T12:00"},
  "release_at": "2026-11-02T12:00",
  "ready_at": "2026-11-02T09:00",
  "required": 1,
  "available": 0,
  "source": "forecast",
  "binding": true,
  "delay_minutes": null
}
```

### 目标与搜索

objectives.scheduled、pending 只数未取消末级项。pending_penalty 是待排优先级的有符号和，先比较个数。forecast_finish 仅用于完整可行方案。scheduled_subset_finish 含已确定的事实。start_deviation_ms 和 finish_deviation_ms 是有基准日期的预测项相对上次计划的绝对偏差总和。crew_changes 只比较同时有旧班组与预测分配的任务。没有对应基准返回 null。

switches 按每个班组的预测开工时间和任务编号排序，取最小物理作业面 ID，含兼作作业面的通道。无作业面时以父任务为代理，再缺失时统计同工种 FS 交接，location_proxy 标记是否用过代理。crew_idle_ms 是各班组首末工作区间之间的可用空档之和，按区间并集、班次、休息日、资源例外、每日上限及连续工作后的强制休息日计算，无班组区间为 null。late_days 只在有 required_finish 且完整时计算，取超过截止日的自然天数，提前完成为 0。

search.requested 是请求策略，strategy 为入选候选的生成策略，selected_candidate 从 1 开始。fallback_reason 可为 no_baseline、incomplete、conflict_repair、alternate_strategy。finish_cost_ms 为相对本次已校验最快完整候选的自然毫秒代价。max_candidates、repair_depth、max_iterations、timeout_ms、horizon_days 是预算，elapsed_ms 是观察值。确定性比较忽略 elapsed_ms。

compare 的 objective_deltas 与 finish_delta_ms 方向相同。全局比较受限时各差值为 null。objective_limits 单列指标受限原因，含基准、作业面口径或截止日不同及指标不适用。两侧保留绝对目标值和搜索状态。

## 渐进排程 P1 的可选分析字段

`solve` 和 `explain` 的 JSON v1 新增以下字段。历史结果可以缺省，二进制排程快照版本不变。

| 字段 | 含义 |
| --- | --- |
| summary.defined_resource_ids | 工程资源编号数组，仅表示定义 |
| tasks[].bound_resource_ids | 显式固定需求的资源编号数组，不含技能自动分配 |
| tasks[].shared_crew_required | 布尔值，表示末级活动是否要求共享班组 |
| tasks[].duration_mode | 普通末级活动的 fixed、physical、quantity 或 estimate |

核对预测分配和占用请读 crew_id 和 occupancy，历史记录读 actual。待排查看 pending_reason、conflicts 及 blocking_tasks。容量竞争导致的顺延可在 driving_constraints 查看。estimate 的 forecast.remaining_minutes 为有效分钟。compare 通过规范化计划记录在 assumption_changes 中比较模式和产量等假设。

## 渐进排程 P2 的可选字段

沿用 v1。缺少以下字段表示“该版本未提供”。空数组表示已报告且没有记录。

- summary.activity_count 为所有非事件末级任务数（包含已取消），event_count 和 summary_count 单列。shared_crew_activity_count 和 resource_activity_count 分别统计其中要求共享班组和关联固定资源的任务，可重叠。material_count 为材料定义数，space_rule_count 为含默认限制的前提条数。计数仅表明建模范围。仅 explain 单项时，摘要仍按全工程计数。
- tasks[].materials 每种材料一项，含 material_id、unit、demand、consumed、remaining。剩余量按总需求扣除全部实耗，下限为零。实际预留仍读 material_reservations。任务取消后可有历史消耗和未执行需求。可供时刻或缺口查 constraints 和 conflicts 的 MATERIAL_READY、MATERIAL_SHORTAGE。
- tasks[].space_requirements 含 space_id、flag、required、implicit。implicit=true 为已跟踪封闭或保护的默认限制。manual_remaining_minutes 是人工填写的剩余分钟，无覆盖为 null。
- 有基线时 tasks[].previous_plan 含 start、finish，start_delta_ms 和 finish_delta_ms 为预测减旧计划的自然毫秒数。无预测时为 null。变更检查不锁定未来日期。
- compare.retained 为两侧都有的 ID。task_changes.changes 可增加 driving_constraints 的 before / after。ID 相同不保证业务含义相同，绑定变化也不单独证明因果。
- summary.sessions 为工程工作时段字符串数组，resource_leveling 为容量处理模式，generated_dependency_count 统计模板生成关系，material_activity_count 为有预测材料需求的末级任务数。explain 的 predecessors 增加 source 和 generated，后者标识模板关系。

## 渐进排程 P2.1 的范围证据

summary.scope 和非事件末级任务的 tasks[].scope 采用相同的六个键。crew 表示按工种选择的共享班组，resource 表示固定资源（作业面单列），space 表示作业面及空间前提，material 表示材料需求，event 表示直接前置、启停、释放、移交或到货事件，time 表示日历、数据日期、任务最早开工和复工时间。

- 每组 objects 为已声明对象数。时间按工程日历、数据日期和各任务的时间条件分别计数。linked、binding、blocked 是有关联、有绑定证据、有直接冲突的非事件末级任务数，各自按任务去重，可重叠。unused_ids 列出未直接关联的对象，动态匹配的 crew 不报告此字段。
- 任务组值 absent 表示未建模，unlinked 表示已声明但未关联，linked 表示已关联，binding 表示本次有绑定证据，blocked 表示有直接冲突，unknown 表示有链接但驱动未知。发生重叠时冲突先于绑定。绑定仅表示可开工时刻与本次计划一致，不能据此估算移除此条件可节省多少时间。核对具体对象请读 driving_constraints、conflicts、pending_roots 和 downstream。
- 历史报告缺少 scope 时显示“该版本未提供”。计数范围与 activity_count 一致，汇总与事件另列。部分计划的 forecast_finish 仍为空，float_calculated=false 仍表示未计算 CPM 时差。

## 施工方式扩展

已排预测任务可带 method、method_name、method_source、effective_minutes、effective_trade。工程量驱动还带 effective_productivity、effective_efficiency。method_source 取 auto、preferred、locked 或 actual，preferred 表示符合偏好。actual_method 单独记录事实，完工不回填预测。待排任务没有 method。旧结果缺少字段时显示“未记录”。

任务的 method_alternatives 列出各方式的状态、已记录尝试次数，以及存在完整方案时的最早项目完工时刻。selected 表示入选，actual 表示实绩固定，excluded_by_actual 和 excluded_by_lock 表示硬约束排除。untried 表示未尝试，unrecorded 表示证据截断。conflict_observed 仅说明尝试中出现过冲突，later_project_finish 表示有记录的相关完整方案均比入选项目完工晚，tried 不推断落选原因。

search.combinations 为实际尝试的不同组合数。method_attempts 用 candidate 关联 attempt_conflicts，methods 为尝试的任务到 XM 映射。可发布候选记录 pending，完整方案记录 project_finish（工程民用时刻）。保留前 128 个候选且最多 100000 个任务方式对，未记录的尝试不推算原因。多项变化时仅比较整体结果。compare 在 task_changes 中列出方式和参数差异。

外层信封与 schedule_v1 键沿用原约定。新写入的二进制载荷内部版本为 3，读取器仍接受旧版 1 和 2。v3 将入选方案的 causes 按完整记录去重，每项任务保存有序索引，保留重复次数、阻塞编号、绑定、时刻和来源。发布前解码并核对持久化字段，载荷上限保持 64 MiB，越界索引、损坏数据及过大的集合均拒绝。旧客户端需升级后才能读 v3。输入摘要覆盖所有方式、需求、策略、基准和实际方式，修改未胜出项同样使结果过期。

### 证据完整性

search.dropped_conflicts 只统计被丢弃的历史冲突记录。正值表示截断，已知为零时省略，旧二进制版本无法确认时输出 null。获选证据保存在任务自身。method_alternatives 的 untried 表示组合映射覆盖全部已尝试候选且未出现该方式，unrecorded 表示组合记录不全，无法断定是否尝试。仅截断冲突不会令完整的组合映射失效。
