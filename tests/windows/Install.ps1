# End-to-end check for a clean Windows account. Never replace an existing install.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$BuildDirectory,
    [Parameter(Mandatory)] [ValidatePattern('^0\.1\.[0-9]+\.[0-9]+$')] [string]$Version
)
$ErrorActionPreference = 'Stop'
$install = Join-Path $env:LOCALAPPDATA 'Programs\Summit'
$profileRoot = Join-Path $env:LOCALAPPDATA 'Summit'
$key = 'HKCU:\Software\airOS\Summit'
if ((Test-Path $install) -or (Test-Path $key) -or (Test-Path $profileRoot)) {
    throw 'Run the installer test in a clean Windows account.'
}
$name = "Summit-$Version-x64-Setup.exe"
$setup = Join-Path $BuildDirectory $name
$verified = & "$PSScriptRoot\..\..\tools\windows\Test-Installer.ps1" -BuildDirectory $BuildDirectory -Version $Version
# Check the actual NSIS version resource against the SignPath restrictions
# even on unsigned preview builds.
[xml]$config = Get-Content -LiteralPath "$PSScriptRoot\..\..\windows\SignPath.xml" -Raw
$pe = $config.'artifact-configuration'.'zip-file'.'pe-file'
$info = (Get-Item -LiteralPath $setup).VersionInfo
if ($name -cne $pe.path.Replace('${version}', $Version) -or
    $info.ProductName -cne $pe.'product-name' -or $info.CompanyName -cne $pe.'company-name' -or
    $info.ProductVersion -cne $pe.'product-version'.Replace('${version}', $Version) -or
    $info.FileVersion -cne $pe.'file-version'.Replace('${version}', $Version)) {
    throw 'Setup metadata does not match the SignPath artifact configuration.'
}
$hash = $verified.Hash
$watch = [Diagnostics.Stopwatch]::StartNew()
$process = Start-Process -FilePath $setup -ArgumentList '/S' -Wait -PassThru
$watch.Stop()
if ($process.ExitCode -ne 0 -or (Get-ItemProperty $key).Version -ne $Version) {
    throw "Setup failed ($($process.ExitCode))."
}
# Exercise the quoted argument and trailing space Windows PowerShell can supply.
function Test-Runtime([int]$Expected) {
    $runtime = Start-Process "$install\app-$Version\Summit.exe" -ArgumentList '"--check-runtime" ' -PassThru
    if (!$runtime.WaitForExit(150000)) {
        $runtime.Kill()
        throw 'The runtime check did not exit.'
    }
    if ($runtime.ExitCode -ne $Expected) { throw "Unexpected runtime status $($runtime.ExitCode)." }
    if (Test-Path $profileRoot) { throw 'The runtime check opened a profile.' }
}
$helper = "$install\app-$Version\WebKitNetworkProcess.exe"
Move-Item $helper "$helper.hold"
try {
    Test-Runtime 1
} finally {
    Move-Item "$helper.hold" $helper
}
Test-Runtime 0
# Verify the shell integration without making Summit the user's default.
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'Summit.lnk'
$appsKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Summit'
$entry = Get-ItemProperty $appsKey
# The package brings the content blocker's lists compiled, or Setup made them (#802).
if (!(Test-Path "$install\app-$Version\content-blocker\Prepared\settings.json") -or
    !(Get-ChildItem "$install\app-$Version\content-blocker\Prepared\Store" -Filter 'ContentRuleList-*')) {
    throw 'The content blocker has no compiled lists.'
}
if (!(Test-Path $shortcut) -or $entry.DisplayVersion -ne $Version -or
    $entry.InstallLocation -ne $install -or $entry.QuietUninstallString -ne ('"' + $install + '\Uninstall.exe" /S')) {
    throw 'Start menu or Installed Apps registration failed.'
}
$handler = 'HKCU:\Software\Classes\SummitHTML'
$capabilities = (Get-ItemProperty 'HKCU:\Software\RegisteredApplications').Summit
$files = Get-ItemProperty "HKCU:\$capabilities\FileAssociations"
$urls = Get-ItemProperty "HKCU:\$capabilities\URLAssociations"
if ($files.'.htm' -ne 'SummitHTML' -or $files.'.html' -ne 'SummitHTML' -or
    $files.'.xhtml' -ne 'SummitHTML' -or $files.'.mhtml' -ne 'SummitHTML' -or $files.'.mht' -ne 'SummitHTML' -or
    $files.'.svg' -ne 'SummitSVG' -or $files.'.pdf' -ne 'SummitPDF' -or
    $urls.http -ne 'SummitHTML' -or $urls.https -ne 'SummitHTML' -or
    (Get-Item "$handler\shell\open\command").GetValue('') -ne ('"' + $install + '\Summit.exe" "%1"')) {
    throw 'The HTML or web link registration does not use the launcher.'
}
foreach ($kind in 'SummitSVG', 'SummitPDF') {
    if ((Get-Item "HKCU:\Software\Classes\$kind\shell\open\command").GetValue('') -ne ('"' + $install + '\Summit.exe" "%1"')) {
        throw "The $kind registration does not use the launcher."
    }
}
foreach ($exe in 'Summit.exe', "app-$Version\Summit.exe", "app-$Version\SummitUpdate.exe") {
    if ((Get-Item (Join-Path $install $exe)).VersionInfo.FileVersion -ne $Version) {
        throw "Wrong executable version for $exe."
    }
}
$installed = (Get-ChildItem -LiteralPath $install -File -Recurse -Force | Measure-Object Length -Sum).Sum
$summary = @(
    "### Summit $Version on Windows x64"
    ''
    '| Measurement | Result |'
    '| --- | ---: |'
    ('| Download | {0:N1} MiB |' -f ((Get-Item $setup).Length / 1MB))
    ('| Installed files | {0:N1} MiB |' -f ($installed / 1MB))
    ('| Setup | {0:N1} s |' -f $watch.Elapsed.TotalSeconds)
)
# summit-cli as Setup put it there, without Summit's libraries on the PATH.
$cli = "$install\summit-cli.exe"
$answer = @(& $cli --version)
if ($LASTEXITCODE -ne 0 -or $answer -cnotcontains "summit-cli $Version") { throw "summit-cli --version failed ($LASTEXITCODE): $answer" }
$answer = @(& $cli --help)
if ($LASTEXITCODE -ne 0 -or $answer.Count -lt 5) { throw "summit-cli --help failed ($LASTEXITCODE): $answer" }
& $cli no-such-command
if ($LASTEXITCODE -ne 2) { throw "summit-cli took a wrong command ($LASTEXITCODE)." }
& $cli tabs
if ($LASTEXITCODE -ne 3) { throw "summit-cli without a Summit profile ended with $LASTEXITCODE." }
if (Test-Path $profileRoot) { throw 'summit-cli made a profile.' }
$path = $env:PATH
$mode = $env:SUMMIT_GRAPHICS_MODE
$web = $null
try {
    $env:PATH = "$install\app-$Version;$path"
    foreach ($test in 'ProfileTests','HistoryTests','UpdateTests','SignatureTests','MP4AudioTests','AudioTempoTests','PlaybackTimerTests','RunLoopTests',
                        'ExtensionArchiveInstallTests','SyncVaultTests','SyncRecordsTests','SyncPanelTests','SavedDetailsTests') {
        & (Join-Path $BuildDirectory "Tests\$test.exe")
        if ($LASTEXITCODE -ne 0) { throw "$test failed." }
    }
    & (Join-Path $BuildDirectory 'Tests\CommandLineTests.exe') $cli
    if ($LASTEXITCODE -ne 0) { throw 'summit-cli failed against a test server.' }
    $measurements = @(& (Join-Path $BuildDirectory 'Tests\ScaleTests.exe') --bench)
    if ($LASTEXITCODE -ne 0) { throw 'ScaleTests failed.' }
    # Keep each context isolated so its commit and working set stay comparable.
    foreach ($context in 'webkit','jsc') {
        $measurements += & (Join-Path $BuildDirectory 'Tests\ContextBench.exe') $context
        if ($LASTEXITCODE -ne 0) { throw "ContextBench failed for $context." }
    }
    $measurements
    & python (Join-Path $PSScriptRoot '..\sync\run.py') (Join-Path $BuildDirectory 'Tests\SyncServiceTests.exe') `
        "$install\app-$Version\summit-rclone.exe" (Join-Path $BuildDirectory 'Tests\sync-webdav.exe')
    if ($LASTEXITCODE -ne 0) { throw 'Installed Summit Sync helper failed.' }
    foreach ($layout in 0..3) {
        & (Join-Path $BuildDirectory 'Tests\CompactHeapTests.exe') $layout
        if ($LASTEXITCODE -ne 0) { throw "Compact heap layout $layout failed." }
    }
    $env:PATH = $path
    # Explicitly cover the fallback graphics path, regardless of runner GPU.
    $env:SUMMIT_GRAPHICS_MODE = 'local'
    $server = 'http://127.0.0.1:18993'
    $run = [guid]::NewGuid().ToString('N')
    $log = Join-Path $env:TEMP "summit-$run.jsonl"
    $web = Start-Process -FilePath python -WorkingDirectory $PSScriptRoot -ArgumentList 'serve.py .' -PassThru -NoNewWindow -RedirectStandardOutput $log
    for ($i = 0; $i -lt 30; ++$i) {
        if ($web.HasExited) { throw 'The loopback server stopped.' }
        try {
            $null = Invoke-WebRequest "$server/startup.html" -UseBasicParsing -TimeoutSec 2
            break
        } catch {
            if ($i -eq 29) { throw }
            Start-Sleep -Milliseconds 200
        }
    }
    # A background Windows session may not expose the window handle.
    # On success the page POSTs its result and closes its own window.
    foreach ($i in 1..2) {
        $start = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
        $url = "$server/startup.html?run=$run&iteration=$i&launched=$start&smoke=1"
        if ($i -eq 2) { $url += '&waitForLink=1' }
        Start-Process "$install\Summit.exe" -ArgumentList ('"' + $url + '"')
        $browser = $null
        for ($attempt = 0; !$browser -and $attempt -lt 100; ++$attempt) {
            Start-Sleep -Milliseconds 100
            $browser = Get-Process -Name Summit -ErrorAction SilentlyContinue |
                Where-Object { $_.Path -eq "$install\app-$Version\Summit.exe" } | Select-Object -First 1
        }
        if (!$browser) { throw "The launcher did not start app-$Version." }
        # Keep the process handle open so Windows PowerShell can read the
        # exit code after this child of the launcher has gone away.
        $null = $browser.Handle
        if ($i -eq 2) {
            # Open a link through the stable launcher while the browser is
            # already running. The new tab must see the first tab's storage.
            $ready = $false
            for ($attempt = 0; $attempt -lt 300 -and !$browser.HasExited; ++$attempt) {
                if (Select-String -Path $log -Pattern '"index": 2,' -Quiet) { $ready = $true; break }
                Start-Sleep -Milliseconds 100
            }
            if (!$ready) { throw 'The running browser did not report its second launch.' }
            $start = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
            $url = "$server/startup.html?run=$run&iteration=3&launched=$start&smoke=1"
            $link = Start-Process "$install\Summit.exe" -ArgumentList ('"' + $url + '"') -PassThru
            if (!$link.WaitForExit(10000) -or $link.ExitCode -ne 0 -or $browser.HasExited) {
                throw 'The launcher failed to pass a link to the running browser.'
            }
        }
        if (!$browser.WaitForExit(45000) -or $browser.ExitCode -ne 0) {
            Get-Process -Name 'Summit*','WebKit*' -ErrorAction SilentlyContinue | Format-Table Id,Name,MainWindowTitle | Out-Host
            throw "Launch $i failed to render or close."
        }
        $result = Get-Content $log | ConvertFrom-Json |
            Where-Object { $_.run -eq $run -and $_.test -eq 'launch' -and $_.value.index -eq $i }
        if (!$result) { throw "Missing page result for launch $i." }
        $expected = if ($i -eq 1) { 'file' } else { 'mse' }
        $codec = if ($i -eq 1) { 'Opus' } else { 'fLaC' }
        if ($result.value.video -ne $expected -or ($i -eq 1 -and $result.value.audio -ne 'flac') -or
            $result.value.fragmented -cne $codec -or !$result.value.images) {
            throw "Locale, image, media or timer check failed ($expected) $($result.value.failure)"
        }
        "Verified AVIF, JPEG XL, PNG, JPEG and WebP pixels on launch $i."
        $timers = $result.value.timers
        if (!$timers -or !$timers.earlier) { throw "A microtask inherited the nesting delay of a timer on launch $i." }
        $summary += "| Launch $i to second animation frame | $($result.value.frames) ms |"
        "Played fragmented MP4 audio ($codec) through Media Source."
        $summary += "| Launch $i median delay for a 1 ms timer from a microtask | $($timers.median) ms |"
        "Timers on launch $i overtook $($timers.earlier) of 12 nested timers. Median delay $($timers.median) ms."
        "Launch $i rendered in $($result.value.frames) ms and played H.264 ($expected)."
        if ($i -eq 2) {
            $linked = Get-Content $log | ConvertFrom-Json |
                Where-Object { $_.run -eq $run -and $_.test -eq 'launch' -and $_.value.index -eq 3 }
            if (!$linked) { throw 'The forwarded link did not render.' }
            $summary += "| External link to second animation frame | $($linked.value.frames) ms |"
        }
    }
    & "$PSScriptRoot\FirstSetup.ps1" -Summit "$install\Summit.exe"
    . "$PSScriptRoot\Windows.ps1"
    $browser = $null
    try {
        & python (Join-Path $PSScriptRoot '..\browser\webcheck.py') --windows "$install\Summit.exe"
        $websiteStatus = $LASTEXITCODE
        $browser = Wait-ForBrowser "$install\Summit.exe"
        if ($websiteStatus -ne 0) { throw 'Website checks failed.' }
        Close-Browser 'the website checks'
    } finally {
        if ($browser -and !$browser.HasExited) { $browser.Kill() }
    }
    & "$PSScriptRoot\Upload.ps1" -Summit "$install\Summit.exe" -Server $server -Log $log
} finally {
    $env:PATH = $path
    $env:SUMMIT_GRAPHICS_MODE = $mode
    if ($web -and !$web.HasExited) { $web.Kill() }
}
$profileFile = Join-Path $profileRoot 'Profile.json'
$before = (Get-FileHash $profileFile).Hash
$process = Start-Process -FilePath "$install\Uninstall.exe" -ArgumentList '/S' -Wait -PassThru
if ($process.ExitCode -ne 0 -or (Test-Path $key) -or (Test-Path "$install\Summit.exe") -or (Test-Path $cli) -or
    (Test-Path $appsKey) -or (Test-Path $shortcut) -or (Test-Path $handler) -or
    (Test-Path 'HKCU:\Software\Classes\SummitSVG') -or (Test-Path 'HKCU:\Software\Classes\SummitPDF') -or
    (Test-Path "HKCU:\$capabilities") -or (Get-ItemProperty 'HKCU:\Software\RegisteredApplications').Summit -or
    (Test-Path "$install\app-$Version") -or (Get-FileHash $profileFile).Hash -ne $before) {
    throw 'Uninstall failed or the profile changed.'
}
"Validated $name ($hash)"
if ($env:GITHUB_OUTPUT) {
    "sha256=$hash" >> $env:GITHUB_OUTPUT
    "publisher=$($verified.Publisher)" >> $env:GITHUB_OUTPUT
}
if ($env:GITHUB_STEP_SUMMARY) {
    $summary += @(
        ''
        'Launch times include a loopback page load. The first launch creates a profile and the second reuses it.'
        'These measurements depend on runner load and CPU features.'
        ''
        '~~~text'
    )
    $summary += $measurements
    $summary += '~~~'
    $summary | Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Encoding UTF8
}
