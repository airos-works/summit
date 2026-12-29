# The browser's windows, by window messages: a background session has them, but
# doesn't show them. For Upload.ps1 and FirstSetup.ps1, which set $browser.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class BrowserWindows {
    delegate bool Each(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(Each each, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, Each each, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageW(IntPtr window, uint message, IntPtr w, string l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageTimeoutW(IntPtr window, uint message, IntPtr w, StringBuilder l, uint flags, uint wait, IntPtr result);
    static string Class(IntPtr window) {
        var text = new StringBuilder(256);
        GetClassNameW(window, text, text.Capacity);
        return text.ToString();
    }
    static bool Is(IntPtr window, string name) { return Class(window) == name; }
    public static string Text(IntPtr window) {
        var text = new StringBuilder(300);
        SendMessageTimeoutW(window, 0x000D, (IntPtr)text.Capacity, text, 2, 500, IntPtr.Zero);
        return text.ToString();
    }
    // Every window of the browser, dialogs with what they say.
    public static string All(uint process) {
        var list = new List<string>();
        EnumWindows((window, data) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != process) return true;
            var line = Class(window) + " \"" + Text(window) + "\"" + (IsWindowVisible(window) ? "" : " (hidden)");
            if (Is(window, "#32770")) EnumChildWindows(window, (child, unused) => {
                if (Text(child) != "") line += "\n      " + Class(child) + " \"" + Text(child) + "\"";
                return true;
            }, IntPtr.Zero);
            list.Add(line);
            return true;
        }, IntPtr.Zero);
        return string.Join("\n   ", list);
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
    $windows = if ($script:browser) { "`nThe browser's windows:`n   $([BrowserWindows]::All($script:browser.Id))" }
    throw "No $What after 30 seconds.$windows"
}
function Wait-ForBrowser([string]$Launcher) {
    $folder = Split-Path $Launcher
    $process = Wait-For 'browser' { Get-Process -Name Summit -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$folder\app-*" } | Select-Object -First 1 }
    $null = $process.Handle # keeps the exit code readable
    $process
}
function Close-Browser([string]$After) {
    $null = [BrowserWindows]::PostMessageW([BrowserWindows]::Top($script:browser.Id, 'SummitBrowserWindow'), 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    if (!$script:browser.WaitForExit(30000)) { throw "Summit did not close after $After.`nThe browser's windows:`n   $([BrowserWindows]::All($script:browser.Id))" }
    if ($script:browser.ExitCode -ne 0) { throw "Summit ended with $($script:browser.ExitCode) after $After." }
}
