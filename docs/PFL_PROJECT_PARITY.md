# PFL 工程字段与迁移边界

桌面编辑使用现有 PFL v1。原生自动排程与树层级偏好按路径写入 QSettings，旧归档中的开关不自动导入。原生结果归档包含输入快照，独立于 PREVIOUS_PLAN 和旧库历史。参见[原生 GUI 对照](NATIVE_GUI_PARITY.md)。

以 f37811b 的 schema.inc、database.cpp 增量列和 imported_plan_preferences 为准。迁移目录内 project.pfl 可独立使用。legacy.json 按原表、原列保留升级前的一致性副本中的行，包括空值、时间戳和旧版额外列，二进制列为带 base64 键的对象。归档只供核对。下表中的原表字段在归档中仍可查到。

|源表和列|工程含义与转换|
|---|---|
|schedule_settings.id, plan_name, project_start, required_finish, status_date, optimization_goal, crew_max_daily_hours, crew_max_consecutive_days, resource_leveling_mode|单例 id=1。PROJECT 的 name、start（首班起点）、required_finish、data_date、objective、同名工时与连续日限制、resource_leveling|
|schedule_settings.weekend_working, ignore_noise_restrictions, work_sessions, overtime_lunch, overtime_night, overtime_holiday|由 ProjectSettings::calendar 展开成 CALENDAR 的 workdays、ignore_noise、sessions 和有效例外。原始加班开关及被覆盖的例外仅归档|
|schedule_settings.auto_recalculate, view_expansion.view_name, visible_levels|界面偏好，仅归档|
|calendar_exceptions.exception_date, is_working, name|CALENDAR_EXCEPTIONS 日期、working、name|
|trade_definitions.name, color, sort_order|TRADES 同名字段，仅用于编辑和显示|
|tasks.id, parent_id, name, trade, duration, duration_days, duration_minutes, task_type, event_status, event_time|TASKS 或 EVENTS，T 或 EV 加原编号。parent、name、trade、duration（旧日数经旧读模型换算分钟）、type、status、time|
|tasks.has_noise, calendar_type, priority, constraint_start, sort_order, manual_order, independent_crew, crew_occupancy, notes, spatial_occupancy_mode, traffic_reduction|noisy、calendar、priority、earliest、sort_order、manual_order、independent_crew、crew_occupancy、notes、spatial、traffic_reduction。汇总和事件不适用的列只留归档|
|tasks.process_template_id, work_template_step_id, template_instance_id, route_template_id|process、step、instance、route。工作实例根引用自身|
|tasks, resources, process_templates 的 created_at, updated_at|审计时间，仅归档|
|dependencies.id, predecessor_id, successor_id, relation_type, lag_days, lag_unit, constraint_category, source_type, template_relation_id, work_template_step_relation_id|仅支持末级 FS。显式关系以端点对标识，保留 lag_days、calendar、category、source。模板派生关系由规则 ID 与实例生成，旧行 id 只归档。非 FS 阻断迁移|
|resources.id, name, resource_type, capacity, enabled, notes|RESOURCES 原数字 ID 按类型加 C/E/S/R 前缀，type 与其余同名属性|
|task_resource_demands.task_id, resource_id, demand_amount, occupancy, phase_minutes, release_event_id|REQUIREMENTS 任务和资源引用、demand、occupancy、phase_minutes、release|
|crew_skills.resource_id, trade|RESOURCES.skills|
|crew_calendar_exceptions.resource_id, exception_date, is_working, name, daily_capacity|RESOURCE_AVAILABILITY 的资源、日期、available、name 和 RESOURCE_CAPACITY.capacity|
|process_templates.id, name, default_trade, notes；process_productivity.template_id, unit, hourly_rate, efficiency|PROCESSES 的编号、name、trade、notes，按 template_id 合并 unit、productivity、efficiency|
|work_template_steps.id, template_id, name, task_type, role, default_trade, duration_minutes, calendar_type, has_noise, event_status, sort_order, notes|WORK_STEPS 编号、process、name、type、role、trade、duration_minutes、calendar、noisy、status、sort_order、notes|
|process_template_dependencies.id, predecessor_template_id, successor_template_id；work_template_step_dependencies.id, template_id, predecessor_step_id, successor_step_id|PROCESS_LINKS 或 STEP_LINKS 的编号、from、to。工作模板由两端所属 process 确定|
|上述两类规则的 relation_type, lag_days, lag_unit, constraint_category|FS、lag_days、calendar、category|
|path_nodes.id, name, node_type, notes|PATH_NODES 编号、name、type、notes|
|path_segments.id, name, from_node_id, to_node_id, direction, travel_minutes, resource_id, notes|PATH_SEGMENTS 编号、name、from、to、direction、travel_minutes、resource、notes。编译时还原资源 pathSegmentId|
|path_segments.is_workface, available_from, available_until, activation_event_id, deactivation_event_id|关联 RESOURCES 的 is_workface、available_from、available_until、activation、deactivation|
|path_segment_calendar_exceptions.segment_id, exception_date, is_available, name|按 segment_id 解析通道资源，写入 RESOURCE_AVAILABILITY 日期、available、name|
|route_templates.id, name, default_trade, notes, alternative_route_id|ROUTES 编号、name、trade、notes、alternative|
|route_template_steps.id, route_id, segment_id, sort_order, reverse_travel, duration_minutes, demand_amount|ROUTE_STEPS 编号、route、segment、sort_order、reverse、duration_minutes、demand|
|activity_execution.task_id, status, actual_start, actual_finish, resume_at, remaining_minutes, completed_quantity, intervals, actual_crew_id|ACTUALS 任务、status、start、finish、resume、remaining_minutes、completed、crew。intervals 写入 ACTUAL_WORK|
|actual_occupancy.task_id, resource_id, intervals, demand|ACTUAL_OCCUPANCY 每个区间及实际数量|
|task_production.task_id, mode, quantity, unit, hourly_rate, efficiency|任务的 mode、quantity、unit、productivity、efficiency，仅工程量模式使用后三组参数|
|space_rules.space_id, flag, value, task_id, confirmed_at, requirement|SPACE_STATE、SPACE_EFFECTS 或 SPACE_CONDITIONS 的空间、标志、布尔值、任务及 at|
|materials.id, name, unit, opening_at, opening_stock|MATERIALS 的 M 编号、name、unit、opening_at、opening|
|stock_entries.material_id, kind, quantity, unit, entry_time, task_id|按 kind 映射 DELIVERIES、MATERIAL_DEMANDS、ACTUAL_CONSUMPTION 的材料、status、quantity、unit、time、来源或任务|
|material_deliveries.id, name, planned_arrival, quantity, unit, notes|旧备忘仅归档，避免计入库存|
|imported_plan_preferences.task_id, start, finish, crew_id, intervals|旧读模型有效偏好写入 PREVIOUS_PLAN 日期、班组、区间|
|schedule_runs.id, created_at, status_date, optimization_goal, name, is_current|历史归档，当前 run 编号写入 source_run|
|task_schedule_results.run_id, task_id, start, finish, crew_id, total_float, free_float, reason_code, productive_intervals, execution_status, forecast_minutes|历史归档。当前参考日期、班组、生产区间进入 PREVIOUS_PLAN|
|schedule_audit.run_id, status, timeline, result_v1；schedule_occupancy.run_id, task_id, resource_id, intervals|历史归档，保留旧二进制审计和占用，无法从缺失输入的旧结果重建当时的工程|

验证入口为 text_tests 的 nativeProject、documentTransaction，cli_tests 的 migrateProject、migrationAndTemplates、wal，以及 pfl_ui_tests。迁移比较规范输入和忽略 elapsedMs 的 ScheduleResult。工程编辑元数据的全部组合尚未逐字段自动验证，保留原库和归档。
