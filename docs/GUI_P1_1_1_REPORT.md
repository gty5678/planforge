# GUI P1.1.1 收尾验收

2026-12-17，基线 `d5127ec`，验收代码 `ea4d652`。沿用 PFL 项目文档、候选校验和任务暂存事务。未修改模型、排程引擎或存储格式。

## 缺陷与回归

| 用例 | 修复前 | 验收内容 |
| --- | --- | --- |
| p111SpaceOwner | 从资源新增未预填并锁定空间 | 全局新增、资源级新增和编辑、按资源删除、保留另一个空间的状态、中文 UTF-8 和 CRLF 保存后重解析 |
| p1TaskCategories、p111RequirementSwitch | 允许零分钟和自由输入释放事件 | 阶段分钟下限 1，事件只能从项目选择，缺事件阻止保存，切换五种模式后清理字段，保留原注释 |
| p111ActualTimes、p11ActualTimestampOnly | 区间和消耗时间缺失仍可确认，未开工可填实绩 | 按状态控制开工、完工和复工，检查缺失与倒序，保留未改时间字面量及夏令时跳变区间中的民用时刻 |
| p111ResourceLinks | 同一任务重复，空间规则遗漏 | 按 T 和 EV 完整编号合并关联类型，覆盖资源需求、实占、空间前提、完成效果和无关联资源 |

## 运行方式

三平台使用 Qt 6.12.0、CMake、Ninja 和 Release。GitHub Actions 在独立运行器中检出源码，缓存仅用于 Qt 工具包。详见[工作流](../.github/workflows/build.yml)和[本次运行](https://github.com/gty5678/planforge/actions/runs/50067245826)。

```bash
preset=macos  # Windows 使用 msvc-release，Linux 使用 linux
cmake --preset "$preset"
cmake --build --preset "$preset" --parallel 3
ctest --preset "$preset" --output-on-failure
for zone in Asia/Shanghai America/New_York; do
  QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 TZ="$zone" \
    build/"$preset"/pfl_ui_tests p111SpaceOwner p111RequirementSwitch \
    p111ActualTimes p111ResourceLinks p1TaskCategories p11ActualTimestampOnly \
    p11PendingRelatedCrud p11MaterialDemandConsumption
done
```

## 结果

本地 macOS 27.2.1 ARM64、Apple Clang 21.0.0，完整 CTest 10/10。GUI QTest 73 通过，0 失败，0 跳过。上海、纽约和另测的 Pacific/Kiritimati 各通过 8 个业务用例，计入初始化及清理各 10 项。运行时前两地为 12 月 17 日，后者为 12 月 18 日，未修改主机时钟。

在 macOS 上复核 2 倍缩放的离屏截图。实际工作区间的日期、必填提示和禁用的确定按钮可见，关联弹窗按任务和事件分行。初测发现全程占用仍显示释放事件必填，修正后不适用的单元格显示“—”，再次截图确认。

| 环境 | 桌面构建与完整 CTest（含 GUI QTest） | 双倍缩放与民用时刻 | 独立 CLI 和部署验证 |
| --- | --- | --- | --- |
| [Windows Server 2022，MSVC 2022 x64](https://github.com/gty5678/planforge/actions/runs/50067245826/job/154353098564) | 通过 | 通过 | 通过 |
| [Ubuntu 24.04，GCC](https://github.com/gty5678/planforge/actions/runs/50067245826/job/154353098475) | 通过 | 通过 | 通过 |
| 本地 macOS，Apple Clang | 通过 | 通过 | 本地未另测 |

[Linux 无界面构建](https://github.com/gty5678/planforge/actions/runs/50067245826/job/154353097890)通过。记录时[远端 macOS](https://github.com/gty5678/planforge/actions/runs/50067245826/job/154353098573)仍在排队，macOS 结论取自上述本地运行。

Windows 和 Linux 的高 DPI 检查为离屏自动化交互，未在实体显示器上目视检查。时区通过进程环境变量指定，未验证 Windows 系统时区切换。各平台使用同一中文 CRLF 样例独立读写。
