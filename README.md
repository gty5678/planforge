<div align="center">
  <h1>Planforge · 工程计划横道图</h1>
  <p>基于 C++20、Qt 6.12.0 和 SQLite 的单机施工进度计划软件。</p>
  <p>
    <a href="https://isocpp.org/"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
    <a href="https://www.qt.io/"><img src="https://img.shields.io/badge/Qt-6.12.0-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.12.0"></a>
    <a href="https://www.sqlite.org/"><img src="https://img.shields.io/badge/SQLite-3-003B57?logo=sqlite&amp;logoColor=white" alt="SQLite"></a>
    <a href="https://cmake.org/"><img src="https://img.shields.io/badge/CMake-Ninja-064F8C?logo=cmake&amp;logoColor=white" alt="CMake + Ninja"></a>
    <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0-blue" alt="GPL v3"></a>
  </p>
</div>

Planforge 用于编制和更新本地施工计划。桌面版可维护任务、里程碑、施工日历和现场资源，查看横道图、单代号与双代号时标网络图，并导出 PNG。命令行可直接校验、求解和比较 PFL 文本方案。项目由 Python / PySide6 版工程计划横道图（MM）迁移而来，面向 Windows、macOS 和 Linux。

## 快速上手

### 桌面版

按[对应平台的说明](#开发构建与打包)构建并启动。从启动页选择“新建工程”或“打开工程”。也可以用仓库自带的施工样例体验完整流程。

1. 在启动页或“文件 → 导入 PFL…”选择 [examples/construction.pf](examples/construction.pf)。导入也接受 `.pfl` 和 `.txt`。
2. 确认任务、事件和资源数量，填写一个尚未使用的 `.planforge` 文件名。
3. 新工程打开后，点击“重新排期”。在任务表查看计算日期和待排原因，在横道图或两个时标网络图中查看进度。

导入的历史偏好用于首次重排。确认后，模板和流水等生成关系会转换为手工 FS 关系。导入失败或取消时，当前工程保持打开。

主界面“项目工具”栏和“文件”菜单都提供“导出 .PFL…”，可将当前工程的排程输入、现场记录和历史偏好写入 `.pfl`。完整备份请使用“工程另存为…”。快照不包含模板库、路径拓扑和历史版本。涉及路径启停等无法在独立新库中恢复的设置，导入时会给出错误。

### PFL 与命令行

仓库提供[从单任务到住宅装修的 PFL 示例](examples/README.md)，每个示例都有对应的求解观察点。

从项目根目录运行。以下使用 macOS Release 构建。Linux 将程序路径换为 `./build/linux/planforge-cli`，Windows 换为 `.\build\msvc-release\planforge-cli.exe`。

```sh
./build/macos/planforge-cli validate examples/construction.pf --json
./build/macos/planforge-cli solve examples/construction.pf --output build/result.json
./build/macos/planforge-cli explain examples/construction.pf --task T103 --json
```

用 `compare` 比较两份 PFL 方案，用 `format` 生成规范文本。启用 SQLite 存储时还可用 `export-db` 导出求解快照、用 `import-db --dry-run` 预检或用 `import-db` 创建新工程。退出码 `10` 表示部分任务待排，JSON 仍包含已排任务和阻塞原因。命令参数和完整工作流见 [CLI 使用步骤](docs/AI_WORKFLOW.md)、[PFL v1 规范](docs/LANGUAGE_SPEC.md) 和 [JSON 契约](docs/RESULT_SCHEMA.md)。

## 工程文件

每个项目使用一个 SQLite `.planforge` 文件，保存任务、关系、资源、日历、项目模板和排程历史。可通过“工程另存为…”生成副本，再交给其他电脑上的 Planforge 打开。

“文件”菜单提供新建（Ctrl/Cmd+N）、打开（Ctrl/Cmd+O）、保存（自动保存）和另存为（Ctrl/Cmd+Shift+S）。修改实时保存到当前工程；另存为后切换到副本。新建工程需使用未占用的文件名。排程期间暂时禁止切换和另存为。

可通过 `planforge "/path/to/项目.planforge"` 打开工程。旧版 `schedule.db` 可在打开对话框选择，再另存为 `.planforge`；`--database` 和 `--data-dir` 继续支持开发与迁移。

## 项目范围与排程模型

围绕一个本地施工计划，提供任务树、工作日历、任务关系、事件/里程碑、班组与空间资源平衡、关键路径、横道图和时标网络图。当前不包括成本、基线和多项目管理。

默认按固定工期排程。也可以在“现场”菜单录入独立实绩、单班组工程量与生产率、阶段性资源占用、空间条件及共享材料库存。基准日将已记录的现场实绩与后续预测衔接起来，历史计划可作为稳定性偏好。详见[现场排程、迁移与局限](docs/SITE_SCHEDULING.md)。

- **任务实例**：持续执行，有开始和完成时间，可占用班组、设备和作业面容量。工期按分钟保存，1 工日 = 8 小时；区分工作日历与自然连续时间。
- **事件实例**：零工期，用于图纸批准、材料到场、验收通过和作业面移交等事实。支持前序推导、预计发生、已实际发生和待发生；待发生事件阻断后续任务。
- **汇总任务**：日期由后代任务汇总，不作为普通末级活动参与排程。
- **工序与衔接**：一道工序可直接生成一条现场任务。工序衔接规则定义上下道工序和交接间隔，排程时按同一上级任务及共同作业面生成现场关系。多步骤作业模板仍可生成任务和事件。
- **资源与空间**：班组按所需工种能力自动分配；设备、作业面和路径按容量参与平衡。资源竞争形成的先后顺序属于计算结果，不写成固定工艺关系。
- **输入与结果**：任务定义与排程输出分离，计算日期、班组、时差和原因按排程历史版本保存。

末级任务和事件之间只使用 **完成后开始（FS）** 关系。后续项最早可在前置项完成并经过设定间隔后开始，间隔可用工作日或自然日。

打开含 SS、FF 或 SF 的旧工程时，这些关系会转为 FS，保留前后任务、间隔和业务类别。之前的排程结果保留在历史中。自动排程模式会按新关系计算日期，手动模式需点击“重新排期”。

现场事件可先设置为“待发生”以阻断后续施工，确认后改为“已实际发生”并填写时间，再重新排程。

### 排程策略与结果解释

引擎提供 `earliest`、`stable` 和 `continuity` 三种策略，分别优先考虑完工时间、与历史计划的偏差和班组转场次数。引擎在预算内生成候选，独立检查日历、容量、库存及其他硬约束，再从通过校验的候选中选取结果。搜索采用有限启发式。详见[引擎与目标](docs/ENGINE.md)。

CLI 的 `solve` 和 `explain` 可查看限制、待排根因与控制链。预测开工的控制链根据实际绑定的约束回溯，可能经过材料、资源或释放事件。JSON 中的 `control_chain.float_calculated` 为 `false`，因此控制链不提供 CPM 总时差或自由时差。详见 [JSON 契约](docs/RESULT_SCHEMA.md)。

## 迁移状态

MM 的日历、任务结构、资源平衡、预计排班和主要图表已有对应实现。旧库迁移、原版对照及各平台验收仍有未完成项。详细状态见 [迁移计划](docs/MIGRATION.md)、[功能复核](docs/PARITY_AUDIT.md)、[分模块对比](docs/MODULE_PARITY.md) 和 [逐行对照记录](docs/LINE_REVIEW.md)。

## 开发、构建与打包

构建需要 C++20、CMake 3.24+、Ninja 和 Qt **6.12.0**。桌面版使用 Qt Core、Widgets、Sql、Concurrent 及 QSQLITE 插件，启用测试时还需 Qt Test。PNG 分条导出优先使用系统 zlib，找不到时使用同版本 Qt 的 ZlibPrivate。每个 preset 使用独立的 `build/<配置名>` 目录，配置、构建和测试使用同名 preset。

| 平台 | 工具链 | Debug | Release |
| --- | --- | --- | --- |
| Windows x64 | MSVC 2022 | `msvc-debug` | `msvc-release` |
| macOS | AppleClang | `macos-debug` | `macos` |
| Linux | GCC | — | `linux` |

关闭 `PLANFORGE_BUILD_GUI` 可构建无界面的 CLI。再将 `PLANFORGE_BUILD_STORAGE` 设为 `OFF`，即可只依赖 Qt Core 运行文本命令。需要 `export-db` 和 `import-db` 时将存储设为 `ON`，并提供 Qt Sql 和 QSQLITE 插件。构建、测试与基准命令见[无界面构建说明](docs/ENGINE.md#构建与复现)。

### Windows 本地开发与 VS Code 调试

安装 VS Code 的 Microsoft C/C++ 扩展，以及 Visual Studio 2022 或 Build Tools 中的 MSVC x64 工具链、Windows SDK 和 C++ CMake 工具（含 Ninja）。用 VS Code 直接打开项目根目录即可。Windows 任务通过 `.vscode/msvc.cmd` 加载 x64 编译环境，无需从开发者命令提示符启动。需要在 VS Code 中切换预设时，可另装 CMake Tools 扩展。

Qt 默认查找 `C:/Qt/6.12.0/msvc2022_64`。若安装在其他位置，在启动 VS Code 前用 `set "Qt6_ROOT=你的Qt套件绝对路径"` 指定套件目录。已有构建缓存若指向旧套件，可在 CMake Tools 清除对应配置的缓存并重新配置。

在“运行和调试”中选择 **Planforge: Windows Release**（`msvc-release`）或 **Planforge: Windows Debug**，按 F5 调试，按 Ctrl+F5 直接运行。启动任务会自动配置并构建对应版本。两项都使用项目目录的 `data/schedule.db`，任务列表也提供对应的 configure、build 和 test 入口。Release 保留编译优化并生成 `build/msvc-release/planforge.pdb`，可在 `src/main.cpp` 的 `QApplication app(argc, argv);` 处验证断点。若优化导致跳行或局部变量不可见，可切换到 Debug。

在 x64 Native Tools 命令提示符中也可直接配置、构建、测试和启动。

```bat
cmake --preset msvc-debug
cmake --build --preset msvc-debug
ctest --preset msvc-debug
build\msvc-debug\planforge.exe --data-dir ".\data"
```

Qt 套件也可在命令行首次配置时通过 `-DCMAKE_PREFIX_PATH="你的Qt套件绝对路径"` 指定。

Windows 构建后会自动调用对应 Qt 套件的 windeployqt，将匹配 Debug/Release 的 DLL、Windows 平台与 SQLite 插件部署到程序旁；无需手动向 PATH 添加 Qt。测试构建另包含 offscreen 插件。需要禁用构建目录部署时可配置 `-DPLANFORGE_DEPLOY_BUILD_RUNTIME=OFF`。

### macOS 本地开发与 VS Code 调试

`macos-debug` 和 `macos` 默认查找 `~/Qt/6.12.0/macos`。需要 Apple Command Line Tools，CMake 和 Ninja 可通过 Homebrew 安装。Qt 位于其他目录时，先运行 `cmake --preset macos-debug -DCMAKE_PREFIX_PATH="你的Qt/6.12.0/macos"`；该值会保存在本地 CMake 缓存中。

```sh
cmake --preset macos-debug
cmake --build --preset macos-debug
ctest --preset macos-debug
open build/macos-debug/planforge.app --args --data-dir "$PWD/data"
```

用 VS Code 打开项目根目录，安装工作区推荐的 CMake Tools、C/C++ 和 CodeLLDB 扩展。在“运行和调试”选择 **Planforge: macOS Debug**，按 F5。启动前会自动配置并构建 Debug 版本，可在 `src/main.cpp` 等 C++ 源文件设置断点；Shift+F5 停止调试。此配置使用项目根目录下的 `data/schedule.db`，首次运行自动创建。通过“任务: 运行任务”选择 **Planforge: test macOS Debug** 可运行测试。命令行启动与 VS Code 调试使用同一数据目录。

若 CodeLLDB 提示找不到 `debugserver`，工作区已通过 `lldb.server` 指向 Apple Command Line Tools 内的 `/Library/Developer/CommandLineTools/Library/PrivateFrameworks/LLDB.framework/Resources/debugserver`。切换到完整 Xcode 工具链后，应将此设置改为对应 Xcode 的 debugserver 路径。

VS Code 同时提供 **Planforge: macOS Release** 启动配置，选择后按 F5 会构建并启动优化后的 Release 版本（`build/macos`）。Debug 使用 `build/macos-debug`，适合源码断点和变量检查；Release 编译优化可能影响单步调试和变量显示。两者共用 `data/schedule.db`。任务列表还提供各自的 configure、build、test 入口；CMake Tools 可切换 `macos-debug` / `macos` preset，代码补全随当前配置更新。

### Linux 构建

Linux 使用 `linux` Release preset。从项目根目录运行以下命令。Qt 未自动找到时给 configure 命令加上 `-DCMAKE_PREFIX_PATH="你的Qt套件绝对路径"`。系统依赖见 [CI 的 Linux 依赖安装步骤](.github/workflows/build.yml)。

```sh
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
./build/linux/planforge --data-dir "$PWD/data"
```

### 开发数据与 Python 旧库

命令行和 VS Code 可使用项目根目录的 `data/schedule.db`。手动指定时，`--data-dir "数据目录"` 直接使用该目录，首次启动可创建目录和数据库；相对路径以启动工作目录为准。`--database "数据库路径"` 直接打开指定文件，两个参数只能选一个。状态栏显示所用数据库的绝对路径。

从 Python 版本迁移时，将旧版 `data` 复制到项目根目录，使库文件位于 `data/schedule.db`，再使用 `--data-dir` 启动。也可无参数启动，在工程选择中直接打开复制的库。旧 `construction.db` 可按文件路径手动打开。开发与迁移验证请使用独立测试库或旧库副本。

### Windows 与 macOS 发布包

在对应平台上运行 Release 构建和测试，然后安装到空的暂存目录。安装阶段会部署 Qt 运行库和插件。部署检查脚本在清理 Qt 开发环境后运行 `--version` 和 `--help`，并检查平台和 SQLite 插件。确认检查通过后再压缩产物。

**Windows x64**（从 x64 Native Tools 命令提示符进入项目根目录，再启动 PowerShell，保留编译器环境）

```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
ctest --preset msvc-release
cmake --install build/msvc-release --prefix dist/windows-x64
cmake "-DPLANFORGE_INSTALL_PREFIX=$PWD/dist/windows-x64" -P cmake/verify_deployment.cmake
Compress-Archive -Path dist/windows-x64 -DestinationPath dist/planforge-windows-x64.zip -Force
Get-FileHash dist/planforge-windows-x64.zip -Algorithm SHA256
```

解压后从 `windows-x64/bin/planforge.exe` 启动，随包保留完整部署目录。目标机需要匹配的 Microsoft Visual C++ x64 运行库；此前应用专用候选包附有 `vc_redist.x64.exe`，以实际包内容为准。

**macOS**（从项目根目录运行）

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos
cmake --install build/macos --prefix dist/macos
cmake "-DPLANFORGE_INSTALL_PREFIX=$PWD/dist/macos" -P cmake/verify_deployment.cmake
ditto -c -k --sequesterRsrc --keepParent dist/macos/planforge.app dist/planforge-macos.zip
shasum -a 256 dist/planforge-macos.zip
```

解压后打开 `planforge.app`。ZIP 对应构建时使用的 Qt 架构。上面两套命令生成 ZIP 候选包。正式分发前需完成签名、macOS 公证和干净系统启动验收，并验证工程的新建、保存和重新打开。

如果需要独立的发布构建，可在平台 Release 测试完成后，用相应 preset 加上 `-B build/production -DBUILD_TESTING=OFF` 配置，执行 `cmake --build build/production`，再将上面安装命令中的构建目录换成 `build/production`。关闭测试后无需 Qt Test。

### CI 与验收记录

GitHub Actions 为 Windows、macOS 和 Linux 配置了构建、测试、部署和部署检查，并保留未签名产物及测试诊断。Linux 在 Xvfb 图形会话下运行同一部署检查。平台矩阵和产物名称见 [构建工作流](.github/workflows/build.yml)。

| 平台 | 已有记录 | 待验收 |
| --- | --- | --- |
| Windows x64 | 此前 Debug 和 Release 各 9/9，应用专用部署通过检查 | 干净系统启动、运行库安装与正式分发 |
| macOS arm64 | 2026-12-15 的 P1 验收记录为桌面版 12/12、纯文本版 7/7、无 GUI 存储版 10/10。此前已验证原生启动、LLDB 断点和本机 Release 部署 | 签名和公证、干净系统验收 |
| Linux | 已有构建和 CI 配置 | 实机构建、部署与交互验收 |

macOS 本机部署时，Qt 报告 Mimer SQL 插件缺少 `/usr/local/lib/libmimerapi.dylib`。应用使用的 Cocoa 和 SQLite 插件均通过部署检查。

Windows 历史候选包、原生操作及迁移测试的证据见 [验收清单](docs/ACCEPTANCE.md) 和 [验证记录](docs/VALIDATION.md)。

## 界面与图表

Windows 与 macOS 统一使用 Qt Fusion 控件样式、固定浅色调色板、14 逻辑像素基础字体及同一份应用级样式表，覆盖主窗口与对话框。系统深色模式不改变应用主题；字体仍按本机可用中文字体回退，字形、系统标题栏和屏幕缩放下的像素渲染可能存在差异。macOS 已通过界面测试和渲染检查，统一样式的 Windows 实机效果仍需复核。

顶部“项目工具”提供项目设置、工种与颜色、工序库、施工资源、现场空间、工作日历和“导出 .PFL…”。右侧为“重新排期”与项目预计完成卡片。任务操作位于任务表页内，排程历史从状态栏选择。

项目设置的“设置修改后”可选择自动重新排期或手动点击按钮。重排期间暂停编辑，失败时保留旧当前版本；手动保存后卡片标记“待重排”。选择任务后新增同级或子任务；点击空白或 Esc 可取消选择。选择施工工序后可按作业面拆分，勾选作业面并分别填写工期。再次拆分仅补建新作业面的子任务。在“约束关系”的“添加关系”菜单中可选择一对一、一对多、多对一，或将同一工序下的不同作业面按子任务保存顺序串联。任务表展示类型/事件状态、模板继承、噪音、工种、班组、工期、日期、原因和备注，汇总任务显示下级数量及混合工种。任务编辑提供工日/小时/分钟单位切换，1 工日固定为 480 分钟，换算后按整数分钟保存。修改施工段后，汇总的作业分钟数按下级重新汇总；已有计算日期时仍显示跨度自然日。仅含事件的汇总可为零合计工期，普通末级活动至少 5 分钟。

顶部“工序库”提供工序、工序衔接和现场实例。每次从工序创建一个现场任务。“现场空间”提供空间与作业面、节点、路段、容量、启停日期/事件、通行日历、路线步骤和替代路线；可直接新增/编辑空间，路径生成的空间在路段页维护。生成物流作业时按可用路线建立分段任务。施工资源分为“人员与班组”“设备”。班组日历默认开启“多选日期”，可跨月批量设为上班/休息或恢复项目日历；班组手动上班仍受项目施工日历约束，下表可双击定位修改日期。项目工作日历同样提供月历、日期编辑和已修改日期列表。管理窗口内的多次修改在关闭后统一触发一次重排；未修改则不重排。

“约束关系”沿用页内新增/编辑、任务搜索、循环定位、多选及整组流水删除；“约束总览”支持文字查询和约束大类筛选；“工种与颜色”可在同一窗口新增、改名和选择颜色。界面迁移范围、两版截图与复现命令见 [界面对照](docs/UI_PARITY.md)。

工序库分为随工程保存的项目库和本机各项目共用的公共库。工序可在两库间复制，同名工序自动另存副本。工序之间的衔接规则在各库内维护。公共库保存在应用数据目录的 `public-process-library.db`。

主窗口有任务表、横道图、双代号时标网络图和单代号时标网络图四个页签。横道图可单独展开/收起和筛选层级。滚轮缩放、Ctrl＋滚轮纵向滚动、Shift＋滚轮横向滚动，中键拖动平移，缩放滑块同步更新。横道图固定任务名称栏和日期栏，班组工作时段显示午休、休息日和每日工时限制留下的空档，汇总及自然连续活动保持连续跨度。两种网络图使用同一排程结果，显示 FS 关系与间隔。双代号用事件圆圈和工作箭线，单代号用活动方框。详见[网络图样式](docs/NETWORK_STYLE.md)。

横道图与两种时标网络图均可导出当前比例下的完整日期范围，横道图采用当前层级和展开状态。PNG 分条渲染、压缩后原子写入，失败时保留已有文件；超宽图片会提示先缩小比例。

数据库兼容性核对见 [数据库契约](docs/DATABASE_PARITY.md)。P1 引擎基准和早期 Windows 大样本及 PNG 导出记录见 [性能记录](docs/PERFORMANCE.md)。

## 分层

`include/planforge` 定义领域输入和结果；`src/calendar.cpp` 与 `src/scheduler.cpp` 不依赖 Widgets；`src/window.cpp` 和 `src/ui` 提供 Widgets 界面。排程输出不写回任务定义。完整排程按版本保存，窗口通过 `Database::loadSchedule()` 读取，详见[结果迁移](docs/MIGRATION.md#p1-排程版本)。预计工作时段按排程版本保存在可空的 `task_schedule_results.productive_intervals` 输出列，避免仅凭起止日期重新猜测休息日；旧版本无记录时保留兼容回退，并在班组预计排班窗口标识为推算。时间使用 UTC 容器表示不带时区的工程民用时间，不依赖本机 DST。

`planforge_storage` 使用 QtSql/SQLite，`Database::session()` 统一管理连接、外键、提交和异常回滚。测试使用构建目录下的独立临时数据库。新建库与旧库迁移由 C++ 执行，不需要 Python。测试样本生成方式见 [数据库对照样本](tests/fixtures/database/README.md)。

`planforge_application` 提供 `SchedulingService::recalculate()`，负责重建模板实例关系、根据项目设置构造日历、运行排程器并发布历史版本。计算失败时保留当前版本。`planforge_text` 负责 PFL 解析与 JSON 输出，启用存储后由 `planforge_snapshot` 负责 PFL 和 SQLite 工程之间的转换。

`planforge_charts` 将图表准备、交互和绘图独立于窗口编排，预览与导出共用绘制代码。`chart_tests` 覆盖冻结栏、缩放锚点、预计工作时段、关键资源/事件驱动映射，以及 PNG 像素、完整尺寸和失败原子性。

`ui_tests` 通过 Qt 离屏平台和临时数据库验证窗口行为；布局渲染在 `build/<配置名>/ui-renders`，不会进入版本控制。`planforge_smoke` 是手工窗口检查入口，使用独立临时项目，关闭后清理该测试项目；`planforge_large_smoke` 提供 1053 行、951 条关系的较大临时项目。两者不在 CTest 中自动运行，也不安装进发布包。

排程新入口为 `SchedulingEngine::calculate(ScheduleModel, ScheduleOptions)`。资源决策只进入结果，不添加到用户工艺关系。`criticalPath` 与 `crewActualWorkIntervals` 供后续界面分析使用；分析班组驱动链时须提供已填充 `assignedCrew` 的任务（数据库历史任务读取会填充）。[排程对照样本](tests/fixtures/README.md)由 Python 参考测试采集，C++ 运行测试不需要 Python。

## 开源协议

本项目沿用 Python 版本的 GNU General Public License v3.0（GPL v3），协议全文见 [LICENSE](LICENSE)。
