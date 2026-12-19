# Planforge 全局 GUI 渐进式披露统一规则｜执行报告

日期：2026-12-19
实际基线：`e27ec00`（工作区原有未提交修改：`README.md`、`src/ui/editing_depth_slider.{h,cpp}`、`tests/pfl_ui_tests.cpp` 中的滑块悬停提示修复，已保留）。
环境：macOS arm64、Qt 6.12.0、CMake/Ninja、现有 Release 构建目录 `build/macos`；GUI 测试使用 `QT_QPA_PLATFORM=offscreen`。未修改排程算法、PFL 语法、默认档位或模块划分。

## 1. 变更文件

- 新增 `src/ui/disclosure_rules.{h,cpp}`：统一、可单测的选项判定函数，输入业务值、`Features`、任务能力与前提，输出 `Hidden / Disabled(reason) / Enabled`；覆盖任务类型、工期模式、自然日单位、资源占用、通行占用、记录区段门控、六态实绩字段与冲突、工序步骤字段。
- `CMakeLists.txt`：将 `disclosure_rules` 加入 `planforge_task_form`（`planforge_pfl_ui` 已依赖它），无循环依赖。
- `src/ui/task_dialog.{h,cpp}`：
  - 任务类型：L0 隐藏整行并只为已有特殊类型/汇总任务给摘要；L1 起恢复合法类型切换。
  - 工期模式：重建候选模型（`QSignalBlocker`），隐藏而非禁用未开放/不适用候选；施工/物流叶任务从 L0 提供 `fixed`、`estimate`，`physical` 需 `TimeConditions`，`quantity` 需 `Crew`；仅 Equipment 自定义不出现 `quantity`；验收/等待/事件/汇总隐藏无意义模式行并保留适用工期输入。
  - 自然日候选随工作日历/自然连续/等待增删；单位切换按整数分钟换算，避免舍入漂移。
  - 班组策略/产量周期/日历恢复改为稳定业务值（itemData/业务 token）；工程量驱动强制共享班组并只显示确定结果；工序同步在已开放、模式适用但未选工序模板时置灰并显示“请先选择工序模板”，未开工序库时隐藏。
  - 低档已有高级模式（如 L1 的 quantity/physical）显示只读摘要与“查看详情”，不把隐藏项放回普通候选；`TaskDialog::task()` 对不可编辑/被过滤字段保留原业务值及关联字段（类型、日历、工期模式、班组策略、日期约束、优先级、工序、空间占用/扣减等）。
  - 资源需求表：低档已有阶段占用改为只读摘要（`requirementOccupancySummary` / `requirementOccupancyDetails`），普通候选不含阶段项；`until_release` 无合法事件时置灰并在 `requirementOccupancyHint`/tooltip/accessibleDescription 说明“请先创建可用的释放事件”；失效引用保留原 ID 与“（事件已失效）”并提示修复，不误选首项；新增 `refreshRequirementEventOptions` 在文档变化后刷新事件候选。
  - 空间页通行占用按 `TransportPath + 对象能力 + 是否选择通道资源` 判定：无通道时可见但置灰并显示“请先选择通道资源”；仅 `reduce` 显示容量扣减输入。
  - 实绩页六态与通用表单共用 `actualFieldVisibility`/`actualStateConflicts`。
- `src/ui/pfl_forms.{h,cpp}`、`src/ui/pfl_form_p.h`：
  - `BusinessContext` 增加 `std::optional<Features> features` 区分“未提供上下文”和“显式空集合”；显式空集合不回退为全资源；`resourceBusinessContext()` 合并资源工具栏与任务内嵌创建规则，资源模块均未开放时不再回退全资源；有资源模块时保留既有 inspector 创建路径。
  - `Form::setRowVisible` 记录可见状态，`active()` 同时检查适用谓词与行可见性，隐藏字段不再收集/误写；`setRowVisible` 与 `controlledChoice` 分离原始值、可选集合与只读展示，隐藏存储值不改写、禁用候选不可键盘/鼠标选中并带可见原因说明，只读摘要含“查看详情”切换。
  - `REQUIREMENTS` 采用受控占用选择器，与任务表共用占用判定；保留阶段/释放草稿，低档只读摘要，失效事件保留引用与提示。
  - `ACTUALS` 六态可见性/冲突与任务页统一；按 `ActualProgress`/`ActualConsumption`/`MaterialSupply`/`SpaceState`/`ProcessLibrary` 等门控区段，关闭时已有记录只读查看、禁止新建。
  - `DELIVERIES` 保留原到货/实收/历史保护流程，增加来源事件失效提示与无来源事件时“按来源事件”置灰原因。
  - `SPACE_STATE/SPACE_CONDITIONS/SPACE_EFFECTS` 单属性记录改为“属性 + 取值（未设置/是/否）”，允许改选；旧多属性记录保留多值编辑不压缩为首项。
  - `WORK_STEPS` 按模板语义：等待步骤自然连续、普通步骤隐藏事件状态、仅事件步骤显示状态；类型/日历/状态采用受控选择器。
- `src/ui/pfl_actions.cpp`、`src/ui/pfl_layout.cpp`、`src/ui/pfl_window.cpp`、`src/ui/pfl_navigation.cpp`、`src/ui/pfl_managers.cpp`、`src/ui/pfl_catalog.cpp`、`src/ui/pfl_workspaces.cpp`、`src/ui/pfl_relations.cpp`、`src/ui/pfl_editing_depth.cpp`：
  - 所有有档位的 `manage → editBusiness`、工作区直调、任务内嵌、批量、新增/编辑/重试/定位入口显式传递 `BusinessContext`；另存的公共库入口不属于工程档位上下文。
  - 任务右键/管理器菜单过滤不可见/禁用动作，去掉空菜单和首尾/连续分隔线；菜单分隔线随动作可见性动态收敛。
  - 图表右键资源入口纳入 `PhaseOccupancy`；任务右键资源入口同步。
  - 工作区 `SectionView` 在临时视图下按实际应用档位（不含 `temporary`）判断可写性，只读展开禁用新增/编辑/管理；显式工具栏编辑入口保持既有合法路径。
  - 任务摘要补充隐藏的工程量驱动/物理时间/阶段占用说明，摘要定位项带占用详情，低档从可见摘要区可访问。
- `tests/pfl_ui_tests.cpp`：迁移旧断言并新增统一披露规则/验收矩阵测试（见下）。

## 2. 旧断言迁移与测试适配

- `taskWorkloadEditing`：旧断言“inspection 时 quantity 候选存在但禁用”改为 `findData("quantity")==-1`，切回施工后候选恢复且不重复；同时检查保守模式/字段草稿。
- `editingDepthFeatureGatingAcrossModules`：L0 `taskType` 改为检查整行隐藏（活动类型标签亦不可见）并检查模式候选集合；不再对 `item(-1)` 解引用。
- `formDisclosureModuleAndActualTables`：L3 未开阶段占用时既有 `start 60` 不再留在普通候选：改为验证无普通 selection、只读摘要文本、点击查看详情仅显示只读摘要、列摘要保持原值保存重开仍为 `start`；L3+PhaseOccupancy 五个候选断言保留。
- `formDisclosureModuleGating`（仅运输路径）：先取消所有通道选择，验证通行占用置灰且显示“请先选择通道资源”；选择通道后恢复可选。
- `p111SpaceOwner`、`p11SpatialStateDisplay`：迁到 `spaceProperty` + `spaceValue` 单属性编辑模型，验证 false 与未设置区分、未压缩旧值。
- `selected` 稳定业务值：`progressiveQuantity` 改为验证 `crewPolicy` 数据为 `shared`（工程量驱动单确定项），不依赖旧索引 2。
- 旧全功能流程测试（`p01InlineResourceCreation`、`p01CommandContext`、`p11CandidateResourceRebase`、`p1ConcretePourWorkflow`、`p1NewTaskCrossCategoryTransaction`）原依赖首开 L1 回退全资源/全模块，按仓库既有“Legacy 测试显式选择 L5”约定显式切换 L5，保持其流程覆盖；未删除任何测试。
- 复用既有 `editingDepthFeatureGatingAcrossModules`、`editingDepthFieldPreservation`、`formDisclosureRequirementDrafts`、`formDisclosureRequirementGenericDrafts`、`formDisclosureTemporaryAndDiagnostics`、`formDisclosureModuleAndActualTables`、`formDisclosureActualTablesAndSixStates`、`formDisclosureSingleModulesAndTypes`。
- 新增测试：`unifiedDisclosureOptionRules`、`unifiedDisclosureTaskFormModes`、`unifiedDisclosureRequirementsAndSpace`、`unifiedDisclosureGenericSpaceAndActions`。

## 3. A01–A12 验收结果

| 编号 | 结果 | 自动化证据/说明 |
|---|---|---|
| A01 | 通过（离屏自动化） | `unifiedDisclosureTaskFormModes`：L0/L1 施工叶任务模式恰为 fixed/estimate；L0 活动类型整行隐藏，L1 可切换。 |
| A02 | 通过（离屏自动化） | 同任务 L2 增加 physical、L3 增加 quantity；施工→验收→施工往返无重复项，验收隐藏 quantity/physical。 |
| A03 | 通过（离屏自动化） | 自定义仅 Crew/仅时间/仅 Equipment 分别得到基础+quantity、基础+physical、仅基础；不依赖预设编号。 |
| A04 | 通过（离屏自动化） | 施工→验收→等待→事件→施工：不适用模式/标签隐藏，事件状态/时间联动，返回恢复 quantity 草稿；汇总隐藏类型切换并显示摘要文本。转换业务校验沿用既有领域校验（既有测试继续通过）。 |
| A05 | 通过（离屏自动化） | 工作日历与自然连续/等待互切，自然日候选增删；1440/480/60 单位切换后 `task().durationMinutes` 保持 480。 |
| A06 | 通过（离屏自动化） | 任务表（`formDisclosureModuleAndActualTables`）与通用表单（`unifiedDisclosureRequirementsAndSpace`）一致：L3 仅 full/productive、低档已有 start 为只读摘要；L3+PhaseOccupancy 两入口均提供五项。 |
| A07 | 通过（自动化覆盖，删除引用事件入口见限制） | `unifiedDisclosureRequirementsAndSpace`：无事件时 until_release 禁用且可见原因“请先创建可用的释放事件”→ 加入事件后可选择且释放事件仅列合法事件；失效引用保留 EV7 + “（事件已失效）”提示、不误选首项。已实现打开/切换页/相关编辑后的候选刷新；通过 UI 删除被引用事件本身受模型引用校验约束，未单独做端到端删除自动化。 |
| A08 | 通过（离屏自动化） | 高档 quantity 120、start 30 分钟、空间 close/0.5、实绩/工作区间，在 L1 仅改名：摘要正确、查看详情不改文档版本/撤销栈；保存重开除名称外关联字段、引用与实绩保持，撤销还原；既有 progressive-03/04 往返测试继续通过。 |
| A09 | 通过（离屏自动化） | `formDisclosureActualTablesAndSixStates` 继续验证任务页与通用表单六态提示逐字一致；新增验证空间单属性未设置/false 区分、WORK_STEPS 等待/事件语义、DELIVERIES expected 无来源事件时按来源事件置灰及仅按时间提交；通行占用 normal/reduce/close 联动在既有与新增测试覆盖。 |
| A10 | 通过（自动化覆盖） | 既有菜单/工具栏深度门控测试继续通过；`unifiedDisclosureGenericSpaceAndActions` 验证各档位无首尾/连续可见分隔线；新增工作区/上下文门控显式传递、空菜单防护、隐藏动作不触发业务。错误定位与临时返回由既有 `editingDepthSummaryNavigation`/`editingDepthSummaryCalendarAndValidation`/`formDisclosureLocateAndValidation` 覆盖。 |
| A11 | 通过（离屏自动化） | 既有草稿/取消/失败重试/撤销重做/多工程隔离测试继续通过；新增验证点击只读摘要/查看详情不改变文档字节、revision、撤销深度；工作区临时视图只读区段不授予写入口（显式工具栏编辑入口仍按原路径可用）。 |
| A12 | 部分通过（自动化），人工检查未完成 | 自动化验证隐藏候选 `findData == -1`、禁用候选项 flags 不可选、可见原因标签/accessibleDescription、隐藏字段草稿不被误写、只读摘要焦点/详情按钮可访问；既有键盘/焦点测试继续通过。真实鼠标/方向键/滚轮/首字母/Tab 走查未在显示环境人工完成，标为未验证。 |

## 4. 测试命令与结果

```sh
cmake --build build/macos -j 8
# exit 0（含 planforge.app、pfl_ui_tests 及全部测试目标）

QT_QPA_PLATFORM=offscreen ./build/macos/pfl_ui_tests -o /tmp/ui-test-final.txt,txt
# exit 0；Totals: 170 passed, 0 failed, 0 skipped, 0 blacklisted

ctest --test-dir build/macos --output-on-failure
# exit 0；10/10 passed，总耗时 55.43 sec

git diff --check
# exit 0
```

## 5. 未验证项 / 冲突与处理说明

- **人工显示环境检查未完成**：按要求需在有显示环境人工检查 L1 工期弹窗、无释放事件置灰提示、低档高级摘要、键盘操作四项；本机仅执行 Qt offscreen 自动化，以上四项人工检查标记为未验证。
- **只读展开与显式编辑入口**：摘要详情（任务模式/占用摘要/通用受控选择器）使用独立只读展示，不复用 `editingDepth.temporary`/`temporaryRows_` 编辑标记；`PflWindow` 既有的临时定位视图仍用 `editingDepth.temporary` 维持原有显示与显式工具栏编辑路径（既有 `editingDepthSummaryNavigation` 要求临时设备视图内显式点击“编辑资源”可修改），但区段 `SectionView` 的写操作按应用档位判断，不因临时查看获得写能力。
- **空间多属性旧记录**：模型解析/校验要求每条空间记录恰有一个属性（`require(found==1)`）。界面已对单属性记录改为属性+取值；若存在手工旧多属性记录，表单保留六属性多值编辑而不压缩为首项，但最终仍由既有领域校验决定是否可提交，未放宽模型语义。
- **删除被引用释放事件**：诊断/刷新路径已实现，失效引用保留；端到端通过 UI 删除被其它需求引用的事件可能先被领域校验阻止，摘要中如实标注。
- **模型与文案冲突**：未发现需要改变模型语义的冲突；实际状态冲突列表与通用/任务页错误文案由共享函数统一，保持原中文提示语义。
