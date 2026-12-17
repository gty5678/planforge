# GUI P1.1 对象编辑与事务验收

2026-12-17 在 macOS 27.2.1 arm64、Qt 6.12.0、Apple Clang 17 Release 验证。开始时本机 main 和 origin/main 均为审核基准 `df4ec41557b5ea1cc456600afa44eac7c7a43ef1`。P1.1-01 至 10 的最终实现与测试在 `88542f2030e8acd7205d5c5934a4d92e33a7200d`，紧随其后的文档提交包含本报告、README 和功能对照。

## 事务与交互

| 编号 | 实现和验收 |
|---|---|
| 01 | `candidate()` 保存会话、revision 和精确基准字节。正式提交核对三者。独立资源表单仍走单步 `commitPreview`，随后更新可选资源，设备默认不选。任务保存从当前有效文档重新构建候选。源码草稿、磁盘与其他事务沿用过期保护。`p11CandidateRejectStaleBase` 覆盖旧版本、同版本不同字节、跨会话、空操作和重做保护。`p11CandidateResourceRebase` 覆盖两种顺序、多设备、勾选与否、取消、非法需求、磁盘、撤销和重做。 |
| 02 | 起止及复工时刻各自比较启用状态和民用日期时间分量。控件使用 UTC 承载民用时间，保留未改字段原文。`p11ActualTimestampOnly` 单测三个已有值、清除和启用复工、毫秒及原字节撤销。 |
| 03 | 先局部补丁任务、引用和需求，再扫描语法定位记录，把附属修改、需求参数、实绩和区间一起交给现有解析与语义验证。正式文档只提交一次。`p11JointCandidateValidation` 复现开工从 08:00 推迟到 09:00 而区间仍从 08:00 开始时拒绝，区间同步推迟后成功，保留结束时间原文和注释。实际占用亦受实绩范围约束。模型没有要求每条实际占用必须对应一条计划需求，未将这种组合当作失败样例。 |
| 04 | 原始语法行和负数临时编号区分已有记录与待新增记录。重复修改合并，删除新增项抵消操作。保存按实际任务键映射两端。`p11PendingRelatedCrud` 注入表单返回值，覆盖前后置、材料、空间前提和效果、实际占用的完整操作及一次撤销。真实子表单另由 `p1NewTaskCrossCategoryTransaction` 等覆盖。 |
| 05 | 来源表单禁用编辑且没有写入路径。保存或取消任务后再到工序库独立编辑。`p11DerivedRuleNavigation` 与 `p1DerivedDependencyReadOnly` 分别检查工序和步骤来源。 |
| 06 | 权威解析要求每条空间记录恰有一个属性。按字段存在性显示中文属性和是/否，未记录的属性不生成记录。工作区按语法行定位，任务列表按原始或临时记录定位。`p11SpatialStateDisplay` 检查六种属性的否定值、肯定条件、确认时刻及同一任务第二条记录。`p1SpatialFilterAndDerived` 检查空间过滤。 |
| 07 | 右键六个分类入口共用任务表单，单任务施工实绩与全局施工实绩台账分开。`p11TaskCategoryActions` 检查分类、目标、事件及空选择。`nativeBusinessForms` 保留批量填报。 |
| 08 | `p11ActivityTypeCapabilities`、`p1TypeAdaptationAndResources`、`nativeEventForm` 检查类型往返、单子项汇总、资源冲突、单位和事件。见下表。 |
| 09 | 按材料、任务和单位汇总当前模型的需求与消耗。日期筛选仅影响实耗，默认截止于数据日期首班开始，未设数据日期时默认全部。缺失显示横线，差额保留负数。模型拒绝单位不匹配，查询不换算。双击返回任务列表。`p11MaterialDemandConsumption` 检查多任务、多笔消耗、超耗、缺失、不同单位拒绝、日期、搜索、定位目标及只读性。 |
| 10 | `p1ConcretePourWorkflow` 在临时副本更改名称和工程量，运行独立 CLI validate、solve，逐字节检查示例原件。未更改 PFL 字段、排程算法或持久化方式。 |

## 类型能力

| 活动 | 工期与班组 | 关联内容 |
|---|---|---|
| 施工、物流 | 支持固定、物理、工程量驱动，支持班组 | 资源、空间、依赖、材料、实绩 |
| 等待与养护 | 自然连续，工日 480 分钟、自然日 1440 分钟。未改工期时保留既有等待任务的日历文本 | 可编辑专用资源、空间、依赖、材料、实绩 |
| 验收 | 固定或物理时间，不提供工程量和普通施工班组设置 | 支持检查资源等末级活动记录 |
| 事件 | 基本属性编辑状态和时刻，无工期 | 可编辑依赖和空间条件或效果。无直接资源需求、材料和普通施工实绩 |
| 汇总 | 由下级派生，保留批量工种及同名拆分总工期入口 | 不直接填写末级活动记录 |

转换遇到不兼容的班组、生产模式、事件状态或施工约束时需先回到原类型处理。未解除的引用由最终校验拒绝。派生边以正式模型为准，保存后重新生成。完全相同且无法唯一识别的重复记录仍按文档层合同拒绝修改。

## 本轮验证

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos --output-on-failure
cmake --preset macos -B build/gui-p11-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/gui-p11-cli
ctest --test-dir build/gui-p11-cli --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build/macos/pfl_ui_tests \
  p11CandidateResourceRebase p11ActualTimestampOnly p11JointCandidateValidation \
  p11PendingRelatedCrud p11MaterialDemandConsumption p11SpatialStateDisplay \
  p11ActivityTypeCapabilities p11TaskCategoryActions p11DerivedRuleNavigation p1ConcretePourWorkflow
TZ=America/New_York QT_QPA_PLATFORM=offscreen build/macos/pfl_ui_tests p11ActualTimestampOnly p11JointCandidateValidation
git diff --check
```

- 桌面 CTest 10/10，含 process_boundary。GUI QTest 69 通过，0 失败，0 跳过。纯 CLI CTest 7/7。两种构建的 SchedulerParityTests 均按原规则跳过 9 个已退役的非 FS 关系参考用例。
- 2 倍缩放 10 个业务用例通过，纽约时区 2 个通过。QTest 计入初始化和清理分别为 12 和 4。差异检查通过。
- Windows、Linux、物理屏幕缩放和系统菜单未在本机验收。推送前未取得本提交的 GitHub Actions 结果。后续需核对三平台工作流，并在真实屏幕复核布局和系统菜单。未发现仍可复现的两项 P0 数据丢失问题。
