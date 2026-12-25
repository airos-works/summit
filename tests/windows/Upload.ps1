# Choose a file for a page through Windows' own dialog (#996). Window messages
# do the clicking: a background session has the windows, but doesn't show them.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Summit,  # the launcher
    [Parameter(Mandatory)] [string]$Server,  # serve.py
    [Parameter(Mandatory)] [string]$Log      # its output
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Windows.ps1"
function Get-Report([string]$Test) {
    Get-Content $Log | ConvertFrom-Json | Where-Object { $_.run -eq $run -and $_.test -eq $Test } | Select-Object -First 1
}
$run = [guid]::NewGuid().ToString('N')
$file = Join-Path $env:TEMP "summit-upload-$run.txt"
[IO.File]::WriteAllText($file, "upload $run")
$browser = $null
try {
    # The first setup would be a second dialog here. FirstSetup.ps1 looks at it.
    Start-Process $Summit -ArgumentList ('--no-first-run "' + "$Server/upload.html?run=$run" + '"')
    $browser = Wait-ForBrowser $Summit
    $null = Wait-For 'page' { Get-Report 'upload-ready' }
    $view = Wait-For 'page view' {
        $window = [BrowserWindows]::Top($browser.Id, 'SummitBrowserWindow')
        $child = [BrowserWindows]::Child($window, 'WebKit2WebViewWindowClass')
        if ($child -ne [IntPtr]::Zero) { $child }
    }
    $at = [IntPtr]((200 -shl 16) -bor 200)
    $null = [BrowserWindows]::PostMessageW($view, 0x0200, [IntPtr]::Zero, $at) # move, press, release
    $null = [BrowserWindows]::PostMessageW($view, 0x0201, [IntPtr]1, $at)
    $null = [BrowserWindows]::PostMessageW($view, 0x0202, [IntPtr]::Zero, $at)
    $null = Wait-For 'file dialog' { [BrowserWindows]::Top($browser.Id, '#32770') -ne [IntPtr]::Zero }
    # The dialog fills its fields after it opened, and may refuse the name until
    # then with a message: again until it has gone.
    $null = Wait-For 'answer of the file dialog' {
        $dialog = [BrowserWindows]::Top($browser.Id, '#32770')
        if ($dialog -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 500
        $edit = [BrowserWindows]::Child($dialog, 'Edit')
        if ($edit -ne [IntPtr]::Zero) {
            [BrowserWindows]::Type($edit, $file)
            $null = [BrowserWindows]::PostMessageW($dialog, 0x0111, [IntPtr]1, [IntPtr]::Zero) # Open
            Start-Sleep -Milliseconds 500
        } else { $null = [BrowserWindows]::PostMessageW($dialog, 0x0111, [IntPtr]1, [IntPtr]::Zero) } # OK
    }
    $got = Wait-For 'chosen file' { Get-Report 'upload' }
    if ($got.value.name -cne (Split-Path $file -Leaf) -or $got.value.text -cne "upload $run") { throw "The page got another file: $($got.value | ConvertTo-Json -Compress)" }
    Close-Browser 'the upload'
    'A page got the file that was chosen in the dialog.'
} finally {
    if ($browser -and !$browser.HasExited) { $browser.Kill() }
    Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
}
