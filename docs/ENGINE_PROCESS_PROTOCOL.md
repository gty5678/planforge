# 原生排程进程协议 v1

Windows 和 Linux 在应用目录查找 planforge-cli（Windows 加 .exe）。macOS 使用 planforge.app/Contents/MacOS，安装 RPATH 为 @executable_path/../Frameworks。客户端传绝对路径和独立参数，不搜索 PATH。缺失、无权限、依赖损坏或不兼容时恢复同包程序。编辑仍可用。没有增加服务或 AppImage 构建。

## 调用

从仓库根目录运行以下示例。确保三个输出路径未被占用。每次调用的 stdout 单独按 UTF-8 JSON 解析，保留原始字节用于摘要校验。使用 PowerShell 重新编码或调整缩进可能改变摘要。

```powershell
$cli = ".\build\native-parity\planforge-cli.exe"
& $cli --capabilities --json
& $cli solve examples/native.pfl --json --result build/example.result.json --view build/example.view.json
if ($LASTEXITCODE -in 0,10) {
    & $cli present examples/native.pfl --json --result build/example.result.json --view build/example.replay.json
}
```

solve 只调用一次求解器。普通 solve 可省略 --view，传 --view 时要求 --json 和 --result。present 先核验 v1 或 v2 信封，完全跳过搜索，并在结果副本上执行不重新搜索的独立硬约束复验。通过当前规则校验的归档按原结果展示；发现违反 FS、工期、容量或资源/材料等硬约束时以退出码 12 返回 invalid 报告与诊断，不写 view、不改写归档文件。旧版 v1 归档通过当前校验时保持原有展示。solve 和 present 的写入目标须为新文件，包括 --output。QSaveFile 分别原子提交，不保证多文件事务。失败后丢弃整组输出。

| 正常退出码 | 含义 | 客户端处理 |
|---|---|---|
| 0、10 | feasible、partial | 全部校验成功后显示完整方案或已排部分和待排原因 |
| 11、12、13、14 | infeasible、invalid、diagnostic、cancelled | 仅显示诊断 |
| 2、3、4、5 | 参数、I/O、输入、内部错误 | 展示错误并保留仍有效的旧方案 |

启动失败和异常退出单独判定。引擎预算允许 partial，外部超时不发布。每个主窗口最多一个活动请求，只留最新候选。编辑、重载、切换、关闭和取消先令旧请求失效，再 kill。启动过程中取消时在 started 补杀。启动独立限时 15 秒。started 后按「应用偏好 → 单次计算运行时限」读取应用偏好 solver/runtimeMinutes（0 不限，1–35791 分钟，默认 60 分钟）。两种命令共用此设置。十轮基线最长约 1.8 秒，样本不能预测困难工程上界，故默认一小时作为可关闭的兜底。引擎 timeoutMs=0 仍表示无墙钟预算。进度不续期。取消立即使回调失效，后台校验结束后再释放目录并启动最新候选。只在状态栏和提示中显示诊断摘要，不自动写复现日志。

## 有界读取与进度

上限集中在 pfl.h 与 result_codec.h。PFL 16 MiB，结果 96 MiB，载荷 64 MiB，归档 120 MiB，view 32 MiB，stdout 128 MiB，stderr 总量 1 MiB。实测海润报告约 5.44 MB，旧结果约 0.90 MB。给长计划保留余量，归档另留 PFL 的 Base64 空间。结果和归档的字符串外结构标记上限 256，排程嵌套集合合计最多 200 万项。大小变化、不可读、非规范 Base64、摘要不符或超限均拒绝。私有文件禁止符号链接。限制针对单份数据，JSON 树和两个归档的比较会有额外内存开销。

同包 GUI 还会在 --view 下传内部参数 --view-refs。可发布任务有超过 64 条约束时，传输报告用 result_constraint_count 引用结果中该任务完整的有序 causes，driving_constraints 照常发送。接收端先核验输出和结果摘要、任务身份与条数，再从已读结果重建 constraints。计数不参与内存分配。普通 CLI 不传该参数，仍输出全部约束。传输缩小后，展开大型报告仍需相应内存。

solve 和 present 可加 --progress。每条事件在 stderr 上以 PF_PROGRESS 加一个空格开头，后接单行 UTF-8 JSON，例如 PF_PROGRESS {"v":1,"stage":"candidate","candidates":2,"verified":1}。阶段依次为 parse、solve（候选开始 candidate 和校验完成 verified）或 present、report、output。首候选后计数事件间隔至少 250 ms。计数是采样值，以报告为准。GUI 忽略未知阶段、未知版本、损坏或达到 4096 字节的事件行，普通诊断仅显示摘要。默认 CLI 不发事件，stdout、--output 与报告摘要复用同一次 JSON 编码。

## 数据绑定

每次请求独占 QTemporaryDir，按原文写 input.pfl。结果信封 source 必须精确等于该文件的规范路径。报告走 stdout，result.json 遵循 [结果格式](RESULT_SCHEMA.md)。view.json 包含下表字段。三个载体合起来提供展示所需事实，避免再次序列化整个模型。

| 字段 | 类型与语义 |
|---|---|
| protocol | 和 --capabilities --json 返回的对象全等。pfl_version、result_schema_version、view_schema_version 都为数字 1，features 为按序排列的 solve、present、view、progress-v1、task_execution_modes_v1，result_envelopes 为 [1,2]，engine_build 为 CMake 对模型、引擎、文本和 CLI 源文件及相关头文件的 SHA-256 链式摘要。源文件字节变化会保守拒绝混用 |
| snapshot_sha256 | 读入的原始 PFL 字节，含注释、BOM 和换行 |
| input_sha256 | 业务指纹，与 v1 input_sha256 相同 |
| result_sha256 | 完整结果文件原始字节 |
| report_sha256 | stdout 完整字节，含末尾换行 |
| process | 控制关系数组，每项为两个内部整数任务 ID |
| driving | 驱动关系数组，每项依次为两个内部整数任务 ID 和非空原因字符串 |
| checksum | 移除 checksum 后用同版本 Qt QJsonDocument::Compact 编码的对象摘要 |

所有摘要用小写十六进制 SHA-256。摘要用于检测错配或损坏，程序信任来自安装目录。GUI 直接核验内嵌 protocol，无需每次启动额外探测进程。旧 v1 文件继续使用原 engine 标识，重新 present 时生成当前版本的投影。

GUI 在独占工作线程验证结果信封、退出码、报告状态、可发布性、任务引用、控制关系和所有摘要。每个活动请求的回调只接收自己的数据。发布前再次核验会话代次、revision、工程路径、当前原文摘要和业务指纹。临时文件在校验后销毁。用户导出或归档时用真实工程规范路径调用 resultFile。历史沿用 pfl_base64 和 result，先按原信封来源验证，再将已验证结果与内嵌的原始 PFL 重新绑定到私有快照并执行 present。归档移动不改变来源。相同指纹的展示变化也走 present。

图表使用已解析 PFL 的名称、工种、层级、关系、工作日历和记录的实际区间，读取结果中的日期、班组、占用、生产区间和现场时间线。已完工但缺实绩区间的行注明未记录。汇总条和事件使用结果日期。控制链成员和证据读取报告，连线来自投影。网络图折叠、叶节点选择、排序、泳道和箭头定位只处理已有日期及关系。PNG 使用同一份图表数据。

原生目标通过 planforge_pfl_ui 链接 planforge_document、planforge_charts、planforge_task_form 和 planforge_model。解析及规范写出（含 fingerprint）保留 normalize 校验。planforge_text 的 solve/report/compare 和 planforge_core 的求解、资源、分析实现不进入原生 GUI 链接行。兼容入口 setProject 和 setData 放在 planforge_legacy_charts。仅旧版需要 QtConcurrent 和 QtSql。测试程序另外链接引擎用于对照，process_boundary 检查原生调用源码。

## P2 展示兼容

沿用 v1 校验及摘要绑定。新增统计、材料、空间前提和变更检查属于 CLI 报告，详见 [结果契约](RESULT_SCHEMA.md)。不改变二进制调度结果和 PFL 版本。比较允许缺少 retained，提供时须为字符串数组。comparison_limits 非空时不得同时给出数值完工差。旧报告缺失可选信息时不能推断为零。

## P2.1

CLI 展示报告附加 summary.scope 和 tasks[].scope，定义见 [结果契约](RESULT_SCHEMA.md)。沿用原校验和、版本及退出码，旧报告可省略范围统计。GUI 仅展示 CLI 给出的绑定、冲突和偏移。变更检查按历史基线日期筛选，不向求解进程传入筛选参数，也不回写历史快照。

## 施工方式能力协商

features 在 progress-v1 后增加 task_execution_modes_v1。GUI 对含方式的求解先调用 `--capabilities --json`，缺少能力则提示更换配套 CLI 并中止。无方式不增加子进程。旧 CLI 对未知分区返回 PFL100。展示仍核对构建、摘要、方式编号和来源，GUI 不计算目标分值。
