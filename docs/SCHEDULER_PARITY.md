# 排程测试逐项对应

2026-11-04 逐行核查另增加 16 个真实参考调用，分别覆盖小数间隔链和关键路径 60 秒判定边界。连同下列原 69 个调用共 85 个，由同一测试程序执行，具体生成方式及修正见 [LINE_REVIEW.md](LINE_REVIEW.md)。下表仍保留原测试的既有编号与映射。

2026-11-03 核对原版 SchedulerTests 的 49 项测试。源文件 SHA256：`274197edc3d114100bead65decc2903bb2fe002505bb47c572d6e509521e744f`。

表中数字为 tests/fixtures/scheduler.json 的一基序号，由 scheduler_parity_tests 每次运行全部执行。48 项原测试的实际计算调用已采集；剩余排序规则通过任务表及横道图的 GUI 回归单独验证。

对照不只检查函数是否存在：schedule 比较完整日期映射、原因文字和班组分配；critical 比较关键任务、工艺控制边和资源/事件驱动边；crew 比较工作时段明细；拒绝输入的样本必须抛出异常。原测试对这些调用结果的结果断言均落在比较范围内。类型化结果的完整性、待排末级任务集合及模型入口一致性另由 core_tests 验证。

| 原测试 | C++ 运行证据 |
| --- | --- |
| `test_critical_path_follows_only_driving_relations` | 31 (schedule), 32 (critical) |
| `test_critical_path_includes_driving_exclusive_resource_chain` | 33 (critical) |
| `test_critical_path_excludes_resource_predecessor_with_real_float` | 30 (critical) |
| `test_critical_path_reports_resource_activation_as_driving_relation` | 34 (critical) |
| `test_constraint_can_break_critical_predecessor_chain` | 14 (schedule), 15 (critical) |
| `test_four_relationship_types` | 44 (schedule) |
| `test_cycle_is_rejected` | 35 (schedule, rejects input) |
| `test_summary_dates_cover_children` | 65 (schedule) |
| `test_relationship_lag_counts_calendar_days` | 54 (schedule) |
| `test_flow_lag_counts_calendar_days_including_weekends` | 43 (schedule) |
| `test_lag_respects_calendar_exceptions` | 46 (schedule) |
| `test_fractional_tasks_continue_within_one_day` | 45 (schedule) |
| `test_shared_resource_serializes_independent_activities` | 61 (schedule) |
| `test_recalculation_preserves_previous_exclusive_resource_order` | 53 (schedule) |
| `test_stable_resource_order_never_overrides_process_dependency` | 62 (schedule) |
| `test_earliest_goal_can_rebuild_previous_resource_order` | 40 (schedule) |
| `test_continuity_goal_can_wait_for_predecessor_crew` | 20 (schedule) |
| `test_continuity_goal_finishes_one_task_group_before_switching` | 21 (schedule) |
| `test_continuity_goal_prefers_group_over_shortest_project_finish` | 22 (schedule), 23 (schedule) |
| `test_continuity_does_not_backfill_other_group_between_released_segments` | 18 (schedule) |
| `test_continuity_keeps_parallel_crews_on_independent_segments` | 24 (schedule) |
| `test_continuity_does_not_spread_pending_event_to_other_groups` | 19 (schedule) |
| `test_continuity_preserves_process_chain_that_requires_switching` | 25 (schedule) |
| `test_crew_daily_hour_limit_extends_task` | 28 (schedule) |
| `test_crew_consecutive_day_limit_inserts_rest_day` | 27 (schedule) |
| `test_resource_overload_mode_keeps_parallel_tasks_and_warns` | 56 (schedule) |
| `test_status_date_freezes_prior_work_and_floors_remaining_work` | 63 (schedule) |
| `test_crew_required_task_waits_when_no_matching_crew_exists` | 29 (schedule) |
| `test_pending_event_blocks_successor` | 49 (schedule) |
| `test_planned_event_gates_working_task` | 51 (schedule) |
| `test_scheduler_automatically_assigns_matching_crew` | 57 (schedule) |
| `test_crew_calendar_day_off_delays_assigned_task` | 26 (schedule) |
| `test_actual_crew_work_intervals_follow_crew_calendar` | 13 (crew) |
| `test_path_segment_calendar_closure_delays_logistics_task` | 48 (schedule) |
| `test_dynamic_workface_waits_for_activation_event` | 38 (schedule), 39 (critical) |
| `test_pending_workface_activation_blocks_task` | 50 (schedule) |
| `test_disabled_path_blocks_assigned_task` | 37 (schedule) |
| `test_construction_can_share_or_close_a_traffic_path` | 16 (schedule), 17 (schedule) |
| `test_scheduler_prefers_crew_that_can_finish_before_day_off` | 59 (schedule) |
| `test_scheduler_spreads_parallel_tasks_across_matching_crews` | 60 (schedule) |
| `test_scheduler_keeps_crew_continuous_on_same_workface` | 58 (schedule) |
| `test_different_resources_can_run_in_parallel` | 36 (schedule) |
| `test_resource_capacity_allows_two_parallel_activities` | 55 (schedule) |
| `test_elapsed_wait_can_start_after_working_finish` | 41 (schedule) |
| `test_noisy_elapsed_task_is_forced_off_rest_days` | 47 (schedule) |
| `test_project_can_ignore_noise_calendar_restriction` | 52 (schedule) |
| `test_explicit_constraint_can_start_before_project_fallback` | 42 (schedule) |
| `test_successor_follows_early_constrained_chain_before_project_fallback` | 64 (schedule) |
| `test_tasks_sort_by_calculated_start_with_undated_last` | ui_tests.taskAndGanttRowsSortWithinHierarchyWithUndatedLast |

三种策略的关键区别保留：stable 延用已形成的资源顺序；earliest 比较可行候选的项目完成时间；continuity 在不改变硬约束的前提下优先减少班组组间切换，再比较完成时间。连续策略允许晚于穿插方案完工，七个显式 continuity 调用分别覆盖等待原班组、组内优先、目标权衡、释放段不回填、并行班组、待发生事件隔离及必要的跨组工艺链。另有两个 earliest 和 53 个 stable 调用；这些计数仅限 62 个 schedule 样本，不能取代样本结果比较。

已记录的修复差异：仅事件汇总允许零合计工期；旧任务派生结果与历史版本共存时保留旧值；连续工作前插边界及按版本精确工作时段。详见 VALIDATION.md，不修改原 Python 或伪造参考结果。
