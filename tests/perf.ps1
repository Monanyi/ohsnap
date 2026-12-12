# Resource probe: memory, CPU, threads and handles of a running ohsnap, idle, during
# a capture (including a drag), with a pin open, and after three capture cycles (to
# spot leaks). Moves the mouse and restores it; never touches the clipboard. Stops as
# soon as another window comes to the front or the mouse is moved.
#
# Usage (keep hands off mouse and keyboard ~15 s):
#   powershell -ExecutionPolicy Bypass -File tests\perf.ps1 -OhsnapPid (Get-Process ohsnap).Id

param([int]$OhsnapPid, [int]$IdleSeconds = 10)
. "$PSScriptRoot\win32.ps1"
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Gui { [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr process, uint flags); }
"@

$cores = [Environment]::ProcessorCount
function Snapshot([string]$label) {
  $p = Get-Process -Id $OhsnapPid
  "{0,-28} working set {1,6:N1} MB   private {2,6:N1} MB   threads {3,3}   handles {4,4}   GDI {5,4}   USER {6,4}" -f $label,
    ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $p.Threads.Count, $p.HandleCount,
    [Gui]::GetGuiResources($p.Handle, 0), [Gui]::GetGuiResources($p.Handle, 1)
}
function CpuDuring([string]$label, [scriptblock]$action) {
  $p = Get-Process -Id $OhsnapPid
  $cpu0 = $p.TotalProcessorTime; $t0 = Get-Date
  & $action
  $p.Refresh(); $cpu = ($p.TotalProcessorTime - $cpu0).TotalMilliseconds; $wall = ((Get-Date) - $t0).TotalMilliseconds
  "{0,-28} CPU {1,6:N0} ms in {2,6:N0} ms  =  {3,5:N1}% of one core, {4,4:N1}% of all {5} cores" -f $label, $cpu, $wall,
    (100 * $cpu / $wall), (100 * $cpu / $wall / $cores), $cores
}
# A slow drag across the primary screen, about one second long.
function SlowDrag {
  $s = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $x1 = [int]($s.Width * 0.2); $y1 = [int]($s.Height * 0.25); $x2 = [int]($s.Width * 0.6); $y2 = [int]($s.Height * 0.65)
  Assert-OhsnapInFront
  [W]::SetCursorPos($x1, $y1) | Out-Null; Start-Sleep -Milliseconds 100; Assert-CursorAt $x1 $y1
  [W]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero)
  try {
    for ($i = 1; $i -le 60; $i++) {
      $x = [int]($x1 + ($x2 - $x1) * $i / 60); $y = [int]($y1 + ($y2 - $y1) * $i / 60)
      [W]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 16; Assert-CursorAt $x $y
    }
  } finally { [W]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero) }
}
function OpenCapture {
  $script:GuardPid = 0
  Key 0x70 -Unguarded   # F1
  Start-Sleep -Milliseconds 800
  if ([W]::ForegroundPid() -ne $OhsnapPid) { throw "STOPPED: the capture overlay did not come to the front" }
  $script:GuardPid = $OhsnapPid
}

$orig = SavedCursor
"screen: " + [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Size
Snapshot "idle"
CpuDuring "idle ($IdleSeconds s)" { Start-Sleep -Seconds $IdleSeconds }

try {
  CpuDuring "F1 until overlay shown" { OpenCapture }
  Snapshot "capture open"
  CpuDuring "dragging a selection" { SlowDrag }
  Snapshot "capture with selection"
  CpuDuring "capture open, mouse still" { Start-Sleep -Seconds 2 }
  Key 0x1B; Start-Sleep -Milliseconds 800
  Snapshot "after capture closed"

  OpenCapture; SlowDrag; Start-Sleep -Milliseconds 200
  KeyWith 0x11 0x54   # Ctrl+T
  Start-Sleep -Milliseconds 800
  Snapshot "one pin open"
  $pin = [W]::VisibleWindows($OhsnapPid)[0]; $r = [W]::Rect($pin)
  $cx = $r.Left + [int]($r.Width / 2); $cy = $r.Top + [int]($r.Height / 2)
  [W]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 150; Assert-CursorAt $cx $cy
  CpuDuring "pin zoom 4 steps in, 4 out" { for ($i = 0; $i -lt 4; $i++) { Wheel 1; Start-Sleep -Milliseconds 80 }; for ($i = 0; $i -lt 4; $i++) { Wheel -1; Start-Sleep -Milliseconds 80 } }
  CpuDuring "pin open, idle" { Start-Sleep -Seconds 2 }
  Key 0x1B; Start-Sleep -Milliseconds 800
  Snapshot "after pin closed"

  for ($n = 1; $n -le 3; $n++) { OpenCapture; SlowDrag; Start-Sleep -Milliseconds 200; Key 0x1B; Start-Sleep -Milliseconds 600 }
  Start-Sleep -Seconds 1
  Snapshot "after 3 more captures"
} catch {
  $_.Exception.Message
} finally {
  [W]::SetCursorPos($orig.X, $orig.Y) | Out-Null
}
