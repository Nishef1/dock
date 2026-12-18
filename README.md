# LiteDock

A macOS-style dock **and menu bar** for Windows 10 and 11, written in C11 and the Win32 API.
One small executable, no runtime, no background CPU when you are not touching it.

> **فارسی – شروع سریع:** فایل `dock.exe` را از [آخرین Release](https://github.com/Nishef1/dock/releases/latest) دانلود و اجرا کنید. داک پایین صفحه و نوار منو بالای صفحه باز می‌شوند. همه تنظیمات (ظاهر، شیشه، بزرگ‌نمایی، سرعت انیمیشن‌ها، رفتار و نوار بالا) در پنجره **Dock Settings…** هستند: روی داک کلیک راست کنید، یا یک بار دیگر `dock.exe` را اجرا کنید. تغییرها همان لحظه دیده می‌شوند و در `dock.ini` ذخیره می‌شوند.

## Features

**Look**
- **Liquid Glass** shelf and menu bar: the desktop behind them is blurred, bent at the
  edges, split slightly into colours at the rim and lit with a soft highlight. Also
  *Frosted glass*, *Windows blur*, *Windows acrylic* and *Solid*.
- Light and dark themes, following Windows or set by hand.
- Crisp icons at any size and DPI, each with a soft shadow; running-app dots; red
  attention badges; app names in a small pill.

**Dock**
- The macOS magnification wave (smooth, gaussian or linear), with smooth or spring motion.
- Bottom, left or right of the screen.
- Pinned apps, a separator, then running apps and recently closed apps.
- Drag icons to reorder them; drag one off the dock to remove it. Drop a file on an
  app to open it there; drop an app or folder on the dock to pin it.
- Downloads and Recycle Bin stacks: click to see the newest files.
- Right-click an app: its open windows, New Window, Show in File Explorer, Keep in /
  Remove from Dock, Quit. Right-click the dock for hiding, magnification, position,
  Start with Windows and settings.
- Click like macOS: launch or bring forward; click the front app again to cycle its
  windows or minimise it.
- Icons bounce while an app opens and when it asks for attention.
- Auto-hide (Ctrl+Alt+D), reserve screen space, hide during full-screen apps and games.

**Menu bar** (same process, same exe)
- Across the top of the primary screen; maximised windows stop below it.
- A system menu (About This PC, System Settings, Task Manager, Sleep, Restart, Shut
  Down, Lock, Sign Out), the front app's name with Minimize / Zoom / Close / Quit,
  and the front app's own menus for classic Windows apps.
- Keyboard language, battery (on laptops), Wi-Fi, volume, search, and the date and
  clock, which open the matching Windows panels.
- Text turns light or dark depending on what is behind the bar, like macOS.

**Settings window**
- Every option in one window, with a live preview: look, glass, magnification,
  animation (bounce height, duration and count, magnification, fade and hide speeds,
  easing), behaviour, and the menu bar.

## Download

Every push to `main` is built on GitHub's Windows machines and published as the
[latest release](https://github.com/Nishef1/dock/releases/latest): download
`dock.exe` and run it. The build also runs the dock on a Windows desktop and saves
screenshots on the run's page under **Actions**. Pushing a tag like `v2.0.0`
publishes a versioned release.

## Build

LiteDock uses CMake 3.20+ and fetches its one library (inih) at configure time.

```sh
# MinGW-w64, cross-compiling from Linux or macOS
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake
cmake --build build

# MSYS2 UCRT64 / MINGW64 on Windows
cmake -S . -B build -G Ninja && cmake --build build

# Visual Studio
cmake -S . -B build -A x64 && cmake --build build --config Release
```

`make` and `build.bat` are short wrappers around the same commands.
See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how the code is laid out and
[docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) for each library and its license.

## `dock.ini`

The first run writes a commented `dock.ini` next to `dock.exe` (or in
`%APPDATA%\LiteDock\` if that folder is read-only). The settings window edits it for
you, and hand edits are picked up as soon as you save.

```ini
[dock]
style       = glass      ; glass | frosted | blur | acrylic | solid
theme       = auto       ; auto | light | dark
position    = bottom     ; bottom | left | right
icon_size   = 50
max_size    = 86
magnify_speed = 220      ; ms
bounce_duration = 900    ; ms
; ...every other option, with its range, is listed in the file

[menubar]
enabled     = 1
style       = glass

[apps]
; app = path | label (optional) | arguments (optional)
app = %windir%\explorer.exe | File Explorer
app = shell:AppsFolder\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App | Terminal
separator =
app = shell:Downloads
app = shell:RecycleBinFolder
```

- A path can be an `.exe`, a `.lnk`, a folder, a file, a path with `%ENV%` variables
  or a `shell:` location. Lines whose path does not exist on this PC are skipped.
- **Store apps:** use `shell:AppsFolder\<AppUserModelID>`. To list the IDs, run
  `Get-StartApps | Sort-Object Name` in PowerShell.
- Files from version 1 (bare path lines, `-` separators, `backdrop =`) still load.

## Notes and limits

- The dock and the menu bar live on the primary monitor.
- App menus in the menu bar work for classic Windows apps that have a menu bar
  (Notepad, Paint, many desktop tools). Apps that draw their own menus (browsers,
  Office, Store apps) show their name and the window menu only.
- Badges show when an app asks for attention (a flashing taskbar button); Windows
  does not share unread counts with other programs.
- Liquid Glass copies the screen behind the bar a few times a second at most, and
  only when something changed. If Windows will not let LiteDock leave its own windows
  out of that copy, it switches to the Windows blur style by itself.
- The blur and acrylic styles use a long-stable but undocumented Windows API
  (`SetWindowCompositionAttribute`).
- Only one copy runs at a time; starting `dock.exe` again opens the settings.
