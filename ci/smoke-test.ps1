param([string]$Exe = "build/dock.exe", [string]$Out = "shots")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public struct RECT { public int Left, Top, Right, Bottom; }
[StructLayout(LayoutKind.Sequential)]
public struct APPBARDATA {
  public uint Size;
  public IntPtr Window;
  public uint Callback, Edge;
  public RECT Rect;
  public IntPtr Param;
}
public static class W {
  [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr process, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
  public static void Sweep(int x0, int y0, int x1, int y1, int ms) {
    var clock = System.Diagnostics.Stopwatch.StartNew();
    do {
      double t = (clock.Elapsed.TotalMilliseconds % 770) / 385.0;
      if (t > 1.0) t = 2.0 - t;
      SetCursorPos(x0 + (int)Math.Round((x1 - x0) * t), y0 + (int)Math.Round((y1 - y0) * t));
      System.Threading.Thread.Sleep(4);
    } while (clock.ElapsedMilliseconds < ms);
  }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, IntPtr title);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint message, IntPtr w, IntPtr l);
  [DllImport("shell32.dll", CharSet=CharSet.Unicode)] static extern int SHParseDisplayName(string name, IntPtr bind, out IntPtr id, uint flags, out uint attrs);
  [DllImport("shell32.dll")] static extern void SHChangeNotify(int change, uint flags, IntPtr item, IntPtr other);
  public static bool SignalRecycleBin() {
    IntPtr id;
    uint attrs;
    if (SHParseDisplayName("shell:RecycleBinFolder", IntPtr.Zero, out id, 0, out attrs) < 0 || id == IntPtr.Zero) return false;
    try { SHChangeNotify(0x1000, 0, id, IntPtr.Zero); return true; }
    finally { Marshal.FreeCoTaskMem(id); }
  }
  [DllImport("shell32.dll")] static extern UIntPtr SHAppBarMessage(uint message, ref APPBARDATA data);
  public static bool TaskbarAutoHide() {
    var data = new APPBARDATA { Size = (uint)Marshal.SizeOf(typeof(APPBARDATA)) };
    return (SHAppBarMessage(4, ref data).ToUInt64() & 1) != 0;
  }
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr h, uint direction);
  public static bool Above(IntPtr above, IntPtr below) {
    if (above == IntPtr.Zero || below == IntPtr.Zero) return false;
    for (int i = 0; i < 2048 && below != IntPtr.Zero; i++) {
      below = GetWindow(below, 3);
      if (below == above) return true;
    }
    return false;
  }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern bool SystemParametersInfo(int a, int b, string c, int d);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, System.Text.StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr other, int x, int y, int w, int hgt, uint flags);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, int d, IntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte key, byte scan, uint flags, IntPtr extra);
  public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(80); mouse_event(2, 0, 0, 0, IntPtr.Zero); mouse_event(4, 0, 0, 0, IntPtr.Zero); }
  public static void RightClick(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(80); mouse_event(8, 0, 0, 0, IntPtr.Zero); mouse_event(16, 0, 0, 0, IntPtr.Zero); }
  public static bool TrayOverflowVisible() {
    foreach (var name in new[] { "TopLevelWindowForOverflowXamlIsland", "NotifyIconOverflowWindow" }) {
      var hwnd = FindWindow(name, IntPtr.Zero);
      if (hwnd != IntPtr.Zero && IsWindowVisible(hwnd)) return true;
    }
    return false;
  }
  public static string Windows(uint pid) {
    var sb = new System.Text.StringBuilder();
    EnumWindows((h, l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid) {
        var c = new System.Text.StringBuilder(64); GetClassName(h, c, 64); RECT r; GetWindowRect(h, out r);
        sb.AppendFormat("  {0} visible={1} {2},{3} - {4},{5}\n", c, IsWindowVisible(h), r.Left, r.Top, r.Right, r.Bottom);
      }
      return true; }, IntPtr.Zero);
    return sb.ToString();
  }
}
"@
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$exe = (Resolve-Path $Exe).Path
$ini = Join-Path (Split-Path $exe) "dock.ini"
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds

$wp = Join-Path $env:RUNNER_TEMP "wallpaper.bmp"
$bmp = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = "AntiAlias"
$grad = New-Object System.Drawing.Drawing2D.LinearGradientBrush((New-Object System.Drawing.Point 0, 0),
        (New-Object System.Drawing.Point $screen.Width, $screen.Height),
        [System.Drawing.Color]::FromArgb(255, 32, 72, 160), [System.Drawing.Color]::FromArgb(255, 220, 90, 120))
$g.FillRectangle($grad, 0, 0, $screen.Width, $screen.Height)
$colors = @("255,196,64", "64,200,160", "250,250,250", "120,60,200", "30,30,40")
for ($i = 0; $i -lt 14; $i++) {
    $c = $colors[$i % $colors.Count].Split(",")
    $br = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(220, [int]$c[0], [int]$c[1], [int]$c[2]))
    $x = ($i * 173) % $screen.Width; $y = $screen.Height - 60 - (($i * 97) % 220)
    if ($i % 3 -eq 0) { $y = ($i * 13) % 40 }
    $g.FillEllipse($br, $x, $y, 120 + ($i % 4) * 40, 70 + ($i % 3) * 30)
}
$font = New-Object System.Drawing.Font("Segoe UI", 40, [System.Drawing.FontStyle]::Bold)
$g.DrawString("LiteDock glass test", $font, [System.Drawing.Brushes]::White, 40, $screen.Height - 170)
$bmp.Save($wp, [System.Drawing.Imaging.ImageFormat]::Bmp)
$g.Dispose(); $bmp.Dispose()
[W]::SystemParametersInfo(0x14, 0, $wp, 3) | Out-Null   # SPI_SETDESKWALLPAPER
Start-Sleep -Seconds 1

function Shot($name, $area) {
    $b = $screen
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $bmp.Save((Join-Path $Out "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    if (-not $area -or $area.Width -le 0) { $area = New-Object System.Drawing.Rectangle 0, 0, $b.Width, $b.Height }
    $area = [System.Drawing.Rectangle]::Intersect($area, (New-Object System.Drawing.Rectangle 0, 0, $b.Width, $b.Height))
    $crop = $bmp.Clone($area, $bmp.PixelFormat)
    $ms = New-Object System.IO.MemoryStream
    $crop.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $b64 = [Convert]::ToBase64String($ms.ToArray())
    for ($i = 0; $i -lt $b64.Length; $i += 4000) {
        "B64|$name|" + $b64.Substring($i, [Math]::Min(4000, $b64.Length - $i))
    }
    $crop.Dispose(); $ms.Dispose(); $g.Dispose(); $bmp.Dispose()
}

function WinRect($cls) {
    $h = [W]::FindWindow($cls, [IntPtr]::Zero)
    if ($h -eq [IntPtr]::Zero -or -not [W]::IsWindowVisible($h)) { return $null }
    $r = New-Object RECT
    [W]::GetWindowRect($h, [ref]$r) | Out-Null
    return $r
}

function Pad($r, $p) {
    New-Object System.Drawing.Rectangle ($r.Left - $p), ($r.Top - $p), ($r.Right - $r.Left + 2 * $p), ($r.Bottom - $r.Top + 2 * $p)
}

function SetIni($key, $value) {
    $lines = Get-Content $ini
    $lines = $lines | ForEach-Object { if ($_ -match "^\s*$key\s*=") { "$key = $value" } else { $_ } }
    Set-Content -Path $ini -Value $lines -Encoding utf8
}

function WaitTaskbarVisibility([bool]$visible) {
    for ($i = 0; $i -lt 64; $i++) {
        $shell = [W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero)
        if ($shell -ne [IntPtr]::Zero -and [W]::IsWindowVisible($shell) -eq $visible) { return $true }
        Start-Sleep -Milliseconds 125
    }
    return $false
}

$script:dockMemoryModules = $null

function MeasureDockMemory($phase) {
    $helpers = @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($p.Id) AND Name = 'dock.exe'" -ErrorAction SilentlyContinue)
    $ids = @($p.Id) + @($helpers | ForEach-Object ProcessId)
    $filter = ($ids | ForEach-Object { "IDProcess = $_" }) -join ' OR '
    $rows = @(Get-CimInstance Win32_PerfRawData_PerfProc_Process -Filter $filter -ErrorAction SilentlyContinue)
    $private = if ($rows.Count -eq $ids.Count) { ($rows | Measure-Object -Property WorkingSetPrivate -Sum).Sum } else { $null }
    $p.Refresh()
    $resident = if ($null -ne $private) { "{0:N2} MiB" -f ($private / 1MB) } else { "unavailable" }
    "Memory budget ${phase}: family private working set ${resident}; dock total working set {0:N2} MiB; dock private commit {1:N2} MiB; helpers {2}" -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $helpers.Count
    $gdi = [W]::GetGuiResources($p.Handle, 0)
    $userObjects = [W]::GetGuiResources($p.Handle, 1)
    "Memory resources ${phase}: GDI {0}, USER {1}, threads {2}, handles {3}" -f $gdi, $userObjects, $p.Threads.Count, $p.HandleCount
    $modules = @((Get-Process -Id $p.Id -ErrorAction SilentlyContinue).Modules |
        ForEach-Object ModuleName | Sort-Object -Unique)
    if ($null -ne $script:dockMemoryModules) {
        $added = @($modules | Where-Object { $_ -notin $script:dockMemoryModules })
        if ($added.Count) { "Memory modules ${phase}: $($added -join ', ')" }
    }
    if ($modules.Count) { $script:dockMemoryModules = $modules }
}

function MeasureFrames($cls, $label, [int]$x0, [int]$y0, [int]$x1, [int]$y1) {
    $appProbe = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
    $targetProbe = [W]::FindWindow($cls, [IntPtr]::Zero)
    $probeMessage = [W]::RegisterWindowMessage("LiteDock.FrameProbe")
    if ($appProbe -eq [IntPtr]::Zero -or $targetProbe -eq [IntPtr]::Zero -or -not $probeMessage) {
        Diagnose "Could not find the frame probe window for $label"
    }
    $traceStart = @(Get-Content $env:LITEDOCK_TRACE).Count
    [W]::SetCursorPos($x0, $y0) | Out-Null
    Start-Sleep -Milliseconds 150
    [W]::PostMessage($appProbe, $probeMessage, [IntPtr]1, $targetProbe) | Out-Null
    $started = $false
    for ($i = 0; $i -lt 24 -and -not $started; $i++) {
        $started = [bool](Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $traceStart |
            Where-Object { $_ -match "frame probe: started $cls$" } | Select-Object -First 1)
        if (-not $started) { Start-Sleep -Milliseconds 80 }
    }
    if (-not $started) { Diagnose "Frame probe did not start for $label" }
    [W]::Sweep($x0, $y0, $x1, $y1, 3000)
    [W]::PostMessage($appProbe, $probeMessage, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $sample = $null
    for ($i = 0; $i -lt 24 -and -not $sample; $i++) {
        $sample = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $traceStart |
            Where-Object { $_ -match "frame probe: $cls refresh=" } | Select-Object -First 1
        if (-not $sample) { Start-Sleep -Milliseconds 80 }
    }
    if (-not $sample) { Diagnose "Frame probe did not finish for $label" }
    $frames = [regex]::Match($sample, 'submissions=(\d+)')
    if ($cls -eq "LiteDock" -and (-not $frames.Success -or [int]$frames.Groups[1].Value -lt 10)) {
        Diagnose "Dock pointer sweep did not produce enough magnification frames to measure"
    }
    "Frame measurement ${label}: $sample"
}

function Diagnose($why) {
    "---- $why"
    if (Test-Path $env:LITEDOCK_TRACE) { "trace:"; Get-Content $env:LITEDOCK_TRACE }
    if (-not $p.HasExited) { "windows of dock.exe:"; [W]::Windows([uint32]$p.Id) }
    $fg = [W]::GetForegroundWindow(); $c = New-Object System.Text.StringBuilder 64
    [W]::GetClassName($fg, $c, 64) | Out-Null; $r = New-Object RECT; [W]::GetWindowRect($fg, [ref]$r) | Out-Null
    "foreground window: {0} {1},{2} - {3},{4}" -f $c, $r.Left, $r.Top, $r.Right, $r.Bottom
    Shot "0-diagnose" $null
    throw $why
}

$env:LITEDOCK_TRACE = Join-Path $env:RUNNER_TEMP "litedock-trace.txt"
[W]::SetCursorPos(400, 300) | Out-Null
$taskbarPresent = [W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero) -ne [IntPtr]::Zero
$taskbarWasAutoHidden = $taskbarPresent -and [W]::TaskbarAutoHide()
$taskbarWasVisible = $taskbarPresent -and [W]::IsWindowVisible([W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero))
$testQuota = $false
if ($env:GITHUB_ACTIONS -eq "true") {
    $usageDirectory = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::LocalApplicationData)) "LiteDock"
    $usagePath = Join-Path $usageDirectory "ai-usage.json"
    $claudePath = Join-Path $usageDirectory "claude-usage.json"
    if (-not (Test-Path $claudePath)) {
        $statusInput = New-Object System.Diagnostics.ProcessStartInfo
        $statusInput.FileName = $exe
        $statusInput.Arguments = "--claude-usage-status"
        $statusInput.UseShellExecute = $false
        $statusInput.RedirectStandardInput = $true
        $statusInput.RedirectStandardOutput = $true
        $status = [System.Diagnostics.Process]::Start($statusInput)
        $deadline = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 14400
        try {
            $status.StandardInput.WriteLine('{"rate_limits":{"five_hour":{"used_percentage":25,"resets_at":'+
                $deadline+'},"seven_day":{"used_percentage":60,"resets_at":'+($deadline+86400)+'}}}')
            $status.StandardInput.Close()
            if (-not $status.WaitForExit(5000)) { $status.Kill(); throw "Claude Code status-line fixture timed out" }
            $summary = $status.StandardOutput.ReadToEnd()
            if ($status.ExitCode -ne 0 -or $summary -notmatch '5h 75% left' -or $summary -notmatch '7d 40% left') {
                throw "Claude Code status-line conversion did not return the expected quota percentages"
            }
            $saved = Get-Content $claudePath -Raw | ConvertFrom-Json
            if ($saved.windows.Count -ne 2 -or $saved.windows[0].usedPercent -ne 25 -or $saved.windows[1].usedPercent -ne 60) {
                throw "Claude Code status-line file did not persist both documented rate limit buckets"
            }
            "Claude Code status-line fixture converted official 5-hour and weekly fields to 75% and 40% remaining."
        } finally { $status.Dispose() }
    }
    if (-not (Test-Path $usagePath)) {
        New-Item -ItemType Directory -Force -Path $usageDirectory | Out-Null
        $nowQuota = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
        @{providers=@(@{name="CI AI"; observedAt=$nowQuota; windows=@(@{usedPercent=42; windowDurationMins=300; resetsAt=$nowQuota+18000})})} |
            ConvertTo-Json -Depth 6 | Set-Content -Encoding utf8NoBOM -Path $usagePath
        $testQuota = $true
    }
}
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds 4
if ($p.HasExited) { Diagnose "dock.exe exited right after start (code $($p.ExitCode))" }
if ($taskbarWasVisible -and -not (WaitTaskbarVisibility $false)) {
    Diagnose "LiteDock did not completely hide the Windows taskbar by default"
}
if ($taskbarWasVisible) { "LiteDock hid the taskbar by default on a fresh configuration." }
SetIni "windows_taskbar_hide" "0"
if ($taskbarWasVisible -and -not (WaitTaskbarVisibility $true)) {
    Diagnose "LiteDock did not restore the taskbar after disabling complete hide"
}
Start-Sleep -Seconds 2
if ($taskbarPresent -and -not [W]::TaskbarAutoHide()) { Diagnose "LiteDock did not enable Windows taskbar auto-hide" }
if (-not $taskbarPresent) { "Windows taskbar unavailable; native taskbar check skipped" }

$dock = WinRect "LiteDock"
if (-not $dock) { Diagnose "the dock window is not visible" }
"trace:"; Get-Content $env:LITEDOCK_TRACE
"Dock window: {0},{1} - {2},{3}" -f $dock.Left, $dock.Top, $dock.Right, $dock.Bottom
$bar = WinRect "LiteDockMenuBar"
if ($bar) { "Menu bar window: {0},{1} - {2},{3}" -f $bar.Left, $bar.Top, $bar.Right, $bar.Bottom } else { "Menu bar window: not visible" }

$bottom = New-Object System.Drawing.Rectangle 0, ($screen.Height - 240), $screen.Width, 240
Shot "1-dock" $bottom
if ($bar) {
    $barSpan = $bar.Right - $bar.Left
    foreach ($position in @("center", "left", "right")) {
        SetIni "clock_position" $position
        $expected = (@{ left = 0; center = 1; right = 2 })[$position]
        $at = $null
        for ($attempt = 0; $attempt -lt 15; $attempt++) {
            Start-Sleep -Milliseconds 125
            $rows = Select-String -Path $env:LITEDOCK_TRACE -Pattern "menubar clock group: position=(\d+) start=(\d+) width=(\d+)"
            $at = $rows | Select-Object -Last 1
            if ($at -and [int]$at.Matches[0].Groups[1].Value -eq $expected) { break }
        }
        if (-not $at -or [int]$at.Matches[0].Groups[1].Value -ne $expected) {
            Diagnose "Clock and date position did not update to $position"
        }
        $start = [int]$at.Matches[0].Groups[2].Value
        $width = [int]$at.Matches[0].Groups[3].Value
        $middle = $start + $width / 2.0
        if (($position -eq "center" -and [math]::Abs($middle - $barSpan / 2.0) -gt 2) -or
            ($position -eq "left" -and $start -ge $barSpan / 4.0) -or
            ($position -eq "right" -and ($start + $width) -le $barSpan * 0.75)) {
            Diagnose "Clock and date are not in the selected area: $position"
        }
    }
    SetIni "clock_position" "center"
    Start-Sleep -Milliseconds 600
    "Clock and date group checked in left, center and right positions"
    $layout = Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "menubar layout begin" | Select-Object -Last 1
    $positions = @{}
    if ($layout) {
        Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $layout.LineNumber | ForEach-Object {
            if ($_ -match 'menubar item (clock|persian-date|date) (\d+) (\d+)') {
                $positions[$Matches[1]] = [int]$Matches[2]
            }
        }
    }
    if ($positions.ContainsKey("clock") -and $positions.ContainsKey("persian-date") -and $positions.ContainsKey("date")) {
        if ($positions["clock"] -ge $positions["persian-date"] -or $positions["persian-date"] -ge $positions["date"]) {
            Diagnose "The time must lead the Persian and Gregorian dates"
        }
        "Menu bar led with time, then the Persian and Gregorian dates."
    }
    Shot "2-menubar" (New-Object System.Drawing.Rectangle 0, 0, $screen.Width, 60)
    $mirror = Select-String -Path $env:LITEDOCK_TRACE -Pattern 'menubar item tray-app ' -Quiet
    if ($mirror) { "Windows tray detected in the menu bar" }
    else { "No visible Windows tray apps exposed by this runner" }
}

$fixture = New-Object System.Windows.Forms.Form
$fixture.Text = "LiteDock overlap fixture"
$fixture.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
$fixture.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
$fixture.SetBounds(60, 100, 210, 126)
$fixture.Show()
$fixture.Activate()
[W]::SetForegroundWindow($fixture.Handle) | Out-Null
Start-Sleep -Milliseconds 400
function WaitOverlap([int]$expected) {
    for ($attempt=0; $attempt -lt 20; $attempt++) {
        [System.Windows.Forms.Application]::DoEvents()
        $last = Get-Content $env:LITEDOCK_TRACE | Where-Object { $_ -match 'dock: IntelliHide overlap=' } | Select-Object -Last 1
        if ($last -match "dock: IntelliHide overlap=$expected\s*$") { return $true }
        Start-Sleep -Milliseconds 120
    }
    return $false
}
$center = [int](($dock.Left+$dock.Right)/2)
$fixture.SetBounds($center-105, $dock.Bottom-75, 210, 95)
if (-not (WaitOverlap 1)) { $fixture.Dispose(); Diagnose "IntelliHide did not detect foreground overlap" }
Start-Sleep -Milliseconds 650
$fixture.SetBounds(60, 100, 210, 126)
if (-not (WaitOverlap 0)) { $fixture.Dispose(); Diagnose "IntelliHide did not clear after moving the window away" }
$fixture.Dispose()
Start-Sleep -Milliseconds 650
Get-Content $env:LITEDOCK_TRACE | Where-Object { $_ -match "dock slide:|glass timing:" } | Select-Object -Last 16
"IntelliHide detected foreground overlap and cleared after window movement."
SetIni "intellihide" "0"
Start-Sleep -Milliseconds 500

$cx = [int](($dock.Left + $dock.Right) / 2)
$cy = $dock.Bottom - 17
[W]::SetCursorPos($cx, $cy) | Out-Null
Start-Sleep -Seconds 1
Shot "3-hover" $bottom
[W]::SetCursorPos($cx + 70, $cy) | Out-Null
Start-Sleep -Milliseconds 700
Shot "4-hover-moved" $bottom
$halfSweep = [Math]::Min(115, [Math]::Max(32, [int](($dock.Right - $dock.Left) / 4)))
MeasureFrames "LiteDock" "dock-magnification" ($cx - $halfSweep) $cy ($cx + $halfSweep) $cy
if ($p.HasExited) { throw "dock.exe crashed while hovering (code $($p.ExitCode))" }

[W]::SetCursorPos(400, 300) | Out-Null
Start-Sleep -Seconds 1
$p.Refresh()
$cpu = $p.TotalProcessorTime.TotalMilliseconds
Start-Sleep -Seconds 3
$p.Refresh()
$idle = $p.TotalProcessorTime.TotalMilliseconds - $cpu
"Working set: {0:N1} MB, private memory: {1:N1} MB, CPU while idle for 3 s: {2:N0} ms" -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $idle


MeasureDockMemory "cold"

if (Test-Path $ini) { SetIni "scope" "folders" }

$np1 = Start-Process notepad.exe -PassThru
$np2 = Start-Process notepad.exe -PassThru
Start-Sleep -Seconds 3
$dock = WinRect "LiteDock"
$preview = $null
$previewY = $dock.Bottom - 17
for ($x = $dock.Right - 20; $x -gt $dock.Left + 12 -and -not $preview; $x -= 17) {
    [W]::SetCursorPos(400, 300) | Out-Null
    Start-Sleep -Milliseconds 150
    [W]::SetCursorPos($x, $previewY) | Out-Null
    Start-Sleep -Milliseconds 570
    if (WinRect "LiteDockPreview") { Diagnose "Window preview appeared before its 800 ms delay" }
    Start-Sleep -Milliseconds 500
    $preview = WinRect "LiteDockPreview"
    if ($preview) { $previewTileX = $x }
}
if ($preview) {
    $previewTrace = @(Get-Content $env:LITEDOCK_TRACE)
    $previewOwner = $null
    $foundSequence = $false
    foreach ($line in $previewTrace) {
        if ($line -match 'dock: name before preview for (.+)$') { $previewOwner = $Matches[1] }
        if ($line -match 'preview: \d+ windows of (.+)$' -and $Matches[1] -eq $previewOwner) {
            $foundSequence = $true
            break
        }
    }
    if (-not $foundSequence) { Diagnose "Dock did not render the app name before the preview" }
    "Dock displayed the app name before the delayed preview."
    "Preview window: {0},{1} - {2},{3}" -f $preview.Left, $preview.Top, $preview.Right, $preview.Bottom
    $area = New-Object System.Drawing.Rectangle 0, ($preview.Top - 10), $screen.Width, ($screen.Height - $preview.Top + 10)
    Shot "09-preview" $area
    $handoff = Select-String -Path $env:LITEDOCK_TRACE -Pattern 'dock: preview handoff test x=(-?\d+)' |
        Select-Object -Last 1
    if ($handoff) {
        $newX = [int]$handoff.Matches[0].Groups[1].Value
        [W]::SetCursorPos($newX, $previewY) | Out-Null
        Start-Sleep -Milliseconds 220
        if ([W]::FindWindow("LiteDockPreview", [IntPtr]::Zero) -ne [IntPtr]::Zero) {
            Diagnose "The old preview window and its surface stayed allocated over the Launchpad icon"
        }
        "Dock closed the old preview when hovering a different icon without windows."
        [W]::SetCursorPos($previewTileX, $previewY) | Out-Null
        Start-Sleep -Milliseconds 1700
        $preview = WinRect "LiteDockPreview"
        if (-not $preview) { Diagnose "Window preview did not reopen after returning to its icon" }
    }
    [W]::SetCursorPos($preview.Left + 96, $preview.Top + 80) | Out-Null
    Start-Sleep -Milliseconds 450
    $peek = WinRect "LiteDockWindowSpotlight"
    if ($peek) {
        $peekHwnd = [W]::FindWindow("LiteDockWindowSpotlight", [IntPtr]::Zero)
        $dockHwnd = [W]::FindWindow("LiteDock", [IntPtr]::Zero)
        $backdrop = [W]::FindWindow("LiteDockBackdrop", [IntPtr]::Zero)
        $previewHwnd = [W]::FindWindow("LiteDockPreview", [IntPtr]::Zero)
        if (-not [W]::Above($dockHwnd, $peekHwnd) -or -not [W]::Above($previewHwnd, $peekHwnd) -or
            ([W]::IsWindowVisible($backdrop) -and -not [W]::Above($backdrop, $peekHwnd))) {
            Diagnose "Window spotlight was painted in front of Dock or its preview/backdrop"
        }
        $desktop = [W]::FindWindow("LiteDockPeekDesktop", [IntPtr]::Zero)
        if (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "preview: native desktop layer=1" -Quiet) {
            if ($desktop -eq [IntPtr]::Zero -or -not [W]::IsWindowVisible($desktop) -or
                -not [W]::Above($peekHwnd, $desktop)) {
                Diagnose "Desktop Peek layer was not visible below the selected window"
            }
            "Window Peek placed the native desktop below the selected window."
        } else { "The native desktop thumbnail was not available on this runner." }
        Shot "09b-window-spotlight" $null
        [W]::SetCursorPos(400, 300) | Out-Null
        Start-Sleep -Milliseconds 650
        if ([W]::FindWindow("LiteDockWindowSpotlight", [IntPtr]::Zero) -ne [IntPtr]::Zero -or
            [W]::FindWindow("LiteDockPeekDesktop", [IntPtr]::Zero) -ne [IntPtr]::Zero) {
            Diagnose "Window Peek did not release both native windows after the preview closed"
        }
    } else { "Window spotlight unavailable on this runner" }

    $beforeContext = @(Get-Content $env:LITEDOCK_TRACE).Count
    [W]::RightClick($previewTileX, $previewY)
    Start-Sleep -Milliseconds 600
    $context = WinRect "LiteDockPopup"
    if ($context -and (WinRect "LiteDockPreview")) { Diagnose "Preview overlapped the right-click menu" }
    if ($context) {
        $first = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $beforeContext |
            Where-Object { $_ -match 'popup: menu first frame surface=dock eager=1 capture=1 ready=[01]' } |
            Select-Object -First 1
        if (-not $first) { Diagnose "Dock context menu did not request glass before its first frame" }
        $first
        Shot "09c-app-context" (Pad $context 20)
        [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
        Start-Sleep -Milliseconds 400
    } else { "Dock app context menu unavailable on this runner" }
} else { "Preview window: did not open" }
if ($p.HasExited) { throw "dock.exe crashed while showing previews (code $($p.ExitCode))" }
[W]::SetCursorPos(400, 300) | Out-Null
Start-Sleep -Seconds 1

MeasureDockMemory "after-preview"
function BarItem($kind) {
    $layout = Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "menubar layout begin" | Select-Object -Last 1
    if (-not $layout) { return $null }
    $line = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $layout.LineNumber |
        Where-Object { $_ -match "menubar item $kind (\d+) (\d+)" } | Select-Object -Last 1
    if ($line -match "menubar item $kind (\d+) (\d+)") { return @([int]$Matches[1], [int]$Matches[2]) }
    return $null
}
function OpenBar($kind, $name, $w, $h) {
    $pt = BarItem $kind
    if (-not $pt) { "Menu bar item ${kind}: not found"; return }
    [W]::Click($pt[0], $pt[1])
    Start-Sleep -Milliseconds 900
    $x = [Math]::Max(0, $pt[0] - $w / 2)
    if ($pt[0] + $w / 2 -gt $screen.Width) { $x = $screen.Width - $w }
    if ($pt[0] -lt $w / 2) { $x = 0 }
    Shot $name (New-Object System.Drawing.Rectangle ([int]$x), 0, ([int]$w), ([int]$h))
    $closeHandle = [IntPtr]::Zero
    if ($name -eq "14-control-center") {
        $closeHandle = [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero)
        $bounds = WinRect "LiteDockPopup"
        if ($bounds) {
            $centerX = [int](($bounds.Left + $bounds.Right) / 2)
            MeasureFrames "LiteDockPopup" "control-center-hover" $centerX ($bounds.Top + 65) $centerX ($bounds.Bottom - 55)
        }
    }
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    if ($p.HasExited) { throw "dock.exe crashed after opening $kind (code $($p.ExitCode))" }
    if ($closeHandle -ne [IntPtr]::Zero) {
        $closePattern = "popup fade: closed hwnd=$($closeHandle.ToInt64()) frames=(?:[2-9]|[1-9][0-9]+) final-alpha=0"
        if (-not (WaitNoticeTrace $closePattern)) { Diagnose "Control Center did not submit a fully transparent final fade frame" }
        "Control Center fade finished with a fully transparent frame."
    }
}
function SendNoticeSnapshot($writer, [uint32]$id, [uint32]$banner, [uint32]$count = 1) {
    $writer.Write([uint32]0x4c444e02)
    $writer.Write([uint32]1)
    $writer.Write($count)
    for ($entry = 0; $entry -lt $count; $entry++) {
        $writer.Write([uint32]($id + $entry))
    $values = @("LiteDock CI", "New message", "Synthetic notification for the center")
    $sizes = @(64, 96, 192)
    for ($i = 0; $i -lt $values.Length; $i++) {
        $value = $values[$i]
        for ($j = 0; $j -lt $sizes[$i]; $j++) {
            $v = if ($j -lt $value.Length) { [uint16]$value[$j] } else { [uint16]0 }
            $writer.Write($v)
        }
    }
        $writer.Write($banner)
    }
    $writer.Flush()
}

function WaitNoticeTrace($pattern, $previousMatches = 0) {
    for ($i = 0; $i -lt 32; $i++) {
        if (@(Select-String -Path $env:LITEDOCK_TRACE -Pattern $pattern).Count -gt $previousMatches) { return $true }
        Start-Sleep -Milliseconds 125
    }
    return $false
}

function CloseNoticeCenter {
    $popup = [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero)
    [uint32]$owner = 0
    [void][W]::GetWindowThreadProcessId($popup, [ref]$owner)
    if ($owner -ne $p.Id -or -not [W]::IsWindowVisible($popup) -or
        -not [W]::PostMessage($popup, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
        Diagnose "Could not close the visible Dock notification center"
    }
    for ($i = 0; $i -lt 32; $i++) {
        if (-not [W]::IsWindowVisible($popup)) { return }
        Start-Sleep -Milliseconds 125
    }
    Diagnose "The Dock notification center stayed open"
}

$pt = BarItem "notifications"
if (-not $pt) { Diagnose "The top-right bell is missing" }
[W]::Click($pt[0], $pt[1])
if (-not (WaitNoticeTrace "notice: opening Windows notification center")) {
    Diagnose "The disconnected bell did not open Windows notifications"
}
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 450
[W]::RightClick($pt[0], $pt[1])
if (-not (WaitNoticeTrace "notice: center opened local=\d+ windows=0 connected=0")) {
    Diagnose "The bell did not distinguish disconnected Windows history from an empty connected list"
}
CloseNoticeCenter
$pipe = [System.IO.Pipes.NamedPipeServerStream]::new(
    "LiteDock.NotificationCenter.$((Get-Process -Id $PID).SessionId)",
    [System.IO.Pipes.PipeDirection]::Out, 1, [System.IO.Pipes.PipeTransmissionMode]::Byte,
    ([System.IO.Pipes.PipeOptions]::Asynchronous -bor [System.IO.Pipes.PipeOptions]::CurrentUserOnly))
try {
    $accept = $pipe.WaitForConnectionAsync()
    if (-not $accept.Wait(8000)) { Diagnose "The dock did not connect to the notification source" }
    $writer = [System.IO.BinaryWriter]::new($pipe)
    SendNoticeSnapshot $writer 99 1 2
    if (-not (WaitNoticeTrace "notice: Windows snapshot connected=1 count=2")) {
        Diagnose "The notification center did not receive the initial list"
    }
    if (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "notice: new Windows notification marked unread" -Quiet) {
        Diagnose "The first snapshot incorrectly marked existing notifications as new"
    }
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace "notice: center opened local=\d+ windows=2 connected=1")) {
        Diagnose "The bell did not show the pre-existing Windows notification history"
    }
    if (WinRect "LiteDockNotice") { Diagnose "Existing Windows notifications replayed a banner" }
    CloseNoticeCenter
    "The bell displayed two pre-existing Windows notices without replaying a banner."
    SendNoticeSnapshot $writer 102 0
    if (-not (WaitNoticeTrace "notice: new Windows notification marked unread")) {
        Diagnose "A new notification did not start the top-right badge"
    }
    if (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "notice: app banner shown" -Quiet) {
        Diagnose "An initial or filtered notification incorrectly showed a banner"
    }
    SendNoticeSnapshot $writer 103 1
    if (-not (WaitNoticeTrace "notice: app banner shown")) {
        Diagnose "A new Windows notification did not reach the native Dock banner renderer"
    }
    Start-Sleep -Milliseconds 500
    $banner = WinRect "LiteDockNotice"
    if (-not $banner) { Diagnose "The actual LiteDock banner window was not visible" }
    Shot "09d-native-app-banner" (Pad $banner 8)
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace "notice: center opened local=\d+ windows=1")) {
        Diagnose "The bell did not open the center with the current Windows list"
    }
    Start-Sleep -Milliseconds 600
    $center = WinRect "LiteDockPopup"
    if (-not $center) { Diagnose "The notification center was not visible" }
    Shot "09d-notification-center" (Pad $center 8)
    CloseNoticeCenter
} finally {
    $pipe.Dispose()
}
"The right-hand bell opened the center, and a new test app notification used the native LiteDock banner."

if ($testQuota) {
    $quotaPoint = BarItem "ai-usage"
    if (-not $quotaPoint) { Diagnose "A supported quota was available but its ring was missing" }
    [W]::Click($quotaPoint[0], $quotaPoint[1])
    Start-Sleep -Milliseconds 650
    $quotaWindow = WinRect "LiteDockPopup"
    if (-not $quotaWindow -or -not (WaitNoticeTrace "ai usage: detail opened")) {
        Diagnose "The AI quota ring did not open its detail panel"
    }
    Shot "09e-ai-quota" (Pad $quotaWindow 8)
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    Remove-Item -LiteralPath $usagePath
    "The quota ring opened details using a local test reading."
}
Add-Type -AssemblyName Microsoft.VisualBasic
if ($env:GITHUB_ACTIONS -eq "true") {
    if (-not (WaitNoticeTrace "dock: recycle shell subscription=1")) {
        Diagnose "The dock did not subscribe to Recycle Bin changes"
    }
    $beforeRecycle = @(Get-Content $env:LITEDOCK_TRACE).Count
    if (-not [W]::SignalRecycleBin()) { Diagnose "The runner could not signal the Recycle Bin shell item" }
    $updated = $false
    for ($attempt = 0; $attempt -lt 32; $attempt++) {
        $changes = (Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $beforeRecycle) -join "`n"
        if ($changes -match '(?s)dock: recycle shell event.*dock: recycle state=[01]') {
            $updated = $true
            break
        }
        Start-Sleep -Milliseconds 125
    }
    if (-not $updated) { Diagnose "The Recycle Bin shell event did not lead to a background query" }
    "The Recycle Bin read responded to a Windows shell event without rescanning application windows."
}

[Microsoft.VisualBasic.Interaction]::AppActivate($np2.Id) | Out-Null
Start-Sleep -Seconds 1
Shot "10-menubar-notepad" (New-Object System.Drawing.Rectangle 0, 0, $screen.Width, 40)
OpenBar "menu" "11-app-menu" 420 420
OpenBar "system" "12-system-menu" 420 520
$systemItem = BarItem "system"
if (-not $systemItem) { Diagnose "System menu was not available for the Task Manager test" }
$systemMenuStart = @(Get-Content $env:LITEDOCK_TRACE).Count
[W]::Click($systemItem[0], $systemItem[1])
$taskManagerRow = $null
for ($attempt = 0; $attempt -lt 24; $attempt++) {
    $taskManagerRow = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $systemMenuStart |
        Select-String -Pattern 'system menu: Task Manager at (-?\d+) (-?\d+)' | Select-Object -Last 1
    if ($taskManagerRow) { break }
    Start-Sleep -Milliseconds 125
}
if (-not $taskManagerRow -or -not (WinRect "LiteDockPopup")) { Diagnose "Task Manager row did not appear in the system menu" }
[W]::Click([int]$taskManagerRow.Matches[0].Groups[1].Value, [int]$taskManagerRow.Matches[0].Groups[2].Value)
$taskManagerLaunched = $false
for ($attempt = 0; $attempt -lt 20; $attempt++) {
    if (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "task manager: system launch accepted" -Quiet) {
        $taskManagerLaunched = $true
        break
    }
    Start-Sleep -Milliseconds 125
}
if (-not $taskManagerLaunched) { Diagnose "System menu did not launch Windows Task Manager" }
"System menu Task Manager action accepted by Windows."
[Microsoft.VisualBasic.Interaction]::AppActivate($np2.Id) | Out-Null
$trayItem = BarItem "tray-app"
if ($systemItem -and $trayItem) {
    [W]::Click($systemItem[0], $systemItem[1])
    Start-Sleep -Milliseconds 450
    $menuBeforeHover = [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero)
    if ($menuBeforeHover -eq [IntPtr]::Zero) { Diagnose "System menu did not open for the tray hover check" }
    $trayItem = BarItem "tray-app"
    if ($trayItem) {
        [W]::SetCursorPos($trayItem[0], $trayItem[1]) | Out-Null
        Start-Sleep -Milliseconds 450
        $after = BarItem "tray-app"
        if ($after -and $after[0] -eq $trayItem[0] -and $after[1] -eq $trayItem[1] -and
            [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero) -ne $menuBeforeHover) {
            Diagnose "Hovering a tray icon switched away from the open menu"
        }
    }
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
}
$trayOverflow = BarItem "tray-overflow"
if ($trayOverflow -and -not [W]::TrayOverflowVisible()) {
    [W]::Click($trayOverflow[0], $trayOverflow[1])
    $opened = $false
    for ($i = 0; $i -lt 20 -and -not $opened; $i++) {
        Start-Sleep -Milliseconds 100
        $opened = [W]::TrayOverflowVisible()
    }
    if ($opened) {
        "Native Windows tray overflow opened from LiteDock."
        [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    } elseif (-not (Select-String -Path $env:LITEDOCK_TRACE -Pattern "tray mirror: Explorer overflow invoked " -Quiet)) {
        Diagnose "Tray overflow click did not reach Explorer integration"
    } else {
        "Windows did not show a detectable tray overflow window on this runner."
    }
}
OpenBar "clock" "13-calendar" 460 520
OpenBar "control" "14-control-center" 480 720

$controlButton = BarItem "control"
if (-not $controlButton) { Diagnose "Control Center button not found" }
$beforeWindowsControls = @(Get-Content $env:LITEDOCK_TRACE).Count
[W]::Click($controlButton[0], $controlButton[1])
Start-Sleep -Milliseconds 600
function ClickControlTrace($pattern, $after) {
    for ($attempt = 0; $attempt -lt 24; $attempt++) {
        $hit = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $after |
            Where-Object { $_ -match $pattern } | Select-Object -Last 1
        if ($hit -match $pattern) {
            [W]::Click([int]$Matches[1], [int]$Matches[2])
            return
        }
        Start-Sleep -Milliseconds 150
    }
    Diagnose "A Control Center shortcut was missing: $pattern"
}
ClickControlTrace 'control center: windows tab (\d+) (\d+)' $beforeWindowsControls
Start-Sleep -Milliseconds 600
$windowsControls = WinRect "LiteDockPopup"
if (-not $windowsControls) { Diagnose "Windows controls did not appear within Control Center" }
Shot "14b-windows-controls" (Pad $windowsControls 12)
ClickControlTrace 'control center: windows power (\d+) (\d+)' $beforeWindowsControls
if (-not (WaitNoticeTrace "control center: power opened from Windows controls")) {
    Diagnose "Power did not open as a Control Center subpanel"
}
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 500
OpenBar "volume" "15-sound" 480 420
OpenBar "wifi" "16-wifi" 480 420
OpenBar "input" "17-keyboard" 420 360

if (Test-Path $ini) {
    SetIni "weather_lat" "35.6892"
    SetIni "weather_lon" "51.3890"
    SetIni "weather_place" "Tehran"
    Start-Sleep -Seconds 6
    Shot "18-menubar-weather" (New-Object System.Drawing.Rectangle ($screen.Width - 700), 0, 700, 40)
    OpenBar "weather" "19-weather" 480 760
}

OpenBar "stats-cpu" "25-activity-cpu" 480 500
OpenBar "stats-gpu" "27-activity-gpu" 480 500
Shot "26-tray" (New-Object System.Drawing.Rectangle ($screen.Width - 520), ($screen.Height - 70), 520, 70)

MeasureDockMemory "after-menubar-panels"
$gameDir = Join-Path $env:RUNNER_TEMP "litedock-games"
New-Item -ItemType Directory -Force -Path $gameDir | Out-Null
$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $gameDir "LiteDockFixtureGame.lnk"))
$shortcut.TargetPath = Join-Path $env:WINDIR "System32\notepad.exe"
$shortcut.Save()
foreach ($name in "LiteDockArrowA", "LiteDockArrowB") {
    $keyApp = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $gameDir "$name.lnk"))
    $keyApp.TargetPath = $shortcut.TargetPath
    $keyApp.Save()
}
SetIni "launchpad_game_folders" $gameDir
Start-Sleep -Seconds 2
MeasureDockMemory "before-launcher-home"

$launcherHomePattern = "launcher: opened mode=0$"
$previousLauncherOpens = @(Select-String -Path $env:LITEDOCK_TRACE -Pattern $launcherHomePattern).Count
if (-not (Select-String -Path $ini -Pattern '^\s*windows_key\s*=\s*1\s*
Start-Sleep -Milliseconds 650
[System.Windows.Forms.SendKeys]::SendWait("LiteDockArrow")
if (-not (WaitNoticeTrace "spotlight: first result LiteDockArrowA at")) {
    Diagnose "Launcher did not find its keyboard test applications"
}
[System.Windows.Forms.SendKeys]::SendWait("{DOWN}{ENTER}")
if (-not (WaitNoticeTrace "spotlight: opened LiteDockArrowB")) {
    Diagnose "Arrow Down and Enter did not launch the second application"
}
Start-Sleep -Milliseconds 500
MeasureDockMemory "after-launcher-home"
Start-Process -FilePath $exe -ArgumentList "--launchpad" | Out-Null
Start-Sleep -Milliseconds 650
[System.Windows.Forms.SendKeys]::SendWait("^g")
Start-Sleep -Seconds 4
$launchPanel = WinRect "LiteDockPopup"
if (-not $launchPanel) { Diagnose "Floating Launchpad did not open" }
if ($launchPanel -and (($launchPanel.Right - $launchPanel.Left) -ge $screen.Width -or
                     ($launchPanel.Bottom - $launchPanel.Top) -ge $screen.Height)) {
    Diagnose "Floating Launchpad unexpectedly covered the full monitor"
}
Shot "20-launchpad" $null
[System.Windows.Forms.SendKeys]::SendWait("{PGDN}{PGUP}")
Start-Sleep -Milliseconds 600
if ($p.HasExited) { throw "dock.exe crashed while switching Launchpad pages" }
[System.Windows.Forms.SendKeys]::SendWait("note")
Start-Sleep -Seconds 1
Shot "21-launchpad-search" $null
[System.Windows.Forms.SendKeys]::SendWait("{BACKSPACE 4}LiteDockFixtureGame")
Start-Sleep -Seconds 1
$launchHandle = [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero)
$launchScale = [W]::GetDpiForWindow($launchHandle) / 96.0
[W]::RightClick([int]($launchPanel.Left + 260 * $launchScale),
                [int]($launchPanel.Top + 126 * $launchScale))
$fixtureMenu = $false
for ($i = 0; $i -lt 30; $i++) {
    $popups = [regex]::Matches([W]::Windows([uint32]$p.Id), "LiteDockPopup visible=True").Count
    if ($popups -ge 2 -and
        (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "launchpad: context for LiteDockFixtureGame (category=Games)" -Quiet)) {
        $fixtureMenu = $true
        break
    }
    Start-Sleep -Milliseconds 130
}
if (-not $fixtureMenu) { Diagnose "Launchpad did not open a context menu for a game discovered in a custom folder" }
"Launchpad showed a separate right-click menu for a game in a configured folder."
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 450
$beforeDrag = WinRect "LiteDockPopup"
if (-not $beforeDrag) { Diagnose "The launcher closed when its app menu was dismissed" }
$oldSpan = $beforeDrag.Right - $beforeDrag.Left
$afterDrag = $null
if ($oldSpan -gt 660 * $launchScale) {
    $edgeX = [int]($beforeDrag.Right - 34 * $launchScale)
    $edgeY = [int](($beforeDrag.Top + $beforeDrag.Bottom) / 2)
    [W]::SetCursorPos($edgeX, $edgeY) | Out-Null
    Start-Sleep -Milliseconds 160
    [W]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero)
    try {
        if (-not (WaitNoticeTrace 'popup: resize captured axes=1,0')) {
            Diagnose "Launcher did not capture the pointer on its right edge"
        }
        [W]::SetCursorPos([int]($edgeX - 38 * $launchScale), $edgeY) | Out-Null
        for ($attempt = 0; $attempt -lt 24; $attempt++) {
            $afterDrag = WinRect "LiteDockPopup"
            if ($afterDrag -and ($afterDrag.Right - $afterDrag.Left) -le ($oldSpan - 40 * $launchScale)) { break }
            Start-Sleep -Milliseconds 100
        }
    } finally {
        [W]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
    }
    Start-Sleep -Milliseconds 380
    $afterDrag = WinRect "LiteDockPopup"
    if (-not $afterDrag -or ($afterDrag.Right - $afterDrag.Left) -gt ($oldSpan - 40 * $launchScale)) {
        Diagnose "Dragging the floating launcher edge did not resize it"
    }
    "Launcher resized from an edge without closing."
}
$powerPanel = WinRect "LiteDockPopup"
[W]::Click([int]($powerPanel.Right - 89 * $launchScale), [int]($powerPanel.Top + 61 * $launchScale))
$powerOpen = $false
for ($i = 0; $i -lt 20; $i++) {
    if ([regex]::Matches([W]::Windows([uint32]$p.Id), "LiteDockPopup visible=True").Count -ge 2) {
        $powerOpen = $true
        break
    }
    Start-Sleep -Milliseconds 120
}
if (-not $powerOpen) { Diagnose "Launchpad Power menu did not open" }
"Launchpad Power menu opened; no power action was selected."
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 350
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 600
if ($p.HasExited) { throw "dock.exe crashed in Launchpad (code $($p.ExitCode))" }
if ($afterDrag) {
    Start-Process -FilePath $exe -ArgumentList "--launchpad" | Out-Null
    Start-Sleep -Milliseconds 650
    [System.Windows.Forms.SendKeys]::SendWait("^g")
    Start-Sleep -Seconds 2
    $reopenedLaunchpad = WinRect "LiteDockPopup"
    if (-not $reopenedLaunchpad -or [Math]::Abs(($reopenedLaunchpad.Right - $reopenedLaunchpad.Left) -
                                               ($afterDrag.Right - $afterDrag.Left)) -gt 3 * $launchScale) {
        Diagnose "Launchpad did not retain its manually resized width"
    }
    "Launcher retained its resized width after closing and reopening."
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
}


MeasureDockMemory "after-launcher-grid"
Start-Sleep -Seconds 9
if (-not (WaitNoticeTrace 'launchpad: isolated icon worker delivered [1-9][0-9]* icons and exited')) {
    Diagnose "Launcher did not receive icons from the isolated Windows decoder"
}
$iconChildren = @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($p.Id) AND Name = 'dock.exe'" |
    Where-Object { $_.CommandLine -like '*--launcher-icon-worker*' })
if ($iconChildren.Count) { Diagnose "An icon decoder stayed running after the launcher closed" }
MeasureDockMemory "after-launcher-grid-idle"
$pt = BarItem "search"
if ($pt) {
    [W]::Click($pt[0], $pt[1])
    Start-Sleep -Seconds 1
    $area = New-Object System.Drawing.Rectangle ([int]($screen.Width / 2 - 420)), ([int]($screen.Height * 0.18)), 840, 700
    Shot "27-spotlight-empty" $area
    $launcherRequest = [W]::RegisterWindowMessage("LiteDock.OpenSettings")
    $launcherOwner = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
    foreach ($request in 1, 2, 1, 2) {
        if (-not [W]::PostMessage($launcherOwner, $launcherRequest, [IntPtr]$request, [IntPtr]::Zero)) {
            Diagnose "Could not repeat the launcher request"
        }
    }
    [System.Windows.Forms.SendKeys]::SendWait("LiteDockFixtureG")
    Start-Sleep -Milliseconds 500
    $searchBounds = WinRect "LiteDockPopup"
    if (-not $searchBounds -or ($searchBounds.Right - $searchBounds.Left) -ge $screen.Width) {
        Diagnose "Spotlight did not fit the monitor"
    }
    [System.Windows.Forms.SendKeys]::SendWait("^k")
    if (-not (WaitNoticeTrace 'spotlight: action menu for LiteDockFixtureGame')) {
        Diagnose "Spotlight Ctrl+K did not open actions for the selected app"
    }
    Shot "27b-spotlight-actions" $area
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 550
    if (-not (WinRect "LiteDockPopup")) { Diagnose "Escape closed Spotlight instead of only its action menu" }
    "Spotlight Ctrl+K opened contextual app actions and Escape returned to Search."
    $firstResult = Select-String -Path $env:LITEDOCK_TRACE -Pattern 'spotlight: first result LiteDockFixtureGame at (-?\d+) (-?\d+)' |
        Select-Object -Last 1
    if (-not $firstResult) { Diagnose "Spotlight did not locate the native-menu test result" }
    $menuStart = @(Get-Content $env:LITEDOCK_TRACE).Count
    [W]::RightClick([int]$firstResult.Matches[0].Groups[1].Value, [int]$firstResult.Matches[0].Groups[2].Value)
    Start-Sleep -Milliseconds 550
    $rightClickTrace = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $menuStart
    if (-not ($rightClickTrace -match 'spotlight: action menu for LiteDockFixtureGame')) {
        Diagnose "Spotlight right-click did not open contextual actions for the selected app"
    }
    MeasureDockMemory "before-native-menu"
    [System.Windows.Forms.SendKeys]::SendWait("w")
    Start-Sleep -Milliseconds 200
    [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
    $nativeShown = $false
    for ($attempt = 0; $attempt -lt 30; $attempt++) {
        $native = [W]::FindWindow("#32768", [IntPtr]::Zero)
        $nativeTrace = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $menuStart
        if ($native -ne [IntPtr]::Zero -and [W]::IsWindowVisible($native) -and
            ($nativeTrace -match 'shell: native Windows options available')) {
            $nativeShown = $true
            break
        }
        Start-Sleep -Milliseconds 125
    }
    if (-not $nativeShown) { Diagnose "Spotlight right-click could not open live Windows shell options" }
    Shot "27c-spotlight-windows-options" $area
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    MeasureDockMemory "after-native-menu"
    "Spotlight right-click opened the real Windows shell menu without selecting a native action."
    [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
    Start-Sleep -Milliseconds 600
    if (WinRect "LiteDockPopup") { Diagnose "Spotlight did not open the selected app" }
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace 'spotlight: home frequent LiteDockFixtureGame native-icon')) {
        Diagnose "Spotlight did not show the launched application with its full name and icon"
    }
    [System.Windows.Forms.SendKeys]::SendWait("LiteDockFixtureG")
    Start-Sleep -Milliseconds 350
    [System.Windows.Forms.SendKeys]::SendWait("^p")
    Start-Sleep -Milliseconds 350
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace 'spotlight: home pinned LiteDockFixtureGame native-icon')) {
        Diagnose "Spotlight did not preserve the pinned application and its icon"
    }
    "Spotlight reopened with the launched app name and native icon, then displayed the same pinned app."
    [System.Windows.Forms.SendKeys]::SendWait("note")
    Start-Sleep -Seconds 2
    Shot "28-spotlight-note" $area
    [System.Windows.Forms.SendKeys]::SendWait("{DOWN}")
    Start-Sleep -Milliseconds 400
    Shot "29-spotlight-down" $area
    [System.Windows.Forms.SendKeys]::SendWait("^3")
    Start-Sleep -Milliseconds 300
    if (-not (Select-String -Path $env:LITEDOCK_TRACE -Pattern 'spotlight: browse mode=3' -Quiet)) {
        Diagnose "Spotlight Ctrl+3 did not switch to Actions"
    }
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 600
    if ($p.HasExited) { throw "dock.exe crashed in Spotlight (code $($p.ExitCode))" }
}
[System.Windows.Forms.SendKeys]::SendWait("% ")
Start-Sleep -Seconds 1
[System.Windows.Forms.SendKeys]::SendWait("readme")
Start-Sleep -Seconds 2
Shot "30-spotlight-hotkey" (New-Object System.Drawing.Rectangle ([int]($screen.Width / 2 - 420)), ([int]($screen.Height * 0.18)), 840, 700)
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 600
Get-Content $env:LITEDOCK_TRACE | Where-Object { $_ -match "launchpad|preview|weather|edges|index|search|spotlight|stats|tray" }
Stop-Process -Id $np1.Id, $np2.Id -Force -ErrorAction SilentlyContinue

MeasureDockMemory "after-search"
SetIni "show_unpinned_windows" "0"
Start-Sleep -Milliseconds 800
Start-Process -FilePath $exe -ArgumentList "--settings" | Out-Null
Start-Sleep -Seconds 2
$set = WinRect "LiteDockSettings"
if (-not $set) { Diagnose "Settings window did not open" }
if (-not (Select-String -Path $env:LITEDOCK_TRACE -Pattern "dock: settings listed=1" -Quiet)) {
    Diagnose "Settings window was not shown in Dock with unpinned apps disabled"
}
MeasureDockMemory "settings-open"
Shot "05-settings" (Pad $set 8)
$settingsWindow = [W]::FindWindow("LiteDockSettings", [IntPtr]::Zero)
[W]::SetForegroundWindow($settingsWindow) | Out-Null
[System.Windows.Forms.SendKeys]::SendWait("^fspace between dock icons")
Start-Sleep -Milliseconds 600
Shot "32-settings-search" (Pad $set 8)
$spacingPattern = '(?ms)^\[dock\](?:(?!^\[).)*?^[ \t]*spacing[ \t]*=[ \t]*([0-9]+(?:\.[0-9]+)?)[ \t]*\r?$'
$invariant = [System.Globalization.CultureInfo]::InvariantCulture
$spacingBefore = [regex]::Match((Get-Content -Raw $ini), $spacingPattern)
if (-not $spacingBefore.Success) { Diagnose "Could not read the starting Dock icon spacing" }
$spacingExpected = [double]::Parse($spacingBefore.Groups[1].Value, $invariant) + 1
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{RIGHT}")
Start-Sleep -Milliseconds 1600
$spacingAfter = [regex]::Match((Get-Content -Raw $ini), $spacingPattern)
if (-not $spacingAfter.Success -or
    [math]::Abs([double]::Parse($spacingAfter.Groups[1].Value, $invariant) - $spacingExpected) -gt 0.001) {
    Diagnose "Keyboard did not adjust Dock icon spacing after settings search"
}
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
$dpiScale = [Math]::Max(1.0, ([W]::GetDpiForWindow($settingsWindow) / 96.0))
[W]::SetWindowPos($settingsWindow, [IntPtr]::Zero, 0, 0, [int](500*$dpiScale), [int](410*$dpiScale), 0x16) | Out-Null
Start-Sleep -Milliseconds 500
$smallSettings = WinRect "LiteDockSettings"
if (-not $smallSettings) { Diagnose "Settings disappeared during resize" }
Shot "33-settings-compact" (Pad $smallSettings 8)
SetIni "notice_position" "bottom-right"
SetIni "notice_direction" "left"
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait("^fpreview notification")
Start-Sleep -Milliseconds 300
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{ENTER}")
Start-Sleep -Milliseconds 400
$notice = WinRect "LiteDockNotice"
if (-not $notice) { Diagnose "Notification preview did not open from Settings" }
if ($notice.Top -lt $screen.Height / 2 -or $notice.Left -lt $screen.Width / 2) {
    Diagnose "Notification preview did not use the saved bottom-right position"
}
if ([W]::GetForegroundWindow() -ne $settingsWindow) { Diagnose "Notification banner took keyboard focus" }
Shot "34-notification-preview" (Pad $notice 10)
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
[System.Windows.Forms.SendKeys]::SendWait("^fcopy tray diagnostics")
Start-Sleep -Milliseconds 300
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{ENTER}")
Start-Sleep -Milliseconds 250
$trayReport = Get-Clipboard -Raw
if ($trayReport -notmatch '^Dock tray diagnostics' -or $trayReport -notmatch 'Artwork:' -or
    $trayReport -notmatch 'Right-click:') { Diagnose "Copy Tray Diagnostics did not copy a report" }
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")


if (Test-Path $ini) {
    SetIni "theme" "dark"
    SetIni "position" "left"
    Start-Sleep -Seconds 3
    Shot "22-left-dark" (New-Object System.Drawing.Rectangle 0, 0, 300, $screen.Height)
    Shot "23-menubar-dark" (New-Object System.Drawing.Rectangle 0, 0, $screen.Width, 60)
    SetIni "position" "bottom"
    SetIni "style" "frosted"
    Start-Sleep -Seconds 3
    Shot "24-frosted-dark" $bottom
    $set = WinRect "LiteDockSettings"
    if ($set) { Shot "31-settings-dark" (Pad $set 8) }
    if ($p.HasExited) { throw "dock.exe exited after a settings change (code $($p.ExitCode))" }
}

[W]::SetCursorPos(400, 300) | Out-Null
Start-Sleep -Seconds 2
$p.Refresh()
$cpu = $p.TotalProcessorTime.TotalMilliseconds
Start-Sleep -Seconds 10
$p.Refresh()
$idle = $p.TotalProcessorTime.TotalMilliseconds - $cpu
"Later: working set {0:N1} MB, private memory {1:N1} MB, CPU while idle for 10 s: {2:N0} ms ({3:N2}% of one core)" -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $idle, ($idle / 100)

[W]::SetForegroundWindow($settingsWindow) | Out-Null
[System.Windows.Forms.SendKeys]::SendWait("%{F4}")
Start-Sleep -Seconds 1
if ((WinRect "LiteDockSettings") -or -not (Select-String -Path $env:LITEDOCK_TRACE -Pattern "dock: settings listed=0" -Quiet)) {
    Diagnose "Closing Settings did not remove its Dock entry"
}
MeasureDockMemory "warm-idle"
$app = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
if ($app -eq [IntPtr]::Zero -or -not [W]::PostMessage($app, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
    Diagnose "Could not close LiteDock normally"
}
if (-not $p.WaitForExit(8000)) { Diagnose "LiteDock did not exit after WM_CLOSE" }
if ($p.ExitCode -ne 0) { throw "LiteDock exited with code $($p.ExitCode)" }
if ($taskbarPresent) {
    if ([W]::TaskbarAutoHide() -ne $taskbarWasAutoHidden) { throw "LiteDock did not restore Windows taskbar auto-hide" }
    "Windows taskbar auto-hide enabled while LiteDock ran and restored on normal exit (prior=$taskbarWasAutoHidden)"
}
if (Test-Path $ini) { "dock.ini was created:"; Get-Content $ini | Select-Object -First 12 }

if ($taskbarPresent -and [W]::IsWindowVisible([W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero))) {
    $guardBaseline = [W]::TaskbarAutoHide()
    SetIni "monitor" "primary"
    SetIni "windows_taskbar_hide" "1"
    try {
        foreach ($force in @($false, $true)) {
            $p = Start-Process -FilePath $exe -PassThru
            if (-not (WaitTaskbarVisibility $false) -or $p.HasExited) {
                Diagnose "Complete taskbar hide did not hide the Explorer taskbar"
            }
            [W]::SetCursorPos(($screen.Width / 2), ($screen.Height - 1)) | Out-Null
            Start-Sleep -Milliseconds 700
            if ([W]::IsWindowVisible([W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero))) {
                Diagnose "Complete taskbar hide revealed the taskbar at the screen edge"
            }
            if ($force) {
                Stop-Process -Id $p.Id -Force
            } else {
                $app = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
                if ($app -eq [IntPtr]::Zero -or -not [W]::PostMessage($app, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
                    Diagnose "Could not close LiteDock during taskbar guard verification"
                }
            }
            if (-not $p.WaitForExit(8000) -or -not (WaitTaskbarVisibility $true) -or
                [W]::TaskbarAutoHide() -ne $guardBaseline) {
                Diagnose "Taskbar guard did not restore visibility and native auto-hide"
            }
            "Taskbar guard hid the taskbar at the screen edge and restored it after exit (forced=$force)"
        }
    } finally {
        if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        SetIni "windows_taskbar_hide" "0"
    }
} else {
    "Native taskbar was not visible; complete taskbar hide smoke test skipped."
}
 -Quiet)) {
    Diagnose "The Windows key is not enabled by default"
}
[W]::keybd_event(0x5B, 0, 1, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[W]::keybd_event(0x5B, 0, 3, [IntPtr]::Zero)
if (-not (WaitNoticeTrace $launcherHomePattern $previousLauncherOpens)) { Diagnose "A standalone Windows key press did not open the Launcher" }
Start-Sleep -Milliseconds 650
[System.Windows.Forms.SendKeys]::SendWait("LiteDockArrow")
if (-not (WaitNoticeTrace "spotlight: first result LiteDockArrowA at")) {
    Diagnose "Launcher did not find its keyboard test applications"
}
[System.Windows.Forms.SendKeys]::SendWait("{DOWN}{ENTER}")
if (-not (WaitNoticeTrace "spotlight: opened LiteDockArrowB")) {
    Diagnose "Arrow Down and Enter did not launch the second application"
}
Start-Sleep -Milliseconds 500
MeasureDockMemory "after-launcher-home"
Start-Process -FilePath $exe -ArgumentList "--launchpad" | Out-Null
Start-Sleep -Milliseconds 650
[System.Windows.Forms.SendKeys]::SendWait("^g")
Start-Sleep -Seconds 4
$launchPanel = WinRect "LiteDockPopup"
if (-not $launchPanel) { Diagnose "Floating Launchpad did not open" }
if ($launchPanel -and (($launchPanel.Right - $launchPanel.Left) -ge $screen.Width -or
                     ($launchPanel.Bottom - $launchPanel.Top) -ge $screen.Height)) {
    Diagnose "Floating Launchpad unexpectedly covered the full monitor"
}
Shot "20-launchpad" $null
[System.Windows.Forms.SendKeys]::SendWait("{PGDN}{PGUP}")
Start-Sleep -Milliseconds 600
if ($p.HasExited) { throw "dock.exe crashed while switching Launchpad pages" }
[System.Windows.Forms.SendKeys]::SendWait("note")
Start-Sleep -Seconds 1
Shot "21-launchpad-search" $null
[System.Windows.Forms.SendKeys]::SendWait("{BACKSPACE 4}LiteDockFixtureGame")
Start-Sleep -Seconds 1
$launchHandle = [W]::FindWindow("LiteDockPopup", [IntPtr]::Zero)
$launchScale = [W]::GetDpiForWindow($launchHandle) / 96.0
[W]::RightClick([int]($launchPanel.Left + 260 * $launchScale),
                [int]($launchPanel.Top + 126 * $launchScale))
$fixtureMenu = $false
for ($i = 0; $i -lt 30; $i++) {
    $popups = [regex]::Matches([W]::Windows([uint32]$p.Id), "LiteDockPopup visible=True").Count
    if ($popups -ge 2 -and
        (Select-String -Path $env:LITEDOCK_TRACE -SimpleMatch "launchpad: context for LiteDockFixtureGame (category=Games)" -Quiet)) {
        $fixtureMenu = $true
        break
    }
    Start-Sleep -Milliseconds 130
}
if (-not $fixtureMenu) { Diagnose "Launchpad did not open a context menu for a game discovered in a custom folder" }
"Launchpad showed a separate right-click menu for a game in a configured folder."
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 450
$beforeDrag = WinRect "LiteDockPopup"
if (-not $beforeDrag) { Diagnose "The launcher closed when its app menu was dismissed" }
$oldSpan = $beforeDrag.Right - $beforeDrag.Left
$afterDrag = $null
if ($oldSpan -gt 660 * $launchScale) {
    $edgeX = [int]($beforeDrag.Right - 34 * $launchScale)
    $edgeY = [int](($beforeDrag.Top + $beforeDrag.Bottom) / 2)
    [W]::SetCursorPos($edgeX, $edgeY) | Out-Null
    Start-Sleep -Milliseconds 160
    [W]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero)
    try {
        if (-not (WaitNoticeTrace 'popup: resize captured axes=1,0')) {
            Diagnose "Launcher did not capture the pointer on its right edge"
        }
        [W]::SetCursorPos([int]($edgeX - 38 * $launchScale), $edgeY) | Out-Null
        for ($attempt = 0; $attempt -lt 24; $attempt++) {
            $afterDrag = WinRect "LiteDockPopup"
            if ($afterDrag -and ($afterDrag.Right - $afterDrag.Left) -le ($oldSpan - 40 * $launchScale)) { break }
            Start-Sleep -Milliseconds 100
        }
    } finally {
        [W]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
    }
    Start-Sleep -Milliseconds 380
    $afterDrag = WinRect "LiteDockPopup"
    if (-not $afterDrag -or ($afterDrag.Right - $afterDrag.Left) -gt ($oldSpan - 40 * $launchScale)) {
        Diagnose "Dragging the floating launcher edge did not resize it"
    }
    "Launcher resized from an edge without closing."
}
$powerPanel = WinRect "LiteDockPopup"
[W]::Click([int]($powerPanel.Right - 89 * $launchScale), [int]($powerPanel.Top + 61 * $launchScale))
$powerOpen = $false
for ($i = 0; $i -lt 20; $i++) {
    if ([regex]::Matches([W]::Windows([uint32]$p.Id), "LiteDockPopup visible=True").Count -ge 2) {
        $powerOpen = $true
        break
    }
    Start-Sleep -Milliseconds 120
}
if (-not $powerOpen) { Diagnose "Launchpad Power menu did not open" }
"Launchpad Power menu opened; no power action was selected."
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 350
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 600
if ($p.HasExited) { throw "dock.exe crashed in Launchpad (code $($p.ExitCode))" }
if ($afterDrag) {
    Start-Process -FilePath $exe -ArgumentList "--launchpad" | Out-Null
    Start-Sleep -Milliseconds 650
    [System.Windows.Forms.SendKeys]::SendWait("^g")
    Start-Sleep -Seconds 2
    $reopenedLaunchpad = WinRect "LiteDockPopup"
    if (-not $reopenedLaunchpad -or [Math]::Abs(($reopenedLaunchpad.Right - $reopenedLaunchpad.Left) -
                                               ($afterDrag.Right - $afterDrag.Left)) -gt 3 * $launchScale) {
        Diagnose "Launchpad did not retain its manually resized width"
    }
    "Launcher retained its resized width after closing and reopening."
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
}


MeasureDockMemory "after-launcher-grid"
Start-Sleep -Seconds 9
if (-not (WaitNoticeTrace 'launchpad: isolated icon worker delivered [1-9][0-9]* icons and exited')) {
    Diagnose "Launcher did not receive icons from the isolated Windows decoder"
}
$iconChildren = @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($p.Id) AND Name = 'dock.exe'" |
    Where-Object { $_.CommandLine -like '*--launcher-icon-worker*' })
if ($iconChildren.Count) { Diagnose "An icon decoder stayed running after the launcher closed" }
MeasureDockMemory "after-launcher-grid-idle"
$pt = BarItem "search"
if ($pt) {
    [W]::Click($pt[0], $pt[1])
    Start-Sleep -Seconds 1
    $area = New-Object System.Drawing.Rectangle ([int]($screen.Width / 2 - 420)), ([int]($screen.Height * 0.18)), 840, 700
    Shot "27-spotlight-empty" $area
    $launcherRequest = [W]::RegisterWindowMessage("LiteDock.OpenSettings")
    $launcherOwner = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
    foreach ($request in 1, 2, 1, 2) {
        if (-not [W]::PostMessage($launcherOwner, $launcherRequest, [IntPtr]$request, [IntPtr]::Zero)) {
            Diagnose "Could not repeat the launcher request"
        }
    }
    [System.Windows.Forms.SendKeys]::SendWait("LiteDockFixtureG")
    Start-Sleep -Milliseconds 500
    $searchBounds = WinRect "LiteDockPopup"
    if (-not $searchBounds -or ($searchBounds.Right - $searchBounds.Left) -ge $screen.Width) {
        Diagnose "Spotlight did not fit the monitor"
    }
    [System.Windows.Forms.SendKeys]::SendWait("^k")
    if (-not (WaitNoticeTrace 'spotlight: action menu for LiteDockFixtureGame')) {
        Diagnose "Spotlight Ctrl+K did not open actions for the selected app"
    }
    Shot "27b-spotlight-actions" $area
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 550
    if (-not (WinRect "LiteDockPopup")) { Diagnose "Escape closed Spotlight instead of only its action menu" }
    "Spotlight Ctrl+K opened contextual app actions and Escape returned to Search."
    $firstResult = Select-String -Path $env:LITEDOCK_TRACE -Pattern 'spotlight: first result LiteDockFixtureGame at (-?\d+) (-?\d+)' |
        Select-Object -Last 1
    if (-not $firstResult) { Diagnose "Spotlight did not locate the native-menu test result" }
    $menuStart = @(Get-Content $env:LITEDOCK_TRACE).Count
    [W]::RightClick([int]$firstResult.Matches[0].Groups[1].Value, [int]$firstResult.Matches[0].Groups[2].Value)
    Start-Sleep -Milliseconds 550
    $rightClickTrace = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $menuStart
    if (-not ($rightClickTrace -match 'spotlight: action menu for LiteDockFixtureGame')) {
        Diagnose "Spotlight right-click did not open contextual actions for the selected app"
    }
    MeasureDockMemory "before-native-menu"
    [System.Windows.Forms.SendKeys]::SendWait("w")
    Start-Sleep -Milliseconds 200
    [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
    $nativeShown = $false
    for ($attempt = 0; $attempt -lt 30; $attempt++) {
        $native = [W]::FindWindow("#32768", [IntPtr]::Zero)
        $nativeTrace = Get-Content $env:LITEDOCK_TRACE | Select-Object -Skip $menuStart
        if ($native -ne [IntPtr]::Zero -and [W]::IsWindowVisible($native) -and
            ($nativeTrace -match 'shell: native Windows options available')) {
            $nativeShown = $true
            break
        }
        Start-Sleep -Milliseconds 125
    }
    if (-not $nativeShown) { Diagnose "Spotlight right-click could not open live Windows shell options" }
    Shot "27c-spotlight-windows-options" $area
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    MeasureDockMemory "after-native-menu"
    "Spotlight right-click opened the real Windows shell menu without selecting a native action."
    [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
    Start-Sleep -Milliseconds 600
    if (WinRect "LiteDockPopup") { Diagnose "Spotlight did not open the selected app" }
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace 'spotlight: home frequent LiteDockFixtureGame native-icon')) {
        Diagnose "Spotlight did not show the launched application with its full name and icon"
    }
    [System.Windows.Forms.SendKeys]::SendWait("LiteDockFixtureG")
    Start-Sleep -Milliseconds 350
    [System.Windows.Forms.SendKeys]::SendWait("^p")
    Start-Sleep -Milliseconds 350
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
    [W]::Click($pt[0], $pt[1])
    if (-not (WaitNoticeTrace 'spotlight: home pinned LiteDockFixtureGame native-icon')) {
        Diagnose "Spotlight did not preserve the pinned application and its icon"
    }
    "Spotlight reopened with the launched app name and native icon, then displayed the same pinned app."
    [System.Windows.Forms.SendKeys]::SendWait("note")
    Start-Sleep -Seconds 2
    Shot "28-spotlight-note" $area
    [System.Windows.Forms.SendKeys]::SendWait("{DOWN}")
    Start-Sleep -Milliseconds 400
    Shot "29-spotlight-down" $area
    [System.Windows.Forms.SendKeys]::SendWait("^3")
    Start-Sleep -Milliseconds 300
    if (-not (Select-String -Path $env:LITEDOCK_TRACE -Pattern 'spotlight: browse mode=3' -Quiet)) {
        Diagnose "Spotlight Ctrl+3 did not switch to Actions"
    }
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 600
    if ($p.HasExited) { throw "dock.exe crashed in Spotlight (code $($p.ExitCode))" }
}
[System.Windows.Forms.SendKeys]::SendWait("% ")
Start-Sleep -Seconds 1
[System.Windows.Forms.SendKeys]::SendWait("readme")
Start-Sleep -Seconds 2
Shot "30-spotlight-hotkey" (New-Object System.Drawing.Rectangle ([int]($screen.Width / 2 - 420)), ([int]($screen.Height * 0.18)), 840, 700)
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
Start-Sleep -Milliseconds 600
Get-Content $env:LITEDOCK_TRACE | Where-Object { $_ -match "launchpad|preview|weather|edges|index|search|spotlight|stats|tray" }
Stop-Process -Id $np1.Id, $np2.Id -Force -ErrorAction SilentlyContinue

MeasureDockMemory "after-search"
SetIni "show_unpinned_windows" "0"
Start-Sleep -Milliseconds 800
Start-Process -FilePath $exe -ArgumentList "--settings" | Out-Null
Start-Sleep -Seconds 2
$set = WinRect "LiteDockSettings"
if (-not $set) { Diagnose "Settings window did not open" }
if (-not (Select-String -Path $env:LITEDOCK_TRACE -Pattern "dock: settings listed=1" -Quiet)) {
    Diagnose "Settings window was not shown in Dock with unpinned apps disabled"
}
MeasureDockMemory "settings-open"
Shot "05-settings" (Pad $set 8)
$settingsWindow = [W]::FindWindow("LiteDockSettings", [IntPtr]::Zero)
[W]::SetForegroundWindow($settingsWindow) | Out-Null
[System.Windows.Forms.SendKeys]::SendWait("^fspace between dock icons")
Start-Sleep -Milliseconds 600
Shot "32-settings-search" (Pad $set 8)
$spacingPattern = '(?ms)^\[dock\](?:(?!^\[).)*?^[ \t]*spacing[ \t]*=[ \t]*([0-9]+(?:\.[0-9]+)?)[ \t]*\r?$'
$invariant = [System.Globalization.CultureInfo]::InvariantCulture
$spacingBefore = [regex]::Match((Get-Content -Raw $ini), $spacingPattern)
if (-not $spacingBefore.Success) { Diagnose "Could not read the starting Dock icon spacing" }
$spacingExpected = [double]::Parse($spacingBefore.Groups[1].Value, $invariant) + 1
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{RIGHT}")
Start-Sleep -Milliseconds 1600
$spacingAfter = [regex]::Match((Get-Content -Raw $ini), $spacingPattern)
if (-not $spacingAfter.Success -or
    [math]::Abs([double]::Parse($spacingAfter.Groups[1].Value, $invariant) - $spacingExpected) -gt 0.001) {
    Diagnose "Keyboard did not adjust Dock icon spacing after settings search"
}
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
$dpiScale = [Math]::Max(1.0, ([W]::GetDpiForWindow($settingsWindow) / 96.0))
[W]::SetWindowPos($settingsWindow, [IntPtr]::Zero, 0, 0, [int](500*$dpiScale), [int](410*$dpiScale), 0x16) | Out-Null
Start-Sleep -Milliseconds 500
$smallSettings = WinRect "LiteDockSettings"
if (-not $smallSettings) { Diagnose "Settings disappeared during resize" }
Shot "33-settings-compact" (Pad $smallSettings 8)
SetIni "notice_position" "bottom-right"
SetIni "notice_direction" "left"
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait("^fpreview notification")
Start-Sleep -Milliseconds 300
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{ENTER}")
Start-Sleep -Milliseconds 400
$notice = WinRect "LiteDockNotice"
if (-not $notice) { Diagnose "Notification preview did not open from Settings" }
if ($notice.Top -lt $screen.Height / 2 -or $notice.Left -lt $screen.Width / 2) {
    Diagnose "Notification preview did not use the saved bottom-right position"
}
if ([W]::GetForegroundWindow() -ne $settingsWindow) { Diagnose "Notification banner took keyboard focus" }
Shot "34-notification-preview" (Pad $notice 10)
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")
[System.Windows.Forms.SendKeys]::SendWait("^fcopy tray diagnostics")
Start-Sleep -Milliseconds 300
[System.Windows.Forms.SendKeys]::SendWait("{TAB}{ENTER}")
Start-Sleep -Milliseconds 250
$trayReport = Get-Clipboard -Raw
if ($trayReport -notmatch '^Dock tray diagnostics' -or $trayReport -notmatch 'Artwork:' -or
    $trayReport -notmatch 'Right-click:') { Diagnose "Copy Tray Diagnostics did not copy a report" }
[System.Windows.Forms.SendKeys]::SendWait("{ESC}")


if (Test-Path $ini) {
    SetIni "theme" "dark"
    SetIni "position" "left"
    Start-Sleep -Seconds 3
    Shot "22-left-dark" (New-Object System.Drawing.Rectangle 0, 0, 300, $screen.Height)
    Shot "23-menubar-dark" (New-Object System.Drawing.Rectangle 0, 0, $screen.Width, 60)
    SetIni "position" "bottom"
    SetIni "style" "frosted"
    Start-Sleep -Seconds 3
    Shot "24-frosted-dark" $bottom
    $set = WinRect "LiteDockSettings"
    if ($set) { Shot "31-settings-dark" (Pad $set 8) }
    if ($p.HasExited) { throw "dock.exe exited after a settings change (code $($p.ExitCode))" }
}

[W]::SetCursorPos(400, 300) | Out-Null
Start-Sleep -Seconds 2
$p.Refresh()
$cpu = $p.TotalProcessorTime.TotalMilliseconds
Start-Sleep -Seconds 10
$p.Refresh()
$idle = $p.TotalProcessorTime.TotalMilliseconds - $cpu
"Later: working set {0:N1} MB, private memory {1:N1} MB, CPU while idle for 10 s: {2:N0} ms ({3:N2}% of one core)" -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $idle, ($idle / 100)

[W]::SetForegroundWindow($settingsWindow) | Out-Null
[System.Windows.Forms.SendKeys]::SendWait("%{F4}")
Start-Sleep -Seconds 1
if ((WinRect "LiteDockSettings") -or -not (Select-String -Path $env:LITEDOCK_TRACE -Pattern "dock: settings listed=0" -Quiet)) {
    Diagnose "Closing Settings did not remove its Dock entry"
}
MeasureDockMemory "warm-idle"
$app = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
if ($app -eq [IntPtr]::Zero -or -not [W]::PostMessage($app, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
    Diagnose "Could not close LiteDock normally"
}
if (-not $p.WaitForExit(8000)) { Diagnose "LiteDock did not exit after WM_CLOSE" }
if ($p.ExitCode -ne 0) { throw "LiteDock exited with code $($p.ExitCode)" }
if ($taskbarPresent) {
    if ([W]::TaskbarAutoHide() -ne $taskbarWasAutoHidden) { throw "LiteDock did not restore Windows taskbar auto-hide" }
    "Windows taskbar auto-hide enabled while LiteDock ran and restored on normal exit (prior=$taskbarWasAutoHidden)"
}
if (Test-Path $ini) { "dock.ini was created:"; Get-Content $ini | Select-Object -First 12 }

if ($taskbarPresent -and [W]::IsWindowVisible([W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero))) {
    $guardBaseline = [W]::TaskbarAutoHide()
    SetIni "monitor" "primary"
    SetIni "windows_taskbar_hide" "1"
    try {
        foreach ($force in @($false, $true)) {
            $p = Start-Process -FilePath $exe -PassThru
            if (-not (WaitTaskbarVisibility $false) -or $p.HasExited) {
                Diagnose "Complete taskbar hide did not hide the Explorer taskbar"
            }
            [W]::SetCursorPos(($screen.Width / 2), ($screen.Height - 1)) | Out-Null
            Start-Sleep -Milliseconds 700
            if ([W]::IsWindowVisible([W]::FindWindow("Shell_TrayWnd", [IntPtr]::Zero))) {
                Diagnose "Complete taskbar hide revealed the taskbar at the screen edge"
            }
            if ($force) {
                Stop-Process -Id $p.Id -Force
            } else {
                $app = [W]::FindWindow("LiteDockApp", [IntPtr]::Zero)
                if ($app -eq [IntPtr]::Zero -or -not [W]::PostMessage($app, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
                    Diagnose "Could not close LiteDock during taskbar guard verification"
                }
            }
            if (-not $p.WaitForExit(8000) -or -not (WaitTaskbarVisibility $true) -or
                [W]::TaskbarAutoHide() -ne $guardBaseline) {
                Diagnose "Taskbar guard did not restore visibility and native auto-hide"
            }
            "Taskbar guard hid the taskbar at the screen edge and restored it after exit (forced=$force)"
        }
    } finally {
        if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        SetIni "windows_taskbar_hide" "0"
    }
} else {
    "Native taskbar was not visible; complete taskbar hide smoke test skipped."
}
