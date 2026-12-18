# Run from the repository root with Qt on PATH. Each sample gets a fresh GUI process.
param([string]$Build = 'build/stable-native', [int]$Rounds = 10)
$ErrorActionPreference = 'Stop'
$oldPlatform = $env:QT_QPA_PLATFORM
$oldBench = $env:BENCH
$oldFonts = $env:QT_QPA_FONTDIR
$dir = New-Item -ItemType Directory -Path (Join-Path $Build ([guid]::NewGuid().ToString()))
try {
    $env:QT_QPA_PLATFORM = 'offscreen'
    $env:QT_QPA_FONTDIR = Join-Path $env:SystemRoot 'Fonts'
    $large = Join-Path $dir.FullName 'large.pfl'
    $lines = @('[FORMAT]', 'version=1', '[PROJECT]', 'start=2026-12-01T08:00', '[TASKS]')
    $lines += 1..1000 | ForEach-Object { 'T{0} name="task {1}" type=wait duration=2h calendar=elapsed' -f $_,($_-1) }
    [IO.File]::WriteAllText($large, ($lines -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
    $log = Join-Path $dir.FullName 'measure.txt'
    for ($i=1; $i -le $Rounds; $i++) {
        foreach ($file in 'examples/native.pfl','examples/coverage.pfl','examples/blocked.pfl','examples/03-crew-leveling.pfl','examples/海润装修.pfl',$large) {
            $env:BENCH = (Resolve-Path $file).Path
            $digest = (Get-FileHash $file).Hash
            & (Join-Path $Build 'pfl_ui_tests.exe') timing -o "$log,txt"
            if ($LASTEXITCODE -or $digest -ne (Get-FileHash $file).Hash) { throw "Measurement failed for $file" }
            $record = Get-Content $log | Select-String ' MEASURE '
            $stages = @{}
            foreach ($line in (Get-Content $log | Select-String ' STAGE ')) {
                if ($line.Line -match ' STAGE (\S+) (\d+)$') { $stages[$Matches[1]] = [long]$Matches[2] }
            }
            if ($record.Line -notmatch ' (\d+) (\d+) (\d+) (\d+)$') { throw 'Missing timing data' }
            [pscustomobject]@{
                StagesUs = ConvertTo-Json $stages -Compress
                Sample = Split-Path $file -Leaf
                Round = $i
                Hash = $digest
                PublishUs = [long]$Matches[1]
                GrabUs = [long]$Matches[2]
                LongestGapUs = [long]$Matches[3]
                PeakKiB = [long]$Matches[4]
            }
        }
    }
} finally {
    $env:BENCH = $oldBench
    $env:QT_QPA_PLATFORM = $oldPlatform
    $env:QT_QPA_FONTDIR = $oldFonts
    Remove-Item -LiteralPath $large,$log -ErrorAction SilentlyContinue
    if (-not (Get-ChildItem -LiteralPath $dir.FullName -Force)) { Remove-Item -LiteralPath $dir.FullName }
}
