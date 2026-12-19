# Planforge 表单内动态披露与草稿保护｜执行报告（含收尾轮）

> 本文保留 e27ec009 的历史验收记录。当前分支的施工方式增量见文末，复测范围见 [施工方式验收](TASK_MODE_ACCEPTANCE.md)。

日期：2026-12-19

审查基线：`e0c5f41a3b91aff2a0587a751cb358a8866ae6b9`；收尾工作起点：`bb030d506731f8c3c0a1094114e2ac3a770d63f0`（本轮修改位于未提交工作树）。

环境：macOS arm64（Darwin 27.2.1）、Apple Clang、Qt 6.12.0 macOS、CMake 4.4.5、Ninja、Release 预设 `macos`（`build/macos`）；GUI 自动化离屏 `QT_QPA_PLATFORM=offscreen`，隔离 `QSettings` 与临时样例副本。Windows/Linux 环境本轮未在本机执行。

## 1. 首轮实现摘要与收尾修正

首轮已落地任务页占用草稿、需求表稳定列、到货三态、材料单位、模块门控与摘要定位等；本收尾轮只修经证据支持的缺口，不改求解器、PFL 格式、CLI 协议或历史只读规则。主要文件：

- `CMakeLists.txt`
  - FD-08：仅为 MSVC 的 `pfl_ui_tests` 目标添加 `/bigobj`，不删除测试、不扩散到产品或其它平台。
- `src/ui/pfl_form_p.h`、`src/ui/pfl_forms.cpp`
  - FD-00：普通「编辑」到货记录时，若从已实收改为 `pending` / `expected`，保存前弹出 `receivedHistoryImpact`，展示旧实收时刻、状态变化、移除/覆盖字段与影响；取消返回本轮表单并保留草稿，确认后才写入领域校验事务。
  - FD-01：通用 `REQUIREMENTS` 按当前编辑记录分别缓存 start/finish 分钟和 until_release 事件 ID，切换方式不串值、只收集当前分支；取消旧的占用参数移除确认不再退出整个表单，而是 `continue` 回到已保留草稿的同一表单。
  - FD-05：`editBusiness` 每轮 `prepareCandidate` 同时恢复主记录种子和关联 `access` 副记录种子；保存重开只更新路段分钟，通道字段及缺省键不变，失败重试不会沿用上轮失败写入的副候选。
  - FD-06：`submitRecords` 增加可重试结果区分；候选验证失败或取消核对时普通表单留在原表单允许改正，外部版本/磁盘变化仍拒绝且不重试写盘。
  - FD-03：资源表单「更多设置」仅对 `access` 显示并汇总“兼作作业面”，设备/班组即使展开更多也不出现不可保存的勾选框。
  - FD-04：通用实绩即时校验与任务页统一六态冲突判定（含未开工的显式完成量 `0`、人工剩余、实际班组），保留最终领域校验。
- `src/ui/task_dialog.h`、`src/ui/task_dialog.cpp`
  - FD-06：任务页实绩校验边界在候选数据日期已确认时使用候选 `actualDate_`，否则沿用原快照 `statusDate` 与首工作时段；日期变化触发即时复核，正例同笔提交日期与实绩并可撤销，反向日期提前拒绝且不写日期也不写实绩。
  - FD-02：抽取 `productionRowBusinessAllowed` 供普通披露和 `revealTemporaryRow` / `temporaryRowBusinessAllowed` 共用；临时展开只放宽深度/折叠/过滤，不越过 fixed/estimate/quantity/waiting/类型能力；应用失败后可切回固定工期并隐藏标签、提示、编辑器，焦点回到工期模式选择器，切回估算恢复草稿；不适用的摘要定位不宣告临时展开成功。空间摘要定位在 L0 临时展开树并聚焦准确行；`focusError` 对 `ACTUAL_WORK` / `ACTUAL_OCCUPANCY` 按诊断行键命中目标行，缺键或无效键只留组级，`selectTreeLike` 不再猜首行。
  - FD-03：需求表占用方式在普通 L3 只提供 `full`/`productive`；已有高级项保留原值可读与可定位，不转成 full；开放 `PhaseOccupancy` 后才提供继续新增 `start`/`finish`/`until_release`。
  - FD-04：施工实绩空工作区间/占用表默认收起，各自保留键盘可达的「添加」入口；点击只展开对应表并聚焦首个编辑器；已有记录显示条数摘要，状态往返保留历史，删除末行重新收起。
- `tests/pfl_ui_tests.cpp`
  - 新增收尾定向测试：`formDisclosureReceivedHistory`、`formDisclosureRetryAndLockedOwner`、`formDisclosureRequirementGenericDrafts`、`formDisclosureActualDateAndRetry`、`formDisclosureTemporaryAndDiagnostics`、`formDisclosureModuleAndActualTables`、`formDisclosureActualTablesAndSixStates`、`formDisclosureSingleModulesAndTypes`、`formDisclosureGuiExamplesAndCli`。
  - 补强既有测试：T01 补 `finish=15` 回切真实断言并移除恒真断言；T03 严格指向第二行第 4 列释放编辑器焦点；T09 断言 `reduce → normal → close → reduce` 后容量 `0.35` 恢复；T10 原空表可见断言改为产品约定的收起/添加入口；`p1TaskCategories` 显式选择 L5 预设以覆盖其本来测试的高级占用流程（不降低断言）。`standaloneExecution` 按“取消核对留在原表单”修正为在重开表单时取消编辑。
- `README.md`
  - 同步收敛表单披露说明与验证范围，明确四样例/成对保存的自动化范围及未验证的实机 DPI/读屏。

## 2. 收尾轮验证命令与结果

```sh
git rev-parse HEAD
# bb030d506731f8c3c0a1094114e2ac3a770d63f0（本轮改动未提交）
cmake --build --preset macos -j 8
# exit 0
QT_QPA_PLATFORM=offscreen ./build/macos/pfl_ui_tests -o /tmp/full-ui-final.txt,txt
# exit 0；Totals: 166 passed, 0 failed, 0 skipped, 0 blacklisted, 55427ms
ctest --preset macos --output-on-failure
# exit 0；10/10 passed，总耗时 55.62 sec（含 pfl_ui_tests 53.53 sec）
git diff --check
# exit 0
./build/macos/planforge-cli validate examples/04-site-constraints.pfl --json
# exit 0
./build/macos/planforge-cli solve examples/progressive-03.pfl --json
# exit 0
./build/macos/planforge-cli solve examples/construction.pfl --json
# exit 0
./build/macos/planforge-cli solve examples/coverage.pfl --json
# exit 10（部分排程预期退出码）
```

收尾轮定向回归（均在同一离屏 Release 构建通过）：上述 9 个新增测试、既有 `formDisclosureRequirementDrafts` / `formDisclosureLocateAndValidation` / `formDisclosureGenericAndResourceForms` / `formDisclosureModuleGating` / `formDisclosureActualAndDelivery`、`standaloneExecution`、`convertEstimate`、`p111ActualTimes`、`p1TaskCategories`。

## 3. 失败与修复证据（首轮与收尾轮）

- 首轮新增 `formDisclosureGenericAndResourceForms` 暴露 `Form::setApplicable` 条件谓词未调用导致切回设备夹带班组幽灵字段；修正为调用 `it.value()` 后测试验证无幽灵字段、显式容量 `0` 保存一次事务。
- 首轮 `formDisclosureRequirementDrafts` 暴露旧 `phase_minutes=60` 切到 `full` 后残留；增加提交前影响确认与仅当前分支生成逻辑后验证取消原记录不变、确认后只保留当前键、撤销恢复原文。
- 首轮 `formDisclosureLocateAndValidation` 暴露 L0 需求表整行隐藏；改为临时展开需求行并在业务适用时显示后验证第二行释放编辑器可见且聚焦。
- 收尾轮修复前复现/静态反例对应关系：
  - FD-00：旧代码 `received → pending/expected` 仅移除 time 后直接提交；新增 `receivedHistoryImpact` 后 `formDisclosureReceivedHistory` 验证两种取消路径字节/版本/撤销栈不变，确认后保存重开为 `pending` 且无旧时刻，撤销并保存重开恢复 `received` 与旧时刻。
  - FD-05：旧 `prepareCandidate` 只重置主记录，失败轮写入的 `access.enabled=false` 在勾回初值后保留；现在主/副种子一起恢复，`formDisclosureRetryAndLockedOwner` 验证非法分钟失败→勾回启用→合法分钟只产生一次事务、通道键集合/值不变、新路段带新通道可重试提交；锁定 owner 的有效提交与外部版本拒绝分别断言具体提示和事务边界。
  - FD-01：旧通用需求共用单个分钟控件且取消影响确认 `return` 退出表单；现在 `formDisclosureRequirementGenericDrafts` 验证 start60/full/finish15/start60/finish15 与 EV9/productive/EV9 往返、取消影响确认回到同一表单并保留 demand 草稿、失败重试后保存仅含 `occupancy=until_release release=EV9` 且无 `phase_minutes`、旧无 occupancy 记录改数量不补写 `occupancy=full`。
  - FD-06：旧实绩门禁使用旧快照日期且通用入口忽略 `submitRecords` 失败返回后退出；现在 `formDisclosureActualDateAndRetry` 验证 12/07 旧日期改候选 12/10 + 12/09 实际开始同笔提交/撤销、候选改 12/08 拒绝且不写日期/实绩、12/10 当天 09:00 仍受 08:00 会话边界约束；通用实绩验证领域失败与取消 `executionPreview` 都留在表单并保留草稿，外部版本变化非重试拒绝。
  - FD-02：旧临时展开不检查计算方式、未适用摘要仍报成功、空间树在 L0 隐藏、实绩诊断默认末行/首行；现在 `formDisclosureTemporaryAndDiagnostics` 在 L0/L5 验证估算缺单位失败聚焦→切固定隐藏标签/控件/Tab 不落入→切回估算草稿恢复、焦点回模式选择器，固定模式产量摘要不被解锁，L0 两条同资源空间前提指向第二条并展开聚焦，工作区间/占用带行键命中第二行、缺键清空选区留在组级。
  - FD-03：旧 L3 无条件创建五种占用方式、资源更多设置重新露出作业面；现在 `formDisclosureModuleAndActualTables` 断言 L3 下拉选项集合、已有 `start 60` 仅改名保存保持原方式、L3+PhaseOccupancy 五个选项齐全，设备/班组更多设置隐藏 `is_workface` 且保存记录无该字段/可识别为设备。
  - FD-04：旧实绩空表常开且两入口六态提示不一致；现在 `formDisclosureActualTablesAndSixStates` 验证空表收起、各自添加只展开对应表并聚焦首个编辑器、已有记录摘要与状态往返保留、六组状态数据任务页与通用表单提示逐字一致（含未开工完成量 `0` 冲突），并保留最终领域校验。
  - FD-07：`formDisclosureGuiExamplesAndCli` 对 `progressive-03.pfl`、`04-site-constraints.pfl`、`construction.pfl`、`coverage.pfl` 副本经真实 `PflWindow` 切档 L0/L2/L3/L5/L1 与任务弹窗摘要临时展开/返回，前后文档字节、版本、撤销栈、事务/保存/求解计数不变；同版 CLI 归一化退出码、任务预测起止、占用与诊断一致（coverage 预期退出码 10）。`progressive-03.pfl` 仅改 T1 名后保存重开经 `compareRenamedDocuments` 验证名称是唯一变化、身份/顺序/旧约束/缺省键保留，同版 CLI 归一化前后一致且 T1/T2 共用 E1 不重叠。`04-site-constraints.pfl` 通过真实任务表单把 T1/E2 占用 `productive → full`，保存重开仅一条需求记录改变（`occupancy` 键移除、其余记录身份/顺序/字段保持不变），CLI 校验/求解通过。
  - 报告纠错：T06 估算产量单位由误写的“每分钟 5”更正为“每小时 5”（对应 `tests/pfl_ui_tests.cpp` 断言 `unitsPerCrewHour == 5.0`、2400 分钟与 `progressive-04.pfl` 数据）；README 与报告已收敛承诺范围。

## 4. T01–T13 验收矩阵（收尾轮复核）

| ID | 结论 | 证据（自动化/命令） | 未验证或限制 |
|---|---|---|---|
| T01 | 通过（自动化覆盖） | `formDisclosureRequirementDrafts` 明确 start60→full→finish15→start60→finish15、EV9 释放往返、重建表、取消/确认影响、只写当前键与撤销；`formDisclosureRequirementGenericDrafts` 覆盖通用入口 | 实机多 DPI/读屏见 T13 |
| T02 | 通过（自动化覆盖） | 既有 `editingDepthFieldPreservation`、`editingDepthSummaryNavigation`、`editingDepthIsolationRoundTrip` 与四样例 GUI 往返；纯查看不改文档/撤销/事务/求解 | 不改求解器/PFL/CLI/历史只读 |
| T03 | 通过（自动化覆盖） | `formDisclosureLocateAndValidation` 第二需求行第 4 列释放框聚焦且不误选首行；可编辑缺事件留原表单聚焦；历史只读保护沿用既有测试 | 真实读屏未验证 |
| T04 | 通过（自动化覆盖） | 材料搜索隐藏/删除/同资源多前提、估算单位/产量/工程量聚焦；`formDisclosureTemporaryAndDiagnostics` L0 两条同资源空间前提指向第二条并展开聚焦、实绩诊断按行键/组级 | 缺键歧义保持组级提示，不猜行 |
| T05 | 通过（自动化覆盖） | `formDisclosureRetryAndLockedOwner` 路段关联通道失败重试种子恢复、单事务、通道不变、新建通道；锁定 owner 有效提交/外部版本具体拒绝；`formDisclosureGenericAndResourceForms` 类别/显式 0/无幽灵字段 | — |
| T06 | 通过（自动化覆盖） | `editingDepthTaskPagesAndSourcePin`、`formDisclosureLocateAndValidation`、`estimateEntry`/`convertEstimate`、L0/L5 `formDisclosureTemporaryAndDiagnostics`：L0 估算保存 2400 分钟、每小时 5、固定隐藏且修复后不重露，切回恢复草稿 | — |
| T07 | 通过（自动化覆盖） | `formDisclosureSingleModulesAndTypes` 仅日历/仅班组/仅工序库 × 普通/等待/里程碑/汇总；既有 `p11ActivityTypeCapabilities`、`progressiveConversion`、`progressivePolicies` | 实机人工交互见 T13 |
| T08 | 通过（自动化覆盖） | `formDisclosureGenericAndResourceForms`、`formDisclosureModuleAndActualTables`：类别上下文、容量 0、技能仅班组、设备无班组键、更多设置无不可保存作业面勾选框；既有内联资源独立事务/重命名候选测试 | — |
| T09 | 通过（自动化覆盖） | `formDisclosureModuleGating` 单模块不越权与 `reduce → normal → close → reduce` 容量数值 0.35 恢复；`formDisclosureModuleAndActualTables` L3 占用方式选项与 PFL 保存 | — |
| T10 | 通过（自动化覆盖） | `formDisclosureActualAndDelivery`、`formDisclosureActualTablesAndSixStates`、`formDisclosureActualDateAndRetry`：空表收起/按需展开、六态任务页与通用表单提示一致、显式 0、候选数据日期门禁、通用实绩失败/取消重试与版本拒绝 | 实机状态录入/多 DPI 未人工验证 |
| T11 | 通过（自动化覆盖） | `formDisclosureActualAndDelivery` 到货三态/互斥/边界/单位；`formDisclosureReceivedHistory` 已实收逆向更改确认/取消草稿/保存重开/撤销恢复历史；既有 `receiptBatches` | 真实管理窗口人工点击未单独录屏 |
| T12 | 通过（自动化覆盖，含四样例成对证据） | `formDisclosureGuiExamplesAndCli` 四样例副本 GUI 切档/摘要临时返回前后字节与计数不变、同版 CLI 退出码及归一化起止/占用/诊断一致；`progressive-03.pfl` 仅改名成对比较、`04-site-constraints.pfl` 占用变更成对比较 | 真实用户桌面点击/实机缩放未人工验收 |
| T13 | 未验证（人工部分保持未验证） | 离屏自动化覆盖键盘 Tab 不进入隐藏字段、焦点回模式选择器、添加按钮 StrongFocus 与聚焦首个编辑器、摘要键盘按钮、几何范围（既有 `editingDepthSliderGeometryAndAccessibility` 及本轮新增断言） | 100%/150%/200% 实机 DPI 与读屏软件人工验收未执行；不因离屏/CI 通过转为通过 |

## 5. 只读与未触及数据抽查

- `git status --short` 仅显示 8 个改动文件：`CMakeLists.txt`、`README.md`、`docs/FORM_DISCLOSURE_REPORT.md`、`src/ui/pfl_form_p.h`、`src/ui/pfl_forms.cpp`、`src/ui/task_dialog.h`、`src/ui/task_dialog.cpp`、`tests/pfl_ui_tests.cpp`；`examples/` 下四份样例与原文件未被修改，测试均使用临时副本。
- 未改动求解器、排程核心、PFL 解析/写回格式、CLI 协议与历史只读入口；纯展开/摘要/切档测试断言文档字节、版本、撤销栈、事务/保存/求解计数不变。
- 实测 `examples/coverage.pfl` 求解仍为部分排程退出码 10；`validate examples/04-site-constraints.pfl` 仍退出 0；样例文件未被写盘。

## 6. 剩余风险与未验证项

- Windows/MSVC 构建与 `pfl_ui_tests` 的 `/bigobj` 修复未在本机执行，需在 Windows 2022 干净 Release/CI 记录新 SHA 与 job URL，区分构建通过和运行通过；Linux/macOS 原目标本轮仅在 macOS arm64 重新验证。
- T13 的 100%/150%/200% 实机缩放、DPI、键盘全流程与读屏人工验收仍未进行，保持「未验证」；离屏自动化不等价于实机可访问性验收。
- 通用实绩表单验证的是即时提示与重试/版本边界，未证明所有冲突组合都能经该入口最终落盘（领域校验仍作为最终防线）。
- 本轮未提交、未推送；`git rev-parse HEAD` 仍为 `bb030d506731f8c3c0a1094114e2ac3a770d63f0`，所有交付位于工作树 diff。

## 工期与生产率页的施工方式

在工期模式旁展开施工方式，首次添加生成“原方案”和“方案 2”。空单元格表示继承。编辑专属设备时可确认将共同设备移入当前行。删除最后两项之一须预览并将保留方式转回普通任务。先解除优先、锁定引用。含实绩时锁定方式编辑。取消不写文档，保存使用同一次 editTask 和 relatedPlan，撤销还原原文。已有方式的共同参数变化要核对差异。预测可由用户主动锁定，绝不自动写入实绩。
