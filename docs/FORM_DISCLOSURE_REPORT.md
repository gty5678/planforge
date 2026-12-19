# Planforge 表单内动态披露与草稿保护｜执行报告

日期：2026-12-19

审查基线：`e0c5f41a3b91aff2a0587a751cb358a8866ae6b9`（main，工作树起点与本次 HEAD 相同）

环境：macOS arm64（Darwin 27.2.1）、Apple Clang、Qt 6.12.0 macOS、CMake 4.4.5、Ninja、Release 预设 `macos`（`build/macos`）；GUI 自动化离屏 `QT_QPA_PLATFORM=offscreen`，隔离 `QSettings` 与临时样例副本。

## 1. 本轮实际修改

- `src/ui/task_dialog.h`、`src/ui/task_dialog.cpp`
  - 资源需求按资源稳定身份维护草稿：`reqStartMinutes_`、`reqFinishMinutes_`、`reqReleaseEvent_`、`reqDemand_`、`reqOccupancy_`，离开当前占用方式时保存，返回时恢复；重建行前保存/恢复稳定行键、行焦点和列焦点；删除“清空控件即不适用”的写回。
  - 重建需求表时按当前方式显示/隐藏阶段分钟与释放事件单元格并收放列；校验不存在/失效/重复记录键，不默认选中第一行；提交校验数量、释放事件并显示字段级原因。
  - 已有记录从 `start/finish` 切到 `full/productive` 等会移除旧参数时，保存前弹出明确影响清单（`requirementImpact`），可取消并保持原记录；通用 `REQUIREMENTS` 表单同步确认、清理废弃分支。
  - 通用 `Form::setApplicable` 与 `setRowVisible` 支持适用性收集；修复适用性谓词未真正调用的问题（隐藏的 crew-only 字段不再夹带进设备记录），并保留每轮提交从编辑开始种子重建候选（`prepareCandidate`）。
  - 任务内定位统一走区段/行键/字段：需求表聚焦具体单元格（隐藏页临时展开但仅在业务适用时开放），材料行支持过滤后定位、缺失或不唯一时报告并留在组级，空间前提/效果使用 `资源#行号` 记录键区分同资源多行，资源选择器与需求表严格分开。
  - 定位失败/缺键/目标删除不猜第一行；离开材料定位或切换页签时恢复原搜索文本；诊断定位与表单摘要共用 `SummaryNavigationItem`。
  - 工期/生产率页按业务方式披露：普通固定工期（含 L5）隐藏工程量、单位、产量周期、综合产量、效率、共享班组占用、同步预览及无关公式；`estimate` 在 L0 即可用，效率默认折叠并有摘要；`quantity` 需要班组生产能力并保留同步门控；`physical` 按 `TimeConditions` 与类型能力开放并解除 `!crew` 连带禁用；等待/养护隐藏生产组并显示自然时间说明；里程碑按事件状态显示时刻并保留转换保护。
  - L2 `TimeConditions` 控制时间类型、日期约束（取消限制即收起编辑器）、噪音限制、工作时段和“更多排程设置”中的优先级摘要；工序同步仅在工序库可用、存在可同步工序且方式支持时出现，切换方式不写工序库。
  - 资源/空间模块门控：`WorkfaceCapacity` 作业面绑定与容量，`PhaseOccupancy` 单独开放时只编辑已有/绑定的占用并给出“先绑定资源”说明，不连带设备/班组新建；`SpaceState` 才显示前提与完成效果及按钮，`TransportPath` 单独开放不连带前提/效果，通行影响仅在任务适用、已选对象为通行区域且 `reduce` 时显示容量输入；混合需求行按列需要显示但无关单元格不显示且不参与 Tab。
  - 实绩状态展开：`unknown/not_started` 仅显示状态并隐藏空白实际时间/进度/占用表（已有冲突行显示处理入口）；`in_progress` 展开实际开始与进度录入；`suspended` 增加可选预计复工并校验不得早于开始；`completed` 要求实际结束且不早于开始；`cancelled` 保留已有开工历史、不自动抹除；即时显示冲突、受影响项与“恢复原状态”，提交仍走原领域校验，不重复弹窗。
  - 会话内“临时展开”行/页签仍按当前业务能力计算有效性，状态或类型变化后重算，不会强行开放不适用的编辑器；被隐藏的焦点行回到控制选择器。
- `src/ui/pfl_form_p.h`、`src/ui/pfl_forms.cpp`、`src/ui/pfl_forms.h`
  - 通用 `Form` 增加适用性收集、行显隐、行标签、种子重建；`BusinessContext` 显式传递允许/默认资源类别并贯穿 `manage()`/`editBusiness()` 与内联资源创建。
  - 资源表单：新建按上下文预选 `crew`/`equipment`（仅开放班组不预选设备），已有资源类型只读；技能/班组需求量仅 `crew` 显示并收集；容量真实展示默认 1、区分缺省与显式 0/输入；日期范围/启停事件/作业面折叠到“更多设置”，有配置显示摘要且不静默物化缺省容量；切换类别往返保留草稿。
  - 材料需求：主数据单位自动跟随，手工不符明确提示并保留，提供“恢复正确单位”，不静默覆盖或换算；计划需求无实际时间，实耗要求实际时刻。
  - 到货三态：`pending` 不显示时间、可选来源事件；`expected` 提供“按预计时间 / 按来源事件”互斥分支且必须填当前分支；`received` 必须填实收时刻并校验不晚于数据日期基准，保留来源事件、锁定字段与重复来源校验。
  - 通用实绩规则与任务页一致：按状态显隐字段、空值/非法值/剩余量正整数/时间基准校验，取消不当作完工。
- `src/ui/pfl_actions.cpp`、`src/ui/pfl_managers.cpp`、`src/ui/pfl_window.cpp`、`src/ui/pfl_editing_depth.cpp`
  - 资源入口按当前子页与可用模块透传显式类别上下文；任务摘要中的空间规则使用稳定记录键并保留同资源多行区分。
- `tests/pfl_ui_tests.cpp`
  - 新增 `formDisclosureRequirementDrafts`、`formDisclosureLocateAndValidation`、`formDisclosureGenericAndResourceForms`、`formDisclosureModuleGating`、`formDisclosureActualAndDelivery`，并修正 `editingDepthTaskPagesAndSourcePin` 原先仅在 `level>=3` 检查估算选项的覆盖缺口，改为在 L0 通过真实操作选择 `estimate`、填写 200 m² / 40 m²/工日并保存为 2400 分钟、每分钟 5 单位。
- `README.md`
  - 补充表单内动态披露、草稿恢复、准确定位、通用表单提交种子与到货/实绩状态规则的使用说明。

## 2. 验证命令与结果

```sh
git rev-parse HEAD e0c5f41a3b91aff2a0587a751cb358a8866ae6b9
cmake --build --preset macos -j 8                    # exit 0
QT_QPA_PLATFORM=offscreen ./build/macos/pfl_ui_tests -o /tmp/full5.txt,txt
# Totals: 157 passed, 0 failed, 0 skipped, 0 blacklisted, 72302ms, exit 0
ctest --preset macos --output-on-failure              # 10/10 passed, 62.19 sec, exit 0
./build/macos/planforge-cli validate examples/04-site-constraints.pfl --json
# status=valid, diagnostics=[]
./build/macos/planforge-cli solve examples/04-site-constraints.pfl --json
# status=feasible, 4 tasks, pending_task_ids=[]
./build/macos/planforge-cli solve examples/progressive-03.pfl --json   # exit 0
./build/macos/planforge-cli solve examples/construction.pfl --json      # exit 0
./build/macos/planforge-cli solve examples/coverage.pfl --json          # exit 10（部分排程预期退出码）
git diff --check                                       # exit 0
```

定向验证（均在同一离屏 Release 构建）：

- `formDisclosureRequirementDrafts`：T01 恢复 `start 60 → full → finish 15 → start 60`、`until_release EV9 → productive → until_release EV9`、重建表后保持、混合行列显隐、取消影响弹窗原记录不变、确认后每行仅写当前方式键、撤销恢复原文。
- `formDisclosureLocateAndValidation`：T03 L0 隐藏需求页下由第二条记录诊断展开并聚焦释放事件框且未误选第一行；可编辑模式缺释放事件停留编辑器并聚焦事件框；T04 材料过滤隐藏目标、删除目标、同资源多前提记录键与缺键歧义报告、搜索恢复；T04 估算空单位/非法产量/空工程量分别聚焦单位、产量、工程量编辑器。
- `formDisclosureGenericAndResourceForms`：T05 首次 `-1` 提交失败后保留控件草稿，切回 `equipment` 后不夹带 `skills`/`crew_demand`、显式容量 `0` 保存一次事务；仅班组上下文不预选设备；既有资源类别只读；版本变化拒绝陈旧提交；T08 独立资源保存与撤销。
- `formDisclosureModuleGating`：T09 仅阶段占用、仅空间状态、仅运输路径、仅作业面分别验证相邻模块不越权显示，`reduce → normal → close` 恢复/隐藏容量输入。
- `formDisclosureActualAndDelivery`：T10 任务页六状态展开/暂停回切/已开工取消/晚于基准/完成量空与 0/剩余量/冲突恢复；T11 到货三态往返、预计时间与来源互斥、实收边界与保留来源、材料单位跟随主数据及手工冲突修复。
- `p111ActualTimes`、`receiptBatches`、`p111RequirementSwitch`、`p11PendingRelatedCrud`、`p11SpatialStateDisplay`、`p11ActivityTypeCapabilities`、`p01InlineResourceCreation`、`p11CandidateResourceRebase`、`p111SpaceOwner`、`estimateEntry`、`convertEstimate`、`progressiveConversion`、`p1TaskCategories`、`p2ConstructionWalkthrough` 全部通过。

## 3. 失败与修复证据（新增回归/开发过程）

- 开发中新增 `formDisclosureGenericAndResourceForms` 暴露出 `Form::setApplicable` 保存的条件谓词在收集中被当作 `std::function` 布尔值判断（始终为真），导致资源类别从 `crew` 切回 `equipment` 后仍夹带 `skills` 幽灵字段并触发“无效或重复工种”；修正为调用谓词 `it.value()()` 后，回归测试验证草稿控件仍保留文本但保存记录只有 `type=equipment`、`capacity=0`，无 `skills`/`crew_demand`，且失败提交后有且仅有一次写入。
- `formDisclosureRequirementDrafts` 初次运行发现保存后的旧 `phase_minutes=60` 在切到 `full` 后仍残留的回归风险；补上提交前影响确认与当前方式生成逻辑后，测试断言取消时原记录不变、确认后旧参数移除、撤销恢复原文。
- `formDisclosureLocateAndValidation` 初次运行发现 L0 下需求表整行被隐藏时仅聚焦单元格无法让目标行可见；改为临时展开资源需求行并只在业务适用时显示，测试验证 L0 第二条需求行可见且焦点落在释放事件框。
- `p11PendingRelatedCrud` 等既有测试在早期改动回归通过；既有 `taskWorkloadEditing`、`progressiveConversion` 按新约定（空需求表隐藏、固定工期隐藏班组占用参数）更新对应断言，未削弱其他断言。

## 4. T01–T13 验收矩阵

| ID | 结论 | 证据（自动化/命令） | 未验证或限制 |
|---|---|---|---|
| T01 | 通过 | `formDisclosureRequirementDrafts`：两资源、A 开始 60/全程/结束 15/开始独立恢复，B 释放 EV9/工作区间/释放恢复，重建表保持；影响确认取消/确认；保存每行仅当前键；`doc.undo()` 恢复原文 | — |
| T02 | 通过 | 既有 `editingDepthFieldPreservation`、`editingDepthSummaryNavigation`、`editingDepthIsolationRoundTrip` 及全量 157 通过；纯展开/摘要查看不写文档/偏好/事务/求解；低档改名仅名称变化、撤销恢复原文 | 仅改名语义差异对照沿用既有字段级比较与真实 CLI 归一化证据 |
| T03 | 通过 | `formDisclosureLocateAndValidation` L0 隐藏需求页诊断指向第二行释放编辑器；缺释放事件停留并聚焦；L0 不升档；历史只读保护沿用既有 R06/导航测试通过 | 真实读屏软件未验证 |
| T04 | 通过 | `formDisclosureLocateAndValidation` 材料搜索隐藏目标、删除目标报告不唯一、同资源多前提按行键区分、缺键歧义提示、返回恢复搜索；估算单位空/非法产量/空工程量分别聚焦 | 空间诊断若完全缺行号且只有单条时按唯一资源匹配，多条时报告歧义 |
| T05 | 通过 | `formDisclosureGenericAndResourceForms` 类别往返无幽灵字段、显式 0 保留、失败草稿保留、仅一次写入；版本变化外部编辑后拒绝陈旧提交且不新增记录 | 锁定 owner 的既有边界沿用 `p11PendingRelatedCrud`/编辑表单检查 |
| T06 | 通过 | `editingDepthTaskPagesAndSourcePin` 在 L0 真实选择估算并保存；`formDisclosureLocateAndValidation` 与 `estimateEntry`/`convertEstimate` 验证固定工期隐藏生产行、200 m²/40 综合产量→2400 分钟、每分钟 5、无共享班组；`progressive-04.pfl` 对照 | — |
| T07 | 通过（自动化） | `p11ActivityTypeCapabilities`、`p1TypeAdaptationAndResources`、`progressiveConversion`、`progressivePolicies`、`formDisclosureModuleGating`：等待按自然时间、事件时刻/状态、普通/汇总/物流转换保护、类型能力模式门控；`progressive-00/04` 实跑 | 真实多 DPI 与人工交互未验证 |
| T08 | 通过 | `formDisclosureGenericAndResourceForms` 班组/设备上下文、无候选原因、容量 0、技能字段仅 crew、切回设备无班组键；`p01InlineResourceCreation` 内联资源独立事务取消任务仍保留、撤销独立；`p11CandidateResourceRebase` | — |
| T09 | 通过 | `formDisclosureModuleGating` L0+单模块组合不越权；`editingDepthTaskPagesAndSourcePin`、`editingDepthComparisonAcrossDepths` 等既有 L3→L4/自定义隔离全量通过；`reduce → normal → close` 恢复；混合行需求表列显隐在 T01 验证 | — |
| T10 | 通过（自动化） | `formDisclosureActualAndDelivery` 六状态、暂停回切、已开工取消、晚于基准、完成量空/0、剩余量、冲突恢复；`p111ActualTimes`、`p11ActualTimestampOnly`、`p11JointCandidateValidation`、`p111ActualTimes` 等通过 | 多 DPI/人工状态录入未验证 |
| T11 | 通过 | `formDisclosureActualAndDelivery` 到货三态往返、预计时间/来源互斥与必填、实收不晚于基准、保留来源、材料单位自动跟随/手工冲突提示与恢复、显式保存；`receiptBatches` 转实收与重复批次校验通过 | 真实管理窗口人工点击未单独录屏 |
| T12 | 通过 | `examples/04-site-constraints.pfl` CLI validate valid / solve feasible 4 tasks pending=[]；`examples/progressive-03.pfl`、`construction.pfl` exit 0；全量 CTest 10/10 含 text/CLI/process_boundary | `coverage.pfl` 部分排程预期退出码 10 |
| T13 | 未验证（人工部分） | 离屏自动化覆盖隐藏行 Tab/焦点恢复、键盘摘要激活与几何范围（既有 `editingDepthSliderGeometryAndAccessibility`、本轮新增焦点断言全部通过）；本机未进行 100%/150%/200% 真实缩放与读屏人工验收 | 多 DPI 实机、读屏软件与人工截图未执行，按任务要求保持未验证 |

## 5. 剩余风险与说明

- 未修改 PFL 格式、CLI 协议、排程算法/求解器或历史只读语义；未新增小数档位、全局复杂度设置或持久化业务字段。
- 通用表单的失败重试沿用原对话框实例重开，控件草稿保留；若外部在同一表单打开期间修改磁盘，仍由原有版本/外部变化检查拒绝并提示。
- 到货/实耗模板切换的单位提示依赖材料主数据单位；若材料主数据本身缺失单位，则无强制提示或换算。
- T13 的真实多 DPI 缩放与读屏验收未实测；其余 T01–T12 均有本轮新增自动化与全量回归证据。
