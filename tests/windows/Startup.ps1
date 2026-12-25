# Run interactively in a test profile. The launches add history entries and,
# if enabled, tabs to restore. The browser must be closed before each sample.
[CmdletBinding()]
param(
    [ValidateRange(1, 30)] [int]$Samples = 5,
    [ValidatePattern('^[a-zA-Z0-9_-]{1,48}$')] [string]$Run = [guid]::NewGuid().ToString('N'),
    [ValidatePattern('^http://(10\.0\.2\.2|127\.0\.0\.1|localhost):[0-9]+$')] [string]$Server = 'http://10.0.2.2:18993',
    [ValidateRange(1, 32)] [int]$Tabs = 1,
    [ValidateRange(0, 32)] [int]$RestoredTabs = 0,
    [ValidateRange(0, 300)] [int]$IdleSeconds = 0,
    [ValidateRange(0, 300)] [int]$IdleDelaySeconds = 60,
    [switch]$Trace,
    [string]$Launcher = (Join-Path $env:LOCALAPPDATA 'Programs\Summit\Summit.exe')
)
$ErrorActionPreference = 'Stop'
$directory = Join-Path $env:LOCALAPPDATA 'Summit'
if ($RestoredTabs) {
    if ($Tabs -gt 1) { throw 'Choose between opening links and restoring a saved session.' }
    # Only seed an unused test account. Never overwrite an existing profile.
    New-Item -ItemType Directory -Path $directory | Out-Null
    $profilePath = Join-Path $directory 'Profile.json'
    $encoding = [Text.UTF8Encoding]::new($false)
}
$counter = $null
if ($Trace) {
    try {
        $counter = [Diagnostics.PerformanceCounter]::new('PhysicalDisk', 'Disk Read Bytes/sec', '_Total')
        $null = $counter.RawValue
    } catch {
        Write-Warning 'Disk counters unavailable. Record disk activity on the host.'
        $counter = $null
    }
}
for ($i = 1; $i -le $Samples; ++$i) {
    if (Get-Process -Name Summit -ErrorAction SilentlyContinue) {
        throw 'Close Summit before timing startup.'
    }
    $window = $null
    $networkStarts = @{}
    for ($tab = 1; $tab -le $Tabs; ++$tab) {
        $index = ($i - 1) * $Tabs + $tab
        $title = "Summit startup $Run $index "
        $url = "$Server/startup.html?run=$Run&iteration=$index&launched="
        if ($RestoredTabs) {
            $pages = @(@{url = $url + 'LAUNCH_TIME'; title = 'Saved page'})
            for ($j = 1; $j -lt $RestoredTabs; ++$j) {
                $pages += @{url = "$Server/startup.html?run=$Run-bg&iteration=$j"; title = "Background $j"}
            }
            $seed = @{version = 1; history = @(); bookmarks = @(); checkForUpdates = $false
                restoreSession = $true; windows = @(@{selected = 0; tabs = $pages})} |
                ConvertTo-Json -Depth 6 -Compress
        }
        $previous = $env:SUMMIT_STARTUP_TRACE
        if ($Trace) { $env:SUMMIT_STARTUP_TRACE = '1' }
        try {
            if ($tab -eq 1 -and $counter) { $before = $counter.RawValue }
            $start = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
            if ($tab -eq 1) { $launched = $start }
            if ($RestoredTabs) {
                [IO.File]::WriteAllText($profilePath, $seed.Replace('LAUNCH_TIME', [string]$start), $encoding)
                Start-Process -FilePath $Launcher -ArgumentList '--no-first-run'
            } else {
                Start-Process -FilePath $Launcher -ArgumentList ('--no-first-run "' + $url + $start + '"')
            }
        } finally {
            $env:SUMMIT_STARTUP_TRACE = $previous
        }
        for ($attempt = 0; $attempt -lt 600; ++$attempt) {
            Start-Sleep -Milliseconds 150
            # A network process may be replaced before the first page is
            # ready. Sampling only the final processes hides that interval.
            if ($Trace -and $tab -eq 1) {
                foreach ($process in (Get-Process WebKitNetworkProcess -ErrorAction SilentlyContinue)) {
                    if ($networkStarts.ContainsKey($process.Id)) { continue }
                    $created = $process.StartTime
                    $path = $process.Path
                    if (!$created -or !$path) { continue }
                    $ms = ([DateTimeOffset]$created).ToUnixTimeMilliseconds() - $launched
                    if ($ms -ge 0) {
                        $networkStarts[$process.Id] = @{Directory = Split-Path $path; CreatedMs = $ms}
                    }
                }
            }
            $shown = Get-Process -Name Summit -ErrorAction SilentlyContinue |
                Where-Object { $_.MainWindowTitle.StartsWith($title) } | Select-Object -First 1
            if ($shown) { break }
        }
        if (!$shown) { throw "No test window for $title. Check the local test server." }
        if ($window -and $window.Id -ne $shown.Id) { throw "The launcher opened another browser." }
        $window = $shown
        if ($tab -eq 1 -and $counter) { $bytes = $counter.RawValue - $before }
    }
    Start-Sleep -Milliseconds 1500
    $apps = Get-Process -Name 'Summit','WebKit*' -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -and (Split-Path $_.Path) -eq (Split-Path $window.Path) }
    $row = [ordered]@{
        Run = $Run
        Index = $i
        Tabs = [Math]::Max($RestoredTabs, $Tabs)
        Processes = $apps.Count
        WorkingSetMiB = [int](($apps | Measure-Object WorkingSet64 -Sum).Sum / 1MB)
        PrivateMiB = [int](($apps | Measure-Object PrivateMemorySize64 -Sum).Sum / 1MB)
        CpuSeconds = ($apps | Measure-Object CPU -Sum).Sum
    }
    if ($IdleSeconds) {
        # Content blocking can still be indexing its lists during startup.
        Start-Sleep -Seconds $IdleDelaySeconds
        $beforeIdle = @(Get-Process -Name 'Summit','WebKit*' -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -and (Split-Path $_.Path) -eq (Split-Path $window.Path) })
        $cpuAtRest = ($beforeIdle | Measure-Object CPU -Sum).Sum
        $row.IdleDelaySeconds = $IdleDelaySeconds
        # Compare the same browser and helper processes at both ends.
        # Drop a sample if a helper exits, starts or is replaced.
        $watch = [Diagnostics.Stopwatch]::StartNew()
        Start-Sleep -Seconds $IdleSeconds
        $after = @(Get-Process -Name 'Summit','WebKit*' -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -and (Split-Path $_.Path) -eq (Split-Path $window.Path) })
        $watch.Stop()
        if (!$beforeIdle.Count -or !$after.Count -or (Compare-Object @($beforeIdle.Id) @($after.Id))) {
            Write-Warning 'Process set changed during the idle interval. Omitting the idle sample.'
        } else {
            $cpu = ($after | Measure-Object CPU -Sum).Sum - $cpuAtRest
            $row.IdleProcesses = $after.Count
            $row.IdleSeconds = [Math]::Round($watch.Elapsed.TotalSeconds, 3)
            $row.IdleCpuPercentOfOneCore = [Math]::Round(100 * $cpu / $watch.Elapsed.TotalSeconds, 2)
            $row.IdlePrivateMiB = [Math]::Round(($after | Measure-Object PrivateMemorySize64 -Sum).Sum / 1MB, 1)
            $row.IdleWorkingSetMiB = [Math]::Round(($after | Measure-Object WorkingSet64 -Sum).Sum / 1MB, 1)
        }
    }
    if ($Trace) {
        if ($counter) { $row.SystemReadMiB = [Math]::Round($bytes / 1MB, 1) }
        $appDirectory = Split-Path $window.Path
        $starts = @($networkStarts.Values | Where-Object { $_.Directory -eq $appDirectory } |
            Sort-Object { $_.CreatedMs })
        $row.NetworkProcessesObserved = $starts.Count
        if ($starts.Count) { $row.FirstNetworkCreatedMs = $starts[0].CreatedMs }
        foreach ($app in ($apps | Sort-Object StartTime)) {
            $field = $app.ProcessName + 'CreatedMs'
            if ($row.Contains($field)) { continue }
            $row[$field] =
                ([DateTimeOffset]$app.StartTime).ToUnixTimeMilliseconds() - $launched
        }
        $file = Join-Path $directory ("Startup-" + $window.Id + ".txt")
        if (Test-Path $file) {
            $created = $window.StartTime.ToFileTimeUtc()
            $last = $created
            $stage = 0
            $lines = @(Get-Content $file)
            foreach ($mark in $lines[0].Trim().Split(' ')) {
                $name = @('LoaderCrtMs', 'ProfileMs', 'ContextGraphicsMs', 'ServicesMs', 'WindowMs')[$stage++]
                $row[$name] = [Math]::Round(([long]$mark - $last) / 10000, 1)
                $last = [long]$mark
            }
            # Since the process started (#599): the restored page's web and
            # network processes, then the first navigation's policy and when
            # it went ahead with the content blocker's lists.
            if ($lines.Count -gt 1) {
                $marks = @($lines[1].Trim().Split(' ') | ForEach-Object { [long]$_ })
                $names = @('WebProcessStartedMs', 'NetworkProcessStartedMs', 'FirstNavigationMs', 'NavigationGoesAheadMs')
                for ($k = 0; $k -lt [Math]::Min($marks.Count, $names.Count); ++$k) {
                    if ($marks[$k]) { $row[$names[$k]] = [Math]::Round(($marks[$k] - $created) / 10000, 1) }
                }
                if ($marks.Count -ge 4 -and $marks[2] -and $marks[3]) {
                    $row.NavigationHeldMs = [Math]::Round(($marks[3] - $marks[2]) / 10000, 1)
                }
            }
            Remove-Item -LiteralPath $file
        }
    }
    [pscustomobject]$row
    $window.Refresh()
    if (!$window.MainWindowTitle.StartsWith($title) -or !$window.CloseMainWindow() -or !$window.WaitForExit(30000)) {
        throw "Unable to close the test window for $title."
    }
    Start-Sleep -Milliseconds 1200
}
if ($counter) { $counter.Dispose() }
