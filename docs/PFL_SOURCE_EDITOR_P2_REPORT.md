# Planforge PFL P2 本地验收记录

2026-12-17，macOS arm64，Qt 6.12.0，Release，GUI 自动化使用 offscreen。开始时工作区干净。目标分支 codex/pfl-native-document 位于 f264a3d，落后 main 56 个提交且无独有提交。已在本地快进至 a0eb546（P1.1），验收时改动尚未提交、推送或发布。已核对 P0、P0.1、P1 报告及现行源码。PFL v1、独立求解进程及存储边界保持不变。

## 任务与验证

|任务|状态与主要文件|本机证据与边界|
|---|---|---|
|P2-01|已实现。line_diff.cpp、project_document.cpp、pfl_window.cpp、pfl_layout.cpp|chooseConflicts、mergeAndRename、externalWorkflow 覆盖逐处选择、取消、同一行不同字段、删除冲突、过期磁盘、失败回滚、撤销、有效工程加草稿和原子替换。标题变动或超出行差异预算时手工处理。未模拟任意非协作程序在最后一次检查之后写盘。|
|P2-02|已实现。pfl.h、parser.cpp、completion.cpp、pfl_source_editor.cpp|typedIndex、schemaFixtures、mergeAndRename 检查分区类型、工种列表位置、同号不同类型、注释和损坏记录。显式字段矩阵见 PFL_SOURCE_EDITOR.md。派生边定位到唯一规则，归档只作历史说明。|
|P2-03|已实现。project_document.cpp、pfl_source_editor.cpp|mergeAndRename 检查共享空间、错误前缀、过期版本、撤销重做和原字节。schemaFixtures 对 coverage.pf、native.pfl 中全部编号逐个重命名、校验、核对引用数和撤销。工种仍按名称管理。未穷举每种关系组合和求解排序。|
|P2-04|已实现。CMakeLists.txt、pfl_source_editor.cpp|offlineHelp 检查嵌入规范及 7 份有效示例。只读复制，粘贴后经草稿校验。未人工逐项检查不同屏幕和全部诊断跳转。|
|P2-05|已实现。pfl_history.cpp、pfl_layout.cpp|当前有效工程与另一文件只读比较。externalWorkflow 核对 GUI 比较表与 CLI 完工值。collaboration 检查同方案和工期变化。另测资源、部分方案、非法输入和中文空格路径。比较进程的超时、崩溃、取消、过期分支未逐一注入故障。|
|P2-06|已实现。completion.cpp、parser.cpp、src/cli/main.cpp|schema_version 与 pfl_version 均为 1，共 31 分区、215 个字段项（含各分区位置参数）。schemaFixtures 检查全部分区、参数顺序、仓库示例字段与出现的枚举值及非法样例。导出为静态提示，规则边界见下文。|
|P2-07|已实现。tools/vscode-pfl|真实 VS Code 的 TextMate 与 Oniguruma 运行 test.cjs 通过。Python 标准库打包，在临时隔离配置中安装并列出 planforge-local.planforge-pfl@0.1.0。仅自动关联 .pfl，.pf 手动关联。无运行时命令、联网或发布。|
|P2-08|已评估。adr/PFL_LSP.md|记录 CLI 与 LSP 权衡、UTF-16、版本、取消、部署和复评条件。延后服务器。|

## 执行记录

以下命令在仓库根目录执行。macOS 无单独的纯 CLI preset，使用相同 preset 覆盖构建目录和 GUI 开关。现行 CMake 未提供独立兼容构建开关，完整 GUI 构建包含 planforge_legacy_charts，CTest 包含 scheduler_parity_tests、chart_tests 和 process_boundary。

```sh
cmake --preset macos
cmake --build --preset macos -j6
QT_QPA_PLATFORM=offscreen ctest --preset macos -j4 --output-on-failure
cmake --preset macos -B build/p2-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/p2-cli -j4
ctest --test-dir build/p2-cli -j4 --output-on-failure
build/macos/planforge-cli schema --json > build/pfl-schema-v1.json
cmp build/pfl-schema-v1.json <(build/p2-cli/planforge-cli schema --json)
cmp build/pfl-schema-v1.json <(build/macos/planforge.app/Contents/MacOS/planforge-cli schema --json)
app="/Applications/Visual Studio Code.app/Contents"
VSC_MODULES="$app/Resources/app/node_modules.asar" ELECTRON_RUN_AS_NODE=1 "$app/MacOS/Code" tools/vscode-pfl/test.cjs
(cd build && python3 ../tools/vscode-pfl/package_vsix.py)
profile=$(mktemp -d)
"$app/Resources/app/bin/code" --extensions-dir "$profile/ext" --user-data-dir "$profile/profile" --install-extension "$PWD/build/planforge-pfl-0.1.0.vsix"
git diff --check
```

最终 GUI 配置 10/10 通过（23.46 秒），纯 CLI 7/7 通过（1.31 秒）。三份 schema 逐字节一致，SHA-256 为 37417faa1d7b9e7960ccd7556c55fb96ef875e8c02a05a627ce5651879988cec。TextMate 样例含两种后缀、中文、引号转义、字符串内井号、注释和关系箭头。

端到端 externalWorkflow 使用最小示例副本，增加设备，应用本地工期变更，保留未应用注释草稿，外部原子替换设备容量。由窗口文件监视触发比较与合并，再保存、排程，独立 CLI validate、solve、compare 与 GUI 完工值一致，工期增量 3600000 ms。另复制 03-crew-leveling.pfl，在中文空格路径将容量 1 改为 2，validate 返回 valid，solve 返回 feasible，compare 返回 compared、完工差 -68400000 ms。对 blocked.pf 的完工差为 null，对 invalid.pf 返回错误码 4。两份副本运行前后 SHA-256 不变。

## 例外和剩余验证

- 静态字段取自 sectionArguments、fieldHints 及条件元数据。枚举由补全候选或共享 token 列表提供，部分转换器仍使用独立的 C++ 枚举函数。示例之外的枚举组合、条件默认值、名称唯一性、空间互斥、图约束、账本顺序、日期及求解可行性没有穷举校验。实际转换和 validate 为准。模板整数接受前导零与通用 ID 描述的差别已在 LANGUAGE_SPEC.md 记载。
- 未执行 Windows、Linux、远端 CI、跨平台安装包检查及大文件新增面板性能测量。没有使用在线 AI 服务。
