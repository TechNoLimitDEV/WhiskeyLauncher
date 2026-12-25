param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [string]$OutputDirectory = "artifacts/screenshots"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class WhiskeyWindowCapture {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int height, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@
if (-not [Environment]::UserInteractive) { throw 'No interactive Windows session; cannot capture a real UI screenshot.' }
[void][WhiskeyWindowCapture]::SetProcessDPIAware()
$exe = (Resolve-Path $Executable).Path
$out = New-Item -ItemType Directory -Force $OutputDirectory
$p = Start-Process -FilePath $exe -ArgumentList '--test' -PassThru
function Wait-Title([string]$pattern) {
    for ($i=0; $i -lt 60; $i++) {
        $p.Refresh()
        if ($p.HasExited) { throw "Whiskey exited ($($p.ExitCode))" }
        if ($p.MainWindowHandle -ne 0 -and $p.MainWindowTitle -match $pattern) { return }
        Start-Sleep -Milliseconds 500
    }
    throw "Whiskey didn't reach expected title: $pattern (actual '$($p.MainWindowTitle)')"
}
function Save-Window([string]$name) {
    $p.Refresh()
    $h = $p.MainWindowHandle
    [void][WhiskeyWindowCapture]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 700
    if ([WhiskeyWindowCapture]::GetForegroundWindow() -ne $h) { throw 'Whiskey is not the active window; refusing to capture other windows.' }
    $r = New-Object WhiskeyWindowCapture+RECT
    if (-not [WhiskeyWindowCapture]::GetWindowRect($h,[ref]$r)) { throw 'Cannot locate Whiskey window.' }
    $screen = [System.Windows.Forms.SystemInformation]::VirtualScreen
    if ($r.Left -lt $screen.Left -or $r.Top -lt $screen.Top -or $r.Right -gt $screen.Right -or $r.Bottom -gt $screen.Bottom) {
        throw 'Whiskey window is partly outside the desktop; refusing incomplete screenshot.'
    }
    $w=$r.Right-$r.Left; $height=$r.Bottom-$r.Top
    if ($w -lt 320 -or $height -lt 200) { throw 'Window dimensions too small.' }
    $bitmap = [System.Drawing.Bitmap]::new($w,$height)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($r.Left,$r.Top,0,0,$bitmap.Size)
        # Reject blank / black / uniform rendering: inspect center region's color diversity.
        $colors = [System.Collections.Generic.HashSet[int]]::new()
        for ($y=100; $y -lt ($height-30); $y+=17) {
            for ($x=35; $x -lt ($w-35); $x+=19) {
                [void]$colors.Add($bitmap.GetPixel($x,$y).ToArgb())
            }
        }
        if ($colors.Count -lt 12) { throw 'Insufficient image diversity; screenshot may be blank/occluded.' }
        $bitmap.Save((Join-Path $out.FullName $name),[System.Drawing.Imaging.ImageFormat]::Png)
        Write-Host "Captured real Whiskey window: $name ($w x $height), title: $($p.MainWindowTitle)"
    } finally { $graphics.Dispose(); $bitmap.Dispose() }
}
try {
    Wait-Title 'Synthetic test'
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea
    if ($screen.Width -lt 640 -or $screen.Height -lt 480) { throw 'Desktop too small for UI screenshot.' }
    $w=[Math]::Min(1280,$screen.Width-40); $h=[Math]::Min(760,$screen.Height-40)
    if (-not [WhiskeyWindowCapture]::SetWindowPos($p.MainWindowHandle,[IntPtr](-1),$screen.Left+20,$screen.Top+20,$w,$h,0x0040)) { throw 'Cannot position Whiskey window.' }
    Wait-Title 'After'
    Save-Window 'whiskey-after.png'
    if (-not [WhiskeyWindowCapture]::PostMessage($p.MainWindowHandle,0x0100,[UIntPtr]::new(0x71),[IntPtr]::Zero)) { throw 'Cannot send F2 to Whiskey.' }
    [void][WhiskeyWindowCapture]::PostMessage($p.MainWindowHandle,0x0101,[UIntPtr]::new(0x71),[IntPtr]::Zero)
    Wait-Title 'Before'
    Save-Window 'whiskey-before.png'
    "Runtime screenshot of Whiskey --test using CI display. Synthetic signal only; not GTA VI footage or physical RTX capture evidence." | Set-Content -Encoding utf8 (Join-Path $out.FullName 'README.txt')
} finally {
    $p.Refresh()
    if (-not $p.HasExited) {
        [void]$p.CloseMainWindow()
        if (-not $p.WaitForExit(5000)) { Stop-Process -Id $p.Id -Force }
    }
}
