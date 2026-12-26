# Run against an open test window with no sync account (#1325).
param([string]$Instance = '')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Windows.ps1"
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class SyncWheel {
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect bounds);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr window, int x, int y, int width, int height, bool repaint);
    public struct Rect { public int left, top, right, bottom; }
    public static Rect Bounds(IntPtr window) {
        Rect r;
        if (!GetWindowRect(window, out r)) throw new Exception("Missing window");
        return r;
    }
}
'@
$main = [IntPtr]::Zero
foreach ($p in Get-Process Summit) {
    $main = [BrowserWindows]::Top($p.Id, "SummitBrowserWindow$Instance")
    if ($main -ne [IntPtr]::Zero) { $browser = $p; break }
}
if (!$browser) { throw 'Open a test window first.' }
$null = [BrowserWindows]::PostMessageW($main, 0x111, [IntPtr]141, [IntPtr]::Zero) # CloudSync
$dialog = Wait-For 'Summit Sync' {
    $h = [BrowserWindows]::Top($browser.Id, '#32770')
    if ($h -and [BrowserWindows]::Text($h) -eq 'Summit Sync') { $h }
}
try {
    $box = Wait-For 'cloud storage' {
        $h = [BrowserWindows]::Child($dialog, 'ComboBox')
        if ($h -ne [IntPtr]::Zero) { $h }
    }
    # Leave room for the provider, with some of the page below the fold.
    $r = [SyncWheel]::Bounds($dialog)
    $b = [SyncWheel]::Bounds($box)
    $null = [SyncWheel]::MoveWindow($dialog, $r.left, $r.top, ($r.right - $r.left), ($b.bottom - $r.top + 32), $true)
    $b = [SyncWheel]::Bounds($box)
    $index = { [SyncWheel]::SendMessageW($box, 0x147, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32() }
    $before = & $index
    if ($before -lt 0) { throw 'No provider selected.' }
    $at = (($b.top + 4) -shl 16) -bor (($b.left + 4) -band 65535)
    $null = [SyncWheel]::SendMessageW($box, 0x20A, [IntPtr](-120 -shl 16), [IntPtr]$at)
    if ((& $index) -ne $before) { throw 'The wheel changed the selected provider.' }
    if ([SyncWheel]::Bounds($box).top -ge $b.top) { throw 'The wheel did not scroll the dialog.' }
    'The Sync dialog scrolled and the provider stayed selected.'
} finally {
    $null = [BrowserWindows]::PostMessageW($dialog, 0x111, [IntPtr]2, [IntPtr]::Zero)
}
