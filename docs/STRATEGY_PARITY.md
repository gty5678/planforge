# 领域边界与三策略专项对比（2026-11-04）

结论：**领域边界有一处确认的漏验，已修正；三策略仍存在实际结果差异，尚未完全对齐。** 此结论来自新增组合场景的实际两版调用，不以原有 85 个样例通过作为完全等价证明。

## 领域边界

逐句比较 domain/model.py、scheduling/options.py 与 C++ model.h、model.cpp、SchedulingEngine 公开入口。枚举 token、正工期/零工期事件、重复 ID、父级循环、关系端点及资源容量已有入口校验。Python dataclass 构造时校验，C++ struct 构造与校验时机不同，不能宣称构造契约完全相同。

本次确认：强制转换得到非法 OptimizationGoal 或 ResourceLevelingMode 后，C++ 直接计算接口原先仍接受输入，甚至空计划也返回成功；Python ScheduleOptions 会立即拒绝。新增 publicEntryRejectsUnknownStrategyEnums 先复现，再在公开 calculate 入口验证两类策略 token。未改变正常枚举输入和业务数据库。

仍保留已记录差异：C++ 更严格拒绝非有限资源值；仅事件的零工期汇总允许排程；Qt 毫秒和 Python 微秒精度不同；Python 兼容字典适配与 C++ 显式字段不是同一调用协议。本次没有证明所有非法数值组合都等价。

## 三策略逐分支核对

| 分支 | 对应实现与核对结果 |
| --- | --- |
| stable | 两版均在 stable + delay 下形成历史独占资源顺序；避免覆盖工艺关系或形成环，使用有效原班组；结果仍有新增样例差异 |
| earliest | 两版都比较本目标、关闭继续比较的 continuity 和 stable 候选，按项目完成时间选择；完成时间相同保留前候选。C++ 使用完整 QDateTime，Python 在此比较分钟字符串，存在精度差异 |
| continuity 派班 | 两版都优先直接前序班组，再比较开始、完成、连续偏好、空闲时间、班组 ID。C++ 空闲时间仍用整秒，Python 为浮点秒 |
| continuity 分组 | 两版均先比较关闭分组的方案，再评估竞争组间的临时屏障；按切换次数优先、完成时间其次；候选前 8 项，最多 3 轮；拒绝形成环或使已排任务变待排的候选 |
| 资源与连续天数 | C++ 有此前已记录的精确工作时段及前插休息日修复，原版使用分配跨度推算。新增差异涉及此类组合，但不能未逐例定位就把全部差异归因于这一改进 |

## 新增实际调用结果

使用 tools/strategy_fixtures.py 构造固定 seed 0—23 的 24 组独立合成计划，每组分别运行 stable、earliest、continuity，共 72 次。覆盖两个班组、共享作业面、优先级、四类关系、工作/自然间隔、历史班组、待发生事件、每日工时、连续工作天数及超负荷模式。输入与实际 Python 输出写入 tests/fixtures/strategy_scheduler.json，不读取业务数据。

| 策略 | 相同 | 不同 | 不同的 seed |
| --- | --- | --- | --- |
| stable | 21/24 | 3/24 | 12、16、18 |
| earliest | 22/24 | 2/24 | 1、9 |
| continuity | 22/24 | 2/24 | 1、12 |
| 合计 | 65/72 | 7/72 | 见上 |

比较日期、排程原因和班组分配；一旦某项不同，该次调用判为不一致。不能把 65/72 解读为功能完成百分比。

具体例子：seed 1 的 earliest/continuity 中，Python 第二组预计完成为 11 月 5 日 14:00，C++ 为 11:00，组内活动先后也不同；seed 9 的 earliest 中，日期比较通过，但活动 3 的班组不同。其余差异亦包含跨休息日的日期变化。这些结果均保留，未修改 Python 期望值，也未宣称修复完成。

## 复现与后续处理

```powershell
C:/Users/yin/Desktop/MM/.venv/Scripts/python.exe tools/strategy_fixtures.py --python-source ../MM
$env:PLANFORGE_PARITY_FIXTURE=(Resolve-Path tests/fixtures/strategy_scheduler.json).Path
./build/msvc-release/scheduler_parity_tests.exe -o build/strategy-audit-final.txt,txt
Remove-Item Env:PLANFORGE_PARITY_FIXTURE
```

在 Qt 测试运行环境下执行，Qt DLL 需可加载。这次专项审计**预期仍以失败退出**，实际报告为 build/strategy-audit-final.txt；它单独加载 72 个新样例，使用同一个正式对照程序及相同断言。常规 CTest 继续运行已有 85 个回归样例和新增领域边界测试；常规通过不包含这 7 个未解决差异。

下一步逐例定位 7 个差异，先区分原版已有缺陷修复与迁移偏差，再分别增加有业务约束断言的回归。不能为了匹配日期恢复原版可能错误计入的休息日，也不能因为 C++ 完成更早就认定 C++ 正确。本轮未改三策略算法，未动原业务库。
