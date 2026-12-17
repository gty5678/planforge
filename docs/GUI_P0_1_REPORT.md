# GUI P0.1 修复与验收

实施基准为 main 的 `c1bdb3639eeec2b93e4a37c47c0162126bb60624`。最终代码及测试提交为 `69aa50b6ad1878786d75c21b1ef4a67a38a2322a`。交付时另提交帮助及本报告，可用 `git log -1 --format=%H -- docs/GUI_P0_1_REPORT.md` 查询文档版本。

## 行为与回归

| 提交 | 改动 | Qt Test |
| --- | --- | --- |
| 241da71 | 全局工具栏按 ProjectDocument 历史启用。源码局部会话的编辑菜单和快捷键只操作文本。草稿保护提示应用后撤销的对象及重做分支失效。任务和资源命令检查当前页与目标，切页或换行关闭旧菜单。 | p01HistoryCommands、p01CommandContext、sourceConversionAndReload、sourceGuardAndPending |
| c5c297c | 任务范围内新增、修改和删除实绩及材料需求均限定所属任务。添加前置时固定后继，添加后置时固定前置。编辑时保留当前端点，排除自身及汇总候选。事件保留 EV 编号。提交前复核范围，依赖环和非法引用由原事务校验拒绝。 | p01TaskScope 验证实际 PFL、反向边、事件、拒绝提交、撤销重做及重开 |
| 69aa50b | 显式池普通任务打开资源子窗口，原表单保留。资源先在文档副本中校验，通过 commitPreview 核对工程身份、版本和原字节再提交。刷新候选时保留勾选，班组按工种调度。任务另行提交，取消任务仍可单独撤销资源。 | p01InlineResourceCreation 覆盖子窗口取消、非法容量、已有和新增任务、两笔历史、一次自动重排、外部修改及工程切换 |

没有增加 PFL 字段、持久化存储或 GUI 求解路径。全局业务管理仍可选择其他任务。历史、日历和既有 GUI P0 测试保留。

## 本地验证

macOS 27.2.1 arm64，Qt 6.12.0，Apple Clang 17，Ninja Release。使用 Qt offscreen 运行 GUI 测试。

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build/macos/pfl_ui_tests p0Commands p0Settings p01HistoryCommands p01TaskScope p01CommandContext p01InlineResourceCreation
cmake --preset macos -B build/gui-p01-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/gui-p01-cli
ctest --test-dir build/gui-p01-cli --output-on-failure
git diff --check c1bdb36 HEAD
```

- 桌面构建 10/10 个 CTest 目标通过，包含 process_boundary。pfl_ui_tests 报告 54 项通过、0 失败、0 跳过。排程对照套件沿用原规则跳过 9 个已退役关系类型的用例。
- 2 倍缩放的 6 个指定测试全部通过，含 800 × 560 主窗口及模态子窗口操作。独立 CLI 构建 7/7 个目标通过。Git 空白检查通过。
- 已核对[基准提交的 CI](https://github.com/gty5678/planforge/actions/runs/50020284693)，四个作业均通过。本轮本地未运行 Windows 和 Linux，推送后的自动化结果以 [GitHub Actions](https://github.com/gty5678/planforge/actions) 为准。离屏测试无法确认物理高 DPI 屏幕及系统菜单的实际呈现。

## 使用边界

任务编辑期间若磁盘内容与工程基线不一致，提交会被阻止。请先处理外部修改，再重新打开表单。新增资源成功后不会自动绑定或自动保存文件。推导资源池、汇总任务和里程碑不提供任务内新增资源。未开展 P1/P2 页面重组。
