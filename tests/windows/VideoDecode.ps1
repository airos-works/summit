# Sample only the test browser's process tree. Start before loading the
# video and leave the browser open until sampling finishes (#1342).
[CmdletBinding()]
param(
    [Parameter(Mandatory)][int] $BrowserId,
    [ValidateRange(1, 3600)][int] $Seconds = 30
)

$ErrorActionPreference = 'Stop'
$browser = Get-Process -Id $BrowserId
$null = $browser.Handle
# Get-Counter resolves wildcards when it starts. Open a new query for each
# interval to see engines created after playback begins.
for ($i = 0; $i -lt $Seconds; ++$i) {
    $sample = Get-Counter '\GPU Engine(*)\Utilization Percentage' -SampleInterval 1 -MaxSamples 1 `
        -ErrorAction SilentlyContinue -ErrorVariable counterErrors
    # An engine can disappear during the interval. Keep valid counters
    # from that sample and explicitly mark an unusable interval.
    if (!$sample) {
        [pscustomobject]@{
            Time = (Get-Date).ToString('o')
            Engine = ''
            Status = 'unavailable'
            Percent = $null
        }
        Write-Warning "$counterErrors"
        continue
    }
    if ($browser.HasExited) { throw 'The test browser exited during sampling' }
    $processes = Get-CimInstance Win32_Process -Property ProcessId,ParentProcessId
    $tree = @{}
    $tree[$BrowserId] = $true
    do {
        $before = $tree.Count
        foreach ($process in $processes) {
            if ($tree.ContainsKey([int]$process.ParentProcessId)) {
                $tree[[int]$process.ProcessId] = $true
            }
        }
    } while ($before -lt $tree.Count)

    # Preserve the adapter, engine, PID and status. A missing counter
    # or a disappearing process is different from a valid zero.
    $found = $false
    foreach ($counter in $sample.CounterSamples) {
        if ($counter.InstanceName -match '^pid_(\d+)_.*_engtype_videodecode$' -and
            $tree.ContainsKey([int]$Matches[1])) {
            $found = $true
            [pscustomobject]@{
                Time = $sample.Timestamp.ToString('o')
                Engine = $counter.InstanceName
                Status = $counter.Status
                Percent = if ($counter.Status -in 0, 1) { $counter.CookedValue }
            }
        }
    }
    if (!$found) {
        [pscustomobject]@{
            Time = $sample.Timestamp.ToString('o')
            Engine = ''
            Status = if ($counterErrors) { 'unavailable' } else { 'missing' }
            Percent = $null
        }
    }
}
