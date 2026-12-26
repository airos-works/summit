# Run from an interactive PowerShell with one restored, horizontal Summit
# window in this process. Checks the actual UI Automation buttons and the
# nonclient hits used by Windows for dragging and Snap layouts (#1267).
param([Parameter(Mandatory)][int]$ProcessId)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class CaptionTest {
    [DllImport("user32.dll")] static extern IntPtr SendMessageW(IntPtr window, uint msg, IntPtr w, IntPtr l);
    public static int Hit(IntPtr window, int x, int y) {
        return (int)SendMessageW(window, 0x84, IntPtr.Zero, (IntPtr)((y << 16) | (x & 65535)));
    }
}
'@
$browser = Get-Process -Id $ProcessId
$window = $browser.MainWindowHandle
if ($browser.ProcessName -ne 'Summit' -or !$window) { throw 'Expected a running Summit window' }
$root = [Windows.Automation.AutomationElement]::FromHandle($window)
function Check-Button([string]$Name, [int]$Hit) {
    $byName = New-Object Windows.Automation.PropertyCondition ([Windows.Automation.AutomationElement]::NameProperty, $Name)
    $button = $root.FindFirst([Windows.Automation.TreeScope]::Children, $byName)
    if (!$button -or $button.Current.ControlType -ne [Windows.Automation.ControlType]::Button) { throw "Missing button $Name" }
    $r = $button.Current.BoundingRectangle
    $actual = [CaptionTest]::Hit($window, $r.X + $r.Width / 2, $r.Y + $r.Height / 2)
    if ($actual -ne $Hit) { throw "$Name returned $actual, expected $Hit" }
    return $button
}
function Check-Caption([string]$Name) {
    $left = (Check-Button 'Minimize' 8).Current.BoundingRectangle
    $zoom = Check-Button $Name 9
    $null = Check-Button 'Close window' 20
    if ([CaptionTest]::Hit($window, $left.X - $left.Width / 4, $left.Y + $left.Height / 2) -ne 2) {
        throw 'No draggable caption before Minimize'
    }
    $zoom.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    Start-Sleep -Milliseconds 800
}
Check-Caption 'Maximize'
Check-Caption 'Restore'
$null = Check-Button 'Maximize' 9
'PASS caption buttons, hit tests, maximize and restore'
