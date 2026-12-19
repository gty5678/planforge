# 排程引擎 P1

原生 GUI 通过独立 CLI 完成求解与控制链分析。编辑校验和规范写出共享模型库。详见[进程与链接边界](ENGINE_PROCESS_PROTOCOL.md)。

## 构建与复现

CMake 3.24+、Ninja、C++20 和 Qt 6.12.0。纯文本构建只需 QtCore 和编译工具，测试另需 QtTest。Qt 已在搜索路径上时，可直接运行以下命令。

```sh
cmake -S . -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DPLANFORGE_BUILD_GUI=OFF -DBUILD_TESTING=ON
cmake --build build/headless
ctest --test-dir build/headless --output-on-failure
build/headless/planforge-cli solve examples/construction.pfl --json
build/headless/planforge_engine_benchmark
```

本机用仓库 macos preset 设置工具链和 Qt 路径。两组配置的复现命令如下。

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos -j4
cmake --preset macos -B build/headless -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/headless
ctest --test-dir build/headless --output-on-failure -j4
```

GUI 专用的 Widgets、图形插件、PNG、zlib 和应用打包只随桌面配置启用。无 GUI 版本将 CLI 安装到 bin，运行环境需提供对应 Qt 库。

## 阶段与依赖

1. `SchedulingEngine::calculate` 保持公开重载。model_validation 规范化私有输入副本，检查标识、需求和事实。serial_solver 中的 Compiled 固定真实工序图、资源池、库存需求与空间规则。内部入口见 src/engine_internal.h。
2. scheduler 驱动候选预算、策略、回滚和修复。每次 serial 建立独立 SerialPass，产生顺序、回放事实、枚举班组，调用 resource_allocation、inventory、site_conditions 查找窗口，再提交占用、解析释放、汇总 WBS。撤销以丢弃整次候选并从原始事实重放实现。临时排序关系只保留在该次搜索中。
3. schedule_validation 从输入及结果独立重建所需占用，扫描负载、日历与库存。共享模型合法性、日历运算和现场规则，独立校验不读取搜索队列、候选分数或占用缓存。
4. objective 评价完成校验的候选。analysis 对选定结果组织限制、时间线、资源用量和待排影响。critical_path 根据绑定证据回溯，未计算 CPM 时差。仅向旧 API 传递裸日期且没有求解记录的调用保留历史近似算法。
5. 核心只依赖 QtCore。planforge_text 处理 PFL 和 [JSON](RESULT_SCHEMA.md)。原生 GUI 和 CLI 使用 text::solve。文档快照按值传入后台，窗口按 revision、取消令牌和输入摘要核对完成的结果。

## 选择政策

同一次搜索依次比较校验状态、待排数、待排优先级之和。完整可行方案优先，非法候选仅供错误诊断。若数量和惩罚相等但待排集合不同，保留先验收的方案，避免跨范围比较工期。相同集合才比较下列目标，部分结果只比较同一已排子集。无法共同计算的指标跳过，完全相同保留生成顺序中的首项。

| 策略 | 字典序 |
| --- | --- |
| earliest | 完工、转场、班组空闲 |
| stable | 开始和完成的绝对偏差之和、班组变更数、完工、转场、空闲 |
| continuity | 转场、完工、空闲 |

Stable 有基准时，历史顺序与原班组候选同最早窗口候选一起验证。旧日期只供评分，不强制留空等待。无可用历史偏好时采用 earliest 顺序生成首个候选。Continuity 可按物理作业面调整就绪队列，仍可用 WBS 分组生成候选。选择时优先使用物理地点，无地点的代理规则见结果契约。搜索均为有限启发式，finish_cost_ms 只相对已见完整候选。没有全局最优或全局不可行证明。

## 施工方式搜索

无方式工程保留既有搜索。含方式时先校验原模型，再按任务编号和 XM 编号建立允许集合。实绩和锁定约束先缩小集合，偏好和可用基准决定首选顺序。生成器依次尝试首选、单任务替换和更大范围替换。双任务替换优先覆盖首轮冲突涉及的任务和最晚完成的任务。没有计算或预存组合总数。

每次按选择合并工期、生产率、工种和设备后编译图，串行排程从原始事实重放。每次串行调用计一次候选，组合共享迭代、超时、取消和候选预算。首轮之后再尝试调序和冲突修复。评价沿用原目标和待排范围，只有可比且同分时才按已排任务满足偏好的数量决胜。校验器以原模型重建已选方式，核对工时、技能、占用和实绩，检查容量证明是否有其他允许方式可以避开。分析取入选组合。搜索受限时只能报告预算内最佳已验证方案，不保证全局最优。
