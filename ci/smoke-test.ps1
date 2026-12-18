# Starts dock.exe on the CI runner's desktop, checks it stays up, and saves screenshots.
param([string]$Exe = "build/dock.exe", [string]$Out = "shots")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Mouse { [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y); }
"@
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$exe = (Resolve-Path $Exe).Path

function Shot($name) {
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $file = Join-Path $Out "$name.png"
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    # also print the part of the screen where the dock lives, so the log alone shows it
    $ch = [Math]::Min(260, $b.Height)
    $crop = $bmp.Clone((New-Object System.Drawing.Rectangle 0, ($b.Height - $ch), $b.Width, $ch), $bmp.PixelFormat)
    $ms = New-Object System.IO.MemoryStream
    $crop.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $b64 = [Convert]::ToBase64String($ms.ToArray())
    for ($i = 0; $i -lt $b64.Length; $i += 4000) {
        "B64|$name|" + $b64.Substring($i, [Math]::Min(4000, $b64.Length - $i))
    }
    $crop.Dispose(); $ms.Dispose(); $g.Dispose(); $bmp.Dispose()
}

$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
[Mouse]::SetCursorPos(10, 10) | Out-Null
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds 4
if ($p.HasExited) { throw "dock.exe exited right after start (code $($p.ExitCode))" }
Shot "1-dock"

# hover over the middle of the dock to show the magnification
[Mouse]::SetCursorPos([int]($b.Width / 2), $b.Height - 40) | Out-Null
Start-Sleep -Seconds 1
Shot "2-hover"

[Mouse]::SetCursorPos([int]($b.Width / 2) + 60, $b.Height - 40) | Out-Null
Start-Sleep -Milliseconds 600
Shot "3-hover-moved"

if ($p.HasExited) { throw "dock.exe crashed while hovering (code $($p.ExitCode))" }
$cpu = $p.TotalProcessorTime.TotalMilliseconds
[Mouse]::SetCursorPos(10, 10) | Out-Null
Start-Sleep -Seconds 3
$p.Refresh()
$idle = $p.TotalProcessorTime.TotalMilliseconds - $cpu
"Working set: {0:N1} MB, CPU while idle for 3 s: {1:N0} ms" -f ($p.WorkingSet64 / 1MB), $idle
Shot "4-idle"
Stop-Process -Id $p.Id -Force
$ini = Join-Path (Split-Path $exe) "dock.ini"
if (Test-Path $ini) { "dock.ini was created:"; Get-Content $ini | Select-Object -First 5 }
