# 数据库测试逐项核对

参考为 MM `tests/test_scheduler.py` 的 `DatabaseTests`，共 42 项。
2026-11-02 源文件 SHA256：`274197edc3d114100bead65decc2903bb2fe002505bb47c572d6e509521e744f`。

下表记录已检查的结果断言，不能仅凭测试函数存在或样本数推断覆盖。
`D` 为 [DatabaseTests](../tests/database_tests.cpp)，`C` 为 [DatabaseContractTests](../tests/database_contract_tests.cpp)，`P` 为 [ProjectTests](../tests/project_tests.cpp)。`S` 为 [原版实际调用对照](../tests/scheduler_parity_tests.cpp)，样本保留完整原测试名称；它覆盖计算输入输出，不单独证明 CRUD。

| 原版测试名 | C++ 证据 | 已核对的结果 |
| --- | --- | --- |
| `test_event_instance_status_and_time_are_saved` | C.eventsAndBusinessRelationMetadata | 实际发生状态、14:30 时间原样读取 |
| `test_dependency_keeps_business_category_and_lag_calendar` | C.eventsAndBusinessRelationMetadata | 验收类别、工作日间隔及约束总览的时间/事件项 |
| `test_resources_are_attached_to_tasks_and_cascade` | C.resourcePartitionsSkillsAndDeleteCascades | 绑定设备与作业面，删除设备只移除相应占用 |
| `test_spatial_objects_and_operational_resources_are_separate` | C.resourcePartitionsSkillsAndDeleteCascades | 空间集合恰为作业面/通道，运营集合恰为班组/设备/检查人员 |
| `test_crew_can_have_multiple_trade_skills` | C.resourcePartitionsSkillsAndDeleteCascades | 两个工种能力完整保存和读取 |
| `test_crew_calendar_exceptions_are_saved_and_cascade` | C.resourcePartitionsSkillsAndDeleteCascades | 日期、休息状态、说明、资源日历映射及删除班组级联 |
| `test_path_network_route_generates_segmented_logistics_tasks` | P.routeCreatesSequentialLogisticsAndHonorsClosures；D.workflowStorageMatchesReference | 分段物流、15/10 分钟工期、路径占用、物流类别 FS、顺序日期；全表数据对照 |
| `test_path_segment_calendar_is_attached_to_access_resource` | C.dynamicPathMetadataAndCalendarReachScheduling | 封路说明、通道资源日历及验收活动顺延至次日 |
| `test_path_can_be_workface_with_dynamic_lifecycle` | C.dynamicPathMetadataAndCalendarReachScheduling | 作业面标记、启停日期/事件、关闭占用和通行折减 |
| `test_unavailable_route_uses_configured_alternative` | C.fixedAvailabilityChoosesConfiguredAlternative | 固定开放日期未到时采用备用路线及其路段 |
| `test_task_rejects_manually_assigned_crew_resource` | D.eventsResourcesAndDependencies | 手动绑定班组失败，事务不留下任务 |
| `test_unclassified_crew_is_not_an_automatic_candidate` | C.unclassifiedCrewAndPersistedAutomaticAssignment；S 同名场景 | 无能力班组不参与，任务待排且说明缺少能力 |
| `test_calculated_crew_assignment_is_saved_as_schedule_result` | C.unclassifiedCrewAndPersistedAutomaticAssignment | 补充能力后自动派班，结果、历史读取、任务展示均返回同一班组 |
| `test_schedule_runs_preserve_results_and_can_be_selected` | C.historyMetadataSelectionAndResultIsolation | 两版日期/原因隔离、版本选择、名称、结果数、基准日及原历史策略文本 |
| `test_legacy_task_schedule_columns_are_migrated_then_removed` | C.legacyResultsMigration；D.referenceParity | 旧结果归档后移除旧列，完整/部分/仅原因/空值及已有历史共存；重复打开不重复导入 |
| `test_crud_and_dependency_cascade` | C.eventsAndBusinessRelationMetadata；D.transactionsAndVersionHistory | 删除前置任务级联关系及结果，保留其他任务/历史 |
| `test_old_dependency_table_is_migrated` | C.oldSettingsAndRelationshipSchemaUpgrade；D.referenceParity | 早期四列关系表升级到包含间隔及单位的新结构 |
| `test_existing_workday_lags_are_preserved` | C.reopeningPreservesExplicitWorkdayLag | 重开后 7 工作日间隔、端点不变 |
| `test_old_settings_table_gets_weekend_mode` | C.oldSettingsAndRelationshipSchemaUpgrade | 旧计划名称/起点保留；新增默认值正确；所有新设置可写回并重开 |
| `test_dependency_can_be_edited` | C.eventsAndBusinessRelationMetadata | 修改后继、SS 类型与 5 日间隔 |
| `test_task_can_be_dragged_between_hierarchy_levels` | D.taskLifecycleAndInheritance | 同级次序、父级变更、拒绝父级移入后代、移回顶层；另有原生窗口验证 |
| `test_task_with_dependencies_cannot_become_drop_parent` | D.eventsResourcesAndDependencies | 已参与关系的任务不能被直接转为汇总父级 |
| `test_task_segments_are_not_forced_into_an_internal_chain` | C.splitInheritsNoiseTradeAndKeepsIndependentSegments | 分段只保存独立子任务，不产生内部工艺关系 |
| `test_noise_flag_is_saved_and_inherited_by_segments` | C.splitInheritsNoiseTradeAndKeepsIndependentSegments | 每个分段均继承噪音标记 |
| `test_migration_removes_only_legacy_internal_segment_chain` | C.legacyInternalChainRemovalIsSelective | 清理旧同工序零间隔 FS，保留跨工序关系和不同类型关系 |
| `test_trade_is_saved_and_inherited_by_segments` | C.splitInheritsNoiseTradeAndKeepsIndependentSegments | 分段继承工种，单段可改，显式应用到后代时更新全部 |
| `test_task_can_be_split_below_one_day_per_segment` | D.splitAndFlowPreserveConstraints；S 同名场景 | 16 段各 300 分钟；原样本排程起止对照 |
| `test_split_task_migrates_existing_dependencies` | D.splitAndFlowPreserveConstraints | 进入接首段、离开接末段，保留 SS/FF、间隔和单位，未增加额外关系 |
| `test_editing_summary_redistributes_duration_to_segments` | D.taskLifecycleAndInheritance；S 同名场景 | 修改总工期后平均重新分配并继承约束日期；原样本排程对照 |
| `test_summary_start_constraint_updates_all_descendants` | C.nestedStartConstraintsPropagateAndClear | 孙级、已有、新增、移动后任务均继承日期；清空日期也向下传播 |
| `test_editing_one_segment_updates_displayed_summary_total` | D.editingOneSegmentUpdatesDisplayedSummaryTotal | 960→840 分钟；仅改汇总名称不重分配 120/240/240/240 分钟 |
| `test_flow_relations_allow_real_resource_or_constraint_gaps` | C.flowKeepsRealResourceGapsAndDeletesWholeGroup；S 同名场景 | 7 自然日逐段关系允许实际间断，不强制同工序连续 |
| `test_entire_flow_relation_group_can_be_found_and_deleted` | C.flowKeepsRealResourceGapsAndDeletesWholeGroup | 从任一关系找到完整组并删除 |
| `test_process_library_generates_instance_relation_in_same_scope` | C.processScopeAndManualPriority | 两个不同范围各自匹配，不交叉；模板来源 ID 和间隔保留 |
| `test_process_library_matches_corresponding_segments_without_internal_chain` | P.processRulesPairSegmentsWithinScope | A1→B1、A2→B2，重复同步不累积，不产生同工序链 |
| `test_process_sync_preserves_manual_relation_and_manual_wins_duplicate` | C.processScopeAndManualPriority；D.workflowStorageMatchesReference | 手工 SS 保留且优先；其他范围仍正常继承 |
| `test_process_library_rejects_template_cycle` | C.processScopeAndManualPriority；P.workflowRulesAndDeletion | 拒绝三节点及双节点模板循环 |
| `test_deleting_process_template_unassigns_tasks_and_removes_generated_relations` | P.workflowRulesAndDeletion；D.workflowStorageMatchesReference | 解除模板关联、清理继承关系/规则、保留业务任务及手工关系 |
| `test_work_template_creates_complete_task_and_event_instance_chain` | C.completeWorkTemplateChainAndRuleRebuild | 五步骤任务/事件、角色相关类型、各工期、自然养护、待确认事件、来源 ID、实例和约束日期 |
| `test_work_template_step_rule_change_rebuilds_existing_instances` | C.completeWorkTemplateChainAndRuleRebuild；P.workflowRulesAndDeletion | 删除规则清理已有实例关系，重加不同类型/单位可重建 |
| `test_custom_trade_color_and_name_are_project_editable` | P.settingsCalendarAndTrades；D.workflowStorageMatchesReference | 改名同步任务/班组/模板/步骤，颜色及全部数据库行对照 |
| `test_used_trade_cannot_be_deleted` | P.settingsCalendarAndTrades | 在用工种及默认杂工禁止删除，未用自定义工种可删 |

本轮额外迁移矩阵覆盖完整旧列、只有原因、部分起止、空旧值、已有当前版本、只有历史无当前版本；导入遇到不存在的旧班组引用时验证整笔回滚，旧列和旧值不丢失。

已有历史与旧列共存时，原 Python 会直接删除旧列而不归档其中结果。C++ 明确修复该数据保留边界：保持当前版本，旧列内容另存“迁移前旧版结果”；没有当前版本时以导入结果作为当前。此差异遵守迁移不得静默丢失业务数据的要求，未更改原 Python 或原业务库。

以上覆盖原版 42 项的已知契约，不等于验证了任意手工损坏的数据库、所有 SQLite 历史版本或未经测试的平台。其他日历/排程/界面测试及平台状态见 [迁移计划](MIGRATION.md) 和 [验证记录](VALIDATION.md)。

C++ 派生结果扩展 `task_schedule_results.productive_intervals` 是可空 JSON 时段记录；旧版本 NULL 表示没有精确记录，已知空数组与 NULL 分开。参考字段快照仅排除此新增列；新列的建库/旧库升级、秒与毫秒精度、版本隔离、非法时段事务回滚、损坏 JSON 拒绝、重开和基准日冻结都有独立断言。
