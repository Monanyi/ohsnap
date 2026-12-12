# Pin smoke test: captures a region, pins it with Ctrl+T, and checks that the pin
# sits on exactly the selected physical pixels and shows them unchanged; then zoom,
# opacity, dragging and Esc. Moves the mouse and restores it; never touches the clipboard.
# Stops as soon as another window comes to the front, so it never types into it.
#
# Usage (ohsnap must already be running; keep hands off mouse and keyboard ~10 s):
#   powershell -ExecutionPolicy Bypass -File tests\pin-smoke.ps1 -OhsnapPid (Get-Process ohsnap).Id -OutDir build\smoke

param([int]$OhsnapPid, [string]$OutDir)
. "$PSScriptRoot\win32.ps1"

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$failures = 0
function Check([string]$what, [bool]$ok, [string]$detail) {
  "{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $what, $detail
  if (-not $ok) { $script:failures++ }
}

$orig = SavedCursor
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds

try {
  Key 0x70 -Unguarded   # F1, a global hotkey
  Start-Sleep -Milliseconds 900
  if ([W]::ForegroundPid() -ne $OhsnapPid) { throw "STOPPED: the capture overlay did not come to the front" }
  $script:GuardPid = $OhsnapPid

  $x1 = [int]($screen.Left + $screen.Width * 0.25); $y1 = [int]($screen.Top + $screen.Height * 0.30)
  $x2 = [int]($screen.Left + $screen.Width * 0.55); $y2 = [int]($screen.Top + $screen.Height * 0.60)
  Drag $x1 $y1 $x2 $y2
  Start-Sleep -Milliseconds 400
  $selectedPath = Join-Path $OutDir "1_selected.png"
  Shot $selectedPath

  KeyWith 0x11 0x54   # Ctrl+T
  Start-Sleep -Milliseconds 700
  $windows = [W]::VisibleWindows($OhsnapPid)
  Check "one pin window" ($windows.Count -eq 1) "visible windows: $($windows.Count)"
  if ($windows.Count -ne 1) { throw "STOPPED: no pin to test" }
  $pin = $windows[0]
  $expected = [System.Drawing.Rectangle]::FromLTRB($x1, $y1, $x2 + 1, $y2 + 1)
  $rect = [W]::Rect($pin)
  Check "pin covers the selection exactly" ($rect -eq $expected) "pin $rect, selection $expected"
  Check "pin has the focus" ([W]::ForegroundPid() -eq $OhsnapPid) ""

  $pinnedPath = Join-Path $OutDir "2_pinned.png"
  Shot $pinnedPath
  # Compare inside a margin: the overlay draws resize handles over the selection edges,
  # and the pin draws its border on its outermost pixels.
  $inner = [System.Drawing.Rectangle]::Inflate($expected, -6, -6)
  $a = [System.Drawing.Bitmap]::FromFile($selectedPath); $b = [System.Drawing.Bitmap]::FromFile($pinnedPath)
  $diff = [W]::CountDifferences($a, $inner, $b, $inner)
  $a.Dispose(); $b.Dispose()
  Check "pin pixels equal the screen pixels" ($diff -eq 0) "$diff of $($inner.Width * $inner.Height) differ"

  $cx = $rect.Left + [int]($rect.Width / 2); $cy = $rect.Top + [int]($rect.Height / 2)
  [W]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 150
  Assert-CursorAt $cx $cy; Wheel 1; Start-Sleep -Milliseconds 300
  $zoomed = [W]::Rect($pin)
  $w110 = [int][math]::Round($expected.Width * 1.1); $h110 = [int][math]::Round($expected.Height * 1.1)
  Check "wheel up zooms to 110%" ($zoomed.Width -eq $w110 -and $zoomed.Height -eq $h110) "$($zoomed.Size), expected {$w110, $h110}"
  $centerDrift = [math]::Abs(($zoomed.Left + $zoomed.Width / 2) - $cx) + [math]::Abs(($zoomed.Top + $zoomed.Height / 2) - $cy)
  Check "zoom keeps the point under the cursor" ($centerDrift -le 2) "drift $centerDrift px"
  Assert-CursorAt $cx $cy; Wheel -1; Start-Sleep -Milliseconds 300
  Check "wheel down returns to 100%" ([W]::Rect($pin) -eq $expected) "$([W]::Rect($pin))"

  Assert-CursorAt $cx $cy; CtrlWheel -1; Start-Sleep -Milliseconds 300
  $alpha = [W]::Alpha($pin)
  Check "Ctrl+wheel down sets 90% opacity" ([math]::Abs($alpha - 230) -le 1) "alpha $alpha"
  Check "Ctrl+wheel leaves the size alone" ([W]::Rect($pin) -eq $expected) "$([W]::Rect($pin))"
  Shot (Join-Path $OutDir "3_translucent.png")

  $before = [W]::Rect($pin)
  Drag $cx $cy ($cx + 100) ($cy + 50)
  Start-Sleep -Milliseconds 300
  $after = [W]::Rect($pin)
  Check "drag moves the pin by the mouse offset" ($after.Left - $before.Left -eq 100 -and $after.Top - $before.Top -eq 50 -and $after.Size -eq $before.Size) "moved by ($($after.Left - $before.Left), $($after.Top - $before.Top))"

  Key 0x1B   # Esc
  Start-Sleep -Milliseconds 500
  Check "Esc closes the pin" ([W]::VisibleWindows($OhsnapPid).Count -eq 0) ""
} catch {
  $_.Exception.Message
  $failures++
} finally {
  [W]::SetCursorPos($orig.X, $orig.Y) | Out-Null
}
"failures: $failures"
exit $failures
