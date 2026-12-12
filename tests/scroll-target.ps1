# A window to scroll in the scrolling-capture test: 500 numbered lines with no caret
# and no hover effects, so every frame is predictable. It writes its state to
# $StateFile ten times a second once it is visible: the text area's screen rectangle
# (physical pixels), the index of its top line and the line height.
#
# It starts scrolled to line $StartIndex, and whenever $StateFile.goto appears it
# scrolls to the line number written in it (then deletes it): the test uses that to
# take reference shots at given positions without sending input.
#
# -Contents adds a table of contents at the right, 160 px wide, like a documentation
# page or a forum thread has: labels that stay put, and behind one of them a highlight
# that moves down with every wheel notch. It changes in place while the lines scroll.
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\scroll-target.ps1 -StateFile build\smoke\target.txt [-StartIndex 200] [-Contents]

param([string]$StateFile, [int]$StartIndex = 0, [switch]$Contents)
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Windows.Forms, System.Drawing @"
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;
public static class Dpi {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
// Draws the lines itself and moves three lines per wheel notch, drawing the result
// at once (double buffered, so never half drawn). The standard list box would do for
// slow scrolling, but with Windows' "smooth-scroll list boxes" setting it animates,
// and when notches pile up it jumps to the end without ever drawing the lines in
// between: no capture could see those. Pages in a browser are drawn at every step,
// like this view.
public class LinesView : Control {
  public string[] Lines = new string[0];
  public int TopLine;
  public const int LineHeight = 23;
  public bool Contents;
  public const int ContentsWidth = 160;
  public LinesView() {
    SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer, true);
    BackColor = Color.White;
  }
  public void ScrollTo(int line) {
    TopLine = Math.Max(0, Math.Min(line, Lines.Length - 1));
    Invalidate();
    Update();
  }
  protected override void OnPaint(PaintEventArgs e) {
    e.Graphics.Clear(Color.White);
    for (int i = 0; i * LineHeight < Height && TopLine + i < Lines.Length; i++)
      TextRenderer.DrawText(e.Graphics, Lines[TopLine + i], Font, new Point(2, i * LineHeight + 2), Color.Black);
    if (!Contents) return;
    // Over the ends of the lines: a light panel, its first 6 columns always blank.
    int left = Width - ContentsWidth;
    using (var panel = new SolidBrush(Color.FromArgb(0xf4, 0xf4, 0xf4))) e.Graphics.FillRectangle(panel, left, 0, ContentsWidth, Height);
    const int pitch = 30;     // not the lines' pitch, as on most pages: the labels never line up with a scroll
    int labels = Height / pitch;
    int current = (TopLine / 3) % labels;
    using (var highlight = new SolidBrush(Color.FromArgb(0xc8, 0xdc, 0xff)))
      e.Graphics.FillRectangle(highlight, left + 6, current * pitch, ContentsWidth - 10, pitch);
    for (int i = 0; i < labels; i++)
      TextRenderer.DrawText(e.Graphics, string.Format("Part {0:D2}", i + 1), Font, new Point(left + 10, i * pitch + 5), Color.Black);
  }
  protected override void WndProc(ref Message m) {
    if (m.Msg == 0x020A) {      // WM_MOUSEWHEEL
      int delta = (short)(((long)m.WParam >> 16) & 0xFFFF);
      ScrollTo(TopLine - delta / 120 * 3);
      return;
    }
    base.WndProc(ref m);
  }
}
"@
[Dpi]::SetProcessDPIAware() | Out-Null

$form = New-Object System.Windows.Forms.Form
$form.Text = "ohsnap scroll target"
$form.StartPosition = "Manual"
$form.Location = New-Object System.Drawing.Point(300, 120)
$form.ClientSize = New-Object System.Drawing.Size(700, 900)
$form.TopMost = $true

$view = New-Object LinesView
$view.Dock = "Fill"
$view.Contents = [bool]$Contents
$view.Font = New-Object System.Drawing.Font("Consolas", 12)
$words = "alpha bravo charlie delta echo foxtrot golf hotel india juliett kilo lima mike".Split(" ")
$view.Lines = for ($i = 1; $i -le 500; $i++) {
  $text = "Line {0:D4}  " -f $i
  for ($j = 0; $j -lt 1 + $i % 6; $j++) { $text += $words[($i * 7 + $j * 3) % $words.Length] + " " }
  $text
}
$form.Controls.Add($view)

$gotoFile = "$StateFile.goto"
$script:started = $false
$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 100
$timer.Add_Tick({
  # Started with a hidden console, Windows applies "hidden" to the first window this
  # process shows, which is the form; a second ShowWindow is obeyed.
  if (-not [Dpi]::IsWindowVisible($form.Handle)) { [Dpi]::ShowWindow($form.Handle, 5) | Out-Null; return }
  # Windows ignores TopMost for a window that never had the focus, so it may open
  # behind the active window; scroll-smoke.ps1 brings it to the front.
  if (-not $script:started) { $view.ScrollTo($StartIndex); $script:started = $true }
  if (Test-Path $gotoFile) {
    $view.ScrollTo([int](Get-Content $gotoFile))
    Remove-Item $gotoFile
  }
  $r = $view.RectangleToScreen($view.ClientRectangle)
  "{0} {1} {2} {3} {4} {5}" -f $r.Left, $r.Top, $r.Right, $r.Bottom, $view.TopLine, [LinesView]::LineHeight |
    Set-Content -Path $StateFile -Encoding ascii
})
$timer.Start()
[System.Windows.Forms.Application]::Run($form)
