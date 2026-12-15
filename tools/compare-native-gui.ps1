# Render after both UI gallery tests. Paths are relative to this repository.
param(
    [string]$Legacy = "$PSScriptRoot/../build/legacy-parity/ui-renders/parity",
    [string]$Native = "$PSScriptRoot/../build/native-parity/ui-renders/native",
    [string]$Output = "$PSScriptRoot/../build/native-parity-comparison.html"
)
$ErrorActionPreference = 'Stop'
$pages = [ordered]@{
    tasks='主窗口'; project='项目设置'; resources='施工资源'; calendar='项目日历'
    trades='工种'; 'task-editor'='任务编辑'; templates='工序库'; relations='约束关系'
    constraints='约束总览'; paths='路径路段'; actuals='施工实绩'; gantt='横道图'
    network='双代号时标网络图'; 'network-single'='单代号时标网络图'
}
$html = [System.Text.StringBuilder]::new()
[void]$html.AppendLine(@"
<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>Planforge · 原生 PFL 界面对照</title>
<style>
body{font:16px system-ui;color:#18344b;background:#f3f6f9;margin:3%}
section{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:1.2rem}
img{max-width:100%;border:1px solid #c5d6e0;display:block;margin:1rem auto;cursor:zoom-in}
img.full{position:fixed;inset:0;max-height:96vh;max-width:98vw;margin:auto;box-shadow:0 0 0 200vw #122537ce;cursor:zoom-out}
figure{margin:0;background:white;padding:16px}h2{margin-top:3rem}a{color:#15578b;margin-right:1em;line-height:2}
@media(max-width:760px){section{display:block}}
</style>
<h1>Planforge · 原生 PFL 界面对照</h1>
<p>Windows · Qt 6.12.0 离屏渲染。旧窗口采用住宅施工测试库，原生窗口采用 native.pfl 临时副本。两边工程数据不同。点击图片可放大查看。</p>
"@)
foreach ($id in $pages.Keys) {
    [void]$html.AppendFormat('<a href="#{0}">{1}</a>', $id, $pages[$id])
}
foreach ($id in $pages.Keys) {
    [void]$html.AppendFormat('<h2 id="{0}">{1}</h2><section>', $id, $pages[$id])
    foreach ($folder in @($Legacy, $Native)) {
        $file = (Resolve-Path -LiteralPath (Join-Path $folder "$id.png")).Path
        $label = if ($folder -eq $Legacy) {'旧版'} else {'原生 PFL'}
        $png = [Convert]::ToBase64String([IO.File]::ReadAllBytes($file))
        [void]$html.AppendFormat('<figure>{0}<img alt="{0}{1}" onclick="this.classList.toggle(''full'')" src="data:image/png;base64,{2}"></figure>', $label, $pages[$id], $png)
    }
    [void]$html.AppendLine('</section>')
}
[void]$html.AppendLine('</html>')
Set-Content -LiteralPath $Output -Value $html.ToString() -Encoding utf8
Get-Item -LiteralPath $Output
