# LiteDock

A macOS-style dock **and menu bar** for Windows 10 and 11, written in C11 and the Win32 API.
One small executable, no runtime, no background CPU when you are not touching it.

> **فارسی – شروع سریع:** فایل `dock.exe` را از [آخرین Release](https://github.com/Nishef1/dock/releases/latest) دانلود و اجرا کنید. داک پایین صفحه و نوار منو بالای صفحه باز می‌شوند. همه تنظیمات (ظاهر، شیشه، بزرگ‌نمایی، سرعت انیمیشن‌ها، رفتار و نوار بالا) در پنجره **Dock Settings…** هستند: روی داک کلیک راست کنید، یا یک بار دیگر `dock.exe` را اجرا کنید. تغییرها همان لحظه دیده می‌شوند و در `dock.ini` ذخیره می‌شوند.

## Features

**Look**
- **Liquid Glass** shelf, menu bar and panels: the desktop behind them is blurred, bent
  at the edges, split slightly into colours at the rim and lit with a soft highlight.
  The shelf is a full capsule with no hard border. Also *Frosted glass*, *Windows
  blur*, *Windows acrylic* and *Solid*.
- Light and dark themes, following Windows or set by hand.
- One font for everything (Segoe UI Variable by default, or any installed font), with
  Segoe Fluent Icons for symbols.
- Crisp icons at any size and DPI, each with a soft shadow; app names in a small pill.

**Dock**
- The macOS magnification wave (smooth, gaussian or linear), with smooth or spring motion.
- Bottom, left or right of the screen.
- A **Launchpad** icon, pinned apps, a separator, then running apps and recently
  closed apps.
- **Drag any icon to reorder it**, including apps that are only running (they get
  pinned where you drop them). Drag a pinned icon off the dock to remove it. The
  Apps page in the settings window also moves, adds and removes apps.
- **One dot per open window** under each app (up to four), and red attention badges.
- **Window previews:** hover an app with open windows to see live thumbnails of each
  one. Click a thumbnail to switch to that window, middle-click or press × to close it.
- Scroll over an icon to step through that app's windows.
- Drop a file on an app to open it there; drop an app or folder on the dock to pin it.
- Downloads and Recycle Bin stacks: click to see the newest files.
- Right-click an app: its open windows, New Window, Show in File Explorer, Keep in /
  Remove from Dock, Quit. Right-click the dock for hiding, magnification, position,
  Start with Windows and settings.
- Click like macOS: launch or bring forward; click the front app again to cycle its
  windows or minimise it.
- Icons bounce while an app opens and when it asks for attention.
- Auto-hide (Ctrl+Alt+D), reserve screen space, hide during full-screen apps and games.

**Launchpad**
- A full-screen grid of every app on the PC: everything Windows lists under
  `shell:AppsFolder` (Start menu shortcuts and Store apps), plus any folders you add
  (for example `D:\Tools`), searched three levels deep for programs.
- Type to search, Enter opens the first match, scroll or use the arrow keys to turn
  pages. Opens from the dock icon, the menu bar's search, a hot corner, or the
  Control Center.

**Menu bar** (same process, same exe)
- Across the top of the primary screen; maximised windows stop below it. Height and
  text size are adjustable, and it can hide itself until the pointer reaches the top.
- Every item opens LiteDock's own menu or glass panel, not a Windows flyout:
  - **System menu:** About This PC, System Settings, Task Manager, Sleep, Restart,
    Shut Down, Lock, Sign Out.
  - **The front app's name and menus:** its real menus for classic Windows apps,
    and File / Edit / View / Window menus that send the usual shortcuts for others.
    Hover across the menus to switch between them, like macOS.
  - **Control Center:** Wi-Fi, Bluetooth, dark mode, Night Shift (warmer colours),
    display brightness, volume and output device, and media keys.
  - **Wi-Fi:** turn it on or off and join nearby networks.
  - **Sound:** volume, mute and the output device.
  - **Battery** (on laptops): charge, time left and power mode.
  - **Keyboard language:** switch between installed layouts.
  - **Weather:** now, hourly and the next days, for a city you search by name or for
    exact latitude and longitude.
  - **Clock:** a month calendar, with the Persian (Solar Hijri) calendar as an option.
- Text turns light or dark depending on what is behind the bar, like macOS.

**Hot corners**
- Each screen corner can open Launchpad, show the desktop, open Task View or the
  Control Center, lock the screen or start the screen saver.

**Settings window**
- Every option in one window, with a live preview: look, glass, magnification,
  animation (bounce height, duration and count, magnification, fade and hide speeds,
  easing), behaviour, apps, Launchpad folders, the menu bar, weather and hot corners.

## Download

Every push to `main` is built on GitHub's Windows machines and published as the
[latest release](https://github.com/Nishef1/dock/releases/latest): download
`dock.exe` and run it. The build also runs the dock on a Windows desktop and saves
screenshots on the run's page under **Actions**. Pushing a tag like `v2.0.0`
publishes a versioned release.

## Build

LiteDock uses CMake 3.20+ and fetches its two libraries (inih and cJSON) at configure time.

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

font        = auto       ; auto or any installed font family
previews    = 1          ; window thumbnails when you hover an app
launchpad_folders = D:\Tools; E:\Games   ; extra folders for Launchpad

[menubar]
text_size   = 13
autohide    = 0
weather_place = Tehran   ; set by the settings window's city search
weather_lat = 35.6892
weather_lon = 51.3890

[corners]
top_left    = none       ; none | launchpad | desktop | taskview | controlcenter | lock | screensaver
bottom_right = desktop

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
- Real app menus come from classic Windows apps that have a menu bar (Notepad, Paint,
  many desktop tools). Apps that draw their own menus (browsers, Office, Store apps)
  get generic File / Edit / View / Window menus that send the standard shortcuts.
- Window previews use the same live thumbnails as the Windows taskbar. Minimised
  windows show their last picture.
- Weather comes from [Open-Meteo](https://open-meteo.com/) (free, no key). Only the
  coordinates you chose are sent; LiteDock never looks up your location from your IP.
- Badges show when an app asks for attention (a flashing taskbar button); Windows
  does not share unread counts with other programs.
- Liquid Glass copies the screen behind the bar a few times a second at most, and
  only when something changed. If Windows will not let LiteDock leave its own windows
  out of that copy, it switches to the Windows blur style by itself.
- The blur and acrylic styles use a long-stable but undocumented Windows API
  (`SetWindowCompositionAttribute`); so does the dark-mode switch in the Control Center.
- Only one copy runs at a time; starting `dock.exe` again opens the settings.

**What Windows does not let a separate program do** (so these are not in LiteDock):
- Show what is playing (song title, artwork) in the Control Center; the media keys work.
- Turn Focus / Do Not Disturb, airplane mode or the built-in Night light on and off.
  The Control Center's Night Shift is LiteDock's own colour filter instead.
- Connect a Bluetooth device from the list; the Bluetooth switch works, and the list
  opens Windows' Bluetooth page.
- Change the brightness of an external monitor that does not support DDC/CI.
