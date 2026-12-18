# LiteDock

A macOS-style dock for Windows 10 and 11, written in plain C11 and the Win32 API.
One ~110 KB executable, no runtime, no frameworks, no background CPU when you are not touching it.

> **فارسی – شروع سریع:** فایل `dock.exe` را از بخش Releases همین ریپو دانلود و اجرا کنید. بار اول فایل `dock.ini` کنار آن ساخته می‌شود؛ برنامه‌ها و تنظیمات را آنجا عوض کنید (یا از منوی کلیک راست «Edit settings…»). تغییرات فایل بلافاصله اعمال می‌شود. برای ساختن از سورس، پایین‌تر بخش Build را ببینید.

## Features

- **Smooth magnification** – the macOS wave, with the icon under the cursor held in place while its neighbours grow. Frames are paced to the display with `DwmFlush`, so it runs at your monitor's refresh rate.
- **Zero idle cost** – when nothing animates the process sleeps in `MsgWaitForMultipleObjectsEx`; no timers tick.
- **Sharp icons at any size** – icons come from the shell's 256 px image list and are resampled with an exact area filter from a mip chain, so they stay crisp from 16 px to the magnified size, at any DPI.
- **Real blur** – the shelf uses the Windows blur / acrylic backdrop behind a rounded, translucent, anti-aliased shelf with a soft shadow. Light and dark follow the Windows theme.
- **Running apps** – dots under running apps; running apps that are not pinned appear after a separator and fade in and out. Store / UWP apps are matched by their AppUserModelID.
- **Click behaviour like macOS** – click launches or brings the app forward; clicking the app that is already in front cycles its windows (or minimises a single window). Shift, Ctrl or middle click opens a new window.
- **Bounce** – icons bounce while an app launches and when an app asks for attention.
- **Labels** – the app name in a small pill above the hovered icon.
- **Auto-hide**, **reserve screen space** (maximised windows stay above the dock), and **hide when a full-screen app or game is in front**.
- **Drag and drop** – drop a file on an app to open it with that app; drop an app or folder anywhere else on the dock to pin it.
- **Right-click menu** – open / new window, show in File Explorer, keep in / remove from Dock, quit the app, auto-hide, magnification, start with Windows, edit and reload settings, quit LiteDock.
- **Per-monitor DPI aware** (PerMonitorV2) and live settings reload when `dock.ini` changes.

## Download

Every push to `main` is built on GitHub's Windows machines and published as the
[latest release](https://github.com/Nishef1/dock/releases/latest) — just download
`dock.exe` from there. The build also starts the dock on a real Windows desktop and
saves screenshots as a `screenshots` artifact on the run's page under **Actions**.
Pushing a tag like `v1.0.0` publishes a versioned release.

## Build

Any of these produces `build\dock.exe`.

**MinGW-w64 from Linux or macOS (cross-compile)**

```sh
make
```

**MSYS2 (MINGW64 or UCRT64 shell) on Windows**

```sh
make CROSS=
```

**MinGW-w64 gcc on Windows without make** (w64devkit, WinLibs…)

```bat
build-mingw.bat
```

**Visual Studio** – open the *x64 Native Tools Command Prompt* and run

```bat
build.bat
```

## Settings: `dock.ini`

The first run writes a commented `dock.ini` next to `dock.exe` (or in `%APPDATA%\LiteDock\` if that folder is read-only). Edits are picked up as soon as you save.

```ini
[dock]
icon_size     = 48        ; resting icon size (px at 100% scaling)
max_size      = 80        ; icon size under the cursor
magnify       = 1
magnify_range = 3         ; how many icons the wave spreads over
spacing       = 6
bottom_margin = 6
autohide      = 0
hide_delay    = 350       ; ms
show_running  = 1
reserve_space = 0
labels        = 1
bounce        = 1
hide_on_fullscreen = 1
backdrop      = blur      ; none | blur | acrylic
theme         = auto      ; auto | light | dark

[apps]
; path | label (optional) | arguments (optional)
%windir%\explorer.exe | File Explorer
%ProgramFiles%\Google\Chrome\Application\chrome.exe | Google Chrome
shell:AppsFolder\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App | Terminal
-
shell:Downloads | Downloads
```

- A path can be an `.exe`, a `.lnk` shortcut, a folder, a file, a path with `%ENV%` variables, or a `shell:` location. Lines whose path does not exist on this PC are skipped.
- `-` draws a separator.
- **Store apps:** use `shell:AppsFolder\<AppUserModelID>`. To list the IDs, run this in PowerShell:

  ```powershell
  Get-StartApps | Sort-Object Name
  ```

- *Keep in Dock* and *Remove from Dock* edit this file for you and keep your comments.

## Notes and limits

- The dock lives on the primary monitor, at the bottom.
- Icons cannot be reordered by dragging yet; change the order in `dock.ini`.
- The blur uses an undocumented but long-stable Windows API (`SetWindowCompositionAttribute`). If it is unavailable the shelf is drawn translucent without blur.
- Only one copy runs at a time.

### What to check on a real Windows desktop

This build was compiled and its drawing code was tested off Windows; it has not yet been run on a Windows desktop. Things worth checking first:

1. It starts, the shelf is rounded and blurred, and there is no dark rectangle behind it.
2. Magnification is smooth and the icons stay sharp at your display scaling.
3. Store apps (Terminal, Calculator, Settings) show their real icons and get a running dot when open.
4. Clicking a running app brings it forward even when another app has focus.
5. A full-screen video or game hides the dock; leaving it brings the dock back.
6. Moving the dock between monitors with different scaling (or changing scaling) redraws it at the right size.
