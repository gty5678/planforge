# PFL 源码编辑器 P0 执行报告

在 main 的 f570938 上直接修改。任务书列出的分支和基线与实际工作区不同。仓库当前使用 Qt 6.12.0、MSVC 2022 和 Ninja，未发现单独的兼容构建预设。

|任务|实现与验证|
|---|---|
|P0-01|新增 PFL 源码页，保留工程记录、任务和图表。QtTest 覆盖页签切换和输入。|
|P0-02|replaceText 和 validateText 复用文档事务。测试覆盖空操作、过期请求、断点、非法字节及精确撤销重做。|
|P0-03|草稿守卫集中处理应用、放弃、取消。测试覆盖取消排程及保留草稿。|
|P0-04|后台校验、代次过滤、全局诊断和 UTF-16 定位。Windows Release 下 1 MiB 注释文本末尾连续输入 30 次约 8 至 9 毫秒，仅计编辑操作。|
|P0-05|统一刷新同步任务、资源、关系、日历、拆分等操作。测试对比源码与有效工程。|
|P0-06|应用后复用现有快照、进程及过期结果检查。测试在模拟 CLI 阻塞时应用新版本并重新排程。|
|P0-07|保存、工程历史与本地输入分开。测试覆盖保存冲突、原子替换与保留本地草稿。|
|P0-08|BOM、混合换行、无末尾换行、中文、非 BMP 字符按字节比较。|
|P0-09|独立模态修复。测试覆盖外部冲突、应用不落盘、保存重开及独立 CLI validate 和 solve。|

## 文件

- 构建和页面涉及 CMakeLists.txt、src/ui 下的 pfl_source_editor.h、pfl_source_editor.cpp、pfl_window_p.h、pfl_window.cpp、pfl_layout.cpp。
- 文档与定位涉及 include/planforge/text 下的 pfl.h、project_document.h，以及 src/text 下的 parser.cpp、project_document.cpp。
- 测试涉及 tests/text_tests.cpp、tests/pfl_ui_tests.cpp。
- 文档涉及 README.md、docs/NATIVE_GUI_PARITY.md、docs/PFL_SOURCE_EDITOR.md 和本报告。

## Windows 验证

- 基线在沙箱内有两项失败，包含硬链接另存失败。在沙箱外复跑通过 10/10。
- cmake --preset msvc-release 和 cmake --build --preset msvc-release 成功。增量构建使用工作区现有 build/build.ps1。
- ctest --preset msvc-release --output-on-failure 通过 10/10，包含 process_boundary、pfl_ui_tests、text_tests、cli_tests。
- 复用 PLANFORGE_BUILD_GUI=OFF 的构建目录。cmake --build build/p0-cli 成功。将 Qt bin 加入 PATH 后，ctest --test-dir build/p0-cli --output-on-failure 通过 7/7。
- GUI 仍通过 planforge_document 和独立 CLI 工作，无新增 SQLite 或 GUI 引擎链接。

## 尚需验证

未在 macOS 和 Linux 构建。QtTest 覆盖自动化交互，真实中文输入法候选窗和不同 DPI 下的操作仍建议人工复核。性能数据不包含解析、求解和首次载入，建议继续测量接近 16 MiB 的工程。外部程序不遵守文件锁时仍有竞争窗口。
