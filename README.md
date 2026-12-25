<div align="center">

  <h1>Planforge · 工程计划横道图</h1>
  <p>基于 C++20、Qt 6.12.0 和 PFL 的单机施工进度计划软件。</p>
  <p>
    <a href="https://isocpp.org/"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
    <a href="https://www.qt.io/"><img src="https://img.shields.io/badge/Qt-6.12.0-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.12.0"></a>
    <a href="https://cmake.org/"><img src="https://img.shields.io/badge/CMake-Ninja-064F8C?logo=cmake&amp;logoColor=white" alt="CMake + Ninja"></a>
    <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0-blue" alt="GPL v3"></a>
  </p>
</div>

Planforge 用于编制和更新本地施工计划，核心是一套纯文本的工程语言 **PFL**（Planforge Language）。**工程的唯一事实来源是 PFL 文本**：任务、里程碑、施工日历、现场资源、约束、实绩与计划假设全部写在 `.pfl` 文件中。求解、校验、比较、格式化都由 `planforge-cli` 直接读取 PFL 完成。

- **PFL 是工程本体**：不依赖数据库或私有二进制格式，可用任意文本编辑器、Git 和 AI 工具读写。
- **GUI 是修改 PFL 的便捷入口**：桌面版把表单编辑、源码编辑、校验、合并和撤销统一落到同一份 PFL 文档上，最终仍以 PFL 文本保存。
- **AI 可直接改 PFL**：通过 `planforge-cli` 的 `schema`、`validate`、`solve`、`compare`、`explain`、`format` 形成闭环，无需操作界面。
- **GUI 负责取回计算结果并可视化**：窗口调用同目录的 `planforge-cli` 对 PFL 求解，取回排程结果后在界面中渲染横道图、双代号/单代号时标网络图，并支持导出 PNG。

```text
  ┌─────────────┐   编辑/校验/应用   ┌──────────────────┐   solve/validate   ┌───────────────┐
  │  GUI 表单 /  │ ───────────────▶ │  PFL 文本（唯一源）│ ────────────────▶ │ planforge-cli │
  │  PFL 源码页  │ ◀─────────────── │   .pfl            │ ◀──────────────── │  求解 / 校验   │
  └─────────────┘   草稿 / 定位/合并 └──────────────────┘   结果 JSON / view  └───────────────┘
        │                                      ▲                                       │
        │ 横道图 / 网络图 / PNG 导出             │ 直接读写同一份 PFL                      │
        ▼                                      │                                       ▼
  ┌─────────────┐                       ┌─────────────┐                        ┌───────────────┐
  │  可视化结果   │                       │  AI / 外部工具│                        │ 结果历史 / 归档 │
  └─────────────┘                       └─────────────┘                        └───────────────┘
```

## 快速上手

### 桌面版

构建并运行 planforge，打开 [住宅装修](examples/construction.pfl) 或 [模板与通道](examples/native.pfl)。建议先另存为新的 `.pfl` 文件再修改。

- **PFL 源码页**：直接编辑工程原文。左侧大纲按分区跳转与折叠，支持 Ctrl+F 查找、Ctrl+H 替换、Ctrl+Space 补全；输入后自动校验，点击“应用修改”生成一笔工程事务并刷新任务、资源与图表，Ctrl+S 应用并保存。非法工程会进入独立的修复窗口。详见[源码编辑与恢复](docs/PFL_SOURCE_EDITOR.md)。
- **工程设置**可在“项目”修改基本信息与工种。“项目 → 项目日历”和“视图 → 日历”均打开一级日历页。切至 L2 或在自定义中开启日历模块后，可查看工作班次、选中日期的出勤状态和例外列表，双击日期即可编辑例外。要求完工用于评价偏差。优化目标、资源平衡和班组工时在“排程 → 排程设置”。单次计算运行时限在应用偏好中按分钟设置，0 表示不限，不写入工程。
- **编辑深度六档滑条**：主工具栏左侧（原新建/打开/保存/撤销/重做按钮位置）提供“编辑深度”六档滑条（L0 基础计划、L1 逻辑计划、L2 时间计划、L3 资源计划、L4 现场计划、L5 动态计划）、当前档位名称和独立“自定义…”按钮；首次默认 **L1 逻辑计划**。切换只改变常规界面入口的可见性，不修改 PFL 格式、文档内容、排程算法或求解调用；已设置的条件仍全部参与排程，隐藏字段保留原值并可读。L0 常驻任务、甘特图、基础分析；L1 增加前后置与网络图；L2 增加项目日历与时间条件；L3 增加资源、工序库、班组生产率与按需“管理作业面容量”；L4 增加空间与路径、现场材料/到货；L5 增加实际进度与实耗；PFL 源码、诊断、控制链、历史只读证据、方案比较和已有结果解释始终可达。主标签、菜单、快捷键和回落共用同一套路由：优先保留当前合法子页，否则选该区首个可见子页，整个工作区隐藏则回任务页；显式定位（摘要链接、对象定位、错误跳转）通过“临时展开 · 返回原视图”只打开目标所需父页、子页和字段，不写长期偏好，返回或关闭后恢复原页、对象和焦点。拖动只移动滑块并高亮目标档位，松开一次应用，Esc/失活/失去抓取/切换工程取消并忽略迟到释放；悬停只高亮刻度；键盘左右/Home/End 直接切档，滚轮不改档。自定义模式按 12 个模块勾选并单独记忆，不能与预设混用。隐藏动作按所在模块开放并按业务前提实时计算可用性，父菜单由可见子项推导；“更多设置…”列出缺失模块的用途与起始预设，可“仅本次打开”临时展开（无目标任务时提示先选择或进入合适管理页），或“切换至 Lx”一次确认切档并保留原自定义组合，全部开放时显示简短空状态。任务表单顶部摘要区分已绑定、已定义未绑定与已设置，仅用当前有效结果说明限制对象和原因，无待排或冲突时显示“本次无待排或冲突”，过期结果不当作当前证据；摘要项可鼠标或键盘点击，当前任务的隐藏字段在原表单临时展开并聚焦所在页/分组/行，跨工作区保留未提交草稿并在返回后恢复焦点；校验失败会临时显示并聚焦目标字段，其他草稿不变。偏好按工程保存在本地设置中，另存为继承当前偏好且原路径记录不变。任务树旁的“任务树层级”只控制树展开，与编辑深度相互独立。
- **表单内动态披露与草稿保护**：普通任务只需名称和工期即可继续；固定工期（含 L5）不展示工程量、产量、效率、共享班组占用和同步预览。切换“独立工程量估算”后按需展开工程量、单位、产量周期、综合产量与预计工期，效率默认折叠且非默认值显示摘要；估算在 L0 即可使用，200 m²、40 m²/工日会按 480 分钟工日与效率 1 显示 2400 分钟，切回固定工期恢复原手填值，临时展开不会在固定工期重新露出生产字段。工期/需求/到货/实绩字段随业务方式、任务类型与状态就地显隐，已配置但收起的条件显示摘要并可临时展开；临时展开仅放宽深度与折叠，不改变原记录、编辑深度或偏好。任务和资源需求分别按稳定资源身份保存开始阶段分钟、结束阶段分钟与直到释放事件，通用资源需求入口同样分方式保留草稿；会移除旧参数的保存先列出影响并可取消，取消后回到表单保留其他未应用草稿。提交任务实绩前按候选数据日期校验实绩时间，候选验证或核对取消后仍留在原表单改正，外部版本变化则拒绝陈旧提交。到达记录由已实收改为待发生或预计前必须明确展示旧实收时刻、移除字段与影响，取消保留草稿和历史。任务实绩的空工作区间/占用表默认收起，各自提供可键盘激活的添加入口，点击后仅展开对应表并聚焦首个编辑器；已有记录显示条数摘要，状态往返不清空历史。普通 L3 新绑定只可选全程/工作区间，开放阶段占用模块后才可新增开始/结束/直到释放；非通道资源展开“更多设置”不会出现不可保存的作业面勾选框。校验与摘要共用稳定行键/字段定位，隐藏页会临时展开到准确行和单元格，材料搜索过滤、重复记录键、缺失目标均有明确处理。通用业务表单每次提交从本轮种子重建候选（含路段关联通道副记录），失败保留控件草稿、不夹带已切换类别或已恢复初值的隐藏字段；资源新建按入口预选类别，容量显示真实默认 1、保留显式 0，材料单位跟随主数据且手工冲突可恢复；到货待发生不显示时间、预计在“预计时间/来源事件”间互斥、实收要求不晚于基准的实刻。自动化覆盖离屏任务/表单交互与四份样例副本的切档、摘要临时返回、仅改名与占用变更成对保存及同版 CLI 归一化对照；100%/150%/200% 实机缩放与读屏人工验收仍未进行。
- **九个工作区**：主窗口注册九个工作区“任务 / 进度图 / 日历 / 资源 / 工序库 / 空间与路径 / 现场 / 分析 / PFL 源码”，默认 L1 下常驻显示任务、进度图与分析三项，其余随编辑深度或自定义模块显示，源码按需打开（任意档位均可从“视图”访问，另有“更多设置…”列明缺少模块及所属档位）。任务页集中任务树、属性编辑和施工组织入口；进度图内部切换横道图、双代号和单代号时标网络图；资源页含班组、设备、资源日历、班组工作区间和材料（含计划需求）；工序库含工序标准、步骤模板、步骤关系、工序衔接、现场实例和公共库；空间与路径含作业面/通道、节点、路段、路线、空间状态、空间前提和完成效果；现场含实绩、材料到货与实耗、空间状态、现场时间线与冲突；分析含排程分析、控制链、资源瓶颈、方案比较和只读结果历史。高级工程记录移至“工具 → 高级工程记录”，保留记录 CRUD 与源码定位。
- **任务表与单位**：任务表默认显示任务名称、工期、开始、完成等核心列；工种、班组、工序、约束开始、作业面、占用资源与实际历时等列由编辑深度及列设置共同控制（低档临时隐藏，升档恢复用户原有列序、宽度与显隐），任务名称列始终保留。点击编号表头按事件、任务分组并按编号数值排序，另可显示计划顺序列；在“列设置…”中按稳定列标识调整可见性、顺序和宽度，可恢复默认并跨重启保存，任务名称列始终保留。工期按工日（480 分钟）、自然日（1440 分钟）、小时和分钟友好显示；等待/养护按自然连续时间，工程量模式读取领域预测公式，未记录/未计算/汇总任务显示“—”或明确状态，不用占位工期或格式化字符串排序。
- **统一编辑语义**：任务属性底部为“应用”“应用并关闭”“取消”。“应用”只提交到内存 PFL 且保持表单打开，可继续修改；取消丢弃尚未应用的修改；“保存”或另存为才写盘；“撤销/重做”作用于完整工程事务，源码页局部编辑使用编辑菜单或标准快捷键。跨分类修改、批量附属记录和单对象编辑均为一次提交、一次撤销。列表管理器逐项提交，关闭前若有已提交修改会提示“关闭并保留 / 继续编辑”，有未提交批量草稿时提示放弃确认。
- **对象定位与现场入口**：“视图 → 定位对象…”（Ctrl+Shift+L）提供统一实体选择器，可按任务、事件、资源、材料、工序、空间类型过滤并搜索编号/名称，空间包含路径节点、路段和路线，同名对象按类型和编号区分。资源瓶颈表可分别双击任务、资源、空间和材料列定位对应对象；资源“关联任务”可再打开任务属性或横道图；源码记录可双向定位到任务、资源、材料、工序和空间。历史与归档始终只读，不能把历史对象当作当前工程直接编辑；源码草稿未处理、对象已删除或被筛选隐藏时会明确提示。材料页“需求与实耗…”可按任务查询计划需求、实耗与差额并定位任务。
- **任务内新增资源**适用于显式资源池的普通任务。“新增资源…”单独提交资源并保留任务输入，新设备需手动勾选，班组由排程器分配。取消任务仍保留已提交的资源。工程级撤销/重做使用“编辑”菜单或标准快捷键，源码局部编辑同样使用编辑菜单或快捷键。
- **工序与空间工作区**：工序标准、步骤模板、步骤关系、工序衔接、现场实例和公共库位于“工序库”子页；作业面/通道、路径节点、通行路段、运输路线、空间状态、空间前提和完成效果位于“空间与路径”子页，并复用同一 `RESOURCES` 编辑器和编号。现场实绩、材料与空间状态位于“现场”子页。
- **表单编辑**：任务、日历、工种、资源、约束、工序模板、路径与空间、现场记录等都提供表单入口，本质是把修改写回 PFL 文档事务；任务树、资源树、图表和记录列表可“定位 PFL 源码”，源码中也可反向“定位图形界面”。
- **排程与可视化**：点击“计算排程”后窗口通过同包 CLI 对当前 PFL 求解，取回结果并刷新任务表以及独立控制的横道图、双代号/单代号时标网络图，三种图保留各自缩放、筛选与 PNG 导出。“将当前排程设为计划基线”写入可撤销的 `PREVIOUS_PLAN`，“排程 → 历史浏览器/归档当前快照”管理只读历史。图表中双击唯一命中的任务可打开属性（保持图表页）；右键可定位任务树、打开属性、查看前后置、查看排程原因、查看关联资源或定位 PFL 源码；重叠节点不猜测并提示回到任务树，失效结果或空白处不提供编辑动作。
- **外部协作**：窗口监视磁盘上的 PFL 文件；外部修改在无本地编辑时自动重载，有本地编辑时可比较、合并或另存副本。修改需要显式保存。

### PFL 与命令行

仓库提供[从单任务到一层混凝土浇筑的 PFL 示例](examples/README.md)，每个示例都有对应的求解观察点。

从项目根目录运行。以下使用 macOS Release 构建。Linux 将程序路径换为 `./build/linux/planforge-cli`，Windows 换为 `.\build\msvc-release\planforge-cli.exe`。

```sh
./build/macos/planforge-cli validate examples/construction.pfl --json
./build/macos/planforge-cli solve examples/construction.pfl --output build/result.json
./build/macos/planforge-cli explain examples/construction.pfl --task T103 --json
```

`planforge-cli` 提供 `schema`、`validate`、`solve`、`present`、`compare`、`format`、`explain` 子命令。`compare` 比较两份 PFL 方案，`format` 生成规范文本。退出码 `10` 表示部分任务待排，JSON 仍包含已排任务和阻塞原因。命令参数和完整工作流见 [CLI 使用步骤](docs/AI_WORKFLOW.md)、[PFL v1 规范](docs/LANGUAGE_SPEC.md) 和 [JSON 契约](docs/RESULT_SCHEMA.md)。

### 用 AI 修改 PFL

AI 或外部工具直接操作 PFL 文本，再通过 CLI 验证，流程与[文件比较施工方案](docs/AI_WORKFLOW.md)一致：

1. 用 `planforge-cli schema --json` 查询字段、引用和条件字段，在副本上修改 PFL。
2. 依次执行 `validate`、`solve`、`compare`，检查诊断、退出码、待排原因、实绩与基准变化。
3. 将确认过的副本替换到工作路径；原生窗口检测到外部修改后可自动重载或进入比较与合并。

`solve` 支持 `--result` 与 `--view` 输出完整结果快照和界面投影，GUI 正是通过这套[进程协议与命令示例](docs/ENGINE_PROCESS_PROTOCOL.md)取回数据并核验摘要；也可用 `present` 对已有结果跳过求解直接重放。VS Code 扩展见 [tools/vscode-pfl](tools/vscode-pfl/README.md)，仅提供本地着色。

## 工程文件

工程文件为 UTF-8 的 `.pfl` 纯文本。默认桌面程序直接读写 PFL，命令行可用 `planforge examples/native.pfl`。窗口通过同包 CLI 对私有输入快照求解，结果默认保存在内存，不写回工程文件；求解结果不会成为工程事实。

## 项目范围与排程模型

围绕一个本地施工计划，提供任务树、工作日历、任务关系、事件/里程碑、班组与空间资源平衡、关键路径、横道图和时标网络图。当前不包括成本和多项目管理。

默认按固定工期排程。也可以在 PFL 中录入独立实绩、单班组工程量与生产率、阶段性资源占用、空间条件及共享材料库存。数据日期（实绩截止日）将已记录的现场实绩与后续预测衔接起来，历史计划可作为稳定性偏好。详见[现场排程与局限](docs/SITE_SCHEDULING.md)。

- **任务实例**：持续执行，有开始和完成时间，可占用班组、设备和作业面容量。工期按分钟保存，1 工日 = 8 小时；区分工作日历与自然连续时间。
- **事件实例**：零工期，用于图纸批准、材料到场、验收通过和作业面移交等事实。支持前序推导、预计发生、已实际发生和待发生；待发生事件阻断后续任务。
- **汇总任务**：日期由后代任务汇总，不作为普通末级活动参与排程。
- **工序与衔接**：一道工序可直接生成一条现场任务。工序衔接规则定义上下道工序和交接间隔，排程时按同一上级任务及共同作业面生成现场关系。多步骤作业模板仍可生成任务和事件。
- **资源与空间**：班组按所需工种能力自动分配；设备、作业面和路径按容量参与平衡。资源竞争形成的先后顺序属于计算结果，不写成固定工艺关系。
- **输入与结果**：任务定义与排程输出分离，排程结果默认保存在内存，CLI 可用 `--result` 保存完整快照。

末级任务和事件之间只使用 **完成后开始（FS）** 关系。后续项最早可在前置项完成并经过设定间隔后开始，间隔可用工作日或自然日。现场事件可先设置为“待发生”以阻断后续施工，确认后改为“已实际发生”并填写时间，再重新排程。

### 排程策略与结果解释

引擎提供 `earliest`、`stable` 和 `continuity` 三种策略，分别优先考虑完工时间、与历史计划的偏差和班组转场次数。引擎在预算内生成候选，独立检查日历、容量、库存及其他硬约束，再从通过校验的候选中选取结果。搜索采用有限启发式。详见[引擎与目标](docs/ENGINE.md)。

CLI 的 `solve` 和 `explain` 可查看限制、待排根因与控制链。预测开工的控制链根据实际绑定的约束回溯，可能经过材料、资源或释放事件。JSON 中的 `control_chain.float_calculated` 为 `false`，因此控制链不提供 CPM 总时差或自由时差。详见 [JSON 契约](docs/RESULT_SCHEMA.md)。

## 桌面界面与图表

Windows 与 macOS 统一使用 Qt Fusion 控件样式、固定浅色调色板、14 逻辑像素基础字体及同一份应用级样式表，覆盖主窗口与对话框。系统深色模式不改变应用主题；字体仍按本机可用中文字体回退，字形、系统标题栏和屏幕缩放下的像素渲染可能存在差异。

通过“文件”菜单打开或保存工程，点击“排程”或“重新排程”取回 CLI 结果并生成可视化。直接启动或从 VS Code 启动时，优先恢复最近打开且仍存在的 `.pfl` 工程。文件无法解析时以空窗口启动并在状态栏提示，不弹出修复对话框。命令行传入工程路径时以传入的为准。

主窗口注册九个工作区：任务、进度图、日历、资源、工序库、空间与路径、现场、分析、PFL 源码。PFL 源码标签页在所有档位和自定义模式下始终可见，可查看完整工程。常规入口先由“编辑深度”控制可见性（默认 L1 逻辑计划，日历从 L2、资源/工序库从 L3、空间/现场从 L4、实绩从 L5 起显示，或由自定义模块单独开启），隐藏只影响界面显示，工程文件仍保留全部高级字段与约束。进度图内部以三个子页分别承载横道图、双代号时标网络图和单代号时标网络图（L0 仅横道图，L1 起显示两种网络图），各自带页内控制栏和独立缩放、筛选、导出；任务表默认只显示六列核心信息，其他列通过“列设置…”开启。横道图可单独展开/收起和筛选层级。滚轮缩放、Ctrl＋滚轮纵向滚动、Shift＋滚轮横向滚动，中键拖动平移，缩放滑块同步更新。横道图固定任务名称栏和日期栏，班组工作时段显示午休、休息日和每日工时限制留下的空档，汇总及自然连续活动保持连续跨度。两种网络图使用同一排程结果，显示 FS 关系与间隔。双代号用事件圆圈和工作箭线，单代号用活动方框。详见[网络图样式](docs/NETWORK_STYLE.md)。

图表使用已解析 PFL 的名称、工种、层级、关系、工作日历和记录的实际区间，读取 CLI 结果中的日期、班组、占用、生产区间和现场时间线。横道图与两种时标网络图均可导出当前比例下的完整日期范围，横道图采用当前层级和展开状态。PNG 分条渲染、压缩后原子写入，失败时保留已有文件；超宽图片会提示先缩小比例。

## 架构分层

- **`planforge-cli`（`planforge_text` + `planforge_core`）**：唯一求解与校验入口，直接读取 PFL；`solve`/`present` 输出结果 JSON 与界面投影 `view.json`，GUI 与 AI 共用。
- **`planforge_pfl_ui`（桌面窗口）**：链接 `planforge_document`、`planforge_charts`、`planforge_task_form` 和 `planforge_model`，不链接 `planforge_text` 或 `planforge_core`。窗口只编辑 PFL 文档，并通过同包 CLI 求解和生成业务报告。
- **`planforge_document`**：PFL 解析、规范写出、文档事务、差异合并、引用索引与进程协议实现，窗口与 CLI 共用。
- **`planforge_charts`**：将图表准备、交互和绘图独立于窗口编排，预览与导出共用绘制代码。`chart_tests` 覆盖冻结栏、缩放锚点、预计工作时段、关键资源/事件驱动映射，以及 PNG 像素、完整尺寸和失败原子性。
- **`planforge_core`**：只依赖 QtCore，承载排程引擎与资源分析。排程新入口为 `SchedulingEngine::calculate(ScheduleModel, ScheduleOptions)`，资源决策只进入结果，不添加到用户工艺关系。

`pfl_ui_tests` 使用 Qt 离屏平台和临时 PFL 工程验证窗口行为；[排程对照样本](tests/fixtures/README.md)由 Python 参考测试采集，C++ 运行测试不需要 Python。

## 开发、构建与打包

构建需要 C++20、CMake 3.24+、Ninja 和 Qt **6.12.0**。默认桌面版使用 Qt Core 和 Widgets，启用测试时还需 Qt Test。PNG 分条导出优先使用系统 zlib，找不到时使用同版本 Qt 的 ZlibPrivate。每个 preset 使用独立的 `build/<配置名>` 目录，配置、构建和测试使用同名 preset。

| 平台 | 工具链 | Debug | Release |
| --- | --- | --- | --- |
| Windows x64 | MSVC 2022 | `msvc-debug` | `msvc-release` |
| macOS | AppleClang | `macos-debug` | `macos` |
| Linux | GCC | — | `linux` |

关闭 `PLANFORGE_BUILD_GUI` 可构建无界面的 CLI。构建、测试与基准命令见[无界面构建说明](docs/ENGINE.md#构建与复现)。

### 跨平台绿色版打包与收集

三个平台都生成免安装的 `-portable` 包。完整解压至可写目录，Windows 运行 `bin/planforge.exe`，Linux 运行 `bin/planforge`，macOS 打开 `planforge.app`。保留根目录的 `planforge.portable` 标记。偏好设置保存在包内 `data/`，公共库默认保存在 `data/libraries/`。迁移时复制整个目录，升级时将旧版的 `data/` 复制到新版。另存到外部的工程需要单独迁移，路径变化后请重新打开工程。

在各平台安装上述工具链和 Python 3.9+，执行 `python tools/package.py`。Windows 自动加载 MSVC x64 环境，Linux 无显示器时还需 xvfb 和 xauth。脚本构建本机 Release 版，在临时目录安装 GUI、CLI 和 Qt 运行库，通过部署检查后将未签名的压缩包及其 SHA-256 文件写入 `dist/packages/`。Windows 使用 ZIP，Linux 和 macOS 使用 tar.gz。已有本机 Release 构建时可加 `--build-dir build/msvc-release`（按平台换成对应目录），跳过配置和编译。

GitHub Actions 的 Qt desktop build 会分别在三个系统构建，并上传汇总产物 `planforge-all`。手动收集时，将各平台压缩包和配套的 `.sha256` 放进 `incoming/` 下，保留原文件名，执行以下命令。

```sh
python tools/package.py --collect incoming --require-all --output dist/release
```

结果在 `dist/release/planforge-<版本>-portable/`，包含各平台包和 `SHA256SUMS`。去掉 `--require-all` 可只收集部分平台。重复收集请指定新的输出目录，避免混入旧包。

### Windows 本地开发与 VS Code 调试

安装 VS Code 的 Microsoft C/C++ 扩展，以及 Visual Studio 2022 或 Build Tools 中的 MSVC x64 工具链、Windows SDK 和 C++ CMake 工具（含 Ninja）。用 VS Code 直接打开项目根目录即可。Windows 任务通过 `.vscode/msvc.cmd` 加载 x64 编译环境，无需从开发者命令提示符启动。需要在 VS Code 中切换预设时，可另装 CMake Tools 扩展。

Qt 默认查找 `C:/Qt/6.12.0/msvc2022_64`。若安装在其他位置，在启动 VS Code 前用 `set "Qt6_ROOT=你的Qt套件绝对路径"` 指定套件目录。已有构建缓存若指向旧套件，可在 CMake Tools 清除对应配置的缓存并重新配置。

在“运行和调试”中选择 **Planforge: Windows Release**（`msvc-release`）或 **Planforge: Windows Debug**，按 F5 调试，按 Ctrl+F5 直接运行。启动任务会自动配置并构建对应版本。两项都默认恢复最近的 `.pfl` 工程，任务列表也提供对应的 configure、build 和 test 入口。Release 保留编译优化并生成 `build/msvc-release/planforge.pdb`，可在 `src/pfl_main.cpp` 的 `QApplication app(argc, argv);` 处验证断点。若优化导致跳行或局部变量不可见，可切换到 Debug。

在 x64 Native Tools 命令提示符中也可直接配置、构建、测试和启动。

```bat
cmake --preset msvc-debug
cmake --build --preset msvc-debug
ctest --preset msvc-debug
build\msvc-debug\planforge.exe examples\construction.pfl
```

Qt 套件也可在命令行首次配置时通过 `-DCMAKE_PREFIX_PATH="你的Qt套件绝对路径"` 指定。

Windows 构建后会自动调用对应 Qt 套件的 windeployqt，将匹配 Debug/Release 的 DLL、Windows 平台插件部署到程序旁；无需手动向 PATH 添加 Qt。测试构建另包含 offscreen 插件。需要禁用构建目录部署时可配置 `-DPLANFORGE_DEPLOY_BUILD_RUNTIME=OFF`。

### macOS 本地开发与 VS Code 调试

`macos-debug` 和 `macos` 默认查找 `~/Qt/6.12.0/macos`。需要 Apple Command Line Tools，CMake 和 Ninja 可通过 Homebrew 安装。Qt 位于其他目录时，先运行 `cmake --preset macos-debug -DCMAKE_PREFIX_PATH="你的Qt/6.12.0/macos"`；该值会保存在本地 CMake 缓存中。

```sh
cmake --preset macos-debug
cmake --build --preset macos-debug
ctest --preset macos-debug
open build/macos-debug/planforge.app --args "$PWD/examples/construction.pfl"
```

用 VS Code 打开项目根目录，安装工作区推荐的 CMake Tools、C/C++ 和 CodeLLDB 扩展。在“运行和调试”选择 **Planforge: macOS Debug**，按 F5。启动前会自动配置并构建 Debug 版本，可在 `src/pfl_main.cpp` 等 C++ 源文件设置断点；Shift+F5 停止调试。通过“任务: 运行任务”选择 **Planforge: test macOS Debug** 可运行测试。

若 CodeLLDB 提示找不到 `debugserver`，工作区已通过 `lldb.server` 指向 Apple Command Line Tools 内的 `/Library/Developer/CommandLineTools/Library/PrivateFrameworks/LLDB.framework/Resources/debugserver`。切换到完整 Xcode 工具链后，应将此设置改为对应 Xcode 的 debugserver 路径。

VS Code 同时提供 **Planforge: macOS Release** 启动配置，选择后按 F5 会构建并启动优化后的 Release 版本（`build/macos`）。Debug 使用 `build/macos-debug`，适合源码断点和变量检查；Release 编译优化可能影响单步调试和变量显示。任务列表还提供各自的 configure、build、test 入口；CMake Tools 可切换 `macos-debug` / `macos` preset，代码补全随当前配置更新。

### Linux 构建

Linux 使用 `linux` Release preset。从项目根目录运行以下命令。Qt 未自动找到时给 configure 命令加上 `-DCMAKE_PREFIX_PATH="你的Qt套件绝对路径"`。系统依赖见 [CI 的 Linux 依赖安装步骤](.github/workflows/build.yml)。

```sh
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
./build/linux/planforge "$PWD/examples/construction.pfl"
```

### 示例工程

VS Code 默认恢复最近的工程。首次启动可打开 `examples/construction.pfl`。

### Windows 与 macOS 发布包

在对应平台上运行 Release 构建和测试，然后安装到空的暂存目录。安装阶段会部署 Qt 运行库和插件。部署检查脚本在清理 Qt 开发环境后运行 `--version` 和 `--help`，并检查平台和 PFL 插件。确认检查通过后再压缩产物。

**Windows x64**（从 x64 Native Tools 命令提示符进入项目根目录，再启动 PowerShell，保留编译器环境）

```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
ctest --preset msvc-release
cmake --install build/msvc-release --prefix dist/windows-x64
cmake "-DPLANFORGE_INSTALL_PREFIX=$PWD/dist/windows-x64" -DPLANFORGE_CHECK_FAILURES=ON -P cmake/verify_deployment.cmake
Compress-Archive -Path dist/windows-x64 -DestinationPath dist/planforge-windows-x64.zip -Force
Get-FileHash dist/planforge-windows-x64.zip -Algorithm SHA256
```

解压后从 `windows-x64/bin/planforge.exe` 启动，随包保留完整部署目录。目标机需要匹配的 Microsoft Visual C++ x64 运行库；此前应用专用候选包附有 `vc_redist.x64.exe`，以实际包内容为准。

**macOS**（从项目根目录运行）

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos
cmake --install build/macos --prefix dist/macos
cmake "-DPLANFORGE_INSTALL_PREFIX=$PWD/dist/macos" -P cmake/verify_deployment.cmake
ditto -c -k --sequesterRsrc --keepParent dist/macos/planforge.app dist/planforge-macos.zip
shasum -a 256 dist/planforge-macos.zip
```

解压后打开 `planforge.app`。ZIP 对应构建时使用的 Qt 架构。上面两套命令生成 ZIP 候选包。正式分发前需完成签名、macOS 公证和干净系统启动验收，并验证工程的新建、保存和重新打开。

如果需要独立的发布构建，可在平台 Release 测试完成后，用相应 preset 加上 `-B build/production -DBUILD_TESTING=OFF` 配置，执行 `cmake --build build/production`，再将上面安装命令中的构建目录换成 `build/production`。关闭测试后无需 Qt Test。

### 持续集成

GitHub Actions 为 Windows、macOS 和 Linux 配置了构建、测试、部署和部署检查，并保留未签名产物及测试诊断。Linux 在 Xvfb 图形会话下运行同一部署检查。平台矩阵和产物名称见 [构建工作流](.github/workflows/build.yml)。

## PFL 外部协作与参考

使用 `planforge-cli schema --json` 查询 v1 元数据。源码页提供离线帮助、查找引用和编号重命名。外部修改可先比较两端差异，再审查合并草稿。“排程 → 方案比较”可比较当前工程与另一方案。参见[操作流程](docs/AI_WORKFLOW.md)、[编辑与引用范围](docs/PFL_SOURCE_EDITOR.md)、[进程协议](docs/ENGINE_PROCESS_PROTOCOL.md)、[VS Code 本地扩展](tools/vscode-pfl/README.md)及[LSP 评估](docs/adr/PFL_LSP.md)。

## 开源协议

本项目沿用 Python 版本的 GNU General Public License v3.0（GPL v3），协议全文见 [LICENSE](LICENSE)。



# 产品认知

每个子档均提供独立、可直接求解的 PFL 案例，见 [L0–L5 子档代表性案例](examples/levels/README.md)。

| 层级       | 新引入的能力                           | 认知复杂度估计 |
| -------- | -------------------------------- | ------- |
| L0.1     | 任务名称、固定工期                        | 1.0     |
| L0.2     | 任务分组、汇总、独立工程量估算                  | 1.5     |
| L1.1     | 基本 FS、一键串联                       | 2.0     |
| L1.2     | 多前置、间隔、里程碑                       | 2.5     |
| L2.1     | 项目日历、工作时间                        | 3.0     |
| L2.2     | 例外日期、时间窗口、物理时间、特殊任务              | 3.5     |
| L3.1     | 单一共享资源互斥                         | 4.0     |
| L3.2     | 资源容量与需求数量                        | 4.5     |
| L3.3     | 班组能力与自动分配                        | 5.0     |
| L3.4     | 资源日历、生产率、工作量驱动、连续施工              | 5.5     |
| L3.5 | 多施工方式（Mode）、不同工期与资源组合、手动锁定方式 | 6.0 |
| L3.6 | 施工方式自动选择、优先方式、全局组合优化        | 6.5 |
| L4.1     | 作业面状态、移交条件                       | 7.0     |
| L4.2     | 材料库存与供应                          | 7.5     |
| L4.3     | 阶段占用、释放、运输路径                     | 8.0     |
| L4.4     | 施工方式与空间、材料、现场条件的联合约束         | 8.5 |
| L5.1     | 实际开始、实际完成、实际施工方式确认               | 9.0     |
| L5.2     | 在施任务、剩余工作、动态重排、施工方式锁定            | 9.5     |
| L5.3     | 历史占用、基线比较、软稳定偏好                  | 10.0    |


## **建议统一整个 GUI 的披露原则**

|情况|处理方式|
|---|---|
|当前档位未开放的功能|隐藏|
|当前任务不适用的功能|隐藏|
|已开放但缺少业务前提的功能|置灰，并解释原因|
|低档位下已有的高级配置|保留只读摘要，允许临时展开|
|已开放且适用的功能|正常显示|

这样，**隐藏代表当前不需要理解，置灰代表当前可以理解但暂时无法操作。**


## 现实抽象
| 软件概念 | 现场对应 | 由谁给出／如何算 | 边界 |
|---|---|---|---|
| 活动、等待、验收 vs. 事件 | 施工、吊运、实地检查耗时；到货、签认、移交是时间点 | 人给预计/实际时刻或触发关系；引擎基于前置派生活动/事件 | 养护可按连续自然时长，但强度、验收是否合格仍是事实，不能由时间自动证明 |
| WBS、工序与作业面 | 楼栋/层/区组织结构、工艺继承、流水移交 | WBS 负责归类和汇总；工艺/空间条件才约束执行，内部 DAG 全出口→全入口交接 | 无空间匹配时的顺序一对一不是一对多移交；SS/FF/SF 需显式拆段或尚不可直接表达 |
| 时间、用工量和日历 | 计划时钟、出勤、例外停工及班组产能 | 量驱动按剩余量÷单位有效小时产率÷效率，向上取整；引擎再把有效工时放入日历与资源窗口 | 每项最多选一个共享班组；工日 480 分钟的单位和日历上的“第二个工作日”不是一回事 |
| 设备、作业面、通道 | 数量、容量、阶段占用、持续保留、真实封控 | 支持全跨度、生产时段、首/尾阶段和直至事件释放；空间状态单独建模 | `spatial=close` 是扣额定通行量，不等于绝对禁行；需用 `closed=true` 状态作绝对门控 |
| 库存、供货、实际消耗 | 绝非“到了就都有货”，而是到同一个材料账本 | 期初实盘＋已知到货−需求/实耗；在开工一次性预留实际未耗的余量 | 没有单位隐式换算、分仓/批号、分次占用或自动采购；已过数据日期未确认的预计到货不补库存 |
| 施工方式 Mode | 同一个结果，可用汽车运输或塔吊等不同资源方案 | 保持同一叶任务和依赖，在项目范围比较工期/产率、工种、设备；有自动/偏好/锁定 | 不是工期模式；不能用 Mode 在梁板现浇与装配式之间切换整个子图、运输/材料/空间条件 |
| 实绩、预测、旧计划 | 实际开完工、剩余量、复工时机及上版计划 | 历史不随求解移动；从数据日期排剩余；旧计划供稳定目标打分，不是未来硬约束 | 不会从进度或天气猜出真实完成。取消不会自动满足后继，未确认事项应明确待排 |


1. 提升工程模型对现实施工的表达能力。
2. 建立真实施工场景的 Benchmark。
3. 持续改进求解质量和独立校验能力。
4. 完善 PFL 与 AI 工具调用接口。
5. 证明相同的 AI 使用 Planforge 后，比不使用 Planforge 得到的结果更好。