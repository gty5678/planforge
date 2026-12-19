# PFL L0–L5 子档代表性案例

本目录按[产品认知表](../../README.md#产品认知)为每个子档提供一个独立、可直接求解的 `.pfl` 案例。
所有案例均使用 `[FORMAT] version=1`，已逐个执行 `validate`（退出码 `0`）与 `solve`（退出码 `0`、`status=feasible`、无待排任务）。

## 案例索引

| 子档 | 文件 | 新增能力 | 求解时观察 |
| --- | --- | --- | --- |
| L0.1 | [L0.1-fixed-duration.pfl](L0.1-fixed-duration.pfl) | 任务名称、固定工期 | 三项任务均从 `12-07 08:00` 开始；`2h` 任务 10:00 完成，`1wd` 任务 17:00 完成，`4h` 任务 12:00 完成。 |
| L0.2 | [L0.2-summary-estimate.pfl](L0.2-summary-estimate.pfl) | 任务分组、汇总、工程量估算 | T1 为汇总，T2 按 `24 ÷ 3`、T3 按 `120 ÷ 15` 各推得 8 小时，均在 `12-07 17:00` 完成，无需共享班组。 |
| L1.1 | [L1.1-fs-chain.pfl](L1.1-fs-chain.pfl) | 基本 FS、一键串联 | T1 `08:00-12:00`，T2 午休后 `13:00-17:00`，T3 顺延至 `12-08 08:00-10:00`。 |
| L1.2 | [L1.2-multiple-predecessors-lag-milestone.pfl](L1.2-multiple-predecessors-lag-milestone.pfl) | 多前置、间隔、里程碑 | T1/T2 均完成后派生里程碑 EV4 在 `12-08 08:00` 实现；经 1 个自然日间隔，T3 于 `12-09 08:00-12:00` 浇筑。 |
| L2.1 | [L2.1-project-calendar.pfl](L2.1-project-calendar.pfl) | 项目日历、工作时间 | 自定义 `07:30-11:30,13:00-17:00` 每日工作：T1 从周五 `07:30` 跨到周六 `09:30`，T2 随后在周六 `15:00` 完成。 |
| L2.2 | [L2.2-exceptions-time-window-special-tasks.pfl](L2.2-exceptions-time-window-special-tasks.pfl) | 例外日期、时间窗口、特殊任务 | 12-08 停工使 T1 延至 `12-09 17:00`；T2 在补班周六 `12-12 08:00-17:00` 施工；T3 按自然时间连续养护 24 小时至 `12-13 17:00`；T4 验收于 `12-14 08:00-09:00`。 |
| L3.1 | [L3.1-shared-resource-mutex.pfl](L3.1-shared-resource-mutex.pfl) | 单一共享资源互斥 | 两台任务都要唯一汽车吊 E1：T1 `08:00-12:00`，T2 午休后 `13:00-17:00` 错开。 |
| L3.2 | [L3.2-resource-capacity-demand.pfl](L3.2-resource-capacity-demand.pfl) | 资源容量与需求数量 | 发电机 E1 容量 2：T1、T2 各需 1 台并行 `08:00-12:00`；T3 同时需 2 台，只能在 `13:00-17:00` 开始。 |
| L3.3 | [L3.3-crew-skill-assignment.pfl](L3.3-crew-skill-assignment.pfl) | 班组能力与自动分配 | 两个安装任务按工种自动分给 C1、C2 并行 `08:00-12:00`；焊接任务匹配 C3，于 `13:00-15:00` 完成。 |
| L3.4 | [L3.4-resource-calendar-productivity-continuous.pfl](L3.4-resource-calendar-productivity-continuous.pfl) | 资源日历、生产率、连续施工 | 每日上限 6 小时且 12-08 班组不可用：T1 于 `12-07` 完成 12 m³、`12-09 15:00` 完成余量；T2 按自然时间连续养护至 `12-10 15:00`。 |
| L4.1 | [L4.1-workface-handover.pfl](L4.1-workface-handover.pfl) | 作业面状态、移交条件 | 作业面 S1 起初未移交；EV4 于 `12-08 08:00` 移交后 T2 才能 `08:00-12:00` 施工，T3 验收 `13:00-14:00`。 |
| L4.2 | [L4.2-material-inventory-supply.pfl](L4.2-material-inventory-supply.pfl) | 材料库存与供应 | 期初库存 6 t 供 T1 于 `12-07 08:00-12:00` 施工；T2 需 8 t，等待 EV3 预计 `12-08 08:00` 到货后 `08:00-12:00` 施工。 |
| L4.3 | [L4.3-phase-occupancy-release-route.pfl](L4.3-phase-occupancy-release-route.pfl) | 阶段占用、释放、运输路径 | 运输子项 `08:00-08:10`、`08:10-08:25`；塔吊 E1 仅占 T4 前 20 分钟、T5 末 20 分钟，并对 T6 保留到 `13:00` EV8 释放，T7 随后 `13:00-14:00` 验收。 |
| L5.1 | [L5.1-actual-start-finish.pfl](L5.1-actual-start-finish.pfl) | 实际开始、实际完成 | T1 以实际起止 `12-07 08:00-15:00` 作为完工事实；数据日期 `12-08` 下未开工的 T2 排为 `12-08 08:00-12:00`。 |
| L5.2 | [L5.2-in-progress-remaining-replan.pfl](L5.2-in-progress-remaining-replan.pfl) | 在施任务、剩余工作、动态重排 | T1 已完成 30/60 m³，剩余 30 m³ 按 1.5 m³/h 需 20 小时；从数据日期 `12-09 08:00` 重排至 `12-11 12:00`，T2 随后 `12-11 13:00` 至 `12-15 17:00`。 |
| L5.3 | [L5.3-history-occupancy-baseline-stability.pfl](L5.3-history-occupancy-baseline-stability.pfl) | 历史占用、基线比较、软稳定偏好 | T1 保留 `12-07 08:00-12:00` 实际占用 E1 记录；稳定目标让 T2 沿用旧基准班组 C3，预测 `12-08 08:00-12:00`，相对旧计划起止各提前 5 小时，延期 0 天。 |

## 批量核对

从仓库根目录运行：

```sh
for f in examples/levels/*.pfl; do
  ./build/macos/planforge-cli validate "$f" --json >/dev/null || exit 1
  ./build/macos/planforge-cli solve "$f" --json >/dev/null || exit 1
done
```

字段语义和默认值见 [PFL v1 规范](../../docs/LANGUAGE_SPEC.md)，其他综合示例见 [示例总览](../README.md)。
