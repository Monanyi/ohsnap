# Scrolling-capture smoke test. Opens tests\scroll-target.ps1 (a list of numbered
# lines), selects part of it with F1 + drag, starts a scrolling capture with Ctrl+L,
# scrolls with the wheel and finishes with the panel's "copy" button, pressed through
# UI Automation. Then checks the long image: its height must be the region's plus
# exactly the lines between the highest and the lowest position the list reached,
# and its top and bottom must equal the region with the list at those two positions
# (reference shots taken afterwards, the list moved there by the test, not by input).
#
# -Scenario picks the scrolling:
#   Down  from the top: down, a little back up, down again (the default)
#   Up    from further down: up, a little back down, up again
#   Both  from the middle: down, then up past the start, then back down inside
#   Fast  from the top: 16 wheel notches 10 ms apart, 48 lines (more than a screenful)
#         in 0.16 s, each step drawn on screen as it happens
#   Jump  down 144 lines, then a fling 60 lines further at once (lost: nothing in
#         between was on screen), back up 135 lines at once into the middle of what was
#         captured (found again there), and down past the end: the long image must
#         still be whole
#   Contents  as Down, with a table of contents at the right whose highlight moves with
#         every notch (scroll-target.ps1 -Contents): it must neither stop the stitching
#         nor end up in the long image, which ends where its labels begin
#
# The copy goes through the clipboard: plain text or an image on it is saved first
# and put back afterwards (other clipboard formats are not).
# Moves the mouse and restores it. Stops as soon as the mouse is moved, another window
# takes the front while keys go to ohsnap, or the list is no longer under the cursor
# while the wheel turns.
#
# Usage (ohsnap must already be running; keep hands off mouse and keyboard ~15 s):
#   powershell -ExecutionPolicy Bypass -File tests\scroll-smoke.ps1 -OhsnapPid (Get-Process ohsnap).Id -OutDir build\smoke [-Scenario Up]
#
# -Finish Pin presses "pin" instead: the long image, taller than the screen, must
# come up as one pin zoomed out to fit the work area, with the image's proportions.
# That run does not use the clipboard.
#
# -CancelSaveFirst presses "save" before finishing and closes the file dialog without
# saving (a window message, no input): the capture must still be there, unharmed.
# -NoScreenshots runs the same pixel comparisons in memory and writes no images.

param([int]$OhsnapPid, [string]$OutDir, [ValidateSet("Copy", "Pin")][string]$Finish = "Copy",
      [ValidateSet("Down", "Up", "Both", "Fast", "Jump", "Contents")][string]$Scenario = "Down",
      [switch]$CancelSaveFirst, [switch]$NoScreenshots)

# Start line, wheel notches per step (negative scrolls down), pause after each step.
$plans = @{
  Down = @{ Start = 0;   Steps = @(-2, -2, -1, 1, -3, -2, -3);        PauseMs = 450 }
  Up   = @{ Start = 200; Steps = @(2, 2, 1, -1, 3, 2, 3);             PauseMs = 450 }
  Both = @{ Start = 150; Steps = @(-2, -3, -2, 3, 3, 3, 3, 3, -2);    PauseMs = 450 }
  Fast = @{ Start = 0;   Steps = @(@(-1) * 16);                        PauseMs = 10 }
  Jump = @{ Start = 0;   Steps = @(@(-3) * 16) + @(-20, 45) + @(@(-3) * 17); PauseMs = 450 }
  Contents = @{ Start = 0; Steps = @(-2, -2, -1, 1, -3, -2, -3);      PauseMs = 450 }
}
$contentsWidth = 160    # LinesView.ContentsWidth; its labels start 6 px further in
$plan = $plans[$Scenario]
. "$PSScriptRoot\win32.ps1"
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class W2 {
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowText(h, s, 256); return s.ToString(); }
  [StructLayout(LayoutKind.Sequential)] public struct PT { public int X; public int Y; }
  [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(PT p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  // Windows lets a background process take the focus only while its input is attached
  // to the thread that has it (the usual way around the foreground lock).
  public static bool Activate(IntPtr h) {
    uint pid; uint front = GetWindowThreadProcessId(GetForegroundWindow(), out pid); uint me = GetCurrentThreadId();
    bool attached = front != 0 && front != me && AttachThreadInput(me, front, true);
    BringWindowToTop(h); SetForegroundWindow(h);
    if (attached) AttachThreadInput(me, front, false);
    return GetForegroundWindow() == h;
  }
  public static uint PidAt(int x, int y) { PT p; p.X = x; p.Y = y; uint pid; GetWindowThreadProcessId(WindowFromPoint(p), out pid); return pid; }
}
"@

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
$failures = 0
function Check([string]$what, [bool]$ok, [string]$detail) {
  "{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $what, $detail
  if (-not $ok) { $script:failures++ }
}
function ReadState {
  # The target rewrites this file every 100 ms. A reader can see the
  # truncated file before the new line has been written completely.
  for ($attempt = 0; $attempt -lt 20; $attempt++) {
    $line = Get-Content -LiteralPath $stateFile -Raw -ErrorAction SilentlyContinue
    if ($line -match '\A(?:-?\d+ ){4}\d+ [1-9]\d*\r?\n\z') {
      [int[]]$v = $line.Trim().Split(" ")
      return [pscustomobject]@{ Left = $v[0]; Top = $v[1]; Right = $v[2]; Bottom = $v[3]; TopIndex = $v[4]; ItemHeight = $v[5] }
    }
    Start-Sleep -Milliseconds 15
  }
  throw "STOPPED: did not receive a complete position from the scrolling target"
}
# While scrolling only wheel input is sent, and Windows gives it to the window under
# the cursor, whichever window is in front (after the overlay closes that is usually
# the window that was active before). So check that the list is under the cursor.
function Assert-ListUnderCursor([int]$x, [int]$y) {
  Assert-CursorAt $x $y
  $owner = [W2]::PidAt($x, $y)
  if ($owner -ne $target.Id) {
    $p = Get-Process -Id $owner -ErrorAction SilentlyContinue
    throw "STOPPED: '$($p.ProcessName)' is under the cursor instead of the test list; no further input was sent"
  }
}
function CropShot([string]$name, [System.Drawing.Rectangle]$rect) {
  $crop = New-Object System.Drawing.Bitmap $rect.Width, $rect.Height, ([System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
  $graphics = [System.Drawing.Graphics]::FromImage($crop)
  try { $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $crop.Size) }
  finally { $graphics.Dispose() }
  if (-not $NoScreenshots) { $crop.Save((Join-Path $OutDir $name)) }
  return $crop
}
# A reference shot only once the region holds still: popups such as the input method's
# mode indicator, shown for a moment when a window takes the focus, must not be in it.
function StableCropShot([string]$name, [System.Drawing.Rectangle]$rect) {
  $whole = New-Object System.Drawing.Rectangle 0, 0, $rect.Width, $rect.Height
  $previous = CropShot $name $rect
  for ($i = 0; $i -lt 10; $i++) {
    Start-Sleep -Milliseconds 400
    $current = CropShot $name $rect
    $stable = [W]::CountDifferences($previous, $whole, $current, $whole) -eq 0
    $previous.Dispose()
    if ($stable) { return $current }
    $previous = $current
  }
  throw "STOPPED: the region never held still for a reference shot"
}

$saveDialogTitle = [string][char]0x4FDD + [char]0x5B58 + [char]0x622A + [char]0x56FE     # "保存截图"
$stateFile = Join-Path $OutDir "target.txt"
Remove-Item -LiteralPath $stateFile -ErrorAction SilentlyContinue
$orig = SavedCursor
$origFront = [W2]::GetForegroundWindow()    # given the focus back at the end

$savedText = $null; $savedImage = $null
if ($Finish -eq "Copy") {
  if ([System.Windows.Forms.Clipboard]::ContainsImage()) { $savedImage = [System.Windows.Forms.Clipboard]::GetImage() }
  elseif ([System.Windows.Forms.Clipboard]::ContainsText()) { $savedText = [System.Windows.Forms.Clipboard]::GetText() }
}

# Scrolls the list to a line through its command file and waits until it is there.
function MoveListTo([int]$index) {
  Set-Content -Path "$stateFile.goto" -Value $index -Encoding ascii
  for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep -Milliseconds 100
    if (-not (Test-Path "$stateFile.goto") -and (ReadState).TopIndex -eq $index) { return }
  }
  throw "STOPPED: the test list did not move to line $index"
}

$targetArguments = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$PSScriptRoot\scroll-target.ps1`"",
  "-StateFile", "`"$stateFile`"", "-StartIndex", $plan.Start)
if ($Scenario -eq "Contents") { $targetArguments += "-Contents" }
$target = Start-Process powershell -PassThru -WindowStyle Hidden -ArgumentList $targetArguments
try {
  for ($i = 0; $i -lt 50 -and -not (Test-Path $stateFile); $i++) { Start-Sleep -Milliseconds 100 }
  Start-Sleep -Milliseconds 500
  $s = ReadState
  "scenario $Scenario; list: ($($s.Left),$($s.Top))-($($s.Right),$($s.Bottom)), line height $($s.ItemHeight), starting at line $($s.TopIndex)"
  if ($s.TopIndex -ne $plan.Start) { throw "STOPPED: the test list did not start at line $($plan.Start)" }
  # It opened behind whatever window was active: bring it to the front.
  $listWindow = [W]::VisibleWindows($target.Id) | Select-Object -First 1
  if (-not $listWindow -or -not [W2]::Activate($listWindow)) { throw "STOPPED: could not bring the test list to the front" }
  Start-Sleep -Milliseconds 300

  # Most of the list, scroll bar included; the selection includes both corner pixels.
  $x1 = $s.Left + 40; $y1 = $s.Top + 2 * $s.ItemHeight + 5
  $x2 = $s.Right - 1; $y2 = $s.Bottom - 3 * $s.ItemHeight
  $region = [System.Drawing.Rectangle]::FromLTRB($x1, $y1, $x2 + 1, $y2 + 1)
  # The stitched image's right columns come from different frames (the scroll bar).
  $strip = [math]::Min([int]($region.Width / 8), 40)
  $compared = New-Object System.Drawing.Rectangle 0, 0, ($region.Width - $strip), $region.Height

  # The list must really be on screen there, or the test would capture whatever is.
  $cx = $region.Left + [int]($region.Width / 2); $cy = $region.Top + [int]($region.Height / 2)
  [W]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 200
  Assert-ListUnderCursor $cx $cy
  (StableCropShot "1_before.png" $region).Dispose()     # wait out temporary overlays

  Key 0x70 -Unguarded   # F1, a global hotkey
  Start-Sleep -Milliseconds 900
  if ([W]::ForegroundPid() -ne $OhsnapPid) { throw "STOPPED: the capture overlay did not come to the front" }
  $script:GuardPid = $OhsnapPid
  Drag $x1 $y1 $x2 $y2
  Start-Sleep -Milliseconds 400
  KeyWith 0x11 0x4C   # Ctrl+L
  Start-Sleep -Milliseconds 700
  $script:GuardPid = 0

  $windows = [W]::VisibleWindows($OhsnapPid)
  $panel = $windows | Where-Object { [W2]::Title($_) -eq "ohsnap scroll" } | Select-Object -First 1
  $frame = $windows | Where-Object { $_ -ne $panel } | Select-Object -First 1
  Check "frame and panel are shown" ($windows.Count -eq 2 -and $panel -and $frame) "visible windows: $($windows.Count)"
  if (-not $panel) { throw "STOPPED: no scroll panel" }
  $f = [W]::Rect($frame)
  $border = $region.Left - $f.Left
  Check "frame sits just outside the region" ($border -ge 2 -and $f -eq [System.Drawing.Rectangle]::Inflate($region, $border, $border)) "frame $f, region $region"
  Check "panel does not cover the region" (-not ([W]::Rect($panel)).IntersectsWith($region)) "panel $([W]::Rect($panel))"
  if (-not $NoScreenshots) { Shot (Join-Path $OutDir "2_scrolling.png") }

  $p = Get-Process -Id $OhsnapPid
  if ($Scenario -eq "Down") {
    # Cost of a capture left open without scrolling: no input for a while, so slow polling.
    Start-Sleep -Milliseconds 1500
    $p.Refresh(); $cpu0 = $p.TotalProcessorTime; $t0 = Get-Date
    Start-Sleep -Milliseconds 3000
    $p.Refresh(); $idleCpu = ($p.TotalProcessorTime - $cpu0).TotalMilliseconds / ((Get-Date) - $t0).TotalMilliseconds * 100
    "perf: open, not scrolling: {0:N1}% of one core, private memory {1:N1} MB" -f $idleCpu, ($p.PrivateMemorySize64 / 1MB)
  }
  $p.Refresh(); $cpu0 = $p.TotalProcessorTime; $t0 = Get-Date

  # Started with --log, ohsnap explains there every frame it could not place.
  $logFile = Join-Path (Split-Path $p.Path) "ohsnap.log"
  $logLines = if (Test-Path $logFile) { @(Get-Content $logFile).Count } else { -1 }

  $highest = $plan.Start; $lowest = $plan.Start
  [W]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 200
  foreach ($notches in $plan.Steps) {
    Assert-ListUnderCursor $cx $cy
    [W]::mouse_event(0x800, 0, 0, 120 * $notches, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds $plan.PauseMs
    if ($plan.PauseMs -ge 200) {    # the list reports its position ten times a second
      $now = (ReadState).TopIndex
      $highest = [math]::Min($highest, $now); $lowest = [math]::Max($lowest, $now)
    }
  }
  Start-Sleep -Milliseconds 600
  $now = (ReadState).TopIndex
  $highest = [math]::Min($highest, $now); $lowest = [math]::Max($lowest, $now)
  $p.Refresh(); $scrollCpu = ($p.TotalProcessorTime - $cpu0).TotalMilliseconds / ((Get-Date) - $t0).TotalMilliseconds * 100
  "perf: scrolling: {0:N1}% of one core, private memory {1:N1} MB" -f $scrollCpu, ($p.PrivateMemorySize64 / 1MB)
  if (-not $NoScreenshots) { Shot (Join-Path $OutDir "4_panel.png") }
  $scrolled = ($lowest - $highest) * $s.ItemHeight
  "lines reached: $highest to $lowest (ended at $now) = $scrolled px beyond one screen"
  if ($logLines -ge 0) {
    $lost = @(Get-Content $logFile | Select-Object -Skip $logLines | Where-Object { $_ -like "*] lost, *" })
    "frames that could not be placed while scrolling: $($lost.Count)"
    if ($lost.Count -gt 0) { "  first: " + $lost[0] }
  }

  $root = [System.Windows.Automation.AutomationElement]::FromHandle($panel)
  function PressPanelButton([string]$name) {
    $condition = New-Object System.Windows.Automation.PropertyCondition ([System.Windows.Automation.AutomationElement]::NameProperty), $name
    $button = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $condition)
    if (-not $button) { throw "STOPPED: no '$name' button found through UI Automation" }
    $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
  }

  if ($CancelSaveFirst) {
    PressPanelButton ([string][char]0x4FDD + [char]0x5B58)     # "保存"
    $dialog = $null
    for ($i = 0; $i -lt 50 -and -not $dialog; $i++) {
      Start-Sleep -Milliseconds 100
      $dialog = [W]::VisibleWindows($OhsnapPid) | Where-Object { [W2]::Title($_) -eq $saveDialogTitle } | Select-Object -First 1
    }
    if (-not $dialog) { throw "STOPPED: the save dialog did not open" }
    Check "the frame and the panel stay while the save dialog is open" ([W]::VisibleWindows($OhsnapPid).Count -eq 3) "visible windows: $([W]::VisibleWindows($OhsnapPid).Count)"
    [W2]::PostMessage($dialog, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null    # WM_CLOSE, as "cancel"
    Start-Sleep -Milliseconds 800
    $left = @([W]::VisibleWindows($OhsnapPid))
    Check "closing the dialog without saving keeps the capture" ($left.Count -eq 2 -and $left -contains $panel) "visible windows: $($left.Count)"
    $notSaved = [string][char]0x6CA1 + [char]0x6709 + [char]0x4FDD + [char]0x5B58     # "没有保存"
    $names = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition) |
      ForEach-Object { $_.Current.Name }
    Check "the panel says nothing was saved" (@($names | Where-Object { $_ -like "$notSaved*" }).Count -eq 1) ""
  }

  # The button texts: "复制" and "贴图".
  PressPanelButton $(if ($Finish -eq "Pin") { [string][char]0x8D34 + [char]0x56FE } else { [string][char]0x590D + [char]0x5236 })
  Start-Sleep -Milliseconds 800

  if ($Finish -eq "Pin") {
    $expectedHeight = $region.Height + $scrolled
    $pins = [W]::VisibleWindows($OhsnapPid)
    Check "one pin replaces the frame and the panel" ($pins.Count -eq 1) "visible windows: $($pins.Count)"
    if ($pins.Count -ne 1) { throw "STOPPED: no single pin to check" }
    $pin = [W]::Rect($pins[0])
    $work = [System.Windows.Forms.Screen]::FromPoint((New-Object System.Drawing.Point $x1, $y1)).WorkingArea
    Check "the pin fits on the work area" ($work.Contains($pin)) "pin $pin, work area $work"
    Check "the pin uses the work area's height" ($pin.Height -ge $work.Height - 1) "pin height $($pin.Height), work area $($work.Height)"
    $aspect = ($pin.Width / $pin.Height) / ($region.Width / $expectedHeight)
    Check "the pin keeps the long image's proportions" ([math]::Abs($aspect - 1) -lt 0.01) "pin $($pin.Width)x$($pin.Height), image $($region.Width)x$expectedHeight"
    if (-not $NoScreenshots) { Shot (Join-Path $OutDir "5_pinned.png") }
    # A real click lets the pin take the focus; a button pressed through UI Automation
    # gives Windows no input to justify it, so the focus may stay where it was.
    if ([W]::ForegroundPid() -eq $OhsnapPid) {
      $script:GuardPid = $OhsnapPid
      Key 0x1B   # Esc closes the focused pin
      Start-Sleep -Milliseconds 400
      Check "Esc closes the pin" ([W]::VisibleWindows($OhsnapPid).Count -eq 0) ""
    } else {
      "info: the pin did not get the focus (button pressed through UI Automation); closing it with WM_CLOSE"
    }
  } else {

    Check "finishing closes the frame and the panel" ([W]::VisibleWindows($OhsnapPid).Count -eq 0) ""
    Start-Sleep -Milliseconds 700
    $p.Refresh(); "perf: after finishing: private memory {0:N1} MB" -f ($p.PrivateMemorySize64 / 1MB)
    $result = [System.Windows.Forms.Clipboard]::GetImage()
    if (-not $result) { throw "STOPPED: no image on the clipboard" }
    $result = $result.Clone((New-Object System.Drawing.Rectangle 0, 0, $result.Width, $result.Height), [System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
    if (-not $NoScreenshots) { $result.Save((Join-Path $OutDir "5_result.png")) }
    if ($Scenario -eq "Contents") {
      # It ends where the labels and the highlight begin: the panel's blank first columns stay.
      $panelLeft = ($s.Right - $contentsWidth) - $region.Left
      Check "the table of contents is left out of the long image" ($result.Width -ge $panelLeft -and $result.Width -le $panelLeft + 16) "width $($result.Width), panel from column $panelLeft of $($region.Width)"
      $compared = New-Object System.Drawing.Rectangle 0, 0, $result.Width, $region.Height
    } else {
      Check "long image is as wide as the region" ($result.Width -eq $region.Width) "$($result.Width) vs $($region.Width)"
    }
    Check "long image spans exactly the lines scrolled through" ($result.Height -eq $region.Height + $scrolled) "height $($result.Height), expected $($region.Height) + $scrolled"

    # References: the region with the list at the highest and the lowest line reached.
    MoveListTo $highest
    $topShot = StableCropShot "6_reference_top.png" $region
    MoveListTo $lowest
    $bottomShot = StableCropShot "7_reference_bottom.png" $region
    $top = [W]::CountDifferences($topShot, $compared, $result, $compared)
    Check "its top equals the region at the highest line reached" ($top -eq 0) "$top of $($compared.Width * $compared.Height) px differ"
    if ($result.Height -ge $region.Height) {
      $bottomRect = New-Object System.Drawing.Rectangle 0, ($result.Height - $region.Height), $compared.Width, $region.Height
      $bottom = [W]::CountDifferences($bottomShot, $compared, $result, $bottomRect)
      Check "its bottom equals the region at the lowest line reached" ($bottom -eq 0) "$bottom of $($compared.Width * $compared.Height) px differ"
    }
  }
} catch {
  $_.Exception.Message
  $_.InvocationInfo.PositionMessage
  $failures++
} finally {
  # Leave nothing open. A save dialog left open goes first, by window message: while it
  # is open Esc is not ohsnap's hotkey. During a scrolling capture Esc is ohsnap's global
  # hotkey; the overlay takes it only while in front. Otherwise Esc is not sent at all.
  foreach ($h in [W]::VisibleWindows($OhsnapPid)) {
    if ([W2]::Title($h) -eq $saveDialogTitle) { [W2]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; Start-Sleep -Milliseconds 800 }
  }
  $left = [W]::VisibleWindows($OhsnapPid)
  if (($left | Where-Object { [W2]::Title($_) -eq "ohsnap scroll" }) -or ($left.Count -gt 0 -and [W]::ForegroundPid() -eq $OhsnapPid)) {
    Key 0x1B -Unguarded; Start-Sleep -Milliseconds 300
  }
  # Pins close on a window message, no input needed.
  foreach ($h in [W]::VisibleWindows($OhsnapPid)) {
    if ([W2]::Title($h) -eq "ohsnap pin") { [W2]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
  }
  Start-Sleep -Milliseconds 300
  if ($Finish -eq "Pin") { Check "the pin is closed" ([W]::VisibleWindows($OhsnapPid).Count -eq 0) "" }
  [W]::SetCursorPos($orig.X, $orig.Y) | Out-Null
  if ($target -and -not $target.HasExited) { Stop-Process -Id $target.Id -Force }
  if ([W2]::IsWindow($origFront)) { [void][W2]::Activate($origFront) }
  if ($savedImage) { [System.Windows.Forms.Clipboard]::SetImage($savedImage) }
  elseif ($null -ne $savedText) { [System.Windows.Forms.Clipboard]::SetText($savedText) }
}
"failures: $failures"
exit $failures
