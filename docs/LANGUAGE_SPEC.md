# PFL v1 工程与求解快照

PFL v1 与直接 API 共用 SchedulingEngine::normalize 的领域校验。GUI 直接编辑 .pfl。旧求解快照可以直接打开，未声明的模板和路径库为空。参见 [住宅装修](../examples/construction.pfl) 和 [现场规则](SITE_SCHEDULING.md)。

## 词法与边界

UTF-8，可有首 BOM，LF 或 CRLF。最多 16 MiB、每行 65536 个 UTF-16 码元、100000 条记录。拒绝 NUL。规范输出无 BOM、LF、末尾换行。format 将注释按出现顺序移至开头，统一排版，不覆盖输入。原生编辑保留 BOM、换行和未修改记录，字段表编辑会规范化当前行。空行忽略，双引号外 # 至行尾为注释。首分区 [FORMAT] 必有 version=1，不兼容版本直接拒绝。分区可重复和前向引用，单例键全局唯一。大小写敏感。每行先写位置参数，后接任意顺序 key=value，用空格或制表符分隔。字符串用双引号，支持 \\"、\\\\、\\n、\\t（分别为引号、反斜线、换行和制表符）。声明的 name 和 notes 须加引号。工种、单位等标签也可用无空白裸词。列表以逗号分隔，空列表 []，skills 可整体加引号，元素中不能含逗号。空字符串 ""、0、false、缺省分别处理。无宏或执行能力。

日期 YYYY-MM-DD，时刻 YYYY-MM-DDTHH:mm[:ss[.zzz]]，工程民用时钟，UTC 容器，不接受时区。布尔 true/false。数值为有限十进制，可带十进制指数，整数为 int32。ID 正整数，拒绝前导零。T 与 EV 共享空间，C 班组、E 设备、S 作业面、R 通道/检查员/一般资源共享空间，M 材料独立。引用前缀必须匹配。工期 min/h/wd/d 分别乘 1/60/480/1440，按十进制字符串精确换算并要求整分钟（如 2.05h 为 123 分钟），拒绝溢出或不可表示的值，d 限自然时间；工作日 lag 乘当日日历标准分钟，自然日乘 86400000 毫秒，均由引擎 qRound64 到毫秒；舍入为零的零间隔按恒等处理，不再对齐工作日历。

## 字段映射和测试矩阵

下表每行开头为分区及位置参数。! 必填，? 缺省为空，其他等号为缺省值。未特别说明的字段影响计算或校验，* 为展示、追溯或编辑信息。枚举对应同名领域 token。测试见 text_tests（解析、领域、往返）和 cli_tests（状态、比较）。

|分区及位置|字段、类型和语义|
|---|---|
|FORMAT|version=1 必填|
|PROJECT|name=""*，start! 时刻，data_date? 日期，required_finish? 日期，objective=stable/earliest/continuity，resource_leveling=delay/allow_overload，crew_max_daily_hours=8 (0,24] 或 none（按整秒向下取整，至少 1 秒） 对应 nullopt，crew_max_consecutive_days=0 非负整数，pool=explicit 或 inferred（空池与 nullopt）|
|CALENDAR|workdays=Mon,Tue,Wed,Thu,Fri 或追加 ,Sat,Sun，sessions=08:00-12:00,13:00-17:00 有序不重叠，ignore_noise=false。当前周历不能单开每周六，示例用指定日期补班|
|CALENDAR_EXCEPTIONS 日期|working! 布尔|
|RESOURCES ID|name! 字符串，type! crew/equipment/workface/access/inspector/resource，capacity=1 非负，班组 crew_demand=1 正数，enabled=true，skills=[]，available_from? available_until? 日期，activation? deactivation? EV，is_workface=false，notes=""*|
|RESOURCE_AVAILABILITY 资源 日期|available! 布尔|
|RESOURCE_CAPACITY 资源 日期|capacity! 正整数，不隐式更改占用|
|TASKS T|name! 字符串，parent? T，type=work/logistics/inspection/wait，duration=480min，mode=fixed/quantity/physical/estimate，quantity 和 estimate 模式填写 quantity! 正数、unit! 非空、productivity! 正数（每小时）、efficiency=1，calendar=working/elapsed，trade=杂工，crew_required 默认 work 和 logistics 为 true，其余 false，independent_crew=false，crew_occupancy=productive/full，noisy=false，earliest? 时刻，priority=50 整数，sort_order=0 整数，manual_order=false*，spatial=reduce/normal/close，traffic_reduction=1 非负，notes=""*|
|EVENTS EV|name、parent、earliest、priority、sort_order、manual_order、notes、calendar、trade 同任务；status=derived/pending/planned/occurred，time? 时刻，仅后两者必填。工期恒零|
|DEPENDENCIES 活动 -> 活动|仅 FS，lag_days=0 非负且至多 3650000，calendar=calendar_day/workday，category=process/material/drawing/inspection/handover/legal/logistics*，source=manual/process_template/work_template/workface_flow/route_template*|
|REQUIREMENTS T 资源|demand=1 正数，occupancy=full/productive/start/finish/until_release，首尾模式须 phase_minutes 正整数，释放模式须 release EV|
|ACTUALS T|status! unknown/not_started/in_progress/suspended/completed/cancelled，缺记录即 unknown，start? finish? resume? 时刻，completed? 非负，remaining_minutes? 正整数，crew? C|
|ACTUAL_WORK T / ACTUAL_OCCUPANCY T 资源|start! finish! 实际半开区间，有序且不重叠，ACTUAL_OCCUPANCY 可带 demand=1，正数，同一任务和资源的所有区间必须一致|
|SPACE_STATE 空间|at! 确认时刻，handed_over/accessible/restricted/protected/closed/accepted 中恰一个布尔属性|
|SPACE_EFFECTS 活动 空间 / SPACE_CONDITIONS 活动 空间|同上布尔属性，分别为完成触发和前置条件，无 at|
|MATERIALS M|name! 字符串，unit! 标签，opening! 实盘余额，opening_at! 时刻|
|DELIVERIES M|quantity! 正数，unit! 标签，status! pending/expected/received，source? EV，time? 时刻。预计时间与事件二选一，实收必填时间，待到货无时间。v1 允许后两种状态附带有效来源事件|
|MATERIAL_DEMANDS T M / ACTUAL_CONSUMPTION T M|quantity! 正数，unit! 严格同材料，实耗另须 time!|
|PREVIOUS_PLAN 活动|start? finish? 成对，crew? C，intervals? 逗号分隔的 开始/结束 时刻对，[] 表示已知空。仅日期和班组参与当前稳定性计算，区间用于追溯|

父子深度最多 128，priority 最小为 -2147483647。汇总由 parent 推导，禁止作为关系端点、填报实绩或生产率。工程量按单共享班组计算，人工剩余优先，零余量不生成完工。合法缺货、等待释放、暂停缺复工时间保留待排语义。不得用历史偏好填充实绩。记录次序在实际区间、空间和库存账本中保留。

assignedCrew 是历史显示投影，releaseAt 是求解中间值，取消指针是运行控制，均不入文件。分段后汇总任务保留的资源绑定可通过 REQUIREMENTS 往返，只有末级活动占用容量。

错误按文件、行列（从 1 开始，UTF-16）、长度、分区、实体和中文消息报告。PFL100 词法/结构/未知字段，PFL200 重复，PFL300 引用，PFL400 类型/范围，PFL500 领域，PFL600 存储，PFL700 I/O 或编码，PFL800 参数，PFL900 运行错误。错误不产生可执行输入。

## 边界和覆盖

- [最小示例](../examples/minimal.pfl) 对照直接构造的固定工期模型。[阻断示例](../examples/blocked.pfl) 包含前向引用，[错误示例](../examples/invalid.pfl) 用于诊断。住宅示例中补班为 12 月 19 日。12 月 14 日 08:00 实盘前的 30 m³ 消耗只抵扣需求，T101 预留 30 m³，按单班组每小时 1.5 m³ 预测剩余 1200 分钟。
- [综合样本](../examples/coverage.pfl) 覆盖暂停、完工、取消、手工剩余、区间、资源开放与关闭、阶段和释放、保护、到货、历史区间及连续工作上限。阶段分钟必须为正，能否装入实际排得的跨度由引擎检查。选择“无需共享班组”或“独立施工”的任务不使用共享池。固定需求不指定班组。inferred 要求声明的每项资源均被任务绑定，explicit 可为空。工种按集合排序。空间允许作业面或通道。开工实绩、材料出入库、盘点及空间确认受数据日期首班时刻约束。晚于基准时刻的已发生事件依引擎保留并报告历史冲突。
- 时间和数量边界详见 [现场语义](SITE_SCHEDULING.md)。project 的工时默认值取 GUI 排程设置 8 小时，none 对应直接调用 ScheduleOptions 的空值；每日工时上限按整秒向下取整且不得低于 1 秒，低于精度的值明确拒绝。生产率、数量须为正，效率 (0,1]，剩余分钟向上取整。期初可为负，保留历史异常。日历时段限整分钟。实绩工作和占用必须落在实际跨度内。阶段、日历及模板来源以外的作者信息不参与求解。
- 规范输出按整数 ID、FS 端点排序；保留 sort_order 和有业务顺序的账本，允许重复分区。编码后超过同样的行长、记录或文件限制会拒绝输出。每次最多收集约 100 个错误。validate 的 PFL501（待发生）、PFL502（暂停待复工）为 warning。文件格式新增不兼容含义须提升版本。
- 命令行流程见 [AI 操作步骤](AI_WORKFLOW.md)，输出与退出码见 [结果契约](RESULT_SCHEMA.md)。

## 排程引擎 P0 的输入边界

- 显式池由 RESOURCES 唯一定义容量、技能、启停事件、有效日期和日历。活动按资源 ID 绑定数量和占用参数。同一活动重复引用、缺失 ID、非正或非有限需求、无效释放引用均为输入错误。历史实际数量由 ACTUAL_OCCUPANCY 的 demand 指定，和预测需求分别计量。旧版不支持新字段时，非单位数量不可无损降级。
- C++ 调用可用 Activity.requirements 和 ResourceRequirement 引用 availableResources。ResourceDefinition 保存全局属性，Resource 仍可用于显示及旧的 Activity.resources 联合行。旧调用使用显式池时联合行的全局属性须与池一致，使用推导池时同 ID 的各行必须一致。修改定义时推荐只修改池，用 ID 需求避免维护副本。使用旧 Resource 位置聚合初始化的调用方应改为按字段赋值。normalize 返回解析后的副本，调用者原模型保持不变。
- 项目起点是原始民用时刻；无前置的自然连续活动从原始项目起点开始，不因周末或非工作时段顺延，受工作日历或共享班组约束的活动仍按对应日历对齐。校验器对两者分别检查。
- 通行资源的施工折减只改变本任务的占用量。正常通行、折减和封闭分别使用 0、traffic_reduction 和资源容量。物流按声明需求。共享班组按工种自动选择，固定需求不能直接指定班组。选择“无需共享班组”或“独立施工”的任务不使用共享池。要求班组的连续自然任务须能装入不中断的可用班次，否则待排。
- 工序和运输实例的最早开始约束所有末级步骤。取实例与步骤中较晚的时间。计划事件早于下界时保持待排，已发生事件保留实绩。部分结果不得整体替换已批准基线。
- 工序实例按内部 FS 图的全部出口到全部入口交接，包括显式里程碑。显示顺序不决定入口或出口。同一作业面存在多个候选时须解除歧义或改用显式依赖。v1 不支持 SS、FF、SF。
- `spatial=close` 按通道额定容量扣减，日容量提高后可能仍有余量。部分限流用 `reduce` 和 `traffic_reduction`。实际禁行用 SPACE_STATE 或 SPACE_EFFECTS 设置 `closed=true`，解除时设置 `closed=false`。
- 设备明确停用日按当地零点到次日零点的半开区间检查。productive 检查生产区间，elapsed 连续占用。start 和 finish 仅检查首尾指定分钟，已开工不再申请 start。full 检查完整跨度，恰在关闭零点结束允许。无设备的自然养护保持连续。
- FS 来自 DEPENDENCIES 和两类模板规则。事件启停和有效期按实际占用区间检查。尾段自完工时刻向前量取自然分钟，遇冲突时先换算新的完工下界，再用工作日历反推起点。until_release 允许引用下游事件。空间与供货从账本判断，条件暂缺时可在新日期产生后重试。辅助排序和重试不会导出为 FS。

## P1 兼容扩展

PROJECT 可选 required_finish=2026-12-31，仅用于完整方案的自然日延期指标，不作为硬约束。缺省不输出该键，旧文件沿用 v1。历史基准使用 PREVIOUS_PLAN，日期与班组可独立提供。旧解析器如拒绝新键，可在交换副本移除该键，延期指标将不可用。

## 工程扩展

示例见 [native.pfl](../examples/native.pfl)。下表数字编号均为分区内唯一的正整数，支持前向引用。name、notes、color 使用双引号。名称必填，备注默认空，trade 默认杂工，sort_order 默认 0。旧解析器遇到新增分区会明确拒绝。

|分区与位置参数|字段|
|---|---|
|TRADES|name 和 color 必填，sort_order。按名称唯一|
|CALENDAR_EXCEPTIONS、RESOURCE_AVAILABILITY|可加 name 记录例外说明|
|PROCESSES 编号|name、trade、notes。可同时设置正数 productivity 和 unit，efficiency 默认为 1，范围 (0,1]|
|WORK_STEPS 编号|process 引用工序，name、trade、notes、sort_order。type=work、calendar=working、status=derived（仅允许 derived 或 pending）、noisy=false。duration_minutes=480。role 取 prerequisite、execution（默认）、postcondition 或 output|
|PROCESS_LINKS 编号、STEP_LINKS 编号|from 与 to 分别引用工序编号或同一模板的步骤编号，lag_days=0、calendar=calendar_day、category=process。禁止成环|
|PATH_NODES 编号|name、notes、type 为 junction（默认）、entrance、loading、elevator、stair、workface|
|PATH_SEGMENTS 编号|name、notes、from 和 to 为不同节点，resource 引用唯一 R 通道。direction 为 two_way（默认）或 forward。travel_minutes=10，至少 5。容量、日期、作业面和启停事件取自通道资源|
|ROUTES 编号|name、trade、notes，alternative 可引用其他路线|
|ROUTE_STEPS 编号|route、segment 必填，duration_minutes 至少 5，demand=1 且为正，reverse=false，sort_order 在同一路线内唯一|
|TASKS、EVENTS|可选 process、step、route 引用对应编号，instance 引用 T 根任务，根任务引用自身|

从工序或路线生成任务时复制步骤属性，后续修改步骤名称或工期只影响新实例。编译时按实例与步骤匹配 STEP_LINKS，按父级、作业面或无绑定时的排序匹配 PROCESS_LINKS。显式同端点关系优先，生成边保留规则编号，规范输出仅写规则。路径实例按工程起点、有效期和有日期的启停事件选路线，复制物流子任务、需求与 route_template 关系。旧快照中仅有 source 的展开边继续按显式边处理。

## 原生 GUI 编辑语义（P0 修复）

新建普通固定工期施工任务和 addTask 显式写入 `crew_required=false independent_crew=false`，表示无需共享班组。独立施工写 true/true，共享班组写 true/false。旧 false/true 组合仍保留。只有要求班组且未选择独立施工时才匹配共享池，设备等显式需求单独生效。

桌面新建物流任务默认共享班组。等待、验收或事件在允许转换时转为施工默认无需共享班组，转为物流默认共享。已有施工与物流互转时保留班组选择。工程量模式锁定共享班组，应用前切回可恢复原选择，应用后以重新解析的字段为准。

PFL v1 解析默认保持不变。work、logistics 省略两项时采用 true/false，quantity 必须为共享班组。schema 的 TASKS 两个班组字段新增字符串元数据 `newFixedWorkValue="false"`，仅供新建固定工期施工任务使用。解析仍按 default 和 defaultTrueForTypes 处理。无新增工程字段。

- 按作业面拆分默认将原任务的每条显式 FS 入边传播到所有执行子任务，并将每条显式出边从所有执行子任务接回原后继；保留间隔数值、自然日/工作日、类别与适用的显式来源，生成的边使用显式来源，不写入模板规则编号。PFL v1 不记录边的继承范围。补建时若存在可参与复制的外部关系，必须明确选择复制共同关系或仅新增作业面。复制范围为所有已有子任务共有且间隔、日历、类别及显式来源一致的关系，可能包含手工边。仅部分子任务具有的边和 `workface_flow` 不复制，参数冲突时拒绝复制。已有实绩、基准、模板/路线引用、非固定工期和父级作业面绑定的任务拒绝拆分；汇总任务不作为关系端点。
- 删除工序默认在预演解除引用和规则删除后，把因规则解除而即将消失的有效 FS 关系固化为显式 `DEPENDENCIES`（`source=manual`，保留端点、间隔、日历和类别）；仍由其他规则支撑的边保持规则来源，已有显式同端点边优先且不重复。删除后同端点有效约束发生语义变化或产生新边时拒绝默认模式并给出冲突诊断；破坏性“同时删除派生约束”需显式选择并再次确认。任务工期、实绩、生产率和独立手工关系不删除。
- 汇总工期均分仅限无实绩、无基线和无施工方式（含历史方式）的固定工期末级活动；接口拒绝时不修改 PFL、版本、基线或撤销栈。普通固定工期末级活动的均分、余数分配及最低五分钟规则不变。
- 原生批量日历按日期意图分别修改出勤例外（`CALENDAR_EXCEPTIONS` / `RESOURCE_AVAILABILITY`）、每日容量（`RESOURCE_CAPACITY`）和例外名称；三者互不隐式覆盖。只设置备注且该日期无例外时不创建新的出勤值，提示并拒绝该批次；清空备注只移除名称。每日容量继续遵守正整数约束。

## PFL v1 机器可读元数据

运行 `planforge-cli schema --json` 可离线导出共享元数据。顶层的 schema_version=1 表示导出结构，pfl_version=1 表示输入语言。sections 按分区名组织，arguments 是位置参数的有序键，fields 包含位置参数和命名字段。required 表示无条件必填，condition 描述适用条件，requiredWhenActive 表示条件成立时必填。default 与 enum 使用源码词值字符串，字符串默认值不带引号。crew_required 的默认表达式取决于任务类型。未提供 default 时请参照分区规范，不能推断为零。references 与 defines 的值标明目标分区，activity 表示 TASKS 或 EVENTS。skills 中的工种名称可没有 TRADES 定义。

导出用于发现语法、补全与提示。日期顺序、图连通性、空间属性互斥、实绩、历史区间、工期与资源适用性等仍须运行 validate。模板类纯数字键使用现有整数读取器，读取时允许 01 与 1 表示同一个编号，带前缀的 ID 仍禁止前导零。重命名只生成规范正整数。WORK_STEPS.type 额外支持 milestone，TASKS 不接受它。duration 的 d 单位也允许 physical 模式。这些行为沿用 v1。

### Schema v1 条件字段

P2.1 保持 `schema_version=1` 和已有的字符串默认值表示。读取方应忽略未知属性。普通 `default` 为源码词值。标为 `defaultKind=expression` 时请按条件计算，不能将表达式直接写入工程。任务的 crew_required 在未显式填写时，仅对 defaultTrueForTypes 列出的任务类型为真。类型本身默认为 work。

|元数据|生成和校验方式|
|---|---|
|activeWhen.field、values|控制字段必须出现。非空 values 表示控制值须在列表内，空列表表示只要求出现。适用后参考 requiredWhenActive。|
|TASKS.mode.requiresByValue|quantity 要求 crew_required 生效值为 true 且 independent_crew 为 false。必须有正工程量、非空单位、正生产率。旧提示表将 unit 写成空默认，完整校验一直拒绝空单位。|
|DELIVERIES.byStatus|按状态解释 required、forbidden、exactlyOne 数组。pending 禁止 time，expected 要求 time、source 恰有一个，received 要求 time。pending 和 received 允许 source。字段上的 condition、requiredWhen 提供文字解释，生成器应优先使用 byStatus。|
|exactlyOne|三种 SPACE 分区每条记录必须出现一个且仅一个列出的布尔键，false 也算出现。|
|resourceTypes、excludedResourceTypes、resourceType|允许类型、禁止类型、指定类型。空间只接受 workface 和 access，固定需求禁止 crew。|
|leadingZerosAllowed|目录数字编号及其引用允许前导零。带前缀编号禁止前导零，任务和事件共享编号空间，各资源前缀共享另一个空间。|
|quoted、quoting|quoted 为 true 时必须加双引号。quoting 为 optional 时允许不含空白的裸标签。skills 的空列表写作未加引号的 []。|

PROCESSES 出现 productivity 时要求 unit，允许 efficiency。RESOURCES 的 crew_demand 仅适用于 crew。REQUIREMENTS 的 start 和 finish 要求 phase_minutes，until_release 要求 release。EVENTS 的 planned 和 occurred 必须有 time，其他状态禁用 time。完整的引用解析、时间顺序和领域校验以 `planforge-cli validate FILE --json` 为准。

## 独立工程量估算（PFL v1 可选扩展）

`TASKS.mode=estimate` 使用现有四个字段。示例见 [progressive-04.pfl](../examples/progressive-04.pfl)。

- `quantity` 和 `productivity` 为有限正数，`unit` 非空，`efficiency` 在 (0,1] 内，默认 1。产量是每有效小时的综合产量。每工日 40 m² 按 8 小时换算，文件保存 `productivity=5`。
- 预计有效分钟为 `ceil((quantity - completed) × 60 / (productivity × efficiency))`。手填剩余分钟优先。已开工但没有已完量或剩余分钟时不推测进度，零余量也不会自动登记完工。
- `duration` 可省略。规范化写出由总工程量推算的分钟快照，排程只使用生产率公式或实绩覆盖。有效分钟按工作日历安排，日历时长变化不会改变小时产量。
- 普通新建估算显式写 `crew_required=false independent_crew=false`。旧的字段缺省规则继续适用。需要共享班组时写 true/false，班组数量不改变单项估算。旧 `quantity` 仍按一个匹配班组的小时产量计算，不能关闭共享班组。
- 格式版本仍为 1，没有新增工程字段。旧读取器会拒绝未知的 estimate 枚举值。使用旧版本协作前先另存副本，核对实绩、工种及产量，再决定是否转为固定工期。转换会丢失估算假设。

## 从现场信息到重排

P2 沿用 PFL v1。只控制同时进场数量时使用 workface 和 REQUIREMENTS。一次性移交或到货可用 EVENTS 和 DEPENDENCIES。持续条件用 SPACE_CONDITIONS，已确认事实用 SPACE_STATE，预计完成效果用 SPACE_EFFECTS。未确认移交不会自动满足前提。已跟踪封闭和保护的默认要求仍有效。

按数量管理时，预计到货可引用 source=EV4，保留原事件和独立的 FS。收货后编辑同一行，改为 status=received 并写入 time。重复行分别入账。撤销 MATERIAL_DEMANDS 不删除 ACTUAL_CONSUMPTION。

PROJECT.data_date 以当日第一工作时段开始为界，休息日不顺移。ACTUALS.completed=0 表示已确认完成量为零，省略表示没有该记录。剩余量为零也须单独确认实际完工。仅在施或暂停可填写正数 remaining_minutes，清除后按工程量和已完量推算。PREVIOUS_PLAN 只表示偏好。

## 任务施工方式

保留 `[FORMAT] version=1`。材料使用 M，施工方式使用独立的 XM 正整数编号，全工程唯一、无前导零。重排和改名不改变编号。未声明方式的任务沿用原行为，规范输出不生成空节。

| 分区与位置参数 | 字段及含义 |
|---|---|
| EXECUTION_MODES XM | 必填 task=T、name="名称"。固定工期允许 duration，工程量驱动允许 productivity、efficiency，共享班组允许 trade。省略即继承 TASKS |
| MODE_REQUIREMENTS XM E | 专属设备。demand 默认为 1，须有限且为正。occupancy 取 full（默认）或 productive |
| MODE_SELECTION T | 每任务至多一行。policy=auto 不带 method，省略整行等价。prefer 和 locked 都须带 method=XM，分别表示同分优先、只准此项 |
| ACTUALS T | 已开工的多方式任务须有 actual_method=XM，暂停及完工也保留。与锁定冲突时拒绝 |
| PREVIOUS_PLAN T | 可选 method=XM，提供首轮搜索的基准方式，不构成锁定 |

只支持末级 work、logistics 的 fixed 和单共享班组 quantity。每个集合至少两项，名称去首尾空白后非空且任务内唯一。原任务只提供默认值。所有方式共享日历、工程量、单位、前置关系、时间约束、班组策略和共同需求。同一设备在同一方式中只能出现一次，不得同时属于共同需求。不同方式可以复用。使用 pool=inferred 的方式工程解析时保留完整资源定义并规范化为显式池，建议直接用默认的 explicit。
