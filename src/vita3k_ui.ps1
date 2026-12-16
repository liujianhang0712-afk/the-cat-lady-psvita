param(
  [string]$keys = "",
  [string]$out = "",
  [int]$wait = 800,
  [switch]$focus
)
# Drive the Vita3K "The Cat Lady" window: optionally bring it to the foreground
# (AttachThreadInput trick so SetForegroundWindow actually works), optionally
# send a virtual-key sequence (comma-separated, e.g. "DOWN,X"), then capture the
# window with PrintWindow to a PNG.
# Run: powershell -NoProfile -ExecutionPolicy Bypass -File src\vita3k_ui.ps1 -keys DOWN,X -out out\shot.png
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class VKUI {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint mapType);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  public struct RECT { public int Left, Top, Right, Bottom; }
  public static IntPtr Find(uint targetPid, string match) {
    IntPtr res = IntPtr.Zero;
    EnumWindows((h, l) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid == targetPid && IsWindowVisible(h)) {
        var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
        if (sb.ToString().Contains(match)) res = h;
      }
      return true;
    }, IntPtr.Zero);
    return res;
  }
  public static void ForceForeground(IntPtr h) {
    uint fgPid; uint fgThread = GetWindowThreadProcessId(GetForegroundWindow(), out fgPid);
    uint myThread = GetCurrentThreadId();
    AttachThreadInput(myThread, fgThread, true);
    ShowWindow(h, 9); BringWindowToTop(h); SetForegroundWindow(h);
    AttachThreadInput(myThread, fgThread, false);
  }
  public static void Key(byte vk) {
    uint scan = MapVirtualKey(vk, 0);
    keybd_event(vk, (byte)scan, 0, UIntPtr.Zero);
    System.Threading.Thread.Sleep(80);
    keybd_event(vk, (byte)scan, 2, UIntPtr.Zero);
    System.Threading.Thread.Sleep(150);
  }
}
"@
Add-Type -AssemblyName System.Drawing
$p = Get-Process Vita3K -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { throw "Vita3K is not running" }
$h = [VKUI]::Find([uint32]$p.Id, 'The Cat Lady')
if ($h -eq [IntPtr]::Zero) { throw "game window not found" }
if ($focus) {
  [VKUI]::ForceForeground($h)
  Start-Sleep -Milliseconds 600
}
$vkMap = @{
  'UP'='0x26'; 'DOWN'='0x28'; 'LEFT'='0x25'; 'RIGHT'='0x27';
  'X'='0x58'; 'C'='0x43'; 'Z'='0x5A'; 'V'='0x56';
  'ENTER'='0x0D'; 'ESC'='0x1B'; 'SPACE'='0x20';
  'A'='0x41'; 'D'='0x44'; 'W'='0x57'; 'S'='0x53';
  'Q'='0x51'; 'E'='0x45'; 'F1'='0x70'; 'F5'='0x74';
  'SHIFT'='0x10'; 'TAB'='0x09'
}
if ($keys -ne "") {
  foreach ($k in $keys.Split(',')) {
    $k2 = $k.Trim().ToUpper()
    if ($vkMap.ContainsKey($k2)) { [VKUI]::Key([byte][Convert]::ToInt32($vkMap[$k2],16)) }
    else { Write-Host "unknown key $k" }
  }
}
Start-Sleep -Milliseconds $wait
if ($out -ne "") {
  $r = New-Object VKUI+RECT
  [VKUI]::GetWindowRect($h, [ref]$r) | Out-Null
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [VKUI]::PrintWindow($h, $hdc, 2) | Out-Null
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Host "captured $out ($w x $hh)"
}
