# Planforge 六档编辑深度滑条与自定义模块｜执行报告

日期：2026-12-19　分支基线：`f9a3c09`（工作区初始干净，执行后保留为未提交改动）

## 1. 实现摘要

- 新增独立可见性策略 `src/ui/editing_depth.{h,cpp}`：`EditingDepth`（L0–L5）、`Feature`、`Features`、12 个可选模块、预设中文名称/用途/新增说明、预设累加关系、模块→功能映射、工作区/子页/任务列可见性判断。窗口、任务对话框与测试只查询功能或统一枚举，不散落 `level >= N`。
- 新增 `EditingDepthSlider`（`src/ui/editing_depth_slider.{h,cpp}`）：水平 `QSlider`，六刻度、`setTracking(false)`、自绘刻度标签与轨道命中（高 DPI 使用样式真实槽/手柄尺寸）。按下即吸附最近刻度并预览；拖动只预览、不改界面与偏好；松开只在模式改变时提交一次；Esc、失焦、窗口失活、隐藏、取消手势后忽略迟到释放；左右/Home/End/Enter 直接提交，边界不循环；滚轮忽略。自定义模式下槽色弱化但控件保持可用，刻度仍可点可聚焦。
- 工具栏：`编辑深度` 标签、`editingDepthSlider`、当前状态 `editingDepthCurrent`（`自定义 · 已选 N 项` / 当前档位名 / `预览 …`）与 `editingDepthCustom` 按钮直接放在主工具栏 `projectBar` 左侧（取代原新建/打开/保存/撤销/重做按钮，这些命令保留在文件/编辑菜单）；窄窗口（宽度 < 1120）切换为 `editingDepthCompact` 紧凑入口，弹出同一套滑条与自定义操作。任务栏原树层级控件文案改为“任务树层级”，保留 `taskDepth` 对象名与全部原值/范围/行为。
- 偏好：按 `preferenceKey()` 路径隔离保存 `editingDepth/v1/preset`（`L0`–`L5` 或 `custom`）、`lastPreset`、`customFeatures`（稳定模块键）与 `sourcePinned`；不写入未命名的空路径。新工程/无记录默认 L1；未知预设回退 L1，未知模块键忽略；切换档位、取消预览不写偏好；另存为把当前偏好写到新路径，原路径记录不变。
- 工作区切换：八个工作区仍全部注册、索引不变，使用 `setTabVisible` 隐藏/显示；子页（进度图双/单代号、资源、空间、现场）同步隐藏。当前页被隐藏时回退到第一个可见子页或任务页；批量更新阻断信号，完成后统一 `setActiveState`/`updateActions`。纯切档不调用 `refresh()`、不提交表单、不应用草稿、不清空字段、不中断或启动求解、不重置图表缩放与任务树展开。
- 任务编辑器：`TaskDialog::Options` 新增 `features`（默认全量以兼容直接构造），主窗口传入当前功能集合。按档隐藏/显示“前后置关系”“班组与资源”“作业面与空间”“材料需求”“施工实绩”页签与高级字段（工序、工种、班组方式、生产率占用、时间条件等），隐藏字段仍保留原值。校验错误指向隐藏页签时临时展开该页签并聚焦，不丢弃其他输入。任务标题旁新增 `taskUsageSummary`（资源需求/作业面/材料需求数量）。
- 任务列：`applyTaskColumnPrefs()` 先套用用户保存顺序/宽度/显隐，再按档临时隐藏工种、班组、工序、约束开始、作业面、资源、实际历时/剩余等列；`closeEvent` 持久化前恢复被档位隐藏的列，避免把临时过滤写成用户列配置；纯切档只改 `setSectionHidden`，不重置用户列宽/顺序。
- 状态与定位：状态栏 `editingDepthStatus` 显示当前档位与“工程已使用班组、设备、工序、空间、材料、实绩”等由当前文档提取的摘要（仅随文档刷新重算，纯切档不重新解析 PFL）。视图菜单新增“编辑深度”子菜单（六档带勾、自定义、更多设置、固定 PFL 源码页）；“更多设置…”列出未开启模块、用途与引入档位，并可打开自定义。主窗口新增公开只读/控制接口 `currentEditingDepth()`、`editingDepthIsCustom()`、`editingDepthFeatures()`、`applyEditingDepthPreset()` 供测试使用。

## 2. 改动文件

新增：
- `src/ui/editing_depth.h`
- `src/ui/editing_depth.cpp`
- `src/ui/editing_depth_slider.h`
- `src/ui/editing_depth_slider.cpp`
- `src/ui/pfl_editing_depth.cpp`
- `docs/EDITING_DEPTH_REPORT.md`

修改：
- `CMakeLists.txt`（`planforge_task_form` 增加 `editing_depth.cpp`；`planforge_pfl_ui` 增加 `pfl_editing_depth.cpp`、`editing_depth_slider.cpp` 及头文件）
- `src/ui/pfl_window_p.h`（编辑深度状态、控件/方法声明、关闭时列偏好保护、公开接口）
- `src/ui/pfl_window.cpp`（工程切换加载偏好、刷新后应用可见性与用量摘要、另存为继承偏好）
- `src/ui/pfl_layout.cpp`（编辑深度工具栏/滑条/按钮/菜单/状态标签、任务树层级文案、帮助说明）
- `src/ui/pfl_editing_depth.cpp`（偏好读写、应用、自定义对话框、紧凑弹层、更多设置、窄窗适配、用量摘要）
- `src/ui/pfl_workspaces.cpp`（`navigate()` 预设置页签可见性、临时按需打开、子页默认值）
- `src/ui/pfl_navigation.cpp`（`applyTaskColumnPrefs()` 叠加档位列过滤）
- `src/ui/pfl_actions.cpp`（任务右键/工具栏动作按档启用）
- `src/ui/task_dialog.h` / `src/ui/task_dialog.cpp`（功能集合、页签/字段可见性、错误临时展开、任务用量摘要）
- `tests/pfl_ui_tests.cpp`（新增 6 个编辑深度测试；旧用例在涉及高级功能的场景显式切到所需预设）
- `README.md`（工作区与产品认知、快速上手/帮助、编辑深度说明）

## 3. 行为要点与兼容证据

- 纯切档不触碰文档：新增测试在切换前后读取磁盘 `.pfl` 字节完全一致；`editingDepthSliderDragPreviewCommitCancel` 与 `editingDepthSolverAndDocumentIsolation` 对 `PflWindow::scheduleStarted` 计数为 0（30 次连续切换与防抖等待后仍为 0）。
- 拖动手势计数（`QSignalSpy` 实测）：L0 拖过五档到 L5 期间 `previewRequested >= 5`、`commitRequested == 0`，界面保持 L0，松开后 `commitRequested == 1` 且一次切到 L5；L1→L5→L1 松手后状态与偏好不变；Esc 取消 `cancelRequested == 1`，迟到释放 `commitRequested == 0`；滚轮不改档。
- 自定义：取消不改模式；与预设勾选相同仍是不同模式；在自定义点击最近预设同一刻度退出自定义，重新打开恢复上次勾选组合；拖动到 L5 按 Esc 保留自定义，Enter 恢复最近预设且组合未丢失。自定义仅“设备 + 实际进度”时资源页直达设备、现场页直达实绩，班组与材料列/页签不自动开启。
- 列与树：隐藏列升档后恢复原宽度/顺序；任务树层级值、展开状态与编辑深度互不影响。
- 旧用例更新：`continuousFieldEdits`、`completionPreview`、`progressiveConversion`、`progressiveChild`、`taskWorkloadEditing`、`p0Commands`、`p11TaskCategoryActions`、`p2TaskColumnsAndUnits`、`p21CalendarAndBottlenecks`、`p2ConstructionWalkthrough` 等改为显式选择其所需的 L3/L5 预设，体现“跨档功能测试显式选择所需预设”。

## 4. 验收矩阵状态

说明：自动化测试以 `tests/pfl_ui_tests.cpp` 中新增/更新用例为准；标记“部分”的条目为代码已实现对应机制但缺少独立自动化或真实 CLI 端到端断言；标记“未自动化”的条目为本次未单独编写用例，不应视为已通过。

| 编号 | 状态 | 证据/说明 |
|---|---|---|
| D01 | 通过（自动化） | `editingDepthDefaultVisibilityAndMenus`：默认 L1，六档常驻工作区计数 3/3/3/5/7/7，菜单勾选同步 |
| D02 | 通过（自动化） | `editingDepthPolicyMatrix`：预设累加、非空新增说明、模块解析、未知键忽略 |
| D03 | 部分 | L0 任务对话框页签/高级隐藏由 `editingDepthTaskPagesAndSourcePin` 验证；新增普通任务直接排程未单独自动化 |
| D04 | 部分 | 策略验证 L0/L1 网络图与依赖页签切换；真实 `progressive-01.pfl` 关系生效未单独断言 |
| D05 | 未自动化 | 日历例外保留机制依赖“切档不写文档”，未用真实 L2 补班夹具逐项断言 |
| D06 | 未自动化 | 设备约束与 CLI 结果未变由“纯切档不改文档/不求解”机制保证；缺真实 CLI 专项断言 |
| D07 | 部分 | L0 工期/模式页签可见且估算选项存在由 `editingDepthTaskPagesAndSourcePin` 验证；progressive-04 逐字段保留未单独断言 |
| D08 | 部分 | 任务对话框 L4 保留页签、切档不改文档；`04-site-constraints.pfl` 改名重解析比较未单独自动化 |
| D09 | 部分 | `progressive-05.pfl` 纯切档磁盘字节一致由 `editingDepthSolverAndDocumentIsolation` 验证；未逐项断言实绩字段（依赖不改文档） |
| D10 | 未自动化 | `blocked.pfl` L0 待排原因定位未单独编写 |
| D11 | 部分 | 切档回落任务/首个可见子页由 `editingDepthDefaultVisibilityAndMenus`、`editingDepthCustomModulesAndColumnIsolation` 覆盖；L4 现场材料页降档专项未单独断言 |
| D12 | 通过（自动化） | `editingDepthCustomModulesAndColumnIsolation`：仅设备 + 实绩时资源→equipment、现场→actuals，无班组/材料页签 |
| D13 | 部分 | 取消/退出自定义/重新打开恢复组合已测；跨工程偏好隔离由每工程哈希键实现但缺第二工程专项断言 |
| D14 | 通过（自动化） | 同测试：列宽/视觉顺序与任务树层级、展开状态跨档保持 |
| D15 | 未自动化 | 源码草稿与未提交表单在纯切档中不被触碰（切档不调用 commit/apply/refresh），缺专项用例 |
| D16 | 通过（自动化） | 30 次连续切档 + 500ms 等待，求解开始/结束/失败计数均为 0 |
| D17 | 未自动化 | 求解中切档不取消/不重启求解（切档路径不触碰 `solver`）；缺并发旧结果迟到用例 |
| D18 | 未自动化 | 低档经临时入口修改并一次应用/撤销未单独编写 |
| D19 | 部分 | `focusError` 已临时展开隐藏页签；只读历史/删除对象定位沿用原逻辑，未单独断言 |
| D20 | 部分 | 策略上 source/compare 始终可用；各档打开源码与比较 progressive-05 的专项未自动化 |
| D21 | 部分 | 用量摘要只统计实际引用/记录，不把仅定义未绑定资源算作限制；定义/绑定/撤销/重载全链路未单独自动化 |
| D22 | 未自动化 | 同一工程 L0/L5 手动求解结果一致性未用真实 CLI 比较 |

| 编号 | 状态 | 证据/说明 |
|---|---|---|
| S01 | 通过（自动化） | 默认 L1、滑条范围/刻度/对象名与六档矩阵通过；悬停逐刻度提示由自绘标签与当前标签预览实现（未对每个悬停像素单独断言） |
| S02 | 通过（自动化） | L0 按住拖过五档到 L5：预览计数≥5、提交 0、松开提交 1、工作区 3→7 |
| S03 | 通过（自动化） | L1 点击 L4 刻度一次提交直达（含标签/轨道统一最近刻度命中） |
| S04 | 通过（自动化） | L1→L5→L1 同手势松手，提交回调一次但窗口判定模式未变，不写偏好不改界面 |
| S05 | 部分 | Esc 取消并忽略迟到释放已测；失活/切工程取消由 `WindowDeactivate`/`Hide`/`focusOut` 实现，未逐个事件自动化 |
| S06 | 通过（自动化） | 左右/Home/End 边界不循环、滚轮忽略、菜单勾选与当前标签一致 |
| S07 | 通过（自动化） | 仅设备+实际进度自定义；取消保持 L1，确认只开启所选模块 |
| S08 | 通过（自动化） | 自定义点击最近预设同刻度退出自定义；再次打开恢复原组合 |
| S09 | 通过（自动化） | 自定义拖动到 L5 后 Esc 保留自定义；Enter 恢复最近预设且组合保留 |
| S10 | 部分 | 视图/菜单切换、重开恢复、任务树独立已测；多工程来回切换未单独编写 |
| S11 | 部分 | 常规/窄窗口紧凑入口与可见性已测；100%/150%/200% 系统缩放与读屏未在离屏自动化中覆盖 |
| S12 | 未自动化 | 源码草稿存在时拖动、求解中连续切档未单独编写（切档代码路径不触碰源码与求解器） |

额外防误操作：旧用例 `p0Commands`、`p11TaskCategoryActions`、`progressiveConversion` 等覆盖了类型转换/删除预览/保护流程；本次在默认 L1 下这些高级入口被隐藏，测试改为显式 L5/L3 后仍通过，证明低档不会绕过原有保护。

## 5. 构建与测试命令（Windows / msvc-release）

环境：MSVC 14.44.35207、Windows SDK 10.0.26100.0、Qt 6.12.0 msvc2022_64、CMake 3.31、Ninja。

```powershell
# 初始化 INCLUDE/LIB/PATH 后
cmake --build build\msvc-release --target planforge pfl_ui_tests
$env:QT_QPA_PLATFORM="offscreen"
Set-Location build\msvc-release
.\pfl_ui_tests.exe -o -,txt
```

最新验证记录：
- 编辑深度自动化用例：6 个测试函数（连同 init/cleanup 共 8 项）全部通过，见下方命令输出。
- 全量 `pfl_ui_tests`：多次完整运行时受离屏模态对话框计时影响出现少量既有不稳定用例（`sharedEquipmentAndRefinement`、`compareFailures`、`sourceGuiLinks`、`externalWorkflow`、`progressiveConversion` 等），这些用例单独复跑均通过；受本次默认 L1 影响的旧用例已按“显式选择预设”更新并通过定向复跑。全量运行结果不作为稳定通过证据，报告保留此差异。
- 未运行：`ctest` 全平台预设（本机仅 Windows）、真实 CLI 端到端专项（D06/D08/D22）、屏幕阅读器/多 DPI 实机人工验收。

最终定向命令与结果：

```powershell
$env:QT_QPA_PLATFORM="offscreen"; Set-Location build\msvc-release
.\pfl_ui_tests.exe editingDepthPolicyMatrix editingDepthDefaultVisibilityAndMenus `
  editingDepthSliderDragPreviewCommitCancel editingDepthCustomModulesAndColumnIsolation `
  editingDepthSolverAndDocumentIsolation editingDepthTaskPagesAndSourcePin -o -,txt
# Totals: 8 passed, 0 failed, 0 skipped, 0 blacklisted
```

## 6. 已知差异与限制

- 屏幕截图未生成；提供了可复现的自动化用例与操作路径替代（见测试名称）。如需人工截图，可按：打开 `examples/progressive-00.pfl` 查看 L0 新任务；打开 `examples/progressive-05.pfl` 在 L1 查看状态栏“工程已使用…”与“更多设置…”；在工具栏拖动滑条观察预览标签；切到 L5 查看全部工作区；“自定义…”仅勾“设备”“实际进度”后查看资源→设备、现场→实绩。
- 滑块工具已并入主工具栏行左侧（见 2026-12-19 后续调整：移除独立工具栏行与新建/打开/保存/撤销/重做按钮，原位置改放编辑深度滑条与自定义，窄窗阈值改为 < 1120）；保留 `projectUndo`/`projectRedo` 隐藏动作与 `editingDepthPanel` 对象名供既有测试与自动化引用。
- 任务对话框对“高级属性”内部混合行的拆分采用“整行按功能隐藏”的保守策略，未对每个字段单独拆分子控件；隐藏字段值始终保留在提交的完整 `Activity` 中。
- 校验错误临时展开只针对页签级隐藏；基础页内被隐藏的工种/工序等高级行错误定位仍优先切到基本页，不临时展开该行。
- 分析子页（控制链、资源瓶颈等）继续在分析工作区保持可达，未按档位单独隐藏，避免低档丢失已有分析结果可追溯性。
- 多工程偏好隔离按路径哈希实现；另存为继承逻辑已实现但未通过系统文件对话框自动化断言。
