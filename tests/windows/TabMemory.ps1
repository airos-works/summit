# What the same set of tabs costs in Summit and in another browser (#735).
#
#   .\TabMemory.ps1 -Browser C:\sw\run-dev\Summit.exe -ProfileDirectory $env:LOCALAPPDATA\Summit-Dev -Label dev
#   .\TabMemory.ps1 -Browser edge -Label edge
#
# Opens the pages one after another in one window, each in front for a while,
# then samples every process of that browser after each of the -After times.
# Counts processes by their parents, so another copy of the browser that is
# running does not matter. Use a build with its own -Instance for Summit:
# the installed one hands its pages to the window that is open already.
#
# PrivateMiB is the memory in RAM that belongs to these processes alone
# (Task Manager's column), CommitMiB all they allocated, in RAM or not, and
# GpuMiB what the graphics driver holds for them, which on a computer without
# a graphics card is RAM too and partly in neither of the others.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Browser,
    [string]$Label = 'run',
    # Emptied before the run: a test profile, never one in use.
    [string]$ProfileDirectory,
    # Summit's settings for the run (Profile.json), as '{"memorySaver":"off"}':
    # with Memory Saver on, the heaviest of many tabs are soon unloaded.
    [string]$Settings,
    [string[]]$Pages,
    [ValidateRange(1, 200)] [int]$Tabs = 20,
    [ValidateRange(1, 120)] [int]$SecondsPerTab = 8,
    [int[]]$After = @(30, 120, 420),
    # The window in screen pixels: the layers of a page cost by its size.
    [int]$Width = 1600,
    [int]$Height = 1000,
    [string]$Output,
    [switch]$KeepOpen
)
$ErrorActionPreference = 'Stop'
if (!$Pages) {
    $Pages = @(
        'https://en.wikipedia.org/wiki/Web_browser', 'https://github.com/WebKit/WebKit', 'https://www.bbc.com/news',
        'https://stackoverflow.com/questions', 'https://www.theguardian.com/international', 'https://developer.mozilla.org/en-US/docs/Web/CSS',
        'https://www.reddit.com/r/programming/', 'https://www.youtube.com/', 'https://www.nytimes.com/', 'https://www.imdb.com/',
        'https://news.ycombinator.com/', 'https://www.amazon.com/', 'https://www.cnn.com/', 'https://arstechnica.com/',
        'https://www.apple.com/', 'https://www.microsoft.com/', 'https://www.theverge.com/', 'https://weather.com/',
        'https://www.ebay.com/', 'https://www.espn.com/')
}
$edge = $Browser -eq 'edge'
if ($edge) {
    $Browser = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
    if (!$ProfileDirectory) { $ProfileDirectory = Join-Path $env:TEMP 'summit-tab-memory-edge' }
}
if (!$ProfileDirectory) { throw 'Name the test profile with -ProfileDirectory.' }
$ProfileDirectory = [IO.Path]::GetFullPath($ProfileDirectory)
if ($ProfileDirectory.TrimEnd('\') -in (Join-Path $env:LOCALAPPDATA 'Summit'), (Join-Path $env:LOCALAPPDATA 'Microsoft\Edge\User Data')) {
    throw 'That is an everyday profile. Use one for tests.'
}
if (Test-Path $ProfileDirectory) { Remove-Item -Recurse -Force $ProfileDirectory }
if ($Settings) {
    New-Item -ItemType Directory -Force $ProfileDirectory | Out-Null
    $written = [ordered]@{ version = 1; windows = @(); bookmarks = @(); history = @() }
    foreach ($setting in (ConvertFrom-Json $Settings).PSObject.Properties) { $written[$setting.Name] = $setting.Value }
    [IO.File]::WriteAllText((Join-Path $ProfileDirectory 'Profile.json'), (ConvertTo-Json $written -Depth 20))
}

function Get-Family([int]$root) {
    $all = Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name, CreationDate
    $family = @($all | Where-Object ProcessId -eq $root)
    for ($i = 0; $i -lt $family.Count; ++$i) {
        $parent = $family[$i]
        # A process id can be used again: a child is younger than its parent.
        $family += @($all | Where-Object { $_.ParentProcessId -eq $parent.ProcessId -and $_.ProcessId -ne $root -and $_.CreationDate -ge $parent.CreationDate })
    }
    $family
}

function Get-Sample([int]$root, [int]$seconds) {
    $family = @(Get-Family $root)
    $ids = @{}
    foreach ($process in $family) { $ids[[int]$process.ProcessId] = $process.Name }
    $counters = @(Get-CimInstance Win32_PerfRawData_PerfProc_Process -Property IDProcess, WorkingSetPrivate, PrivateBytes |
        Where-Object { $ids.ContainsKey([int]$_.IDProcess) })
    $gpu = 0
    try {
        foreach ($item in (Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory)) {
            if ($item.Name -match '^pid_(\d+)_' -and $ids.ContainsKey([int]$Matches[1])) { $gpu += $item.DedicatedUsage + $item.SharedUsage }
        }
    } catch { $gpu = 0 }
    [pscustomobject][ordered]@{
        Label = $Label; Tabs = $Tabs; AfterSeconds = $seconds; Processes = $counters.Count
        PrivateMiB = [int](($counters | Measure-Object WorkingSetPrivate -Sum).Sum / 1MB)
        CommitMiB = [int](($counters | Measure-Object PrivateBytes -Sum).Sum / 1MB)
        GpuMiB = [int]($gpu / 1MB)
        FreeMiB = [int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 1KB)
        ByName = (@($counters | Group-Object { $ids[[int]$_.IDProcess] } | ForEach-Object {
            '{0} x{1} {2}' -f $_.Name, $_.Count, [int](($_.Group | Measure-Object WorkingSetPrivate -Sum).Sum / 1MB) }) -join ', ')
        Details = @($counters | Sort-Object WorkingSetPrivate -Descending | ForEach-Object {
            [ordered]@{ id = $_.IDProcess; name = $ids[[int]$_.IDProcess]; privateMiB = [math]::Round($_.WorkingSetPrivate / 1MB, 1); commitMiB = [math]::Round($_.PrivateBytes / 1MB, 1) } })
    }
}

[string[]]$common = if ($edge) { @("--user-data-dir=`"$ProfileDirectory`"", '--no-first-run', '--no-default-browser-check') } else { @('--no-first-run') }
if (!('TabMemoryWindow' -as [type])) {
    Add-Type 'using System; using System.Runtime.InteropServices; public static class TabMemoryWindow {
        [DllImport("user32")] public static extern bool ShowWindow(IntPtr window, int how);
        [DllImport("user32")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags); }'
}
$root = $null
for ($i = 0; $i -lt $Tabs; ++$i) {
    $url = $Pages[$i % $Pages.Count]
    $started = Start-Process -FilePath $Browser -ArgumentList ($common + "`"$url`"") -PassThru
    if (!$root) {
        $root = $started
        Start-Sleep -Seconds 6
        $root.Refresh()
        $null = [TabMemoryWindow]::ShowWindow($root.MainWindowHandle, 9)
        if (![TabMemoryWindow]::SetWindowPos($root.MainWindowHandle, [IntPtr]::Zero, 40, 40, $Width, $Height, 0x14)) { throw 'The browser has no window. Does it ask something?' }
    }
    Start-Sleep -Seconds $SecondsPerTab
    if ($root.HasExited) { throw 'The browser ended, or gave its page to one that was open already.' }
    if ($i -eq 0 -and @(Get-Family $root.Id).Count -lt 3) { throw 'The browser has no page. Does it ask something?' }
}
$samples = @()
$clock = [Diagnostics.Stopwatch]::StartNew()
foreach ($seconds in $After) {
    Start-Sleep -Milliseconds ([Math]::Max(0, $seconds * 1000 - $clock.ElapsedMilliseconds))
    $sample = Get-Sample $root.Id $seconds
    $samples += $sample
    $sample | Select-Object * -ExcludeProperty Details
}
if ($Output) { ConvertTo-Json -InputObject @($samples) -Depth 5 | Set-Content -Encoding utf8 $Output }
if (!$KeepOpen) {
    $family = @(Get-Family $root.Id)
    $null = $root.CloseMainWindow()
    if (!$root.WaitForExit(8000)) { foreach ($process in $family) { Stop-Process -Id $process.ProcessId -Force -ErrorAction SilentlyContinue } }
    # Edge can go on in the background: end what still uses the test profile.
    if ($edge) {
        Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($ProfileDirectory) } |
            ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    }
}
