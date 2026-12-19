# Planforge 六档编辑深度滑条与自定义模块｜P0.2 收尾执行报告

> 本文保留 e27ec009 的历史验收记录。当前分支的施工方式增量见文末，复测范围见 [施工方式验收](TASK_MODE_ACCEPTANCE.md)。

日期：2026-12-19

审查基线：`99e94df2d5679f9c24779507aa2bc315938d8528`

执行范围：Qt Widgets 桌面端、测试、使用说明与本报告

最终状态：未提交工作区改动（18 个已跟踪的源码/测试/构建/README 文件、本报告，以及新增 `src/ui/navigation_target.h`；起始工作区的未提交修改已保留并扩展，未回退）

结论：任务书 01–08、R01–R06 均通过自动化与真实 CLI 证据；附录 34 项中 33 项通过，S11 的 100%/150%/200% 实机多 DPI 与读屏人工验收未实测，按任务书要求保持“未验证”。

## 1. 本轮实际修改

- `src/ui/navigation_target.h`（新增）：稳定对象定位结构 `NavigationTarget`（种类、稳定 ID、子页、记录区段、行号、记录键、只读/来源标记）与任务表单摘要定位项 `SummaryNavigationItem`（分类、目标字段、行键、是否表单内临时展开、提示）。
- `CMakeLists.txt`：将 `src/ui/task_dialog.h`、`src/ui/navigation_target.h` 加入 `planforge_task_form` 目标源文件，保证新头文件参与构建与依赖跟踪。
- `src/ui/editing_depth.{h,cpp}`：新增 `EditingDepthChanges`、`editingDepthChanges()` 与 `editingDepthModuleGroup()`，按用户可理解的模块组计算新增/收起差异。
- `src/ui/pfl_editing_depth.cpp`：滑条预览改用已确认集合（预设或自定义，排除临时展开）到目标预设的模块组差异；重写工程用量摘要（未绑定/已绑定/已设置、当前有效结果的待排与冲突、只报告结果中明确出现的容量等限制、过期结果不推断原因）；实现任务摘要项生成、临时视图、更多设置对话框（缺失模块用途/预设/仅本次打开/切换至 Lx/自定义/空状态）。
- `src/ui/pfl_window_p.h`、`src/ui/pfl_window.cpp`：统一导航快照与恢复、焦点令牌与延迟聚焦保护、动作门控业务条件 `setActionBusiness()`、父菜单由可见子项推导 `registerDerivedMenu()`、初始化和切档刷新、任务对话框模态暂停/恢复回调、事务/求解/保存/深度应用/偏好写入计数器。
- `src/ui/pfl_layout.cpp`：临时展开横幅与返回按钮；动作门控与按动作业务前提实时计算；移除仅按路径非空强制启用；更多设置菜单入口；帮助文本同步 P0.2 行为。
- `src/ui/pfl_actions.cpp`：右键菜单仅显示可见且可用的动作，跳过隐藏/禁用项并整理分隔符。
- `src/ui/pfl_navigation.cpp`：定位前预检只读来源、目标种类、子页、记录键、对象存在性与 ID；统一快照回滚（嵌套失败只退回本次进入层）；按真实资源类型分流设备/班组/作业面并修复 `record + RESOURCES` 被空间分支提前匹配；仅材料自定义模式临时打开资源父页与材料子页；返回原对象已删除时提示并回安全页、不默认选中邻行；任务/事件、日历例外、摘要目标等定位与焦点。
- `src/ui/task_dialog.{h,cpp}`：摘要区改为可点击的真实按钮/链接控件，携带稳定 ID/记录键/目标字段；当前任务隐藏字段在原表单临时展开并显示所在页/分组/行与“临时展开”提示；跨工作区暂停模态表单并在返回后恢复草稿、选区、校验提示与焦点；校验失败后重新展开并聚焦目标行；顶部用量摘要改用工程摘要语义。
- `src/ui/pfl_calendar.cpp`、`src/ui/pfl_forms.{h,cpp}`、`src/ui/pfl_form_p.h`：日历对话框支持传入聚焦日期并定位修改列表项；项目设置透传日历聚焦日期。
- `src/ui/pfl_relations.cpp`：共用设备/作业面与普通任务细化对话框按当前可用功能过滤可选资源/列，混合对话框不显示未开放选项。
- `tests/pfl_ui_tests.cpp`：新增字段级改名比较函数（显式目标任务 ID 与期望名称、数量/身份/顺序/键集合/值核对、首个差异输出）及负向对照；新增真实 CLI 归一化比较（退出码、JSON 结构、必填字段、任务 ID 唯一、非空预测结果、占用/用量结构校验）；新增 P0.2 专项测试并加强 S03 标签/端点/轨道点击与“自定义仅实际进度”从 L0 的完整流程。
- `README.md`、`docs/EDITING_DEPTH_REPORT.md`：说明与验收证据更新。

未修改 PFL 格式、CLI 协议、排程算法/求解策略与历史只读保护；未新增小数档位或第二套导航状态。

## 2. 验证环境、命令与结果

环境：macOS arm64（Darwin 27.2.0）、Apple Clang（`clang++`）、CMake 4.4.5、Qt 6.12.0 macOS、Release 构建（`build/macos`）；GUI 自动化使用 `QT_QPA_PLATFORM=offscreen`，隔离 `QSettings` 与临时工程副本。

```sh
# 构建（修改后增量构建；CLI/GUI/测试目标全部成功）
cmake --build --preset macos                         # exit 0

# 编辑深度专项 25 个测试函数（加 init/cleanup 共 27 项）
QT_QPA_PLATFORM=offscreen ./build/macos/pfl_ui_tests \
  editingDepthPolicyMatrix editingDepthDefaultVisibilityAndMenus \
  editingDepthToolbarReplacesFileButtons editingDepthSliderDragPreviewCommitCancel \
  editingDepthCustomModulesAndColumnIsolation editingDepthSolverAndDocumentIsolation \
  editingDepthTabAndMenuRouting editingDepthFeatureGatingAcrossModules \
  editingDepthIsolationRoundTrip editingDepthFieldPreservation \
  editingDepthNavigationRollback editingDepthActionGatingCustom \
  editingDepthMoreSettings editingDepthUsageAndTemporaryNavigation \
  editingDepthUsageSemantics editingDepthSliderPreviewDiff \
  editingDepthSliderHoverCancelAndCompact editingDepthSourceDraftAndSolverSwitch \
  editingDepthMultipleProjectsAndRealCli editingDepthTaskPagesAndSourcePin \
  editingDepthSummaryNavigation editingDepthSummaryCalendarAndValidation \
  editingDepthLowDepthScenarios editingDepthCompareAcrossDepths \
  editingDepthSliderGeometryAndAccessibility -o /tmp/p02-editing-depth-final.txt,txt
# Totals: 27 passed, 0 failed, 0 skipped, 0 blacklisted, 14701ms, exit 0

# 全量 UI 测试
QT_QPA_PLATFORM=offscreen ./build/macos/pfl_ui_tests -o /tmp/p02-full-ui-final.txt,txt
# Totals: 152 passed, 0 failed, 0 skipped, 0 blacklisted, 50799ms, exit 0

# 相关套件与全量 CTest
ctest --preset macos -R "pfl_ui_tests|process_boundary|chart_tests" --output-on-failure
# 3/3 passed, 51.25 sec, exit 0
ctest --preset macos --output-on-failure
# 10/10 passed（engine/core/scheduler_parity/calendar/network/process_boundary/pfl_ui_tests/chart/text/cli）, 51.74 sec, exit 0

git diff --check                                     # exit 0
```

真实 CLI 独立复核（`build/macos/planforge-cli solve <file> --json`）：

- D08：`examples/04-site-constraints.pfl` 与仅在临时副本中改 T1 名称的文件各执行一次，退出码均为 0，`status=feasible`，任务 ID 唯一（4 项），`pending_task_ids=[]`，`resource_usage` 3 项；归一化后的日期、待排、分配、占用、预留等完全相等。
- D06：`examples/progressive-03.pfl` 退出码 0，`status=feasible`，3 项任务，结果包含完成时间 `2026-12-07T17:00`。
- D22：`examples/progressive-05.pfl` 两次独立执行退出码 0，归一化结果相等，`status=feasible`，2 项任务，`pending_task_ids=[]`，`resource_usage` 1 项。

GUI 测试同时通过 `CLI_PATH` 指向真实 `planforge-cli`，并另用 `fake_cli` 的 `# solveHold=` 验证求解中切档/编辑失效场景。

## 3. 任务书 01–08 与 R01–R06

| 编号 | 实际修改或复现结果 | 测试函数或操作 | 断言与实测证据 | 结论及遗留 |
|---|---|---|---|---|
| 01 | 修复低档改名比较漏检：新比较函数显式接收目标任务 ID 与期望名称，核对记录数量、顺序/身份、字段键集合与值；仅目标任务 `name` 允许一次预期变化，原名必须不同于期望名，输出首个差异的记录/字段/前后值。负向对照覆盖目标工期、目标工种、新增字段、删除字段、其他任务改名、关联记录 `REQUIREMENTS.occupancy` 篡改、记录顺序交换、完全未改名、错误期望名称。`04-site-constraints.pfl` 走 L4→L1 与 L0 真实 GUI 改名并保存重开；含实绩/实际工作区间/实际占用/剩余量/基线/材料实耗的 `coverage.pfl`+`ACTUAL_CONSUMPTION` 夹具走 L5→L0；真实 CLI 先校验结构再比较业务字段 | `editingDepthFieldPreservation`、`normalizedCliSolve()`、`runCliSolveNormalized()`、`compareRenamedRecords()`/`compareRenamedDocuments()`；直接 CLI 复核 | 所有负向篡改均被拒绝且首差异指向对应字段；只改目标名通过；两组站点改名 T1 保持 `duration=4h`、`trade=起重`，其余记录逐字段一致；实绩夹具改名前后实际执行对象（实际开始、工作区间、占用、剩余量）与基线日期一致；真实 CLI 改名前后归一化 JSON 相等（exit 0、4 任务、pending 空、usage 3） | 通过 |
| 02 | `navigateTo()` 在任何 UI 改动前预检只读/归档、种类、子页、记录键、对象存在与 ID；保存/恢复统一导航快照（原临时集合、目标、活动页/子页、树选择、筛选、搜索、焦点、来源固定状态），嵌套失败仅回滚本次进入；按真实资源类型分流 `RESOURCES`（设备→资源/设备、班组→资源/班组、作业面→空间/作业面），修复空间分支提前截获；仅材料自定义模式临时展开资源父页并只显示材料子页；延迟聚焦带令牌且失败后失效；返回原对象已删除时提示“原对象已删除”，回安全任务页且不选邻行 | `editingDepthNavigationRollback`（R01–R06）；`p2EntityNavigation` 回归 | R01：L1 缺材料 M999、L0 缺工序 P999 均失败并说明原因，页面/选择不变、无临时条、无偏好写入；R02：E1 临时页内无效材料与非法子页失败后仍保持资源/设备、当前 E1、搜索“E1”、筛选索引、返回目标和临时条；R03：展开后列表无法匹配 M1 时回滚到任务/树、保留 T1 选择、无临时条，字节/修订/撤销栈/事务/偏好写入不变；R04：`RESOURCES` E2/C1/S3 分别进入资源/设备、资源/班组、空间/作业面且实际选中 ID 正确，设备记录不再落入空间页；R05：仅材料模式下定位 M1 临时显示资源/材料（仅材料子页可见，无班组页），返回后恢复自定义且无偏好/文档变更；R06：历史/归档/只读、错误行号过期记录、已删除 S999 均不跳转、不写偏好/文档；临时页中删除 T1 后返回提示且任务树无当前项 | 通过 |
| 03 | 摘要项携带稳定 ID、记录键、目标字段与表单行键，由真实摘要按钮/键盘触发；当前任务隐藏字段在原表单临时展开页/分组/行并显示“临时展开”提示；跨工作区时暂停模态任务表单，返回后恢复草稿、选区、校验信息与焦点；L2 日历例外在 L0 从摘要可定位到日历编辑器指定日期；隐藏字段校验失败后重新展开并聚焦目标行；查看与取消零事务 | `editingDepthSummaryNavigation`、`editingDepthSummaryCalendarAndValidation`、`editingDepthLowDepthScenarios`（D04 表单内依赖行） | 点击真实 `summaryLink_resource_E1_requirementTable` 暂停表单并进入临时设备页选择 E1，取消表单后文档修订/撤销栈/字节、事务、保存、求解、偏好写入均不变；再次进入实际把 E1 容量 1 改为 2，产生恰好 1 次事务/1 笔撤销，自动排程重排，返回原任务（草稿保留/恢复焦点）并一次撤销恢复；L0 日历摘要按钮（含键盘 Space）打开日历并定位 2026-12-05、显示“上班/周六补班”，取消零事务；隐藏材料页签在点击摘要后临时展开、M1 行获得焦点，数量改为 0 校验失败后仍停留表单、目标行可见且获焦、其他草稿保留、零事务 | 通过 |
| 04 | 重写工程用量摘要：区分“已定义未绑定/已绑定/已设置/本次限制”；待排与冲突单独统计；仅使用当前有效结果的明确原因，成功排程也可显示设备容量限制及受影响任务；无待排/冲突显示“本次无待排或冲突”；删除“本次限制 无”推断；缓存按修订号与结果代号，不为摘要额外调用求解器 | `editingDepthUsageSemantics`、`editingDepthUsageAndTemporaryNavigation` | 单台汽车吊串行两项 4h 工作：未绑定时摘要为“已定义未绑定：设备 E1 汽车吊”且无限制文字、solveStarts=0；源码绑定后（未求解）变“已绑定”且仍无容量限制、solveStarts=0；求解后显示“本次无待排或冲突”并给出“限制：设备 E1 汽车吊（容量限制，任务 T2）”，T2 在 17:00/13:00；编辑使结果失效后显示“结果已过期”且不出现容量限制或“无待排”；撤销恢复已绑定但不复活旧结果；保存后同路径重开无陈旧结果/假限制，重新求解后语义恢复；GUI/CLI 断言无额外求解调用 | 通过 |
| 05 | 按具体动作依赖注册功能门控并叠加业务条件：共用设备/作业面按对应模块开放，拆分/流水需作业面能力，工序/路线生成按来源开放，普通任务细化按叶子任务业务前提判断且无模块前提；父菜单由可见子项推导；`updateActions()` 每次重新计算业务条件；移除仅凭路径非空强制启用的分支；混合对话框只列出当前开放选项 | `editingDepthActionGatingCustom`、`editingDepthTabAndMenuRouting` | 仅设备/仅班组/仅作业面/仅工序库/仅运输路径/无模块六种自定义下，视图入口、组织菜单、细化/共用/拆分/流水/生成、行右键菜单、工具栏按钮与快捷键开关一致且父菜单由可见子项决定；无选中任务、汇总任务、源码只读页门控正确；隐藏或禁用动作被程序触发也不产生事务/字节/偏好变化；设备/作业面共用对话框、生成来源对话框、细化列均不列出未开放选项；降 L1 再升 L5 与重新确认自定义后业务门控可恢复，`serialTasks` 等状态正确 | 通过 |
| 06 | “更多设置…”按模块定义生成缺失项列表：用途、对应预设、“仅本次打开”、“切换至 Lx”，保留“自定义…”；部分开放的混合模块只列缺失能力；仅本次打开复用临时导航，无目标任务时提示先选择或进入合适管理页；明确切档只提交一次并保留上次自定义组合；取消无偏好写入；全部开放显示简短空状态 | `editingDepthMoreSettings` | L0 对话框列出 ≥10 模块组、用途文案、`切换至 L3`，取消后档位/可见页/偏好写入/应用计数不变；临时打开设备进入资源/设备且仅临时 feature 生效，菜单/滑条仍 L0、偏好与文档不变，返回回到任务/树；明确切换一次 `depthApplies+1`、偏好写入、滑条与菜单勾选同步、资源页可见；自定义 equipment+actualProgress 只列缺失模块，临时打开班组后可返回且仍为自定义，切换 L3 一次后重启恢复 L3 且原自定义组合仍可重新载入；无目标任务时提示含“选择”“管理页”，进入资源管理页后临时打开班组成功；L5 全开放显示“没有缺失模块”空状态且无组 | 通过 |
| 07 | 滑条预览差异取已确认集合（`editingDepthAppliedFeatures()`，排除临时展开）到目标预设，按用户模块组去重显示新增与收起；说明收起只隐藏入口、已设置条件仍参与排程；常规与紧凑滑条复用同一计算；拖动预览不应用、不写偏好、不求解，松手有效变化恰好一次；Esc/失焦/失活/失去抓取/切工程/迟到释放不提交；自定义点击最近预设同刻度可退出 | `editingDepthSliderPreviewDiff`、`editingDepthSliderHoverCancelAndCompact`、`editingDepthSliderDragPreviewCommitCancel`、`editingDepthSliderGeometryAndAccessibility` | L1→L4 拖动中文本含“预览 L4 现场计划”“新增”及时间/资源/现场三组、工具提示与 accessibleDescription 同步，应用档位/可见页仍 L1、commits/深度应用/偏好写入/求解/文档字节不变（界面仍 3 页）；松手一次提交、应用一次、偏好一次、可见页 7、零求解；L5→L1 拖动显示收起实绩等与“已设置的条件仍继续参与排程”，Esc 零提交零应用零偏好；拖回原档零额外应用；失活/失去抓取/Esc/切工程后迟到释放零提交；自定义仅实际进度→L3 同时显示新增逻辑/时间/资源与收起实绩；紧凑入口同一文本、松手一次切 L4 且零求解/零文档改动；同刻度点击退出自定义并保留原组合 | 通过 |
| 08 | 修正 `editingDepthIsolationRoundTrip` 撤销等待：撤销前单独记录完成次数，要求本次新完成、文档恢复原文、结果有效且签名非空、求解空闲，随后重建基线；覆盖 L5→L0→L5 与 `4,3,2,1,0,1,2,3,4,5` 三轮共 30 次有效切档；复核附录 34 项并补 D03/D04/D05/D07/D13/D15/D18/D19/D20/D21/S11 等证据；真实 CLI 复核 D06/D08/D22；更新 README、内置帮助与本报告 | `editingDepthIsolationRoundTrip` 及第 3、4 节所列全部测试；README/帮助文本；真实 CLI 命令 | 自动排程勾选；对照编辑证明事务/求解计数可观测，撤销等待不再复用旧完成事件；30 次及 L5→L0→L5 后内存/磁盘字节、修订号、脏标记、撤销/重做深度、结果有效性与完整签名不变，求解启动/取消/失效取消/保存/事务/撤销/重做增量均为 0，`depthApplies` 增量 ≥30；附录 33 项通过、S11 未实测；定向 27/0、全量 UI 152/0、CTest 10/10、`git diff --check` 均通过 | 通过（S11 多 DPI/读屏人工项未验证） |
| R01 | 定位前验证对象与功能需求；已删除材料/不存在工序失败不改变页面、选择、临时条与偏好 | `editingDepthNavigationRollback` R01 | 见 02 行；另保留原 E999 缺失对象测试 | 通过 |
| R02 | 嵌套失败只回滚本次进入层，保留已有临时页、筛选与返回目标 | `editingDepthNavigationRollback` R02 | 见 02 行 | 通过 |
| R03 | 展开成功但列表无法匹配对象时统一回滚，保留草稿/选择且无额外事务 | `editingDepthNavigationRollback` R03；`p2EntityNavigation` 源码草稿保护 | 见 02 行；源码草稿存在时定位弹确认，取消后停留源码页 | 通过 |
| R04 | `record + RESOURCES` 按真实资源类型分流设备/班组/作业面，修复空间分支提前匹配 | `editingDepthNavigationRollback` R04 | 见 02 行；记录键匹配与仅设备记录不落入空间页均断言 | 通过 |
| R05 | 仅材料自定义模式临时打开资源父页/材料子页，不引入班组页，返回恢复 | `editingDepthNavigationRollback` R05 | 见 02 行 | 通过 |
| R06 | 历史/归档/只读、过期快照与已删除对象遵守只读保护，不误跳不写偏好；返回原对象已删除时提示并回安全页 | `editingDepthNavigationRollback` R06 与返回删除对象段；`editingDepthUsageSemantics` | 见 02 行；另在临时页删除 T1 后返回，任务树无邻行被默认选中且状态栏含“原对象已删除” | 通过 |

## 4. 附录验收矩阵

### 4.1 P2-02 验收矩阵

| 编号 | 实际修改或复现结果 | 测试函数或操作 | 断言与实测证据 | 结论及遗留 |
|---|---|---|---|---|
| D01 | 空偏好新建工程默认 L1；六档常驻工作区计数与菜单/工具栏同步 | `editingDepthDefaultVisibilityAndMenus`、`editingDepthPolicyMatrix` | 默认 L1；依次六档可见工作区 3/3/3/5/7/7；滑条、当前名称、菜单勾选、工具栏入口一致 | 通过 |
| D02 | 六档 Feature 累加、名称与新增说明保持矩阵定义 | `editingDepthPolicyMatrix`、`editingDepthFeatureGatingAcrossModules` | 每档包含前档全部常规能力，名称/新增说明匹配预设定义，隐藏入口逐档断言 | 通过 |
| D03 | `progressive-00.pfl` L0 新增普通任务，名称/工期同屏，无需资源与工序即可排程 | `editingDepthLowDepthScenarios` D03 段 | 新建表单首屏可见 `taskName`/`durationValue`/`durationUnit`，资源/依赖相关页签隐藏；新增 T4 一笔事务，调用求解后 result 有效、T4 有日期、pending 为空 | 通过 |
| D04 | `progressive-01.pfl` L1→L0→L1 前后置/网络图入口按档切换，关系仍生效可追溯 | `editingDepthLowDepthScenarios` D04 段、`editingDepthActionGatingCustom` | L1 显示依赖页/网络图/串联动作；L0 隐藏入口但摘要点击可临时展开依赖树并列出 T2；两档求解 dates/pending/occupancy 相等；回 L1 恢复入口，文档与磁盘字节未变 | 通过 |
| D05 | L2 通过真实日历编辑器设置补班后降 L0；日历生效、工期单位/时间口径不变，摘要可定位例外 | `editingDepthSummaryCalendarAndValidation` | L2 日历对话框添加 2026-12-05 上班“周六补班”，产生一笔事务且原文保留 `duration=2wd`；自动重排完成日为 2026-12-05T17:00；L0 摘要定位按钮打开日历选中该日期/列表项并显示上班与备注，取消零事务；L0 表单单位“工日”、口径“按工作日历累计” | 通过 |
| D06 | `progressive-03.pfl` L3→L1 设备容量 1 仍限制两项工作，完成保持 2026-12-07T17:00；查看原因可直达 E1 并返回 | `editingDepthMultipleProjectsAndRealCli`、`editingDepthSummaryNavigation`、`editingDepthUsageSemantics`；直接 CLI | L3/L1 通过真实 CLI 的完整签名 dates/pending/occupancy 相等且含 2026-12-07T17:00，磁盘未变；摘要真实点击设备条件进入 E1 并返回恢复草稿/焦点、零事务；CLI 直接执行 `progressive-03.pfl` feasible、含该完成时间 | 通过 |
| D07 | `progressive-04.pfl` L0 编辑估算保留数量、单位、产量与效率，不要求共享班组 | `editingDepthLowDepthScenarios` D07 段 | 表单模式为 estimate、原值 200/`m²`/5/1.0 均可编辑，`crewPolicy` 隐藏；数量改 220 保存后重新解析：mode=Estimate、quantity=220、unit=`m²`、unitsPerCrewHour=5、efficiency=1、durationMinutes=2640、crewRequired=false、independentCrew=false，档位保持 L0 | 通过 |
| D08 | `04-site-constraints.pfl` L4→L1 及 L0 只改吊装任务名称并保存重开；记录逐字段与真实 CLI 业务结果一致 | `editingDepthFieldPreservation`；直接 CLI | 两组改名均通过新比较函数（无首个差异），关联/空间条件/效果/到货/需求/资源记录不变，T1 工期工种保留；真实 CLI 归一化前后相等（exit 0、4 任务、pending 空、usage 3） | 通过 |
| D09 | `progressive-05.pfl` L5→L0→L5 数据日期、两条未开工实绩与吊车需求保持原值，纯切档字节一致；独立实绩夹具复测实际区间/基线/剩余量/材料实耗 | `editingDepthIsolationRoundTrip`、`editingDepthFieldPreservation` | 30 次与 L5→L0→L5 内存/磁盘字节一致；`coverage.pfl`+`ACTUAL_CONSUMPTION` 改名往返前先断言 ACTUALS/ACTUAL_WORK/ACTUAL_OCCUPANCY/ACTUAL_CONSUMPTION/PREVIOUS_PLAN 均存在，后重新解析并断言执行状态/实际开始/工作区间/占用/剩余/基线/消耗逐字段一致 | 通过 |
| D10 | `blocked.pfl` L0 查看待排原因，可定位待发生事件，返回保持 L0，不自动确认事件 | `editingDepthMultipleProjectsAndRealCli`、`editingDepthUsageAndTemporaryNavigation` | 求解摘要含待排；定位 EV2 后任务树选中 EV2，档位仍 L0、无临时条、文档与磁盘字节不变 | 通过 |
| D11 | L4 查看现场材料后降档，回安全可见子页且工具栏/焦点/活动页/快捷键一致 | `editingDepthTabAndMenuRouting`、`editingDepthFeatureGatingAcrossModules`、`editingDepthActionGatingCustom`、`editingDepthSummaryNavigation` | L5 查看 `site/actuals` → L4 进入可见 `site/materials` → L1 回 `tasks/tree`；菜单/工具栏/右键/快捷键门控逐档一致由动作门控测试覆盖；临时返回后恢复原页与焦点由摘要导航测试覆盖 | 通过 |
| D12 | 从资源与现场切到仅设备、仅实绩等组合无隐藏默认页或空白；能直达目标模块 | `editingDepthTabAndMenuRouting`、`editingDepthCustomModulesAndColumnIsolation`、`editingDepthLowDepthScenarios` 自定义实际进度段 | 仅设备点资源直达 `resources/equipment`、仅材料落 `site/materials`、仅实际进度落 `site/actuals`（资源页不显示、无班组），仅工作面通过“管理作业面容量”按需打开并返回；自定义 equipment+actualProgress 只显示对应子页 | 通过 |
| D13 | 切换预设、取消自定义、重新打开与切换工程保持已确认自定义选择且不串工程 | `editingDepthMultipleProjectsAndRealCli`、`editingDepthMoreSettings`、`editingDepthCustomModulesAndColumnIsolation` | 两个工程分别记忆 L0 与自定义 equipment+actualProgress，重开后保持；未命名窗口写偏好计数为 0；取消自定义保持 L1 且偏好不写，切换 L3 后原组合仍可恢复，重启后预设 L3 与原组合均保留；未知预设回退 L1、非法模块键忽略 | 通过 |
| D14 | 任务树折叠、列宽/顺序/显隐、任务树层级与图表缩放跨档保持 | `editingDepthCustomModulesAndColumnIsolation`、`chart_tests` | 名称列宽 222 与视觉顺序跨 L0/L5 不变，隐藏工种/实际列升档恢复，任务树层级/展开值保持，纯切档零求解；图表测试在 CTest 中通过 | 通过 |
| D15 | 源码未应用草稿或表单未提交时切档不应用、不丢失、不改写原文；错误可定位，取消无新事务 | `editingDepthSourceDraftAndSolverSwitch`、`editingDepthLowDepthScenarios` D15 段、`editingDepthSummaryNavigation`、`editingDepthSummaryCalendarAndValidation` | 源码草稿文本/光标/选区/修改标记跨 L0/L5 保持，文档修订/事务/磁盘字节不变；表单改名/工期草稿取消后文档/撤销栈/磁盘/事务/保存/求解均不变，重开仍为原值；跨临时页或校验失败时其他草稿保留且目标字段可定位 | 通过 |
| D16 | 自动排程开启、空闲时连续 30 次切档，排空定时器后求解/取消/保存/撤销命令增量均为 0 | `editingDepthIsolationRoundTrip` | 自动排程勾选；对照组验证计数器可观测；撤销等待改用新完成事件+当前修订+非空签名+求解空闲；30 次与 L5→L0→L5 后所有七类计数器增量 0、结果签名/有效性与原文档字节/修订/脏/撤销结构不变 | 通过 |
| D17 | 求解进行中切档不取消原求解；正常结果可发布；真实编辑导致的旧结果迟到不覆盖新结果 | `editingDepthSourceDraftAndSolverSwitch` | `fake_cli` `solveHold` 暂停时 L0/L5 连续切档：solveCancels=0、solveStaleCancels=0、cancelled 信号 0；放行后 scheduleFinished 触发且结果有效完整；另一轮暂停时真实编辑任务使 stale 取消计数 1，放行后旧结果不发布且 finished=0 | 通过 |
| D18 | L0 底档从摘要临时打开高级对象并真正修改：一次应用、一笔撤销、按原策略重排，撤销恢复原工程且预设不变 | `editingDepthSummaryNavigation` 第 2 轮 | 从任务摘要真实点击设备 E1，暂停任务表单进入临时设备页，编辑 E1 容量 1→2：修订+1、事务+1、撤销深度+1、字节出现 `capacity=2`；返回任务表单恢复，档位 L1/非自定义/应用 features 不变、偏好写入 0；自动重排后 T1/T2 日期变化；一次撤销恢复原字节与基线日期，预设仍 L1 | 通过 |
| D19 | 隐藏条件冲突、只读历史、已删除对象：错误直达正确字段，历史无写权限，失效对象不误跳 | `editingDepthSummaryCalendarAndValidation` 第 2 轮校验、`editingDepthNavigationRollback` R06、`p2EntityNavigation` | 隐藏材料页点击摘要临时显示并聚焦 M1 行，数量设为 0 保存失败后表单不关闭、目标行仍展开且获焦、显示“数量必须为正”、其他草稿保留、零事务；历史/归档/只读定位拒绝且不改变页面/选择/偏好；临时页返回已删对象不误选邻行 | 通过 |
| D20 | 所有档位打开源码与方案比较，比较 `progressive-05.pfl` 与 `progressive-05-alt.pfl` 可达性与结果独立于档位、工程无额外差异 | `editingDepthCompareAcrossDepths` | L0–L5 每档源码动作可见可用、`source` 页签可见且可来回任务；比较动作每档可打开选择器；真实 `compareSnapshots` 的哈希等于两文件 SHA-256、归一化 JSON 与 diff 在六档完全一致且非空；每档项目字节/磁盘/修订/事务/保存/求解/脏标记不变，无临时态 | 通过 |
| D21 | 仅声明未绑定资源，随后绑定、撤销、源码重载：摘要区分定义/关联/实际限制，失效快照不显示为当前证据 | `editingDepthUsageSemantics`、`editingDepthUsageAndTemporaryNavigation` | 未绑定只显示“已定义未绑定”；绑定后未求解只显示“已绑定”；求解后显示“本次无待排或冲突”与 E1 容量限制任务 T2；编辑后结果失效只显示“结果已过期”，不显示旧限制/无待排；撤销恢复绑定但不复活旧结果；保存同路径重开后绑定保留、无当前结果与假限制，重新求解恢复真实语义 | 通过 |
| D22 | 同一工程 L0 与 L5 分别求解，输入摘要/目标/预算一致时日期、待排、分配、占用及预留一致 | `editingDepthMultipleProjectsAndRealCli`；直接 CLI | GUI 分别切 L0/L5 并调用真实 CLI 求解，完整 `currentResultSignature` 相等且磁盘未变；直接 CLI 对 `progressive-05.pfl` 独立运行归一化结果相等（feasible、2 任务、pending 空、usage 1） | 通过 |

### 4.2 P2-03 滑条专项验收矩阵

| 编号 | 实际修改或复现结果 | 测试函数或操作 | 断言与实测证据 | 结论及遗留 |
|---|---|---|---|---|
| S01 | 冷启动默认 L1；六个刻度等距、可悬停名称与新增能力，无提交 | `editingDepthSliderHoverCancelAndCompact`、`editingDepthSliderGeometryAndAccessibility` | 默认 L1；六刻度鼠标悬停 `hoveredValue()` 逐档正确且 `hovered` 计数 6、无 preview/commit/偏好写入；相邻刻度间距 ≥10px、首尾可命中；滑条/当前标签 accessibleName/Description 含当前档位与“逻辑计划/基础计划”；滚动不变档 | 通过 |
| S02 | L0 按住拖过五档到 L5：拖动中有多个预览，常驻工作区仍 3 个；松开一次切到 7 个 | `editingDepthSliderDragPreviewCommitCancel` | 拖过 1–5 级期间 `previewRequested≥5`、commits=0、档位仍 L0、资源页仍不可见、标签含“预览”；松开 commits=1 → L5、资源/现场页可见、零求解、偏好/磁盘未在预览中变化 | 通过 |
| S03 | L1 点击 L4 标签、L0 端点与轨道中间：直达最近目标，每次仅一次有效变化，无过渡 | `editingDepthSliderDragPreviewCommitCancel` S03 段 | 以真实鼠标事件点击 L4 标签带 → L4、commits=1、depthApplies+1；L1 点击 L0 端点 → L0、commits=1、应用+1；L0 点击 L3/L4 间轨道 3/4 处 → L4、commits=1、应用+1 | 通过 |
| S04 | L1→L5→L1 全程按住后松开：零有效提交、零界面重排、首选项与文档不变 | `editingDepthSliderDragPreviewCommitCancel` | 按住拖到 L5 再回 L1，previews≥2，松手后档位仍 L1、菜单 L1 勾选、未发生界面重排；另在 L1→L5 预览后 `cancelGesture()` 并重开，仍为 L1，磁盘字节未变，求解计数 0 | 通过 |
| S05 | 拖动中 Esc、失活、抓取丢失、工程切换均取消并忽略迟到释放；新工程按自身偏好显示 | `editingDepthSliderDragPreviewCommitCancel`、`editingDepthSliderHoverCancelAndCompact`、`editingDepthSliderPreviewDiff` | Esc/deactivate/UngrabMouse 发出 cancel、gestureActive=false，迟到 mouseRelease commits=0、档位不变；切换工程前 gestureActive=true，load 后取消计数递增、无提交、新工程显示其 L4 偏好，迟到释放无效 | 通过 |
| S06 | 左右键、Home/End、边界重复与滚轮：正确吸附、不循环、滚轮不变档、菜单/标签一致 | `editingDepthSliderDragPreviewCommitCancel` | Right 使 L2→L3，End→L5，边界 Right 仍 L5，Home→L0，边界 Left 仍 L0；滚轮事件不改档；菜单 L0 勾选与标签一致 | 通过 |
| S07 | L1 自定义仅加设备与实际进度，取消保持 L1；确认只增加所选模块及必要容器，班组/材料不自动选中 | `editingDepthCustomModulesAndColumnIsolation`、`editingDepthLowDepthScenarios` 自定义实际进度段 | 首次打开取消后仍 L1/非自定义/零求解；确认 equipment+actualProgress 后仅对应资源/现场子页可见，班组/材料/工序/空间页隐藏；从 L0 自定义仅勾 actualProgress 后可直接进入 `site/actuals`，无班组/材料/设备能力，切回 L0 再开自定义选择仍保留 | 通过 |
| S08 | 自定义时点击最近预设同刻度退出，重新打开保留原组合 | `editingDepthCustomModulesAndColumnIsolation`、`editingDepthSliderHoverCancelAndCompact`、`editingDepthSliderPreviewDiff` | 自定义（appliedValue=1）真实鼠标按下松开同级刻度后退出为 L1；再次打开自定义 equipment+actualProgress 勾选仍保留、crew 未勾选；预览中同刻度松手也退出自定义并切 L4 | 通过 |
| S09 | 自定义拖到 L5 后 Esc 保留自定义，Enter 恢复最近预设，组合不丢 | `editingDepthCustomModulesAndColumnIsolation`、`editingDepthSliderHoverCancelAndCompact` | 自定义拖动至 L5 按 Esc：cancel 计数 1、仍自定义且设备/实绩能力保留；再按 Enter 退出自定义并回最近预设 L1；后续重新确认自定义组合正常 | 通过 |
| S10 | 通过视图菜单切档、重启恢复、切换工程无重复提交/自动升档；菜单/工具栏一致，任务树独立 | `editingDepthMultipleProjectsAndRealCli`、`editingDepthTabAndMenuRouting`、`editingDepthDefaultVisibilityAndMenus` | 两工程偏好独立，重开保持 L0/自定义；切菜单/工具栏/滑条状态一致；任务树层级/展开不随切档改变；未命名工程不写偏好 | 通过 |
| S11 | 常规/窄窗口、紧凑入口与可访问性已有离屏自动化；100%/150%/200% 实机缩放与读屏人工验收未执行 | `editingDepthSliderGeometryAndAccessibility`、`editingDepthSliderHoverCancelAndCompact` | 离屏断言常规与紧凑弹层六刻度均在范围内且间距 ≥10px、首尾可悬停、紧凑入口可拖动、键盘 Home/End 可用、accessibleName/Description 与当前模式同步；未测试 100%/150%/200% 实机缩放与真实读屏软件，未生成人工截图 | 未验证（保留离屏自动化几何/语义证据；多 DPI/读屏人工验收未实测） |
| S12 | 源码草稿存在时拖动/切档，或求解中连续切档：草稿/选择/修改标记保留，无新增求解或中断原求解 | `editingDepthSourceDraftAndSolverSwitch`、`editingDepthSliderPreviewDiff`、`editingDepthSummaryNavigation` | 源码草稿文本/光标/选区/修改标记跨 L0/L5 保持，文档/磁盘不变；`fake_cli` 求解暂停时切 L0/L5 不取消原求解，放行后正常发布有效结果；拖动预览期间求解计数 0、文档不变；临时查看返回原视图无误 | 通过 |

## 5. 失败与复跑记录

- 本轮最终代码在 macOS arm64 离屏环境未出现测试失败：专项 27 passed / 0 failed（14701ms）；全量 UI 152 passed / 0 failed（50799ms）；相关 CTest 3/3 passed（51.25s）；全量 CTest 10/10 passed（51.74s）；`git diff --check` exit 0。
- 过程中仅执行过一次主动补强后的定向复跑（S03 标签/端点/轨道点击与 L0 自定义仅实际进度流程）：`editingDepthSliderDragPreviewCommitCancel`、`editingDepthLowDepthScenarios` 4 passed / 0 failed，随后完成上述专项与全量复跑；未通过放宽断言、跳过测试或修改默认档位换取通过。
- 上轮（P0.1）历史记录保留：全量离屏模态对话框计时下曾出现既有不稳定用例——`sharedEquipmentAndRefinement` 单独复跑 3 次通过、`sourceGuiLinks` 单独复跑通过、`releaseInSequence` 单独复跑 5 项通过、`editingDepthFieldPreservation` 模态交互改为 `ModalSteps` 后专项与全量通过。本轮这些用例包含在全量 152 项内再次通过。

## 6. 未验证项、限制与说明

- S11：未在真实桌面上执行 100%/150%/200% 多 DPI 与读屏软件人工验收，也无人工截图；仅保留离屏自动化刻度几何、首尾命中、紧凑拖动与可访问性语义证据，状态保持“未验证”。
- 任务书附录要求的人工操作记录“自定义仅开现场实绩”：已补充自动化等效流程（`editingDepthLowDepthScenarios` 最后一段，从 L0 打开自定义仅勾实际进度，进入 `site/actuals`，切回 L0 后重开自定义仍保留），未进行真人手工录屏/截图，因此不将其称为人工实测。
- “另存为”继承当前编辑深度偏好的系统文件对话框流程未单独自动化（该行为未在本轮修改；D13 的项目隔离、重启、切档与自定义恢复已自动化）。
- 全量回归的映射依赖测试通过 `CLI_PATH` 调用真实 `planforge-cli`，`editingDepthIsolationRoundTrip` 等同时校验了隔离环境；未收录的视觉主题/高对比度或辅助技术兼容性不在本轮范围。
- 未修改 PFL 格式、CLI 协议、排程算法/求解策略与历史只读语义；所有预览、临时展开与返回不写工程、不写长期偏好、不触发或中断求解，仅用户明确确认档位/自定义时写入长期偏好。

## 施工方式增量

六档保持不变。Feature::ExecutionModes 使用位 27，模块键 executionModes，L3 起默认启用。自定义组合按已保存键恢复。L0–L2 对已有方式提供摘要和临时展开，无方式隐藏入口。L3 编辑候选和策略，设备、工种与生产率由相应模块控制。L4 延用共同现场约束，L5 允许确认实际方式。methodDepth、methodTransaction、methodCli 分别检查披露、事务和进程求解。
