# 验证记录

> 本文保留历史版本的对照和测试记录。当前版本只支持 PFL 工程，构建和使用方法见 [README](../README.md)。

## 2026-12-15 排程引擎 P0

在 Apple M6、macOS 27.2.1、Qt 6.12.0 上使用 macos Release 预设。原始提交 `5530ea0` 通过 10/11 组，macOS 的 PFL 导入确认测试以窗口标题识别对话框失败。改用问题正文识别同一个确认框，保留历史偏好、取消、导入和重开断言。基线另行运行五个最小反例，均复现失败。最终 11/11 组通过，耗时 9.29 秒。QtTest 汇总含初始化和清理共 320 项通过、0 失败、9 跳过。跳过项是原 scheduler_parity_tests 中使用已退役非 FS 关系的案例，未新增跳过。未测试 Windows、Linux 或原生窗口人工操作。

```bash
cmake --preset macos
cmake --build --preset macos -j8
ctest --preset macos --output-on-failure
build/macos/planforge-cli solve tests/fixtures/engine/window.pfl --json
build/macos/planforge-cli explain tests/fixtures/engine/phase.pfl --task T2 --json
build/macos/planforge-cli solve tests/fixtures/engine/release.pfl --json
build/macos/planforge-cli import-db tests/fixtures/engine/quantity.pfl --output build/macos/quantity.db --dry-run --json
```

- 运行 core_tests、calendar_tests、scheduler_parity_tests、text_tests、cli_tests、database_tests、database_contract_tests、project_tests、network_tests、chart_tests 和 ui_tests。案例及搜索边界见 [P0 验收清单](ACCEPTANCE.md)。
- 逐一比较基线和当前 CLI 的 solve 退出码、状态、summary，以及各任务的 forecast、occupancy、crew_id 和 pending。五个示例一致。minimal、construction 为 feasible 0，blocked、coverage 为 partial 10，invalid 为输入错误 4。新增样本中限时吊装从 08:00 开始，尾段起吊任务从 09:00 开始，模板在 10:00 拆模时释放。实际占用量 1.5 经 PFL、SQLite、PFL 往返一致。
- 修订旧断言及数据的原因如下。显式池缺项、指向普通任务的释放引用必须报输入错误。禁用资源用例先检查缺项，再加入资源验证待排。推导池同一资源的每日容量必须一致。待发生事件不携带原预计时间。通道容量不能放宽，有明确缺口时即使开启超载分析也返回 Infeasible。原有 FS 排程对照文件未改。

### 同机性能对照

从 git archive 导出基线，在独立临时目录按同一预设构建。运行原 planforge_benchmark，每个策略、每个版本预热 1 次，再交替先后顺序测 5 次。参数为 `-n 1000 -g stable|earliest|continuity -o <独立结果路径>`，无 --export。1000 个末级任务、950 条 FS、12 个班组、4 个作业面。表中取 JSON schedule_ms 中位数，不包含图表准备及渲染。所有样本的内置校验均通过，修改版三种策略均以 completed 结束。

| 策略 | 5530ea0 毫秒 | P0 毫秒 | 变化 | P0 构造 / 校验次数 |
|---|---:|---:|---:|---:|
| Stable | 137 | 153 | +11.7% | 1 / 1 |
| Earliest | 412 | 464 | +12.6% | 3 / 3 |
| Continuity | 2736 | 3030 | +10.7% | 20 / 20 |

首轮使用 1 亿检查点时，Continuity 在第 18 个候选触限，只完成 17 次校验，该轮数据未用于上表。默认值调整到 10 亿后复测，保留 32 个候选和 2 层局部回溯上限。新增规范化、每候选校验和内层停止检查带来额外开销，本轮未做增量索引优化。

## 2026-11-04 额外增加单代号时标图

保留双代号页，额外增加单代号页，主窗口为四页。NetworkWidget 支持独立构造的 SingleNode / DoubleArrow 样式，共用实际日期和关系端点；单代号以活动 ID 方框及 St/Fin 虚拟节点显示，各页独立缩放、关键路径开关和完整 PNG 导出。刷新与历史切换向两页传入同一准备结果；不新增排程版本或改业务输入。

新增两种图式同数据/不同绘制、关键路径切换、PNG 尺寸，以及四页入口和独立缩放回归。最终 Debug 9/9（26.62 秒）、Release 9/9（13.65 秒）通过，日志 build/single-network-debug.log、build/single-network-release.log；Python 115 项（14.449 秒）通过。单代号合成参考图和导出已查看，具体路径见 NETWORK_STYLE.md。本轮为离屏自动验证，未新增原生人工验收，非 Windows 平台未实测。三策略专项未解决差异与本次图表功能独立，旧 dist 未更新。

## 2026-11-04 双代号时标图样式

用户明确选择圆圈编号和工作箭线的双代号图式。NetworkWidget 改为末级工作、按拓扑/时间编号的开始完成事件、工作实箭线、逻辑/搭接虚线、项目起终事件和关键线路粗红线；放大行距、名称/工期留白，缩小无关日期范围，更新主窗口图例。未改变排程和业务数据库。四类搭接约束保留正确端点，未虚构自由时差波形线；此扩展展示不等于标准逐条符合性认证。

新增编号/时标/导出、四种关系端点与零工期事件回归。原网络数据折叠函数及其单元测试保留，窗口不再自动折叠工作。最后 Debug 9/9（25.40 秒）、Release 9/9（13.23 秒）通过，日志 build/network-style-debug.log、build/network-style-release.log；Python 115 项（16.232 秒）通过。参考图与完整 PNG 已查看，路径见 NETWORK_STYLE.md；本轮无新的原生人工或非 Windows 平台验收。三策略专项 7 项不一致尚未解决，旧 dist 未更新。

## 2026-11-04 领域边界与三策略专项

新增 24 组独立合成计划、三策略各执行一次，共 72 个 Python 参考调用；专项结果 65 个一致、7 个不一致（stable 3、earliest 2、continuity 2），未宣称对齐或修复完成。复现保存在 build/strategy-audit-final.txt，输入/期望为 tests/fixtures/strategy_scheduler.json，生成工具为 tools/strategy_fixtures.py。测试程序支持 PLANFORGE_PARITY_FIXTURE 单独加载探索样例；专项有失败，未将失败改成跳过或修改期望。

领域入口非法策略枚举漏验已有先失败后修复的回归。修复后常规 Debug 9/9（23.22 秒）、Release 9/9（8.91 秒）通过，日志 build/strategy-debug-final.log、build/strategy-release-final.log；此常规结果不包含上述 7 个未解决差异。Python 115 项（14.217 秒）通过，日志 ../MM/build/strategy-python.log。详细分支核对及已知精度/资源语义差异见 STRATEGY_PARITY.md。未修改三策略算法或原业务库。

## 2026-11-04 继续逐行核查

本轮新增 16 个真实 Python 调用样例（四类关系的工作/自然日小数间隔链，以及四种关键控制的 59.9/60.9 秒边界），与原 69 个样例合计 85 个，原有期望未修改。修复小数工作日间隔先取整、时间差截秒、任务半分钟舍入与不足五分钟校验、路线关系编辑限制、运输默认名称/空白取消，以及最早日期被固化为旧首班时刻的问题。任务/模板/运输实例统一保持原版日期约束含义，并兼容旧 C++ 日期时间读取；没有新增数据库列或读写真实业务库。

最终 Debug 9/9（26.47 秒）、Release 9/9（14.25 秒）通过；原 Python 115 项（27.109 秒）通过且 git status 干净。日志为 build/line-review-debug-final.log、build/line-review-release-final.log、../MM/build/line-review-python.log。工作时段跨午休毫秒往返、实际排班精确工时、旧 C++ 日期读取及实例继承另有独立回归。

逐行对应分支、失败记录、源文件哈希、精度限制和未覆盖范围见 [LINE_REVIEW.md](LINE_REVIEW.md)。本轮未完成新的原生人工检查，macOS/Linux 仍无实测，旧 dist 包未更新。Qt 毫秒精度不等于 Python 的任意微秒精度；直接 typed ScheduleModel 的显式时刻仍保留，持久化的最早约束遵循原版日期语义。

## 2026-11-04 再次对照 Python 功能

逐项复核操作处理器、对话框类别、排程和数据库证据，发现并修正模板创建父级/空模板过滤/实例展开、关系保存前循环检测、搜索字段/名称补全、多选编辑限制、模板继承删除保护、重复选择展开深度、空间双击、模板步骤小时输入、实际排班汇总和日期筛选、删除默认“否”。新增 9 个 GUI 回归函数，其中模板创建覆盖手动和后台自动两模式。修正均使用正式服务和 Repository；未改变排程算法及数据库结构。

最终 Debug 9/9（26.08 秒）、Release 9/9（13.62 秒）通过，日志 build/parity-audit-debug-final.log、build/parity-audit-release-final.log。原 Python 115 项（18.904 秒）通过，日志 ../MM/build/parity-audit-python.log；原仓库 git status 干净。参考图扩展为 15 组，新增实际排班、班组日历和步骤编辑图均已查看。仍存在明确保留的扩展及部分弹窗布局/文字/范围差异，不能称完全等价。

computer-use/sky.list_windows 本轮仍报 native pipe unavailable / os error 2，原生人工检查未执行；macOS/Linux 和干净 Windows 仍未验证。此次更新为两个 MSVC 构建目录内的应用，旧 dist 包未更新。完整功能清单、差异及证据边界见 [PARITY_AUDIT.md](PARITY_AUDIT.md)。

2026-11-02，Windows / MSVC 19.44 / Qt 6.12.0 / Ninja。

- CMake 配置、编译成功；Qt 自动部署脚本执行成功。
- CTest：1 个测试可执行程序通过，内含 4 组用例（日历、FS/SS/FF/SF、事件及自然时间、输入验证和汇总）。这不代表原排程器全部测试已经移植。
- 原 MM 测试：115 项全部通过。沙箱默认临时目录权限不足，改用 MM/build/test-temp 作为 TEMP/TMP 后运行。
- 窗口实际启动成功；任务和中文文本、分段工作横道、连续养护横道可见。检查后调整图表左上对齐和初始窗格宽度并重新编译测试。
- 展开/收起、重排按钮及横向滚动人工交互未完成：自动化提示用户正在操作窗口，停止继续输入。
- macOS/Linux 尚未实际编译、部署或人工验证。跨平台 API 和构建配置不能代替真机验收。

本地 MSVC 默认 /Zi 的 PDB 管理器在沙箱失败，验证时以 /Z7 生成内嵌调试信息，不修改系统配置。`build-local.cmd` 是已忽略的本机辅助脚本；正式构建使用 README 中的通用 preset 命令。

## 存储层继续迁移

- 新增 `planforge_storage` 和 `database_tests`，Windows 编译通过。
- CTest 两个测试程序均通过。数据库测试包含三行参考对照、事务/历史排程、任务生命周期及继承、事件/资源引用与关系、分段/流水关系等用例。
- 对照样本由 Python 在临时库生成；当前、旧派生列、早期设置/关系表三个场景升级结果逐表匹配，重新打开保持不变。
- 覆盖外键开启、参数绑定、失败回滚、历史版本切换失败不影响原当前版本、删除级联、非里程碑输入验证、禁止手工指定班组、层级环拒绝、分段工期与关系迁移。
- 旧业务数据库未触碰。存储库还未与窗口集成，不能以这些测试推断完整迁移或三平台验收已完成。

## 资源与排程继续迁移

- Windows Qt 6.12.0 / MSVC / Ninja：完整重新编译及三个 CTest 测试程序通过。
- 新增排程参考对照测试，69 个合成场景全部通过：62 个排程、6 个关键路径、1 个实际排班。
- 原 Python 完整测试在采集参考结果时运行：115 项通过；不改写原代码或数据库。
- 数据库新增资源/能力/班组日历 CRUD，及历史结果、派班和路径资源组合读取；集成测试以持久化资源构建 ScheduleModel，验证休息日顺延、派班保存、历史读取和删除班组后的待排状态。
- 补充汇总任务部分后代待排时不生成日期、待排集合只计末级任务、亚分钟班组每日工时不会让时间计算停滞的回归测试。
- 核心按原实现保留完整活动跨度的资源占用；自然连续活动与工作活动的日历行为分别保留。连续施工比较临时分组约束，不写入工艺依赖表。
- UI 尚未接入这些核心功能。macOS/Linux 和完整 GUI/导出验收仍未完成。

## 模板、路径、项目设置与应用服务

- C++ 五个 CTest 测试程序通过，原 Python 完整 115 项测试再次通过。
- `calendar_tests` 逐项迁入原版 11 个 WorkCalendarTests，验证工作时段、加班、周末、节假日/调休、自然日计数和实际工作时段。
- 新增合成工作流的数据库快照对照：模板、规则重建、手工优先、跨模板、路线物流、工种改名、项目设置及日历，最终全部表的列定义与业务行匹配 Python 参考结果。
- 项目级测试覆盖删除模板保留业务任务、步骤/模板关系成环拒绝、流水同范围匹配、路线方向/连通性、原子回滚、路径日历、动态开放门槛与替代路线，以及失败重排保留旧当前版本。
- 新增展示查询及约束总览测试，包含事件阻断、能力、噪音、空间占用、路径启停和班组日历。
- 修复本机中文 MSVC 在 `/utf-8` 下与编译器识别阶段的头文件提示编码差异：Ninja 原先记录 window.cpp 的依赖数为 0；按真实编译参数探测后为 231。构建配置不硬编码中文或英文提示前缀。
- 仍未完成窗口集成、完整图表/导出以及 macOS/Linux 真机验收。

## 主窗口与基础管理界面集成

- 主窗口由内存演示切换至 Database/SchedulingService；使用 QtConcurrent 后台计算，计算失败保留旧当前版本；GUI 测试验证发布版本及重新读取。
- 新增任务编辑、父级选择、同级/子任务、事件状态、资源勾选、分段/流水、关系编辑/搜索/批量删除、历史版本选择、项目设置与基础资源/工种/日历管理。
- Qt GUI 回归使用临时库，验证保存后重开仍有任务、手动模式不隐式计算、取消选择禁用相应操作、展开状态保留、事件零工期、资源能力保存、日历说明保存、关系模糊筛选、后台重排、树与横道展开联动及横向滚动。
- `ui-renders/main-window.png` 与 `scrolled-window.png` 为实际 Qt 离屏窗口渲染，已检查布局；修复离屏平台中文方框，字体配置优先使用系统已有 CJK 字体，未打包或分发系统字体。
- 六个 CTest 程序全部通过。原 Python 完整 115 项测试再次通过。
- 原生桌面检查尝试通过 computer-use 启动独立临时项目，工具返回 `Computer Use app approval timed out`，随后窗口列表为空。因此没有将离屏检查记为原生桌面启动/鼠标拖放验收。
- 模板/路径/路线管理界面、正式横道图及网络图/导出、macOS/Linux 真机验证仍待完成。

## 模板库与现场空间界面

- 增加作业模板库窗口：模板增删改、步骤类型/角色/工种/工期/日历/噪音/事件默认状态、步骤关系、跨模板衔接以及实例生成。删除模板通过存储层保留业务实例。
- 增加现场空间窗口：独立作业面入口、节点、单向/双向路段、容量与工期、固定日期和事件门槛、路段日历、路线步骤及替代路线、生成分段物流。
- GUI 回归直接操作控件创建上述数据，并运行正式服务验证事件阻断/解除和物流顺序；主窗口回归验证管理窗口有改动关闭后只重排一次，无改动不重排。
- Qt 离屏渲染 `template-library.png` 和 `path-network.png` 已检查布局与中文文本；这不替代原生桌面输入验收。
- 新增 `network_tests`：原版 4 个网络图数据测试及额外边界用例通过，规则模块不依赖 Widgets。
- 七个 CTest 程序全部通过，原 Python 115 项测试通过。正式图表、导出、剩余交互核对及三平台验收仍未完成。


## 正式横道图、时标网络图与 PNG

- 主窗口改为任务表、横道图、时标网络图三个页签；任务表和横道图保留独立的展开状态，横道层级控件与全部展开/收起按钮同步。
- `planforge_charts` 预计算工作班次、班组实际工时/休息日、连续汇总跨度、工种及关键路径；横道图冻结左栏和顶部日期，支持四关系端点、鼠标锚点缩放、滚动和平移。网络图使用已迁入的数据折叠/泳道规则，保留工艺、资源、开放事件驱动和起止节点。
- 新增 `chart_tests`：工作/自然时间/噪音、午休/周末、班组每日工时和休息日、汇总颜色、层级与关键路径开关、冻结栏、缩放锚点、Shift 滚动、驱动链映射、PNG 跨条带像素及完整尺寸、导出中途失败保留旧文件。
- PNG 用最多 128 行/16 MiB 图像条带压缩，QSaveFile 原子提交；完整图表预览和导出复用绘图代码。解码后的 PNG 尺寸和指定像素已验证。已人工查看实际离屏导出的 `gantt-full.png`、`network-full.png` 及主窗口，并调整网络关系连线路径，减少名称重叠。
- Windows Debug 下 8 个 CTest 程序全部通过；原 MM 完整 115 项测试再次通过，原仓库保持干净，业务数据库未打开。
- 新增 Release Ninja preset 和 Windows/macOS/Linux GitHub Actions 构建/测试/部署配置。远端 CI 尚未执行；原生输入、复杂项目性能、macOS/Linux 真机构建仍未验证。
- Windows Release 已独立从空构建目录配置、编译并通过全部 8 个 CTest 程序（4.71 秒）。CMake 初始编译器探测仍会使用 Debug 参数，本机验证继续在已忽略 helper 中传入 /Z7，正式 Release 对象按 /O2 编译。
- Release 部署至 `dist/windows-x64`，已核对 Qt6Core.dll、qwindows.dll 和 qsqlite.dll；该目录已忽略。Debug 部署目录与 Release 目录分开；部署成功不等于原生交互验收。


## 班组批量日历、任务展示与 Windows 原生冒烟

- 对照原版 CrewCalendarDialog 补上默认多选、跨月保留选择、点击取消、清空选择、单日模式、批量上班/休息、恢复项目规则、说明和例外日期表格双击定位。保存后清空多选；恢复默认保留选择，与参考交互一致。手动上班但项目当天不施工时给出明确状态。
- 新增 GUI 回归覆盖跨月批量保存/恢复、重复点击取消、空选择禁用、重开读取、项目周末限制；数据库测试验证批量列表中任一日期无效时全部回滚。主窗口集成验证保存期间不重排，关闭资源管理器后只重排一次，未修改关闭不生成版本，班组两天调休确实把施工推迟到第三天。
- 任务树缺失详情先由回归复现：10 列与参考 14 列不符；恢复类型/事件状态、模板继承、噪音、汇总工种、班组待计算、精确分钟工期、备注和提示。GUI 用例验证汇总数量、混合工种、事件零工期及模板实例/步骤来源。双击任务编辑不再同时展开收起。
- Debug 和 Release 全部 8 个 CTest 程序通过，Release 5.06 秒；原 Python 115 项测试通过。离屏 `crew-calendar.png` 和 `task-table.png` 已检查。Release 已重新部署至 dist/windows-x64。
- 2026-11-02 15:20–15:33，使用 computer-use/sky 在真实 Windows 桌面启动最新 planforge_smoke（独立临时库），验证重新排程发布历史、树全部收起/展开、横向拖动滚动条后任务栏固定、原生滚轮让缩放滑块 384→392，网络图显示关键节点及连续控制链。之前应用授权超时已解除。
- 经原生保存对话框分别写出 native-gantt-20261102-1522.png、native-network-20261102-1526.png；再次解码并检查完整尺寸 1916×138、1562×218，人工查看中文和内容。
- 原生拖动将墙面施工移到顶层再移回汇总任务；sky.drag 后需要补一次落点点击结束 Qt 拖动。两次移动均保留源任务选择并完成后台重排。以只读方式复核临时数据库：两子任务恢复父级、原 FS 关系仍在、4 个排程版本且只有最后一个为当前。报告含图片 SHA256，保存在 build/native-validation-20261102.json。随后关闭测试窗口，独立临时项目已清理。
- 本次原生样本仅 3 个任务；复杂项目性能、更多原生交互和 macOS/Linux 真机仍待验收。本机 wsl --list --quiet 明确返回 WSL 未安装；未修改系统功能或安装 WSL。

### 汇总作业工期读取修正

- 视觉检查待排汇总行后发现读取逻辑缺失：修改某施工段后 db.task()/tasks() 仍返回原汇总输入工期。按原版 test_editing_one_segment_updates_displayed_summary_total 新增回归，先确认失败（960 分钟，期望 840），再补齐只读汇总。重命名汇总沿用当前 840 分钟，不触发重新平均分配；原各段 120/240/240/240 分钟保持不变。
- 读取时汇总不把派生工期写回 tasks。新增服务回归确认仅含事件的汇总合计为零时，待发生事件继续阻断汇总日期；事件发生后汇总起止与事件一致，原 tasks 汇总输入工期仍为 480。
- 原 Python 的 Activity.from_mapping 拒绝零合计的非事件汇总，单独重现该边界会报错。C++ 在已有层级上下文中将汇总与普通末级活动区分：允许仅事件汇总为零，继续拒绝零工期普通末级活动和负工期。这是为保持“汇总不作为普通末级活动排程”语义而明确修复的边界差异，不改变里程碑零工期约束。新增核心和服务测试覆盖，未修改原 Python。
- Windows Debug 全部 8 个 CTest 程序通过（9.23 秒），69 个原版排程/关键路径/排班对照继续通过。
- 增加任务表与横道图集成排序回归：同层按已计算开始日期排序，较晚录入但较早开始的任务排在前，待排任务最后；有日期的独立任务排在待排汇总前，子级始终保留在各自父级中。最后一轮 Debug 8/8（9.48 秒）与 Release 8/8 全部通过；最新 Release 已再次部署。


## 数据库契约逐项核对与精确工作时段

- 已对照原 DatabaseTests 的 42 项测试读取并逐项列出 C++ 断言/样本证据，见 DATABASE_PARITY.md；清单与源 AST 核对为 42/42，不把存在同名函数当作覆盖证明。新增 database_contract_tests，覆盖资源分类/级联、完整五步骤模板、范围匹配、嵌套约束、历史元数据与旧库边界等。
- 先复现已有历史与旧派生列共存时只保留 1 版、期望 2 版的失败，再修复为归档旧结果、保持已发布当前版本；无当前版本时导入成为当前。完整字段、仅原因、部分起止、空值、已有当前和无当前历史均测试，失败外键导入回滚保留旧列/旧值。
- 较大计划检查复现了“前插任务延长已排后续班组连续天数”问题；缩小用例先失败（错误排到 11/03，应为 11/04 09:00），再修复为检查整段日期并仅在新增工作日插入休息；内存分配记录保留实际工作时段，不把先前休息日算成工作日。覆盖长任务休息、连续占用后休息及回填边界。
- 仅凭起止范围无法唯一确定长任务中间哪天休息。引擎现在返回精确 productiveIntervals，应用服务按版本保存在 task_schedule_results.productive_intervals 可空 JSON 输出列；Activity 的 previousProductiveIntervals 仅用于历史输入/冻结，tasks 表没有新增派生字段。自然连续活动保留连续跨度，班组排班按日拆行。
- 新建库 DDL 和原地升级均包含新增列。旧版本 NULL 与已知空数组区分；秒/毫秒精度、版本隔离、无效时段事务回滚、损坏 JSON 拒绝、重开和基准日冻结均有独立测试。排程起止有秒或毫秒时保存精度，整分钟仍沿用旧格式。
- Python 数据库快照仍比较所有原版共有列，只显式排除这一个 C++ 新增派生输出列；新增列另测，不改期望样本来掩盖差异。原 69 个排程/关键路径/排班调用对照继续通过。原 Python 完整 115 项通过，原仓库及业务库不变。
- 横道图与班组实际排班优先使用所选版本记录；老版本缺失记录时回退推算，并在实际排班窗口明确标识。GUI 测试覆盖两类来源；日期跨度一致但休息日不同的绘图回归确认读取记录而不重新猜测。
- 较大计划报告与 PNG 校验见 PERFORMANCE.md。1000 活动三种策略、5000 活动稳定策略均校验工艺/能力/容量/日历/实际工时/每日工时/连续天数；6 张完整 PNG 的 chunk CRC、zlib 结束状态和解压总字节通过，预览已查看。5000 活动完整导出未运行。
- 按用户补充，当前先完成本机工作；macOS/Linux 仍无可用实际环境，保留构建配置与 CI，不将其表述为已验证。
- 最后 Debug 9/9（16.04 秒）、Release 9/9（10.62 秒）通过，已部署最新 Release。最终重测性能以 PERFORMANCE.md 和 build/benchmarks 报告为准（1000 活动三策略约 0.25/0.76/5.03 秒，5000 活动稳定约 20.13 秒），所有约束再次通过；6 张当前 PNG 再次逐块核验通过并记录 SHA256。
- 17:36–17:39 再次通过 computer-use/sky 检查最新原生临时窗口启动、重排、树收起/展开、横向滚动冻结栏、保存对话框导出。只读检查当前版本包含施工 6 条/验收 1 条精确工作时段，施工合计 1440 分钟；完整 PNG 为 1882×138，中文与内容已查看。build/native-ledger-validation-20261102.json 记录结果，随后关闭窗口清理临时项目。

## 2026-11-03 本机交付补充

- 新增旧任务/关系类型化读取、ScheduleModel 与便利入口一致性、非法枚举/里程碑工期拒绝测试。中键平移双轴、释放停止及 Ctrl+Shift 滚轮优先级由 Qt 事件回归覆盖。
- Debug 9/9（16.41 秒）、Release 9/9（10.00 秒）通过；原 MM 完整 115 项再次通过（14.254 秒），git status 干净。
- production preset 单独关闭 BUILD_TESTING，干净配置和应用构建成功，无 Qt6Test_DIR；部署包含 qwindows/qsqlite 和 vc_redist.x64.exe。未执行运行库安装器，未声称干净系统启动已验证。
- 原生 planforge_large_smoke 的 83 项临时任务验证任务表和两图纵向滚动、固定日期栏；窗口已关闭且临时库清理。记录为 build/native-scroll-validation-20261103.json。首次误用 Release 程序与 Debug DLL 未启动，改用匹配 Debug 程序完成检查。
- Windows 本机候选包 dist/planforge-windows-x64-local.zip（61032117 字节），SHA256：5C0BDBDFEAF2FB20E0C6211D892C8BDAC4DCE3F115AB2F047FD0817613F8BDA6。已核对压缩包内主程序、平台/SQLite 插件和运行库安装包。包未签名；验收范围见 ACCEPTANCE.md。

## 零工期事件汇总编辑边界

2026-11-03 继续核对编辑流程发现：数据库可读出零分钟事件汇总，排程也支持，但 updateTask 的普通活动校验和 TaskDialog 的保存校验仍拒绝零分钟，导致汇总无法重命名。新增 eventOnlySummaryCanBeRenamedWithoutChangingEvents 回归先失败，再修复。

存储更新在事务内检查实际直接子任务，只对具有子任务且其分钟数全为零的汇总允许零分钟；普通末级活动仍要求正工期。汇总比较不再把零分钟事件的兼容 duration=1 当成工作时长。编辑窗口锁定此类汇总的作业时长，保存名称和其他信息不分配事件工期。测试验证保存接受、名称和事件零工期/待发生状态保持，重排继续无日期。

修复后 Debug 9/9（13.07 秒）、Release 9/9（8.09 秒）通过。部署程序的 --version/--help 在 PATH 仅含系统目录时均以 0 退出；这不代表干净系统或原生全部管理功能认证。

原 Python 115 项再次通过（14.681 秒）。最新候选 ZIP 为 61032214 字节，SHA256：D47DFD502A63FCB3618325DF38B26E1992B63D1D7E5DCAD4C999F8720955DCE1；旧哈希仅代表上一轮包。当前机器的发布程序 --version 复测退出 0。

## 千项任务原生验收及网络标题修复

2026-11-03 使用 Release 的 planforge_large_smoke 创建独立临时项目：1053 行（1002 末级）、951 条 FS 关系、12 班组、4 作业面，三工种、6 小时/天、连续 3 天、减少班组切换策略。原生看到正在排程状态和编辑禁用，结束后恢复；检查横道全部收起、网络图跨月缩放及两图原生保存。只读完整复核全部任务完成、FS/自然日间隔、各项精确工作量、班组能力、资源/班组容量、周末、每日工时及连续天数，两个历史版本且仅一个当前。记录为 build/native-project-validation-20261103.json。PNG 尺寸 7450×1482（51 汇总行）和 1034×3106，逐块 CRC 和完整解压通过。临时窗口关闭及库清理完成。

查看原生网络图发现长活动标题受 dayWidth*1.75 固定限制，即使横道很长仍只显示编号。新增 longNetworkActivityKeepsItsNameWhenZoomedOut 图像回归，先确认 chart_tests 失败，再按横道实际跨度扩大可用宽度（仍最多 260 像素），保留短活动省略。再次启动原生较大样本，确认最小缩放下长活动名称/工期可见，保存新的网络 PNG 并核验 CRC/完整解压。build/native-network-caption-validation.json 记录，临时库亦已清理。

最终 Debug 9/9（13.41 秒）、Release 9/9（8.41 秒），原 Python 115 项（14.991 秒）通过。production 重新构建部署，候选包重新生成；当前摘要以 dist/planforge-windows-x64-local.json 为准。其 SHA256 为 AB8532CC9F165B9E8E0357E72F83E3C29CA0F8D5F7053B91FE4698BF184B8FD1（61032201 字节）。此修复不涉及数据库结构或排程算法。

## 领域、策略与产品入口最终对照

2026-11-03 对原 SchedulerTests 的 49 项重新建立逐项映射：48 项有实际调用样本，排序项由 GUI 回归独立验证。检查对照程序确实比较完整日期/原因/班组、关键任务/工艺及驱动边、实际时段，而非仅检查测试函数存在。三策略共 53 个 stable、2 个 earliest、7 个 continuity 排程调用。领域 4 项、引擎 API 3 项和应用服务 2 项的结果断言与现有核心/存储/服务测试核对。新增 SCHEDULER_PARITY.md 和 FEATURE_PARITY.md，明确原 README 产品范围的实现和证据入口，保留未执行项。

原生补查只完成施工资源窗口打开、数据和控件显示；随后窗口被最小化，输入工具要求恢复窗口，故本轮停止继续桌面操作。新增资源未实际提交，也未据此声称其余管理操作通过。该临时项目 session-WfbwQc 未确认关闭/清理，不能记录为已清理；不涉及原业务库。本轮仅新增核对文档，未变更应用或测试源码，上一轮通过的测试和 ZIP 摘要仍有效。

## 部署产物检查与桌面延期

2026-11-03 用户明确要求稍后再做桌面检查，后续未操作桌面。新增 cmake/verify_deployment.cmake：按宿主系统检查部署主程序、平台插件和 SQLite 插件，移除 Qt/动态库开发环境变量、限制 PATH 后执行版本与帮助。当前 Windows production 部署通过，日志 build/deployment-validation.log；空部署和仅复制主程序的部署分别因缺主程序、缺 qwindows 插件返回 1，符合预期，记录 build/deployment-negative-validation.json。不完整部署在启动前拒绝，未触发缺 DLL 的窗口。

三平台 CI 在安装后运行同一检查，Linux 增加 Xvfb/xauth，以实际 X11 平台插件运行命令行入口。macOS/Linux 分支未运行，不能据配置推断通过；Qt 部署脚本在本项目 CMake 版本下不需要额外强制启用 patchelf。SQLite 此处只检查插件存在，数据库行为仍以独立数据库回归为依据。本轮未改变应用或测试源码，未重新打包；候选 ZIP SHA256 复核仍为 AB8532CC9F165B9E8E0357E72F83E3C29CA0F8D5F7053B91FE4698BF184B8FD1。

## 5000 活动全部策略及完整导出补测

2026-11-03 恢复目标后，继续执行无需桌面的大样本验证。5000 末级活动、5250 总行、4750 FS 关系的 stable/earliest/continuity 三策略均完成，并通过完成性、FS、班组能力、容量、项目/班组日历、精确工作量、每日及连续工作天数八类检查。排程分别为 20902、60008、594436 毫秒；完整横道导出约 27 秒，网络约 2 秒。连续策略约 9.9 分钟，是实际测得的规模限制，未改算法来缩减比较范围。

六张完整 PNG 均逐块 CRC、尺寸/格式、完整 zlib 和解压字节数及 SHA256 校验通过；横道高度 147054、宽 8170/8242，解压数据约 4.8 GB，使用流式验证。报告见 PERFORMANCE.md 的目录与复现命令。校验脚本增加 --directories 参数，允许同样检查任意已有报告目录；原默认千项检查入口保留。此前“5000 其他策略/完整导出未运行”仅为历史状态，现已补齐。应用源码和已部署候选包未改变；桌面及跨平台未执行项仍保留。

脚本新参数对三种 5000 活动的 6 张图片通过，默认入口对原三种 1000 活动的 6 张图片也通过。查看连续策略两张视口图片，中文任务名、日期刻度和绘图内容可见；这只是离屏图片检查，不替代用户延期的原生桌面操作。原 MM git status 仍干净，候选 ZIP 哈希仍为 AB8532CC9F165B9E8E0357E72F83E3C29CA0F8D5F7053B91FE4698BF184B8FD1。

## 桌面恢复授权与工具连接失败

2026-11-03 用户回答“现在可以检查桌面”，解除此前延期。重新阅读 computer-use 技能及恢复规则后，通过 node_repl 导入 @oai/sky 并调用 list_windows，工具报 Computer Use native pipe is unavailable: failed to connect native pipe: 系统找不到指定的文件 (os error 2)。等待 2 秒后同一轻量调用重试仍失败；js_reset 后重新初始化并再试，仍为同一错误。按恢复规则停止桌面尝试，未启动程序、未激活窗口、未发送界面输入，也未据此声称完成任何新的原生验收。当前桌面阻碍为工具本地通道不可用，已不再是用户延期；macOS/Linux 环境仍缺少。

## Visual Studio DLL 与 data-dir 启动修复

2026-11-03 按用户新要求，为 Windows 应用目标增加构建后 windeployqt，按配置部署 Debug/Release Qt DLL、平台与 SQLite 插件；不依赖本机 Qt PATH。测试构建额外部署 offscreen：首轮本地 QtCore 部署改变插件查找前缀后，两个图形测试因缺该插件失败，补齐后完整通过。

程序新增 --data-dir，使用指定目录内的 schedule.db，路径不存在时由原 Database 事务/初始化入口创建。保留无参数的系统应用数据目录行为和 --database；同时指定两者或空值拒绝。新增 GUI 测试使用临时库覆盖中文/空格目录、相对路径、写入后重新打开、兼容旧参数、默认路径和非法组合。

cmake/launch.vs.json.in 在 Windows 配置阶段首次生成 .vs/launch.vs.json，已有用户文件不覆盖；默认工作目录为项目根目录，参数 --data-dir 指向项目 data。也设置 Visual Studio 生成器调试属性。本机生成文件已核对；未通过 IDE 实际按 F5 验证。

Debug 9/9（15.45 秒）、Release 9/9（8.44 秒）通过，日志 build/data-dir-debug.log、build/data-dir-release.log。两套实际主程序在 PATH 仅含系统目录且移除 Qt 插件环境变量后，版本及帮助四次启动均以 0 退出，帮助含 --data-dir；记录 build/data-dir-runtime-validation.json。未打开项目 data 或原业务数据库。当前更新的是 dev/release 构建，先前 dist 候选包仍为此前版本。

## 复制 Python data 的核对及四项 CMake 配置

2026-11-03 用户反馈复制 Python data 后看不到数据，并要求 Windows 仅 msvc-debug/msvc-release，macOS/Linux 各一项。只读核对两份 schedule.db 均为 588 任务、26 排程版本、15288 历史结果；construction.db 是另一个旧库。无参数入口原本使用系统应用数据目录，仅复制 data 不会切换项目路径。

按用户要求统一配置为 msvc-debug、msvc-release、macos、linux，全部 Ninja，同名构建/测试 preset；宿主条件与 VS hostOS 过滤使本机 configure 列表只显示两个 MSVC 项。新构建目录为 build/配置名，CI 和 README/性能复现命令同步。VS 本机当前配置为 msvc-debug，启动配置名改为直接的 planforge.exe，参数 --data-dir 指向项目 data。已有配置不会被后续 CMake 首次生成逻辑覆盖。

两个 MSVC 新目录实际配置、完整构建成功，Debug 9/9（14.25 秒）、Release 9/9（8.31 秒）通过，日志 build/presets-msvc-debug.log 和 build/presets-msvc-release.log。macOS/Linux 仍只配置，未实机构建。

业务数据验证仅在 SQLite 只读备份生成的临时副本执行 C++ 初始化/升级和读取。正式 Database 读出 588 任务、642 关系、9 资源、26 历史版本和当前 588 结果；正式 Window 在 offscreen 平台构造后，任务树共 588 行且状态栏正确显示副本数据库路径，未执行事件循环或自动重排。报告 build/copied-data-cpp-validation.json；用户复制到项目 data 的原文件 SHA256 前后保持相同，未将其作为可写测试输入。此检查说明现有复制库可以被当前 C++ 存储和窗口加载，不等于所有原生编辑操作的验收。

## Python 界面与交互补迁移

2026-11-03 用户指出界面不同后，直接对照原版 main_window.py、dialogs.py、icons.py，并用同一三任务合成样本分别渲染 12 个主要窗口。恢复原版主窗口配色、图标按钮顺序、页内任务操作、完成卡片、图例和层级；保留历史选择于状态栏。任务编辑恢复字段顺序、工日/小时/分钟与班组提示；补齐项目设置连续天数开关、模板当前选择及实例页、资源分类、工作日历例外表和定位、关系页内编辑、工种页内维护、约束总览筛选、空间直接操作与路线分区。

新增界面对照回归先确认文字工具栏结构不符合原版。查看两版网络图后，新增几何回归复现首行 y=154 而原版应为 y=124，修复首行偏移和整体高度各多出的 30px。图表语义、排程算法和数据库结构未改动。主要窗口图像均已查看；期间发现的按钮拉伸、空提示占位和颜色对比度差异也已修正。

最终 msvc-debug 9/9（18.54 秒）、msvc-release 9/9（9.81 秒）通过，原 Python 115 项（17.374 秒）通过且 git status 干净。UI 和图表回归覆盖单位换算及小工期精度、零工期汇总/事件、模板选择与继承数量、关系新增编辑、资源分类/能力、工种改名、空间编辑、查询过滤和既有模板/物流工作流。12 张 C++ 图位于各构建目录 ui-renders/parity，原版图可用 tools/render_python_ui_reference.py --python-source ../MM 复现。

本轮原生桌面检查 list_windows 再次报告 Computer Use native pipe is unavailable / os error 2，未发送界面输入；本轮人工原生检查仍缺少，详见 UI_PARITY.md。测试和参考图均使用临时合成数据库，未修改 Python 源码或用户 data。当前更新应用为 build/msvc-debug、build/msvc-release；此前 dist 候选包保持原版本。
