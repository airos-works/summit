# Run interactively in a test profile. The launches add history entries and,
# if enabled, tabs to restore. The browser must be closed before each sample.
[CmdletBinding()]
param(
    [ValidateRange(1, 30)] [int]$Samples = 5,
    [ValidatePattern('^[a-zA-Z0-9_-]{1,48}$')] [string]$Run = [guid]::NewGuid().ToString('N'),
    [ValidatePattern('^http://(10\.0\.2\.2|127\.0\.0\.1|localhost):[0-9]+$')] [string]$Server = 'http://10.0.2.2:18993'
)
$ErrorActionPreference = 'Stop'
$launcher = Join-Path $env:LOCALAPPDATA 'Programs\Summit\Summit.exe'
for ($i = 1; $i -le $Samples; ++$i) {
    if (Get-Process -Name Summit -ErrorAction SilentlyContinue) {
        throw 'Close Summit before timing startup.'
    }
    $title = "Summit startup $Run $i"
    $start = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
    $url = "$Server/startup.html?run=$Run&iteration=$i&launched=$start"
    Start-Process -FilePath $launcher -ArgumentList ('"' + $url + '"')
    $window = $null
    for ($attempt = 0; $attempt -lt 200; ++$attempt) {
        Start-Sleep -Milliseconds 150
        $window = Get-Process -Name Summit -ErrorAction SilentlyContinue |
            Where-Object { $_.MainWindowTitle.StartsWith($title) } | Select-Object -First 1
        if ($window) { break }
    }
    if (!$window) { throw "No test window for $title. Check the local test server." }
    Start-Sleep -Milliseconds 1500
    $apps = Get-Process -Name 'Summit','WebKit*' -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -and (Split-Path $_.Path) -eq (Split-Path $window.Path) }
    [pscustomobject]@{
        Run = $Run
        Index = $i
        Processes = $apps.Count
        WorkingSetMiB = [int](($apps | Measure-Object WorkingSet64 -Sum).Sum / 1MB)
        PrivateMiB = [int](($apps | Measure-Object PrivateMemorySize64 -Sum).Sum / 1MB)
        CpuSeconds = ($apps | Measure-Object CPU -Sum).Sum
    }
    $window.Refresh()
    if (!$window.MainWindowTitle.StartsWith($title) -or !$window.CloseMainWindow() -or !$window.WaitForExit(12000)) {
        throw "Unable to close the test window for $title."
    }
    Start-Sleep -Milliseconds 1200
}
