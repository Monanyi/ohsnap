# Shared helpers for the UI smoke tests: synthetic input, window queries and
# screenshots, all in physical pixels. Dot-source it: . "$PSScriptRoot\win32.ps1"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetLayeredWindowAttributes(IntPtr h, out uint key, out byte alpha, out uint flags);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

  public static List<IntPtr> VisibleWindows(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h)) list.Add(h); return true; }, IntPtr.Zero);
    return list;
  }
  public static Rectangle Rect(IntPtr h) { RECT r; GetWindowRect(h, out r); return Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom); }
  public static uint ForegroundPid() { uint p; GetWindowThreadProcessId(GetForegroundWindow(), out p); return p; }
  public static int Alpha(IntPtr h) { uint k, f; byte a; return GetLayeredWindowAttributes(h, out k, out a, out f) && (f & 2) != 0 ? a : 255; }

  // Number of pixels that differ between two equally sized regions of two bitmaps.
  public static int CountDifferences(Bitmap a, Rectangle ra, Bitmap b, Rectangle rb) {
    var da = a.LockBits(ra, ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
    var db = b.LockBits(rb, ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
    var rowA = new int[ra.Width]; var rowB = new int[rb.Width]; int diff = 0;
    for (int y = 0; y < ra.Height; y++) {
      Marshal.Copy(da.Scan0 + y * da.Stride, rowA, 0, ra.Width);
      Marshal.Copy(db.Scan0 + y * db.Stride, rowB, 0, rb.Width);
      for (int x = 0; x < ra.Width; x++) if ((rowA[x] & 0xFFFFFF) != (rowB[x] & 0xFFFFFF)) diff++;
    }
    a.UnlockBits(da); b.UnlockBits(db);
    return diff;
  }
}
"@
[W]::SetProcessDPIAware() | Out-Null

# Synthetic input goes to whatever window is in front. Set $script:GuardPid to the
# ohsnap process, and every key, wheel and drag first checks that ohsnap is still in
# front: if the user clicked elsewhere meanwhile, the test stops instead of typing
# into their window. Global hotkeys (F1) are sent with Key -Unguarded.
$script:GuardPid = 0
function Assert-OhsnapInFront {
  if ($script:GuardPid -and [W]::ForegroundPid() -ne $script:GuardPid) {
    $front = Get-Process -Id ([W]::ForegroundPid()) -ErrorAction SilentlyContinue
    throw "STOPPED: ohsnap lost the foreground to '$($front.ProcessName)' (user input?); no further input was sent"
  }
}

function Key([byte]$vk, [switch]$Unguarded) {
  if (-not $Unguarded) { Assert-OhsnapInFront }
  [W]::keybd_event($vk, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 30
  [W]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
}
function KeyWith([byte]$modifier, [byte]$vk) {
  Assert-OhsnapInFront
  [W]::keybd_event($modifier, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 30
  try { Key $vk } finally { [W]::keybd_event($modifier, 0, 2, [UIntPtr]::Zero) }
}
# The cursor must still be where the test put it; otherwise the user moved the mouse
# and the result would say nothing about ohsnap.
function Assert-CursorAt([int]$x, [int]$y) {
  $p = SavedCursor
  if ($p.X -ne $x -or $p.Y -ne $y) {
    throw "STOPPED: the mouse moved to ($($p.X),$($p.Y)) instead of ($x,$y) (user input?)"
  }
}

function Drag([int]$x1, [int]$y1, [int]$x2, [int]$y2, [scriptblock]$beforeRelease = $null) {
  Assert-OhsnapInFront
  [W]::SetCursorPos($x1, $y1) | Out-Null; Start-Sleep -Milliseconds 100
  Assert-CursorAt $x1 $y1
  [W]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  try {
    for ($i = 1; $i -le 10; $i++) {
      $x = [int]($x1 + ($x2 - $x1) * $i / 10); $y = [int]($y1 + ($y2 - $y1) * $i / 10)
      [W]::SetCursorPos($x, $y) | Out-Null
      Start-Sleep -Milliseconds 30
      Assert-CursorAt $x $y
    }
    if ($beforeRelease) { & $beforeRelease }
  } finally {
    [W]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero)
  }
}
function Wheel([int]$notches) {
  Assert-OhsnapInFront
  [W]::mouse_event(0x800, 0, 0, 120 * $notches, [UIntPtr]::Zero)
}
# Wheel with Ctrl held, releasing Ctrl even when the guard stops the test.
function CtrlWheel([int]$notches) {
  Assert-OhsnapInFront
  [W]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 30
  try { Wheel $notches; Start-Sleep -Milliseconds 100 } finally { [W]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero) }
}
function Shot([string]$path) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $bmp.Size)
  $g.Dispose(); $bmp.Save($path); $bmp.Dispose()
}
function SavedCursor { $p = New-Object W+POINT; [W]::GetCursorPos([ref]$p) | Out-Null; $p }
