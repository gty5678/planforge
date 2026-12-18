# PFL P2.1 架构收尾与验收

2026-12-17，分支 `main`。起点 [461b988](https://github.com/gty5678/planforge/commit/461b988dd93aa8bc41fe540c71d07ac56088e30c)，代码与测试提交 [fb7ac09](https://github.com/gty5678/planforge/commit/fb7ac0916fb2fa4abc5722938e4a7c4fa59af859)，最终代码提交 [0d86157](https://github.com/gty5678/planforge/commit/0d86157f3bdb5bba03d024333faec262528ad2d9)。开始时工作区干净。验收记录独立提交，使用 `git log -1 -- docs/PFL_SOURCE_EDITOR_P2_1_REPORT.md` 可查询报告版本。

## 任务与实现

|编号|状态|交付与证据|
|---|---|---|
|01|已完成|language_schema.cpp、common.h、completion.cpp、reference_index.cpp 共用字段提示、适用条件、位置与目标定义。schemaConditions 覆盖全部分区、字段表、枚举及条件，schemaFixtures 校验仓库示例，deliveryContract 用真实 CLI 穷举 12 种到货组合。|
|02|已完成|pfl_cli_process 统一路径、私有输入、启动及运行时限、输出限制、取消和退出处理。SolverProcess 保留 solve/present 特有的进度与结果校验。pfl_comparison.cpp 在后台运行和验证 compare。compareFailures、processFailures、externalWorkflow 及进程边界通过。|
|03|已完成|document_refactor.cpp 映射活动端点、工序关系 ID 和步骤关系 ID。catalogRename 验证合法规则改号与来源错配，sameAfterRename 在测试侧逆映射类型化模型并对照原始模型、规范编码和撤销字节。|
|04|已完成|line_diff.cpp 合并相同局部替换，document_merge.cpp 保存文档事务边界。chooseConflicts、mergeBoundaries、mergeAndRename、externalWorkflow 检查局部重叠、取消、过期、字节保留和新基线。|
|05|已完成|pfl_compare_dialog.cpp 展示两侧状态、来源、摘要、五列指标、限制和三类变化。变化列表使用 Qt 模型，原始 JSON 分页。工期、同方案及受限比较在 GUI 分别显示 -1 小时、0、不可比较。|
|06|已完成|拆分帮助、引用、合并、比较和历史浏览。沿用 ProjectDocument、原生 PFL 和绑定到同包 CLI 的进程协议。CMake 将文本模块和界面模块分别纳入原目标。|
|07|已完成（自动验收）|本机完整构建、部署、故障测试、VS Code 和性能实测见下。|

### 协议与安全边界

- 保留 schema_version=1 和 pfl_version=1。初轮通用断言把 crew_required 条件默认值当成布尔字面量，导致两套配置的 text_tests 各失败一项。增加 defaultKind 和 defaultTrueForTypes 后逐种验证实际解析值。quantity 模式的单位在 Reader 可缺省，但后续 forecastMinutes 拒绝空单位，因此按完整校验声明为条件必填。pending、received 都允许额外的有效来源事件。未更改转换器规则。
- 比较使用与主窗口相同的进程配置，启动上限 15 秒，运行时限对一次 compare 整体生效。标准输出默认上限 128 MiB，标准错误上限 1 MiB。进程退出后在后台检查版本、字段类型、输入副本及外部字节，显示前核对工程路径、revision 和有效内容。界面仅转换单位，直接使用 CLI 差值和限制。
- 通过测试 CLI 注入程序缺失、无效解释器（Unix）、运行超时、崩溃、错误退出码、非法 JSON、错误版本或状态、错误字段类型、过大输出及快照改变。用临时文件同步测试外部替换与关闭弹窗，并核对临时目录已清理。启动超时保护与运行超时共用停止路径，未独立制造操作系统启动挂起。
- 对 coverage.pfl、native.pfl、construction.pfl 的可改号实体及带前导零的工序规则夹具，检查层级、实例、派生来源、资源与例外、需求、路径与路线、库存及账本、实绩与占用、空间和工程内基准。检查 UTF-16 位置、中文、转义、注释、BOM、混合行尾及同前缀编号。历史文件不改写。ID 仍可能影响引擎等价候选排序。
- 合并保留 QLockFile、QSaveFile 和写入前二次检查。选取本地内容且字节未变时只接受外部基线，不产生空事务。标题改变、预算超限或无法无损取出草稿时保守处理。非协作程序仍可能在最后一次检查和原子提交之间写入。

## 持续集成

[首次运行 49957743371](https://github.com/gty5678/planforge/actions/runs/49957743371) 对应 fb7ac09。Linux 无界面、Ubuntu 桌面和 Windows 均通过。macOS 的 foldedEditing 在撤销后折叠失败，记录了两次第 106 行断言失败。本地移除固定等待 260 ms 后出现三次同一断言失败。大纲延迟刷新期间点击折叠会被忽略。0d86157 在点击时刷新大纲，用文本块和分区名称重新定位选中项，已删除或更名的目标不折叠。回归测试去掉固定等待，覆盖连续编辑后立即折叠。

[修复后运行 49959359905](https://github.com/gty5678/planforge/actions/runs/49959359905) 对应 0d86157。四项任务全部通过，包括 Linux 无界面构建及三个桌面平台。工作流采用 Qt 6.12.0，桌面矩阵为 macos-15 clang_64、ubuntu-24.04 linux_gcc_64、windows-2022 win64_msvc2022_64。每项依次运行桌面测试、独立 CLI 构建和测试、安装及部署校验，Linux 部署使用 Xvfb，macOS 额外校验增量构建后同包 CLI 的字节一致性。

## 本机执行与结果

macOS 27.2.1 arm64，Apple M6，Apple clang 21.0.0，Qt 6.12.0，Ninja Release。GUI 自动回归用 offscreen，部署检查清除开发环境和平台插件覆盖。两套最终 CTest 均全部通过，GUI 10/10（24.02 秒），纯 CLI 7/7（0.62 秒）。包含 scheduler_parity、chart、process_boundary、源码编辑、文件保存、历史及 CLI 回归。

```sh
cmake --preset macos
cmake --build --preset macos -j6
QT_QPA_PLATFORM=offscreen ctest --preset macos -j4 --output-on-failure
QT_QPA_PLATFORM=cocoa build/macos/pfl_ui_tests offlineHelp externalWorkflow compareFailures processFailures
cmake --preset macos -B build/p21-cli -DPLANFORGE_BUILD_GUI=OFF
cmake --build build/p21-cli -j4
ctest --test-dir build/p21-cli -j4 --output-on-failure
cmake --install build/macos --prefix "$PWD/build/p21-fixed"
cmake "-DPLANFORGE_INSTALL_PREFIX=$PWD/build/p21-fixed" -DPLANFORGE_CHECK_FAILURES=ON -P cmake/verify_deployment.cmake
build/macos/planforge-cli schema --json > build/p21-schema.json
cmp build/p21-schema.json <(build/p21-cli/planforge-cli schema --json)
cmp build/p21-schema.json <(build/macos/planforge.app/Contents/MacOS/planforge-cli schema --json)
cmp build/p21-schema.json <(build/p21-fixed/planforge.app/Contents/MacOS/planforge-cli schema --json)
git diff --check
git diff --cached --check
```

macOS 原生 Cocoa 平台的离线帮助、外部协作、比较故障和进程故障四项自动测试全部通过。日志中出现 Consolas 缺失及输入法端口警告。

四份 Schema 逐字节相同，SHA-256 为 `1bff5de0912cb21008f5f8b885acd3979d7f6f0ecd0877e6abb3507c88dcf18b`。部署检查通过 --version、--help、--check-engine（读取离线帮助与示例并实际启动同包程序）、schema。独立安装副本移除、替换为不兼容 CLI、恢复后分别得到退出码 7、7、0。

使用部署后的 CLI，在临时目录复制 examples/03-crew-leveling.pfl 为“现状 A.pfl”，另建“方案 B.pfl”仅将 capacity=1 改为 capacity=2。两者 validate --json 均为 0/valid，solve --json 均为 0/feasible，完工分别为 2026-12-08T11:00、2026-12-07T16:00。compare A B --json 返回 0/compared、-68400000 ms，自比为 0 ms。对 blocked.pfl 的差值为 null，限制为范围、起点及缺少完整完工时间。对 invalid.pfl 返回 4/error。运行前后两个 SHA-256 均不变。

- A `10d4bd1cd7ad1c17b7960448b3de6ca045621f00cd315b99cbcc4171092c7ab2`
- B `e0a134fd437432b999e73a4f8ac226ce70344fda1c039997c8571bcdf0f653c2`

VS Code 使用本机 TextMate、Oniguruma 测试通过。以隔离扩展目录安装并列出 planforge-local.planforge-pfl@0.1.0，无发布操作。

```sh
app="/Applications/Visual Studio Code.app/Contents"
VSC_MODULES="$app/Resources/app/node_modules.asar" ELECTRON_RUN_AS_NODE=1 "$app/MacOS/Code" tools/vscode-pfl/test.cjs
(cd build && python3 ../tools/vscode-pfl/package_vsix.py)
profile=$(mktemp -d)
"$app/Resources/app/bin/code" --extensions-dir "$profile/ext" --user-data-dir "$profile/profile" --install-extension "$PWD/build/planforge-pfl-0.1.0.vsix"
"$app/Resources/app/bin/code" --extensions-dir "$profile/ext" --user-data-dir "$profile/profile" --list-extensions --show-versions
```

## 性能对照

在同一台机器、同一 Qt 和 Release 配置下，从两次提交用 git archive 提取独立源码快照，在构建目录内注入相同 QtTest 测量。每种规模交替启动两个版本，各运行三次取中位数。使用独立进程的 /usr/bin/time -l 最大常驻集作为整次测试的内存指标，包含 Qt 进程启动、源码页和结果对话框，不能据此推断单个组件的独占内存。数据均为本次测量，P2 原报告未给出这些面板的基准。

|版本|任务数|引用索引 ms|引用面板 ms|行差异及合并 ms|比较至弹窗 ms|最大常驻集 MiB|
|---|---:|---:|---:|---:|---:|---:|
|461b988|1000|0.491|12.712|0.365|223|107.11|
|fb7ac09|1000|0.495|2.811|0.352|154|82.86|
|461b988|5000|2.573|59.785|2.001|2632|246.61|
|fb7ac09|5000|2.601|8.457|2.068|2164|162.67|

生成器见 tests/pfl_ui_tests.cpp 的 collaborationPerformance。工程起点 2026-12-01T08:00，1000 或 5000 个独立等待活动，输入分别为 43953、223953 字节。索引同时收集正反向关系。面板计时从单击开始，到弹窗首个事件循环时关闭为止。合并时本地修改首条任务的优先级，外部在末尾追加注释。比较时全部工期从 30min 改成 60min。

要复测上表的界面口径，可将该测试中调用 compareSnapshots 的末段替换为下列代码，并把同一测试放入两个版本的临时测试源码。5 ms 轮询会带来采样误差，包含子进程计算和结果装载，未计量用户滚动或屏幕呈现时间。

```cpp
QTimer sample;
qint64 ready=-1;
connect(&sample,&QTimer::timeout,&page,[&]{
    auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if(!dialog || dialog->windowTitle().startsWith("正在比较"))return;
    if(dialog->findChild<QTableWidget *>())ready=clock.elapsed();
    dialog->reject();
});
sample.start(5);
clock.restart();
pf::ui::compareProject(&page,doc,b);
sample.stop();
QVERIFY(ready>=0);
qInfo()<<"PFL_BENCH"<<count<<indexUs<<panelUs<<mergeUs<<ready;
```

仓库内测试默认关闭测量。直接运行下列命令可复测后台比较至结果模型就绪，不计构建弹窗。在最终构建单次测量中，1000 任务为 141 ms、1796426 字节 JSON、2000 项变化。5000 任务为 2086 ms、8984428 字节 JSON、10000 项变化。

```sh
for n in 1000 5000; do
  QT_QPA_PLATFORM=offscreen PFL_P21_MEASURE=$n /usr/bin/time -l build/macos/pfl_ui_tests collaborationPerformance
done
```

批量填充编号选择器及限制初始测宽后，5000 任务引用面板用时低于 P1 的 50 ms 输入响应参考值，两项测量场景不同。相同规模下索引、合并的中位数分别增加 0.028 ms、0.067 ms，三次采样不足以判定存在稳定退化。大方案比较仍需秒级时间，在后台执行，保留取消入口。以上样本不能外推到 16 MiB 的复杂资源网络。

## 验证范围

**已完成**　01 至 07 的实现与自动化验收均已完成。

**部分完成**　平台交互验证覆盖 macOS 原生自动化和 CI 场景，未安排各平台人工走查。

**未完成**　本阶段无已知待修复的验收失败。范围外未实现 LSP、PFL v2、字段级自动合并、云端 AI、数据库或新排程算法。

**未验证**　未覆盖全部操作系统故障、所有引擎枚举组合、真实输入法及各平台人工交互。以已有编译目标和自动化验收结果为准。
