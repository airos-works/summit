<#
.SYNOPSIS
Train a profile for Summit's Windows engine (profile-guided optimization).

.DESCRIPTION
Runs an instrumented build (native-build.ps1 -Pgo generate, staged with
-Step stage) through Speedometer 3.1, then merges the counters its DLLs wrote
(wtf/win/SummitPGOWriter.h) into one .profdata for native-build.ps1 -Pgo, or
for CI. The profile depends only on the source and the compiler, not on the
host: one trained here serves the Linux cross-build of the same revision with
the same clang.

Summit allows one instance per user (Local\SummitBrowser): this quits a
running Summit first, and the instrumented build runs in your normal profile.
JavaScriptCore runs with one GC marker, as Summit for Android trains
(docs/android.md): with several, the markers and the main thread can spin in
the profiling runtime's indirect-call counters.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tools\windows\pgo-train.ps1 -Exe C:\sw\run-pgogen\Summit.exe -Speedometer C:\src\speedometer-3.1 -Out C:\sw\pgo\summit-windows-x64-20261216.profdata
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    # A checkout of https://github.com/WebKit/Speedometer at release/3.1.
    [Parameter(Mandatory)][string]$Speedometer,
    [Parameter(Mandatory)][string]$Out,
    [int]$Runs = 2,
    [string]$Llvm = $(if ($env:SUMMIT_LLVM) { $env:SUMMIT_LLVM } else { 'C:\sw\tools\llvm' }),
    [int]$TimeoutSec = 1800
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
$python = @(Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Where-Object { $_.Source -notmatch 'WindowsApps' })
$python = if ($python.Count) { $python[0].Source } else { "$env:LOCALAPPDATA\Programs\Python\Python313\python.exe" }
$counters = Join-Path ([IO.Path]::GetTempPath()) "summit-pgo-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $counters | Out-Null

function Stop-Summit {
    Get-Process Summit -ErrorAction SilentlyContinue | ForEach-Object { [void]$_.CloseMainWindow() }
    $deadline = (Get-Date).AddSeconds(60)
    while ((Get-Process Summit, WebKitWebProcess, WebKitGPUProcess, WebKitNetworkProcess -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 500
    }
    if (Get-Process Summit -ErrorAction SilentlyContinue) { throw 'Summit did not quit' }
}

Stop-Summit
$saved = @{}
foreach ($pair in @(@('SUMMIT_PGO_DIR', $counters), @('JSC_numberOfGCMarkers', '1'))) {
    $saved[$pair[0]] = [Environment]::GetEnvironmentVariable($pair[0], 'Process')
    [Environment]::SetEnvironmentVariable($pair[0], $pair[1], 'Process')
}
try {
    for ($run = 1; $run -le $Runs; $run++) {
        # A fresh port per run: a fresh origin, and restored tabs from an
        # earlier run never reach a live server.
        $port = Get-Random -Minimum 20000 -Maximum 40000
        $results = Join-Path $counters "run$run"
        $server = Start-Process -FilePath $python -PassThru -WindowStyle Hidden `
            -ArgumentList @('-I', "$repo\tools\bench\serve-speedometer.py", '--source', $Speedometer, '--port', $port, '--out-dir', $results) `
            -RedirectStandardOutput "$counters\server$run.log" -RedirectStandardError "$counters\server$run.err"
        try {
            Start-Sleep -Seconds 2
            Start-Process $Exe -ArgumentList "http://127.0.0.1:$port/?startAutomatically=true"
            $deadline = (Get-Date).AddSeconds($TimeoutSec)
            while (-not (Test-Path "$results\result.json") -and -not (Test-Path "$results\error.json")) {
                if ((Get-Date) -gt $deadline) { throw "Speedometer run $run did not finish" }
                Start-Sleep -Seconds 5
            }
            if (Test-Path "$results\error.json") { throw "Speedometer run $run failed: $(Get-Content "$results\error.json" -Raw)" }
            $score = (Get-Content "$results\result.json" -Raw | ConvertFrom-Json).payload.score.mean
            Write-Host "run $run`: Speedometer $score (instrumented)"
        } finally {
            Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
        }
    }
    # Each DLL writes its counters every 10 seconds.
    Start-Sleep -Seconds 25
    Stop-Summit
} finally {
    foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name], 'Process') }
}

$raw = @(Get-ChildItem $counters -Filter '*.profraw')
if (-not $raw.Count) { throw "No counters in ${counters}: was the build instrumented (native-build.ps1 -Pgo generate)?" }
$raw | Group-Object { ($_.BaseName -split '-', 2)[1] } | ForEach-Object { Write-Host ("{0}: {1} files" -f $_.Name, $_.Count) }
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
& "$Llvm\bin\llvm-profdata.exe" merge -o $Out @($raw.FullName)
if ($LASTEXITCODE) { throw "llvm-profdata exited with $LASTEXITCODE" }
& "$Llvm\bin\llvm-profdata.exe" show $Out | Select-Object -Last 6
Write-Host "Profile: $Out ($([int]((Get-Item $Out).Length / 1MB)) MB); counters in $counters"
