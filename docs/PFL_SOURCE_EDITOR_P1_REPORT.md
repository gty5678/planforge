# PFL 源码编辑器 P1 实现与验证

2026-12-16，Windows 11 x64，MSVC 2022 Release，Qt 6.12.0，offscreen。当前仓库只有 main 和 origin/main，从干净的 883b2ec 开始。已核对 P0、P0.1 报告、草稿代次、单线程有界校验、replaceText、文件锁及外部版本守卫。未重置旧提交。旧 build/p1-native 的测试程序与当前测试源码不匹配，不能作为基线。重新构建 msvc-release 后，加入文档层改动的第一轮回归通过 10/10。当前 CMake 未提供单独的兼容构建目标。

## 回归结果

- msvc-release 配置、编译通过。最终 CTest 10/10，20.95 秒，含原生 QtTest、进程边界、图表、文档和 CLI。独立无 GUI 构建 7/7，1.79 秒。
- QT_SCALE_FACTOR=1.5 下运行 sourceSectionsAndHistory、sourceReading、sourceCompletionContexts、sourceFormatAndNavigation 和 sourceGuiLinks，含初始化与清理共 7 项通过。使用 offscreen，未进行人工桌面验收。
- 新增批量关系确认后，原自动化流程曾停在确认框。已补充候选分区与箭头断言并显式点击确认，保留原业务校验。
- 未运行 macOS、Linux 或额外兼容构建。没有推送或提交。PFL v1、工程保存入口和独立 CLI 排程边界不变。

## 交付范围

|任务|实现与核验|边界|
|---|---|---|
|P1-01|src/ui/pfl_tools.cpp 的 CodeView、Highlight 用文本块绘制行号及着色。sourceReading 检查中文、非 BMP、字符串中井号、引号转义与尾注释。|当前行在行号栏显示。离屏缩放不能替代实际显示器、主题切换和中文输入法人工验收。|
|P1-02|SourceTools 的分区扫描、可见性切换、关联列表和 220 ms 防抖。sourceReading 覆盖重复、非法标题、折叠及搜索定位。|保留工程记录页。仅能映射到原文本块的折叠状态可延续。|
|P1-03|SourceTools 的搜索与替换。sourceReading 覆盖中文、非法正则、零宽、批量确认和单次撤销。|正则匹配仍在主线程。最多 50000 处，替换文本不展开捕获组。|
|P1-04|src/text/conversion.cpp 的 fieldHints 与 parser.cpp 的 sectionArguments。sourceCompletionContexts 使用真实弹窗选择字段与值。|提示覆盖常用字段，未建完整 schema。补全后须按 P0 流程校验。|
|P1-05|从有效记录或 scanRecord 取得编号、名称、类型和行号。sourceReading 检查非法草稿中的新增实体及自引用过滤。sourceCompletionContexts 插入依赖后应用。|跳过残缺声明，未回填上次有效版本或隐式生成项。前缀匹配最多显示 120 项。|
|P1-06|pfl_layout.cpp、pfl_catalog.cpp、pfl_managers.cpp 和 SourceEditor。sourceGuiLinks 覆盖任务、资源、工序、依赖往返。|图表经任务树中转。草稿按分区、位置参数、名称核对，拒绝重复或改名。相同 ID、名称的删除重建仍无法可靠识别。|
|P1-07|ProjectDocument::previousBytes 根据现有 Edit 逆推。sourceDiff 用 32 行前瞻比较，预览复用候选和版本。sourceSectionsAndHistory、nativeBusinessForms 及现有拆分、解除继承路径回归。|使用通用事务名。差异可能有多种对齐方式。确认框只显示前约 500 行，超过 30 万行仅给出摘要。|
|P1-08|project_document.cpp 的 insertSections 处理 append、applyChanges、editTask、instantiate、writeBaseline。patchFields 保留直接任务编辑的字段顺序。sourceSectionsAndHistory 检查重复、空分区、BOM、混合换行、注释和撤销重做。|转换层用整数键排序任务。按分区保留追加顺序，并比较原策略和新布局的完整 encode，无法确认则回退。代价是新增时可能多解析两次。类型转换及部分联动仍会重写记录。|
|P1-09|SourceEditor::formatDocument 与 CLI format 共用 encode，比较重解析编码与 fingerprint。sourceFormatAndNavigation 核验取消、幂等和应用后逐字节撤销。|只支持全文，注释集中到开头，默认取消，确认仅生成草稿。|
|P1-10|sourcePerformance、sourceLargeValidation、sourceLifetime、sourceScheduleAndReload。复用干净文档索引，按文本块高亮，按需比较差异。|开窗、同步复核与模型刷新仍可能阻塞。没有同机旧版本的完整前后对比。|

## 性能复现

在仓库根目录使用配置好 Qt 的 MSVC 环境。先执行以下命令。另对已有 GUI 关闭配置 build/p0-cli 执行构建与 CTest。

```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
ctest --preset msvc-release --output-on-failure
$env:QT_QPA_PLATFORM='offscreen'
$env:PFL_MEASURE='1'
./build/msvc-release/pfl_ui_tests.exe sourcePerformance -o build/p1-perf.log,txt
Remove-Item Env:PFL_MEASURE
```

[60 轮原始数据](PFL_SOURCE_P1_TIMINGS.csv)。0 为 native.pfl，1 为海润装修.pfl。负数表示相应数量的简单等待任务。正数 1000 与 5000 各有十条并行依赖链，所有任务竞争同一设备。每组 10 轮，表内分别为最近秩 P50/P95。输入单位为微秒，峰值为进程累计工作集 KiB，其他时间均为毫秒。0 表示不足一个计时单位。

|样本|字节|记录|打开|索引|输入 µs|校验|应用|差异|整窗载入|校验等待间隔|峰值 KiB|
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
|0|787|17|2/57|0/0|625/749|21/29|0/0|0/0|9/16|15/16|66912/67236|
|1|287523|2630|49/55|1/2|1108/1290|52/57|24/26|0/1|64/66|16/16|100600/100732|
|-1000|43997|1003|16/21|1/1|866/934|27/30|8/9|0/0|27/27|15/16|100732/100732|
|-5000|223997|5003|74/76|7/8|895/974|68/80|44/46|1/1|120/122|16/17|129524/130016|
|1000|74594|2993|30/37|2/2|482/516|43/48|17/17|0/0|46/47|16/17|130016/130016|
|5000|390585|14993|154/158|14/15|579/853|120/134|93/157|2/3|269/273|16/17|181424/182144|

打开含解析和源码页构造。输入测量末尾插入一个井号到同步重绘返回。校验点击按钮立即触发，排除防抖。校验等待间隔是该阶段 QTest::qWait(1) 的最大实测间隔，包含系统定时器粒度。整窗载入单独测量窗口构造及 load，包含 GUI 刷新。各列不能相加。测量期间另有自动化测试运行。5000 任务样本的输入达到 50 ms 目标，应用重新解析和整窗构造仍明显慢于输入。未测全流程事件循环最长停顿、单独刷新耗时、真实输入法合成延时与跨平台实际绘制。
