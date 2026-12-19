# PFL 示例

初次录入普通施工任务可先打开 [progressive-00.pfl](progressive-00.pfl)。三项任务都在周一 08:00 开始，最晚 12:00 完成。[progressive-01.pfl](progressive-01.pfl) 只增加 T1 → T2、T2 → T3 两条手工 FS，完工时间变为周二 10:00。两个工程都不需要资源池。下表的 minimal.pfl 演示连续养护。

按下表顺序阅读。各示例均可用命令行求解，原生桌面版用“文件 → 打开”直接读取。先另存为新文件，再试验修改。打开 native.pfl 可在约束总览查看步骤生成边，在路径与空间查看通道，应用模板后可撤销。coverage.pfl 用于核对现场字段，海润装修.pfl 用于大工程打开、编辑及自动排程合并测试。

| 顺序 | 文件 | 学习内容 | 求解时观察 |
| --- | --- | --- | --- |
| 1 | [最小示例](minimal.pfl) | 工程起点、单项固定工期、自然时间 | 养护从 12 月 1 日 08:00 持续到 10:00。 |
| 2 | [地坪施工与验收](02-dependencies.pfl) | 工作日历、完成到开始（FS）关系、连续养护、移交里程碑 | 面层施工从周五延续到周一，随后连续养护 24 小时，验收结束时触发移交。 |
| 3 | [两层桥架安装](03-crew-leveling.pfl) | 工程量与生产率、技能匹配、共享班组平衡 | 两层分别需要 4 小时和 6 小时，共用一个安装班并错开施工。联合验收等两层都完成后开始。 |
| 4 | [设备基础吊装](04-site-constraints.pfl) | 作业面移交、材料到货、设备占用 | 作业面于 12 月 8 日移交，但吊装要等到 12 月 9 日 08:00 构件到场。 |
| 5 | [住宅楼装修](construction.pfl) | 基准日、已完成工程量、材料实耗、日历例外和多作业面 | 一层砌筑共 60 m³，已有 30 m³ 实绩。剩余 30 m³ 按 1.5 m³/h 预测需 20 小时。 |
| 6 | [一层混凝土浇筑](05-concrete-pour.pfl) | 三个流水段、五道工序、多工种共享班组与泵车 | A/B/C 三区各用 1 天完成钢筋、模板、浇筑，养护 7 天后验收，12 月 21 日一层结构移交。 |
| 7 | [三层建筑土建施工](06-three-story-building.pfl) | 楼层与分区汇总、跨层移交、共享班组与泵车 | 每层 A、B 两区结构验收后移交，三层结构移交后开始砌筑，2027 年 2 月 17 日完成土建移交。 |

从仓库根目录运行以下命令。这里使用 macOS Release 构建的 CLI。

```sh
./build/macos/planforge-cli validate examples/04-site-constraints.pfl --json
./build/macos/planforge-cli solve examples/04-site-constraints.pfl --json
./build/macos/planforge-cli explain examples/04-site-constraints.pfl --task T1 --json
```

## 待排和诊断样本

| 文件 | 预期表现 |
| --- | --- |
| [待移交](blocked.pfl) | 输入有效。移交事件尚未发生，验收待排，`solve` 退出码为 `10`。 |
| [未定义的任务引用](invalid.pfl) | 依赖引用了未声明的任务 `T2`，`validate` 报 `PFL300`，退出码为 `4`。 |
| [综合语法覆盖](coverage.pfl) | 覆盖实绩区间、阶段占用、释放事件和历史偏好等字段。输入有效，`solve` 返回部分排程，退出码为 `10`。 |

字段含义和默认值见 [PFL v1 规范](../docs/LANGUAGE_SPEC.md)。

## 渐进排程 P1

- [共用移动升降机](progressive-03.pfl) 只限制 T1 和 T2。容量 1 时项目周一 17:00 结束，改为 2 时中午结束。
- [无班组估算](progressive-04.pfl) 200 m²，每工日 40 m²，按每小时 5 m² 保存，周五 17:00 完成。
- [普通任务细化](progressive-05-refined.pfl) T1 汇总两个按序执行的子项，T2 检查次日 09:00 完成。删除 T3 → T4 并补上 T3 → T2 可对照并行结果。

[现场快照](progressive-05.pfl) 与 [增加吊车容量](progressive-05-alt.pfl) 只相差 E1 容量。用 compare 核对完工差值和绑定证据。

## 07 施工方式

运行 `planforge-cli solve examples/07-task-modes.pfl --json`。T1 选 XM2，用车运输 6 小时，T2 可以同时使用吊机，当日 17:00 完工。将选择行改成 `T1 policy=locked method=XM1`，T1 自身缩短至 2 小时，两任务合计使用吊机 10 小时，工程次工作日 10:00 完工。详见 [语言规范](../docs/LANGUAGE_SPEC.md)。

## L0–L5 子档代表性案例

[子档案例目录](levels/README.md)按产品认知表提供 L0.1、L0.2、L1.1、L1.2、L2.1、L2.2、L3.1、L3.2、L3.3、L3.4、L4.1、L4.2、L4.3、L5.1、L5.2、L5.3 共 16 个独立案例。每个文件只聚焦该子档新增能力，均通过 `validate` 且 `solve` 为 `feasible`，目录内附逐项求解观察点与批量核对命令。
