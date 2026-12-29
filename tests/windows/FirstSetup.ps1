# The first setup (#945) opens in a new profile, takes the recommended settings
# and does not come again.
[CmdletBinding()]
param([Parameter(Mandatory)] [string]$Summit) # the launcher
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Windows.ps1"
$dialog = { [BrowserWindows]::Top($script:browser.Id, '#32770') }
$browser = $null
try {
    Start-Process $Summit
    $browser = Wait-ForBrowser $Summit
    $null = Wait-For 'first setup' { (& $dialog) -ne [IntPtr]::Zero }
    if ([BrowserWindows]::Text((& $dialog)) -cne 'Set up Summit') { throw "Another dialog came first:`n   $([BrowserWindows]::All($browser.Id))" }
    $null = [BrowserWindows]::PostMessageW((& $dialog), 0x0111, [IntPtr]1, [IntPtr]::Zero) # Use recommended settings
    $null = Wait-For 'end of the first setup' { (& $dialog) -eq [IntPtr]::Zero }
    Close-Browser 'the first setup'
    $browser = $null
    Start-Process $Summit
    $browser = Wait-ForBrowser $Summit
    $null = Wait-For 'window' { [BrowserWindows]::Top($browser.Id, 'SummitBrowserWindow') -ne [IntPtr]::Zero }
    Start-Sleep -Seconds 5
    if ((& $dialog) -ne [IntPtr]::Zero) { throw "A dialog came at the second start:`n   $([BrowserWindows]::All($browser.Id))" }
    Close-Browser 'the second start'
    'The first setup came once, and closed.'
} finally {
    if ($browser -and !$browser.HasExited) { $browser.Kill() }
}
