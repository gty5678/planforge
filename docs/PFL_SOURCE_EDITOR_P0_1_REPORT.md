# PFL 源码编辑器 P0.1 收尾报告

2026-12-16。在 main 的 7cdb74e7afe8a40c83520f48e27c4dac2d323203 上修改。开始时工作区干净，未切分支、提交或推送。Windows 11 x64，Qt 6.12.0，MSVC 2022 19.44.35228，Ninja，Release。除本报告外，git diff --stat 为 13 个文件、增加 708 行、删除 136 行。

## 逐项验收

表中 UI 用例均位于 tests/pfl_ui_tests.cpp。工程身份和调度字段在 src/ui/pfl_window_p.h，编辑状态和换行映射在 src/ui/pfl_source_editor.h。使用说明同步更新至 docs/PFL_SOURCE_EDITOR.md 和 docs/NATIVE_GUI_PARITY.md。

|任务 ID|完成状态|改动文件和关键函数|回归测试|实测结果|未完成或风险|
|---|---|---|---|---|---|
|P0.1-01|本地通过|src/ui/pfl_source_editor.cpp eventFilter、load，src/ui/pfl_layout.cpp projectHistory|sourceLocalHistory、sourceConversionAndReload、sourceTransactions|局部撤销至原文后重做不触发工程历史，应用仅增加一次版本|macOS 实机快捷键待测|
|P0.1-02|本地通过|src/ui/pfl_window.cpp guardDraft、bindProject，src/ui/pfl_layout.cpp run，src/ui/task_tree.h 和 .cpp 的拖拽代次|sourceGuardAndPending、sourceInvalidActions、nativeBusinessForms|复用 T1 后原编辑取消，保留新名称。无目标排程可继续|未逐一人工操作全部旧表单|
|P0.1-03|本地通过|src/ui/pfl_source_editor.cpp LineMap::change、candidate|sourceLocalHistory、sourceConversionAndReload、sourceTransactions|混合换行局部撤销、多行编辑块、中文输入事件和逐字节事务恢复通过|特殊分隔符需确认，映射失配阻止应用|
|P0.1-04|本地通过|src/ui/pfl_source_editor.cpp validationPool、validate，include/planforge/text/project_document.h 和 src/text/project_document.cpp validationSnapshot|sourceValidationAndExport、sourceLargeValidation、sourceLifetime、sourceScheduleAndReload|单线程阻塞时反复创建和关闭 12 个修复页，最新输入生效。销毁后线程池可排空|退出等待当前有限输入解析结束，未强杀线程|
|P0.1-05|本地通过|src/ui/pfl_window.cpp setPending、refresh，src/ui/pfl_layout.cpp replan，src/ui/pfl_results.cpp request|sourceGuardAndPending、sourceScheduleAndReload、largeProjectDebounce|放弃、撤销至原文恢复待排，显式取消清除意图，手动合并后启动和发布计数符合预期|无法据此推断任意 CLI 耗时|
|P0.1-06|本地通过|src/ui/pfl_source_editor.cpp canApply、apply，src/ui/pfl_window.cpp applyDraft、guardDraft|sourceInvalidActions、sourceGuardAndPending、sourceTransactions、sourceValidationAndExport|未校验和非法候选未写盘，保存冲突保留内存版本，冲突状态拒绝提交|校验期间用户需稍后重试|
|P0.1-07|本地通过|src/ui/pfl_source_editor.cpp exportDraft、exportTo，src/text/project_document.cpp writeNewFile|sourceValidationAndExport|非法、冲突、修复草稿可导出，拒绝原路径、既有文件和无效目录，原磁盘字节及历史不变|依赖目标文件系统支持硬链接，未覆盖所有网络文件系统和路径别名|
|P0.1-08|本机完成，跨平台待验|tests/pfl_ui_tests.cpp、上述文档及本报告|process_boundary、pfl_ui_tests、text_tests、cli_tests 及完整 CTest|桌面 10/10，纯 CLI 7/7|远端基线 Windows 失败，本次改动未运行远端 CI|

## 设计及边界

- 编辑会话与是否偏离原文分离。换行差异按 Qt 撤销步数记录，新增命令截断旧重做分支。无法验证映射时允许确认后导出显示文本。
- 工程打开代次由窗口集中更新。另存成功也更新身份，失败不更新。目标相关命令在应用后取消，通用管理窗口执行期间禁止嵌套切换工程，旧表单继续使用原有事务验证。
- 所有编辑器共用一个受限线程池，使用 tryStart，忙时仅保留编辑器最新定时请求，不在池内堆积候选。每个编辑器独有的 future watcher 接收结果，检查路径、打开代次、版本、编辑代次和修复标志。最终事务使用通过预校验的字节并再次校验。
- 导出与正式另存共用底层新文件发布函数，不调用工程另存事务。未修改 CMake 链接关系、PFL 语法或 CLI 协议。

## 构建和测试

- 本轮修改前执行 ctest --preset msvc-release --output-on-failure 和 ctest --test-dir build/p0-cli --output-on-failure，分别通过 10/10 和 7/7。
- cmake --preset msvc-release 成功，cmake --build --preset msvc-release 在链接 planforge.exe 时报告 LNK1104。保留原程序，改用 cmake --preset msvc-release -B build/p01-native 和 cmake --build build/p01-native。沙箱内新配置曾报 MSVC C1902，沙箱外配置成功。
- 将 Qt bin 加入 PATH，QT_QPA_FONTDIR 指向 Windows Fonts。最终 ctest --test-dir build/p01-native --output-on-failure 通过 10/10，19.14 秒。复用 PLANFORGE_BUILD_GUI=OFF，cmake --build build/p0-cli 和 ctest --test-dir build/p0-cli --output-on-failure 成功，7/7，1.91 秒。
- [GitHub Actions 第 27 次构建](https://github.com/gty5678/planforge/actions/runs/49798352572) 对应基线提交。headless、Ubuntu、macOS 成功。[Windows 作业](https://github.com/gty5678/planforge/actions/runs/49798352572/job/153423665512) 中 sourceScheduleAndReload 运行 300005 毫秒后异常退出，代码 0xc0000409。日志不足以确定根因。测试改用稳定按钮名并提前处理意外弹窗，本机独立重复 5 次均成功，未声称远端已修复。
- 本机没有 Linux 或 macOS 工具链。待在相应系统以 linux 或 macos 代入 PRESET，执行 cmake --preset PRESET、cmake --build --preset PRESET、ctest --preset PRESET --output-on-failure。Qt 离屏自动化覆盖输入事件、快捷键、诊断和冲突。真实候选窗口、系统级按键、多 DPI 和退出时的人工交互待复核。

## 性能

开启 PF_SOURCE_TIMING=1，在 Qt offscreen 下运行 pfl_ui_tests.exe sourceLargeValidation。样本为有效工程头和多行 1 KiB 注释。载入从已打开文档同步到编辑器，输入为末尾 30 次插入。关闭测试再次提交校验后立即销毁编辑器，单独计量其后等待后台结束的耗时。单位为毫秒，0 表示不足 1 毫秒。单次采样不包含首次磁盘读取、300 毫秒防抖、排队和求解，不能代表复杂业务模型。

|原始字节|首次载入|30 次输入|候选构造|后台校验|UI 回调|关闭编辑器|等待排空|
|---:|---:|---:|---:|---:|---:|---:|---:|
|1048628|5|17|1|3|0|1|2|
|16776244|86|132|27|56|0|5|52|
