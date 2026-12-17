# GUI P1 对象级业务编辑实施报告

实施基准为包含 GUI P0 与 P0.1 的 main（`1df6185`），未新增 PFL 字段、持久化数据库或 GUI 求解路径。排程仍由独立 CLI 进程完成，所有修改仍写入单一 `ProjectDocument` 事务。

## 交付内容

| 范围 | 改动 |
|---|---|
| 单一事务入口 | `ProjectDocument::commitCandidate` 接受由当前文档副本构造并预演过的候选，作为一次校验、一次 revision、一次撤销提交。任务属性与附属记录先在候选副本中完成 `editTask` 和 `applyChanges`，成功后一次提交。 |
| 任务属性分类编辑 | `TaskDialog` 重构为 8 个分类页签：基本属性、工期与生产率、班组与资源、作业面与空间、前后置关系、材料需求、施工实绩、排程结果。顶部显示任务编号与名称；保留原控件对象名以兼容现有自动化测试与入口。 |
| 资源占用保真 | 资源占用参数表按资源维护数量、占用阶段、阶段分钟和释放事件。仅当单元格被用户修改时才在保存时写入对应 `REQUIREMENTS` 行；未编辑资源的 demand/occupancy/phase/release 与原字节保留。阶段/释放控件随占用模式动态启用。 |
| 活动类型适配 | 等待/养护强制自然连续时间并隐藏班组/生产率不适用控件；时间单位增加自然日（1440 分钟），与工日（480 分钟）区分，切换仅换算显示、不损失分钟；自然日仅对自然连续/等待模式可用。事件隐藏工期与不适用排程；汇总保持子项汇总与批量操作。 |
| 前后置关系 | 属性页列出当前任务前置与后继，支持筛选、新增前置/后继、编辑间隔/日历/类别、删除。显式 `DEPENDENCIES` 记录可编辑；由 `PROCESS_LINKS`/`STEP_LINKS` 生成的继承边只读，并通过“定位来源规则”打开来源规则编辑表单。全局约束、批量一对多/多对一和作业面串联入口保留。 |
| 材料、空间、实绩 | 属性页支持材料需求增删改；材料单位在新增时默认继承所选材料定义。空间页支持空间前提/完成效果增删改，并保留作业面、通行影响与容量。施工实绩页直接编辑状态、实际起止、完成量、剩余工期、实际班组，提供实际工作区间可增删表格和实际占用列表。新任务的附属记录暂存后与任务在同一事务写入，临时编号在提交时重映射。 |
| 工序与空间入口 | 工序模板下步骤、步骤关系、工序衔接菜单定位到统一 `catalogWorkspace` 的对应子页。现场空间工作区新增路径节点、空间状态、空间前提、完成效果页签；`RESOURCES` 页按真实资源类型与 `servesAsWorkface()`/通道语义过滤，班组与非空间设备不进入空间列表，兼作作业面的通道保留。作业面页增加资源日历、空间状态、关联任务入口。 |
| 现场对象入口 | 任务属性“施工实绩”可直接填任务实绩、工作区间与占用；材料管理器增加“到货记录”和“需求与实耗”；到货编辑复用原计划/预计/已到货状态与校验，不重复增加库存。全局台账、批量新增、时间线与冲突页继续保留。 |
| 输入控件 | 任务分类编辑、实际工作区间可选空值使用 `QDateTimeEdit`；`editBusiness` 的实际起止、复工、材料期初时刻、到货/消耗时刻改用带可选“记录”勾选的日期时间控件，按工程民用时钟分量读写。材料单位继承、工种颜色预览、错误提示聚焦具体分类页与字段。 |

## 新增与回归测试

`tests/pfl_ui_tests.cpp` 新增 6 项：

- `p1TaskCategories`：六类属性（基本、工期生产率、资源占用、前置关系、材料需求、施工实绩）一次保存只产生一次撤销；注释与未编辑资源保留；实际工作区间与占用参数写入；最终文件通过独立 CLI `validate`。
- `p1TypeAdaptationAndResources`：养护 7 自然日=10080 分钟与单位往返精度；等待隐藏不适用控件；取消不改变字节；带资源任务转事件被拒绝且原文不变；占用参数只改被编辑字段。
- `p1NewTaskCrossCategoryTransaction`：新增任务同时携带资源占用、材料需求、前置关系、实绩，全部作为一次事务提交；临时编号正确重映射；一次撤销恢复原字节；非法引用提交被拒绝且原文不变。
- `p1DerivedDependencyReadOnly`：步骤继承的派生关系在任务属性中只读，可定位并打开来源 `STEP_LINKS` 表单。
- `p1SpatialFilterAndDerived`：空间资源页排除班组与非空间设备，保留作业面与兼作作业面的通道。
- `p1ConcretePourWorkflow`：复制 `examples/05-concrete-pour.pfl` 到临时目录，经任务编辑、独立 CLI `validate` 与 `solve` 验证；仓库示例保持未修改。

## 本地验证

环境：macOS 27.2.1 arm64，Qt 6.12.0，Apple Clang 17，Ninja Release。

```sh
cmake --build --preset macos
ctest --preset macos --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build/macos/pfl_ui_tests p1TaskCategories p1TypeAdaptationAndResources p1NewTaskCrossCategoryTransaction p1DerivedDependencyReadOnly p1SpatialFilterAndDerived
cmake --preset macos -B build/gui-p1-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/gui-p1-cli
ctest --test-dir build/gui-p1-cli --output-on-failure
git diff --check
```

结果：

- 桌面 CTest 10/10 通过，含 `process_boundary`；`pfl_ui_tests` 报告 60 passed、0 failed、0 skipped。
- 无 GUI 构建 CTest 7/7 通过。
- 2 倍缩放运行 5 项 P1 新增测试通过。
- `git diff --check` 通过。
- 未在 Windows/Linux 本地运行，未人工检查物理高 DPI 屏幕与系统菜单实际呈现；平台差异以 CI 结果为准。

## 仍保留的过渡入口与边界

- “业务管理 → 现场 → 填报实绩”旧入口仍打开原现场管理器（任务属性中的“施工实绩”和右键“编辑实绩与工作区间”提供对象级编辑）；“业务管理 → 路径与空间 → 通行路段”仍直接打开原路段管理器，其余路径与空间菜单已定位到现场空间工作区。
- 现场尚未合并为单一的 Dock/工作区窗口；任务、材料、作业面对象入口与全局台账并存，留待 P2 统一主窗口导航与可选属性面板。
- 工种技能仍使用逗号分隔文本框（保留原有校验）；未改为多选控件。颜色已提供文本预览色块与颜色选择器。
- 未修改 `examples/` 下任何示例文件；本轮未提交构建目录产物。
