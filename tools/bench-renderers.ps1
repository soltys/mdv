<#
.SYNOPSIS
    Starts mdv with each SDL renderer on each Markdown file, many times, and
    collects every startup timing log in one folder for analysis.

.DESCRIPTION
    Needs an mdv build that has the startup timing log: a Debug build, or
    Release configured with -DMDV_TIMING_LOG=ON (Release is the one worth
    measuring):

        cmake --preset vs2026 -DMDV_TIMING_LOG=ON
        cmake --build --preset release

    Each run starts mdv.exe --renderer=NAME FILE with stderr redirected to a
    file (so mdv stays attached and writes its report there), waits for the
    report that follows the first full render, then ends the process. mdv is
    killed rather than closed so it does not write settings.ini between runs.
    Windows pop up and close one after another: leave the machine alone
    while it runs.

    The order is interleaved (every file x renderer once, then again) so a
    slow phase of the machine does not land on one renderer only. The first
    -Warmup rounds are kept in the data but marked Warmup and left out of
    the summary. A renderer that SDL cannot create (mdv falls back to the
    default and says so) is reported and skipped from then on.

    Output, in -OutDir (default build\bench\<date-time>):
        report.md     a few KB summing the session up (read it, or hand it to
                      an LLM): renderers, files, phases, slowest steps
        logs\<renderer>\<file>-<round>.log  each run's raw report
        runs.csv      one row per run: first full render, time before main(),
                      the main-thread steps (SDL_Init, window, renderer, ...)
        marks.csv     every timing line of every run (long format)
        summary.csv   per renderer x file: median, mean, min, max, stddev
        results.json  all of the above plus the machine and mdv version
    and runs.csv rows are also appended to build\bench\all-runs.csv, with
    the session name, so sessions can be compared later.

.EXAMPLE
    pwsh tools/bench-renderers.ps1

.EXAMPLE
    pwsh tools/bench-renderers.ps1 -Renderers direct3d11,software -Runs 10 -Files docs/features.md,README.md

.EXAMPLE
    # Keep each window open 2 s more to catch later events (background layout, images).
    pwsh tools/bench-renderers.ps1 -Settle 2
#>
#Requires -Version 7
[CmdletBinding()]
param(
    # mdv executable. Default: the first that exists of build\vs2026\Release,
    # RelWithDebInfo, Debug (build/linux elsewhere), else mdv on PATH.
    [string]$Exe,
    # Markdown files or wildcards. Default: docs\*.md.
    [string[]]$Files,
    # SDL renderer names (direct3d11, direct3d12, opengl, software; SDL may
    # also know vulkan and gpu).
    [string[]]$Renderers = @('direct3d11', 'direct3d12', 'opengl', 'software'),
    # Measured rounds per file x renderer.
    [ValidateRange(1, 1000)][int]$Runs = 5,
    # Extra rounds before those, marked Warmup and left out of the summary.
    [ValidateRange(0, 100)][int]$Warmup = 1,
    # Seconds to wait for the report before giving up on a run.
    [ValidateRange(1, 600)][double]$Timeout = 30,
    # Seconds to keep mdv running after the report, for the "later events".
    [ValidateRange(0, 600)][double]$Settle = 0,
    # Milliseconds to wait between runs, after the previous process is gone.
    [ValidateRange(0, 60000)][int]$Pause = 300,
    # More mdv options for every run, for example --dark or --sans.
    [string[]]$MdvArgs = @(),
    # Where to write the results. Default: build\bench\<yyyyMMdd-HHmmss>.
    [string]$OutDir
)

Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$invariant = [Globalization.CultureInfo]::InvariantCulture
# CSV and JSON numbers with a dot whatever the Windows region (Polish would
# write 211,7, which other tools read as text).
[Threading.Thread]::CurrentThread.CurrentCulture = $invariant
# pwsh -File passes "a,b" as one string: split lists on commas too.
$Renderers = @($Renderers | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
if ($Files) { $Files = @($Files | ForEach-Object { $_ -split ',' } | Where-Object { $_ }) }

# ------------------------------------------------------------- inputs --

if (-not $Exe) {
    $candidates = if ($IsWindows -or $env:OS -eq 'Windows_NT') {
        'Release', 'RelWithDebInfo', 'Debug' | ForEach-Object { Join-Path $repo "build/vs2026/$_/mdv.exe" }
    } else {
        @(Join-Path $repo 'build/linux/mdv')
    }
    $Exe = $candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $Exe) {
        $cmd = Get-Command mdv -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cmd) { $Exe = $cmd.Source }
    }
    if (-not $Exe) { throw "No mdv build found; pass -Exe path\to\mdv.exe" }
}
$Exe = (Resolve-Path -LiteralPath $Exe).Path

if (-not $Files) { $Files = @(Join-Path $repo 'docs/*.md') }
$fileList = @(@(foreach ($f in $Files) {
    $found = @(Resolve-Path -Path $f -ErrorAction SilentlyContinue | ForEach-Object Path)
    if (-not $found) { throw "No file matches '$f'" }
    $found
}) | Sort-Object -Unique)

if (-not $OutDir) { $OutDir = Join-Path $repo ('build/bench/' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
$OutDir = [IO.Path]::GetFullPath($OutDir)
$session = Split-Path -Leaf $OutDir
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$version = (& $Exe --version 2>&1 | Out-String).Trim()
if ($version -notmatch '(?m)^startup timing log: on') {
    throw "$Exe has no startup timing log, so there is nothing to measure.`n" +
          "Build it with: cmake --preset vs2026 -DMDV_TIMING_LOG=ON; cmake --build --preset release`n" +
          "(mdv --version says 'startup timing log: on' when it has it; builds older than this check never say so.)"
}

# ------------------------------------------------------------ helpers --

function Read-Shared([string]$path) {
    # mdv still has the file open for writing.
    if (-not (Test-Path -LiteralPath $path)) { return '' }
    $fs = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try { return (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
}

function Num([string]$s) { [double]::Parse($s, $invariant) }

# One timing line: "%10.3f %10.3f  %-8s %s" (total, step, thread, what).
$markRe = [regex]'^\s*(\d+\.\d+)\s+(\d+\.\d+)  (\S+)\s+(.*?)\s*$'

function Parse-Report([string]$text) {
    $marks = [Collections.Generic.List[object]]::new()
    $later = $false
    $r = [ordered]@{
        FirstRenderMs = $null; BeforeMainMs = $null; BeforeMainCpuMs = $null
        RendererUsed = $null; Fallback = $false; SubpixelText = $null
        SdlInitMs = $null; CreateWindowMs = $null; CreateRendererMs = $null
        WaitFontsMs = $null; ShowWindowMs = $null; Frames = 0; Marks = $marks
    }
    foreach ($line in $text -split "\r?\n") {
        if ($line -eq '-- later events --') { $later = $true; continue }
        if ($line -match '^before main\(\): mdv used (\d+) ms CPU .* of (\d+) ms wall time') {
            $r.BeforeMainCpuMs = Num $Matches[1]; $r.BeforeMainMs = Num $Matches[2]; continue
        }
        $m = $markRe.Match($line)
        if (-not $m.Success) { continue }
        $total = Num $m.Groups[1].Value; $step = Num $m.Groups[2].Value
        $thread = $m.Groups[3].Value; $what = $m.Groups[4].Value
        $marks.Add([pscustomobject]@{ TotalMs = $total; StepMs = $step; Thread = $thread; What = $what; Later = $later })
        if ($later -or $thread -ne 'main') { continue }
        switch -Regex ($what) {
            '^== first full render ==$'       { $r.FirstRenderMs = $total }
            '^process start -> main\(\)$'     { if ($null -eq $r.BeforeMainMs) { $r.BeforeMainMs = $total } }
            '^SDL_Init\(VIDEO\)$'             { $r.SdlInitMs = $step }
            '^create window \(hidden\)$'      { $r.CreateWindowMs = $step }
            '^create renderer \((.*)\)$'      { $r.RendererUsed = $Matches[1]; $r.CreateRendererMs = $step }
            "^renderer '.*' failed"           { $r.Fallback = $true }
            '^wait for font thread$'          { $r.WaitFontsMs = $step }
            '^show window( \(empty frame\))?$' { $r.ShowWindowMs = $step }
            '^create text engine \((\w+)\)$'  { $r.SubpixelText = $Matches[1] -eq 'subpixel' }
            '^frame \d+: present'             { $r.Frames++ }
        }
    }
    [pscustomobject]$r
}

function Invoke-Run([string]$renderer, [string]$file, [string]$logPath) {
    $errPath = "$logPath.stderr"
    $outPath = "$logPath.stdout"
    $argList = @("--renderer=$renderer") + $MdvArgs + @('--', $file) | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }
    $proc = Start-Process -FilePath $Exe -ArgumentList $argList -PassThru -NoNewWindow `
        -RedirectStandardError $errPath -RedirectStandardOutput $outPath
    $status = 'timeout'
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Timeout) {
        if ((Read-Shared $errPath) -match '(?m)^-- later events --') { $status = 'ok'; break }
        if ($proc.HasExited) { $status = "exited ($($proc.ExitCode))"; break }
        Start-Sleep -Milliseconds 20
    }
    if ($status -eq 'ok' -and $Settle -gt 0) { Start-Sleep -Milliseconds ([int]($Settle * 1000)) }
    if (-not $proc.HasExited) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
        $proc.WaitForExit(10000) | Out-Null
    }
    $text = Read-Shared $errPath
    $stdout = Read-Shared $outPath
    Set-Content -LiteralPath $logPath -Value ($text + $stdout) -NoNewline -Encoding utf8
    Remove-Item -LiteralPath $errPath, $outPath -ErrorAction SilentlyContinue
    if ($status -eq 'ok' -and $text -notmatch '== first full render ==') { $status = 'no report' }
    [pscustomobject]@{ Status = $status; Text = $text }
}

function Stats([double[]]$v) {
    if (-not $v -or $v.Count -eq 0) { return $null }
    $s = [double[]]($v | Sort-Object)
    $n = $s.Count
    $median = if ($n % 2) { $s[($n - 1) / 2] } else { ($s[$n / 2 - 1] + $s[$n / 2]) / 2 }
    $mean = ($s | Measure-Object -Average).Average
    $sd = if ($n -gt 1) { [math]::Sqrt((($s | ForEach-Object { ($_ - $mean) * ($_ - $mean) }) | Measure-Object -Sum).Sum / ($n - 1)) } else { 0 }
    [pscustomobject]@{ Median = [math]::Round($median, 1); Mean = [math]::Round($mean, 1)
                       Min = [math]::Round($s[0], 1); Max = [math]::Round($s[-1], 1); StdDev = [math]::Round($sd, 1) }
}

# --------------------------------------------------------------- runs --

$rounds = $Warmup + $Runs
$total = $rounds * $fileList.Count * $Renderers.Count
Write-Host "mdv:       $Exe"
Write-Host "version:   $($version -split "`n" | Select-Object -First 1)"
Write-Host "files:     $($fileList.Count)   renderers: $($Renderers -join ', ')"
Write-Host "rounds:    $Warmup warm-up + $Runs measured = $total runs"
Write-Host "results:   $OutDir"
Write-Host ''

$rows = [Collections.Generic.List[object]]::new()
$allMarks = [Collections.Generic.List[object]]::new()
$skip = @{}
$n = 0
$probe = $true
for ($round = 1; $round -le $rounds; ++$round) {
    $isWarmup = $round -le $Warmup
    foreach ($file in $fileList) {
        $name = [IO.Path]::GetFileNameWithoutExtension($file)
        foreach ($renderer in $Renderers) {
            ++$n
            if ($skip.ContainsKey($renderer)) { continue }
            $dir = Join-Path $OutDir "logs/$renderer"
            New-Item -ItemType Directory -Force -Path $dir | Out-Null
            $log = Join-Path $dir ('{0}-{1:d2}.log' -f $name, $round)
            Write-Progress -Activity 'mdv renderer benchmark' -Status "$renderer  $name  (round $round of $rounds)" `
                -PercentComplete ([int](100 * ($n - 1) / $total))

            $res = Invoke-Run $renderer $file $log
            $p = Parse-Report $res.Text
            if ($probe -and $res.Status -ne 'ok' -and $res.Text -notmatch 'mdv startup timing') {
                throw "mdv printed no timing report ($($res.Status)); log: $log`n" +
                      "Build it with the timing log: cmake --preset vs2026 -DMDV_TIMING_LOG=ON"
            }
            $probe = $false

            $row = [pscustomobject][ordered]@{
                Session = $session; Run = $rows.Count + 1; Round = $round; Warmup = $isWarmup
                Renderer = $renderer; RendererUsed = $p.RendererUsed; Fallback = $p.Fallback
                File = [IO.Path]::GetFileName($file); Status = $res.Status
                FirstRenderMs = $p.FirstRenderMs; BeforeMainMs = $p.BeforeMainMs; BeforeMainCpuMs = $p.BeforeMainCpuMs
                SdlInitMs = $p.SdlInitMs; CreateWindowMs = $p.CreateWindowMs; CreateRendererMs = $p.CreateRendererMs
                WaitFontsMs = $p.WaitFontsMs; ShowWindowMs = $p.ShowWindowMs; Frames = $p.Frames
                SubpixelText = $p.SubpixelText
                Log = [IO.Path]::GetRelativePath($OutDir, $log)
            }
            $rows.Add($row)
            foreach ($mk in $p.Marks) {
                $allMarks.Add([pscustomobject][ordered]@{
                    Session = $session; Run = $row.Run; Round = $round; Warmup = $isWarmup
                    Renderer = $renderer; File = $row.File; TotalMs = $mk.TotalMs; StepMs = $mk.StepMs
                    Thread = $mk.Thread; What = $mk.What; Later = $mk.Later
                })
            }

            $shown = if ($null -ne $p.FirstRenderMs) { '{0,8:N1} ms' -f $p.FirstRenderMs } else { '       --' }
            $note = if ($p.Fallback) { "  fell back to $($p.RendererUsed); skipping $renderer" }
                    elseif ($res.Status -ne 'ok') { "  $($res.Status)" } else { '' }
            Write-Host ('{0,4}/{1}  {2,-11} {3,-28} {4}{5}{6}' -f $n, $total, $renderer, $row.File, $shown,
                        $(if ($isWarmup) { '  (warm-up)' } else { '' }), $note)
            if ($p.Fallback) { $skip[$renderer] = $true }
            if ($Pause -gt 0) { Start-Sleep -Milliseconds $Pause }
        }
    }
}
Write-Progress -Activity 'mdv renderer benchmark' -Completed

# ------------------------------------------------------------ results --

$summary = @(foreach ($g in ($rows | Where-Object { -not $_.Warmup -and $_.Status -eq 'ok' -and -not $_.Fallback } |
                             Group-Object Renderer, File)) {
    $first = $g.Group[0]
    $fr = Stats ([double[]]@($g.Group | ForEach-Object FirstRenderMs))
    $cr = Stats ([double[]]@($g.Group | Where-Object { $null -ne $_.CreateRendererMs } | ForEach-Object CreateRendererMs))
    $bm = Stats ([double[]]@($g.Group | Where-Object { $null -ne $_.BeforeMainMs } | ForEach-Object BeforeMainMs))
    [pscustomobject][ordered]@{
        Renderer = $first.Renderer; File = $first.File; Runs = $g.Count
        FirstRenderMedian = $fr.Median; FirstRenderMean = $fr.Mean; FirstRenderMin = $fr.Min
        FirstRenderMax = $fr.Max; FirstRenderStdDev = $fr.StdDev
        CreateRendererMedian = $(if ($cr) { $cr.Median }); BeforeMainMedian = $(if ($bm) { $bm.Median })
    }
})

$onWindows = $IsWindows -or $env:OS -eq 'Windows_NT'
$meta = [ordered]@{
    session = $session; date = (Get-Date).ToString('o'); exe = $Exe; version = $version
    machine = [Environment]::MachineName; os = [Environment]::OSVersion.VersionString
    cpu = $(if ($onWindows) { (Get-CimInstance Win32_Processor -ErrorAction SilentlyContinue | Select-Object -First 1).Name })
    cores = [Environment]::ProcessorCount
    gpu = $(if ($onWindows) { @(Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object Name) })
    params = [ordered]@{ renderers = $Renderers; files = $fileList; runs = $Runs; warmup = $Warmup
                         settle = $Settle; pause = $Pause; mdvArgs = $MdvArgs }
}

$rows | Export-Csv -LiteralPath (Join-Path $OutDir 'runs.csv') -NoTypeInformation -Encoding utf8
$allMarks | Export-Csv -LiteralPath (Join-Path $OutDir 'marks.csv') -NoTypeInformation -Encoding utf8
$summary | Export-Csv -LiteralPath (Join-Path $OutDir 'summary.csv') -NoTypeInformation -Encoding utf8
$json = [ordered]@{}
foreach ($k in $meta.Keys) { $json[$k] = $meta[$k] }
$json.summary = $summary; $json.runs = $rows; $json.marks = $allMarks
$json | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $OutDir 'results.json') -Encoding utf8

# ---------------------------------------------------------- report.md --
# A few KB that sum the whole session up: small enough to read at a glance
# or to hand to an LLM in one piece. Measured, finished runs only.

function Fmt($v) { if ($null -eq $v) { '-' } else { ([double]$v).ToString('0.0', $invariant) } }
function Med([object[]]$v) { $st = Stats ([double[]]@($v | Where-Object { $null -ne $_ })); if ($st) { $st.Median } }
function Spread([object[]]$v) {
    $st = Stats ([double[]]@($v | Where-Object { $null -ne $_ }))
    if ($st) { '{0} ({1}-{2})' -f (Fmt $st.Median), (Fmt $st.Min), (Fmt $st.Max) } else { '-' }
}
function Table([string[]]$head, [object[]]$body) {
    '| ' + ($head -join ' | ') + ' |'
    '|' + (($head | ForEach-Object { ' --- ' }) -join '|') + '|'
    foreach ($b in $body) { '| ' + (($b | ForEach-Object { if ($null -eq $_ -or "$_" -eq '') { '-' } else { "$_" } }) -join ' | ') + ' |' }
}

$good = @($rows | Where-Object { -not $_.Warmup -and $_.Status -eq 'ok' -and -not $_.Fallback })
$goodRuns = @{}; foreach ($g in $good) { $goodRuns[$g.Run] = $g }
$used = @($Renderers | Where-Object { -not $skip.ContainsKey($_) -and (@($good | ForEach-Object Renderer) -contains $_) })
$byRenderer = @{}; foreach ($r in $used) { $byRenderer[$r] = @($good | Where-Object Renderer -eq $r) }

$md = [Collections.Generic.List[string]]::new()
$md.Add("# mdv renderer benchmark $session")
$md.Add('')
$md.Add('All times in ms. "First render" = process creation to the first full render of the page')
$md.Add('(the window shows the real page). Medians over the measured rounds; warm-up rounds,')
$md.Add('failed runs and renderer fallbacks are left out. "a (b-c)" = median (min-max).')
$md.Add('')
$md.Add('## Setup')
$md.Add('')
$md.Add("- mdv: $(($version -split "`n")[0]) ($Exe)")
$md.Add("- machine: $($meta.machine); $($meta.os); $($meta.cpu) ($($meta.cores) logical cores)")
if ($meta.gpu) { $md.Add("- GPU: $($meta.gpu -join '; ')") }
$md.Add("- rounds: $Warmup warm-up + $Runs measured; files: $($fileList.Count); extra mdv options: $(if ($MdvArgs) { $MdvArgs -join ' ' } else { 'none' })")
$md.Add("- runs: $($rows.Count) total, $($good.Count) used")
foreach ($r in $skip.Keys) {
    $fb = $rows | Where-Object { $_.Renderer -eq $r -and $_.Fallback } | Select-Object -First 1
    $md.Add("- $r is not available here: mdv fell back to $($fb.RendererUsed); not measured")
}
foreach ($g in ($rows | Where-Object { $_.Status -ne 'ok' } | Group-Object Renderer, Status)) {
    $md.Add("- $($g.Count) run(s) $($g.Group[0].Renderer): $($g.Group[0].Status)")
}
$md.Add('')

$md.Add('## First render by renderer, all files')
$md.Add('')
$md.AddRange([string[]](Table (@('Renderer', 'Runs', 'Median', 'Mean', 'Min', 'Max', 'StdDev')) @(
    foreach ($r in $used) {
        $st = Stats ([double[]]@($byRenderer[$r].FirstRenderMs))
        , @($r, $byRenderer[$r].Count, (Fmt $st.Median), (Fmt $st.Mean), (Fmt $st.Min), (Fmt $st.Max), (Fmt $st.StdDev))
    })))
$md.Add('')

$md.Add('## First render by file')
$md.Add('')
$md.AddRange([string[]](Table (@('File') + $used) @(
    foreach ($f in ($good | Group-Object File | Sort-Object Name)) {
        , (@($f.Name) + @(foreach ($r in $used) { Spread @($f.Group | Where-Object Renderer -eq $r | ForEach-Object FirstRenderMs) }))
    })))
$md.Add('')

$md.Add('## Main-thread phases (median per run, all files)')
$md.Add('')
$md.Add('"before main()" is the wall time from process creation to main(); its CPU column is the')
$md.Add('CPU mdv itself used then (Windows only, +-16 ms): far less than the wall time means the')
$md.Add('wait was outside mdv (antivirus, loader). Step times include any waiting on that thread.')
$md.Add('')
$phases = [ordered]@{
    'before main() wall' = 'BeforeMainMs'; 'before main() CPU' = 'BeforeMainCpuMs'; 'SDL_Init(VIDEO)' = 'SdlInitMs'
    'create window (hidden)' = 'CreateWindowMs'; 'create renderer' = 'CreateRendererMs'
    'wait for font thread' = 'WaitFontsMs'; 'show window' = 'ShowWindowMs'; 'first render' = 'FirstRenderMs'
}
$md.AddRange([string[]](Table (@('Phase') + $used) @(
    foreach ($ph in $phases.Keys) {
        , (@($ph) + @(foreach ($r in $used) { Spread @($byRenderer[$r] | ForEach-Object $phases[$ph]) }))
    })))
$md.Add('')

# Steps: frame numbers, pixel sizes and the numbers in parentheses (sizes,
# byte and block counts) become #, so the same step lines up across runs
# and files; repeats within one run (every "open font ...", every frame)
# are summed per run first.
function Normalize([string]$what) {
    $w = $what -replace '\bframe \d+', 'frame #' -replace '\b\d+(\.\d+)?px\b', '#px'
    [regex]::Replace($w, '\(([^()]*\d[^()]*)\)', { param($m) '(' + ($m.Groups[1].Value -replace '(?<![A-Za-z])\d+(\.\d+)?(?![A-Za-z])', '#') + ')' })
}
$perRun = @{}
foreach ($mk in $allMarks) {
    if ($mk.Later -or -not $goodRuns.ContainsKey($mk.Run)) { continue }
    if ($mk.What -match '^(thread started|== first full render ==)$') { continue }
    $key = "$($mk.Run)`t$($mk.Thread)`t$(Normalize $mk.What)"
    $perRun[$key] = $(if ($perRun.ContainsKey($key)) { $perRun[$key] } else { 0.0 }) + $mk.StepMs
}
$steps = @{}
foreach ($kv in $perRun.GetEnumerator()) {
    $run, $thread, $what = $kv.Key -split "`t", 3
    $id = "$thread`t$what`t$($goodRuns[[int]$run].Renderer)"
    if (-not $steps.ContainsKey($id)) { $steps[$id] = [Collections.Generic.List[double]]::new() }
    $steps[$id].Add($kv.Value)
}
$stepRows = foreach ($g in ($steps.Keys | Group-Object { ($_ -split "`t")[0..1] -join "`t" })) {
    $thread, $what = $g.Name -split "`t", 2
    $cells = [ordered]@{}; $top = 0.0
    foreach ($r in $used) {
        $id = "$thread`t$what`t$r"
        $v = if ($steps.ContainsKey($id)) { Med @($steps[$id]) } else { $null }
        $cells[$r] = $v
        if ($null -ne $v -and $v -gt $top) { $top = $v }
    }
    [pscustomobject]@{ Thread = $thread; What = $what; Cells = $cells; Top = $top }
}
$md.Add('## Slowest steps (median ms per run, steps of 0.5 ms or more, top 40)')
$md.Add('')
$md.Add('Threads: main (window, renderer, drawing), fonts (font thread), loader (read, parse,')
$md.Add('highlight), hl (more highlighting), unpack (other font faces), image. Only main-thread steps add up to the first')
$md.Add('render; a worker step matters only if main waits for it ("wait for ...", "document ready").')
$md.Add('')
$md.AddRange([string[]](Table (@('Thread', 'Step') + $used) @(
    foreach ($s in ($stepRows | Where-Object Top -ge 0.5 | Sort-Object Top -Descending | Select-Object -First 40)) {
        , (@($s.Thread, ($s.What -replace '\|', '/')) + @(foreach ($r in $used) { Fmt $s.Cells[$r] }))
    })))
$md.Add('')

$md.Add('## Workers per file (median over all renderers)')
$md.Add('')
$md.Add('When each worker thread put down its last startup mark, next to the first render.')
$md.Add('')
$threadsSeen = @($allMarks | Where-Object { -not $_.Later -and $_.Thread -notin 'main', '?' } | ForEach-Object Thread | Sort-Object -Unique)
$md.AddRange([string[]](Table (@('File', 'first render') + @($threadsSeen | ForEach-Object { "$_ done" })) @(
    foreach ($f in ($good | Group-Object File | Sort-Object Name)) {
        $ids = @{}; foreach ($x in $f.Group) { $ids[$x.Run] = $true }
        $marksF = @($allMarks | Where-Object { -not $_.Later -and $ids.ContainsKey($_.Run) })
        , (@($f.Name, (Fmt (Med @($f.Group.FirstRenderMs)))) + @(foreach ($t in $threadsSeen) {
            Fmt (Med @($marksF | Where-Object Thread -eq $t | Group-Object Run | ForEach-Object { ($_.Group | Measure-Object TotalMs -Maximum).Maximum }))
        }))
    })))
$md.Add('')
$md.Add('Raw data next to this file: runs.csv (one row per run), marks.csv (every timing line),')
$md.Add('summary.csv, results.json, logs\<renderer>\<file>-<round>.log.')
Set-Content -LiteralPath (Join-Path $OutDir 'report.md') -Value $md -Encoding utf8

# Every session's runs in one file, for comparing builds and machines.
$all = Join-Path (Split-Path -Parent $OutDir) 'all-runs.csv'
$rows | Export-Csv -LiteralPath $all -NoTypeInformation -Encoding utf8 -Append

Write-Host ''
Write-Host 'Median first full render (ms), measured runs only:'
$pivot = foreach ($g in ($summary | Group-Object File)) {
    $o = [ordered]@{ File = $g.Name }
    foreach ($r in $Renderers) {
        if ($skip.ContainsKey($r)) { continue }
        $hit = @($g.Group | Where-Object Renderer -eq $r)
        $o[$r] = if ($hit) { $hit[0].FirstRenderMedian } else { $null }
    }
    [pscustomobject]$o
}
Write-Host ($pivot | Format-Table -AutoSize | Out-String -Width 200).TrimEnd()
$failed = @($rows | Where-Object Status -ne 'ok')
if ($failed) { Write-Warning "$($failed.Count) run(s) did not finish: see Status in runs.csv" }
if ($skip.Count) { Write-Warning "Not available here: $($skip.Keys -join ', ')" }
Write-Host "Report:  $(Join-Path $OutDir 'report.md')"
Write-Host "Results: $OutDir"
Write-Host "All sessions: $all"
