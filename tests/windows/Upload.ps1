# Choose a file for a page through Windows' own dialog (#996). Window messages
# do the clicking: a background session has the windows, but doesn't show them.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Summit,  # the launcher
    [Parameter(Mandatory)] [string]$Server,  # serve.py
    [Parameter(Mandatory)] [string]$Log      # its output
)
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class UploadWindows {
    delegate bool Each(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(Each each, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, Each each, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageW(IntPtr window, uint message, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
    static bool Is(IntPtr window, string name) {
        var text = new StringBuilder(256);
        GetClassNameW(window, text, text.Capacity);
        return text.ToString() == name;
    }
    public static IntPtr Top(uint process, string name) {
        var found = IntPtr.Zero;
        EnumWindows((window, data) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == process && Is(window, name)) found = window;
            return found == IntPtr.Zero;
        }, IntPtr.Zero);
        return found;
    }
    public static IntPtr Child(IntPtr parent, string name) {
        var found = IntPtr.Zero;
        if (parent != IntPtr.Zero) EnumChildWindows(parent, (window, data) => {
            if (Is(window, name)) found = window;
            return found == IntPtr.Zero;
        }, IntPtr.Zero);
        return found;
    }
    public static void Type(IntPtr edit, string text) { SendMessageW(edit, 0x000C, IntPtr.Zero, text); }
}
'@
function Wait-For([string]$What, [scriptblock]$Ready) {
    for ($i = 0; $i -lt 300; ++$i) {
        $value = & $Ready
        if ($value) { return $value }
        if ($script:browser -and $script:browser.HasExited) { throw "Summit ended ($($script:browser.ExitCode)) before $What." }
        Start-Sleep -Milliseconds 100
    }
    throw "No $What after 30 seconds."
}
function Get-Report([string]$Test) {
    Get-Content $Log | ConvertFrom-Json | Where-Object { $_.run -eq $run -and $_.test -eq $Test } | Select-Object -First 1
}
$run = [guid]::NewGuid().ToString('N')
$file = Join-Path $env:TEMP "summit-upload-$run.txt"
[IO.File]::WriteAllText($file, "upload $run")
$browser = $null
try {
    Start-Process $Summit -ArgumentList ('"' + "$Server/upload.html?run=$run" + '"')
    $folder = Split-Path $Summit
    $browser = Wait-For 'browser' { Get-Process -Name Summit -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$folder\app-*" } | Select-Object -First 1 }
    $null = $browser.Handle # keeps the exit code readable
    $null = Wait-For 'page' { Get-Report 'upload-ready' }
    $view = Wait-For 'page view' {
        $window = [UploadWindows]::Top($browser.Id, 'SummitBrowserWindow')
        $child = [UploadWindows]::Child($window, 'WebKit2WebViewWindowClass')
        if ($child -ne [IntPtr]::Zero) { $child }
    }
    $at = [IntPtr]((200 -shl 16) -bor 200)
    $null = [UploadWindows]::PostMessageW($view, 0x0200, [IntPtr]::Zero, $at) # move, press, release
    $null = [UploadWindows]::PostMessageW($view, 0x0201, [IntPtr]1, $at)
    $null = [UploadWindows]::PostMessageW($view, 0x0202, [IntPtr]::Zero, $at)
    $null = Wait-For 'file dialog' { [UploadWindows]::Top($browser.Id, '#32770') -ne [IntPtr]::Zero }
    # The dialog fills its fields after it opened: again until it has gone.
    $null = Wait-For 'answer of the file dialog' {
        $dialog = [UploadWindows]::Top($browser.Id, '#32770')
        if ($dialog -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 500
        $edit = [UploadWindows]::Child($dialog, 'Edit')
        if ($edit -ne [IntPtr]::Zero) {
            [UploadWindows]::Type($edit, $file)
            $null = [UploadWindows]::PostMessageW($dialog, 0x0111, [IntPtr]1, [IntPtr]::Zero) # Open
            Start-Sleep -Milliseconds 500
        }
    }
    $got = Wait-For 'chosen file' { Get-Report 'upload' }
    if ($got.value.name -cne (Split-Path $file -Leaf) -or $got.value.text -cne "upload $run") { throw "The page got another file: $($got.value | ConvertTo-Json -Compress)" }
    $null = [UploadWindows]::PostMessageW([UploadWindows]::Top($browser.Id, 'SummitBrowserWindow'), 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) # close
    if (!$browser.WaitForExit(30000) -or $browser.ExitCode -ne 0) { throw 'Summit did not close after the upload.' }
    'A page got the file that was chosen in the dialog.'
} finally {
    if ($browser -and !$browser.HasExited) { $browser.Kill() }
    Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
}
