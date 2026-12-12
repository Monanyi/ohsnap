# UI smoke test: presses F1, drags a selection on the primary screen, saves two
# screenshots of what the overlay looks like, presses Ctrl+S and closes the save
# dialog without saving (a window message), checks the selection is still there,
# then presses Esc. Moves the mouse briefly and restores it; never touches the
# clipboard. Stops as soon as another window comes to the front, so it never types
# into it.
#
# Usage (ohsnap must already be running; keep hands off mouse and keyboard ~8 s):
#   powershell -ExecutionPolicy Bypass -File tests\ui-smoke.ps1 -OhsnapPid (Get-Process ohsnap).Id -OutDir build\smoke

param([int]$OhsnapPid, [string]$OutDir)
. "$PSScriptRoot\win32.ps1"
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class W2 {
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowText(h, s, 256); return s.ToString(); }
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
}
"@
$saveDialogTitle = [string][char]0x4FDD + [char]0x5B58 + [char]0x622A + [char]0x56FE     # "保存截图"
function SaveDialog { [W]::VisibleWindows($OhsnapPid) | Where-Object { [W2]::Title($_) -eq $saveDialogTitle } | Select-Object -First 1 }
$failures = 0
function Check([string]$what, [bool]$ok, [string]$detail) {
  "{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $what, $detail
  if (-not $ok) { $script:failures++ }
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$orig = SavedCursor
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
"screens: " + (([System.Windows.Forms.Screen]::AllScreens | ForEach-Object { "$($_.DeviceName) $($_.Bounds)" }) -join '; ')
"visible windows before: " + [W]::VisibleWindows($OhsnapPid).Count

try {
  Key 0x70 -Unguarded   # F1, a global hotkey
  Start-Sleep -Milliseconds 900
  "after F1: visible windows " + [W]::VisibleWindows($OhsnapPid).Count + ", foreground pid " + [W]::ForegroundPid() + " (ohsnap $OhsnapPid)"
  if ([W]::ForegroundPid() -ne $OhsnapPid) { throw "STOPPED: the capture overlay did not come to the front" }
  $script:GuardPid = $OhsnapPid

  $x1 = [int]($screen.Left + $screen.Width * 0.25); $y1 = [int]($screen.Top + $screen.Height * 0.30)
  $x2 = [int]($screen.Left + $screen.Width * 0.55); $y2 = [int]($screen.Top + $screen.Height * 0.60)
  Drag $x1 $y1 $x2 $y2 { Start-Sleep -Milliseconds 300; Shot (Join-Path $OutDir "1_dragging.png") }
  Start-Sleep -Milliseconds 400
  Shot (Join-Path $OutDir "2_selected.png")
  "selection dragged from ($x1,$y1) to ($x2,$y2) physical px"

  # Ctrl+S, then the dialog closed without saving: the selection must still be there.
  $overlays = [W]::VisibleWindows($OhsnapPid).Count
  KeyWith 0x11 0x53
  $script:GuardPid = 0      # the dialog may take the front; no keys are sent meanwhile
  $dialog = $null
  for ($i = 0; $i -lt 50 -and -not $dialog; $i++) { Start-Sleep -Milliseconds 100; $dialog = SaveDialog }
  if (-not $dialog) { throw "STOPPED: the save dialog did not open" }
  Check "the overlay stays while the save dialog is open" ([W]::VisibleWindows($OhsnapPid).Count -eq $overlays + 1) "visible windows: $([W]::VisibleWindows($OhsnapPid).Count)"
  [W2]::PostMessage($dialog, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null    # WM_CLOSE, as "cancel"
  Start-Sleep -Milliseconds 800
  Check "closing the dialog without saving keeps the overlay" ([W]::VisibleWindows($OhsnapPid).Count -eq $overlays -and -not (SaveDialog)) "visible windows: $([W]::VisibleWindows($OhsnapPid).Count)"
  Check "the overlay has the focus again" ([W]::ForegroundPid() -eq $OhsnapPid) "foreground pid $([W]::ForegroundPid())"
  if ([W]::ForegroundPid() -ne $OhsnapPid) { throw "STOPPED: the overlay is not in front; Esc is not sent" }
  $script:GuardPid = $OhsnapPid
  Shot (Join-Path $OutDir "3_after_cancelled_save.png")

  Key 0x1B   # Esc
  Start-Sleep -Milliseconds 600
  "after Esc: visible windows " + [W]::VisibleWindows($OhsnapPid).Count
  Check "Esc ends the capture" ([W]::VisibleWindows($OhsnapPid).Count -eq 0) ""
} catch {
  $_.Exception.Message
  $failures++
} finally {
  $dialog = SaveDialog
  if ($dialog) { [W2]::PostMessage($dialog, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; Start-Sleep -Milliseconds 800 }
  if ([W]::VisibleWindows($OhsnapPid).Count -gt 0 -and [W]::ForegroundPid() -eq $OhsnapPid) { Key 0x1B -Unguarded; Start-Sleep -Milliseconds 400 }
  [W]::SetCursorPos($orig.X, $orig.Y) | Out-Null
}
"failures: $failures"
exit $failures
