# Dock

The Dock's Launcher combines application browsing with app and file search. Open **App grid** from the Apps tab for the category grid. Launchpad settings control whether that grid floats or fills the screen.

A macOS-style dock **and menu bar** for Windows 10 and 11, written in C11 and the Win32 API.
One small executable, no runtime, no background CPU when you are not touching it.

> **فارسی – شروع سریع:** فایل `dock.exe` را از [آخرین Release](https://github.com/Nishef1/dock/releases/latest) دانلود و اجرا کنید. داک پایین صفحه و نوار منو بالای صفحه باز می‌شوند. همه تنظیمات (ظاهر، شیشه، بزرگ‌نمایی، سرعت انیمیشن‌ها، رفتار و نوار بالا) در پنجره **Dock Settings…** هستند: روی داک کلیک راست کنید، یا یک بار دیگر `dock.exe` را اجرا کنید. تغییرها همان لحظه دیده می‌شوند و در `dock.ini` ذخیره می‌شوند.

## Features

**Look**
- **Liquid Glass** shelf, menu bar and panels: the desktop behind them is blurred, bent
  at the edges, split slightly into colours at the rim and lit with a soft highlight.
  The shelf is a full capsule with no hard border. Also *Frosted glass*, *Windows
  blur*, *Windows acrylic* and *Solid*.
- In Control Center, choose **Dock theme → Light** or **Dark** to change Dock, its panels and the menu bar independently of Windows. **Auto** follows Windows. The separate **Windows** tile changes the system theme.
- **Inter** is the automatic Latin font, loaded from the copy built into the exe. If it cannot load, Auto falls back to Segoe UI Variable Text, Segoe UI Variable or Segoe UI.
  Dock uses bundled **Vazirmatn** for Persian in Auto. Both use the same Windows shaping and rendering path. Custom font
  choices and **Phosphor** icons remain independent. **Appearance** also has global
  scale, high-quality rendering and an always-bold switch.
- Squircle frames around original Windows app icons, with no substituted graphics. Custom ICOs are unframed. Turn frames off in Appearance for plain Windows icons.

**Dock**
- Settings: use **Ctrl+F** to find controls by title or category, **Tab / Shift+Tab** to move between controls, and **Arrow keys** to adjust a focused slider. Narrow windows use a Categories menu. Restore Defaults asks for confirmation and does not unpin apps.
- Mac-style magnification (smooth, gaussian or linear), hover by default. Pick click-only in Settings → Magnification if preferred.
- Bottom, left or right of the screen. **Appearance → Display** moves the dock and menu bar together. If the selected display is disconnected, they fall back to the primary display.
- The main dock shows pinned items, the optional **Launchpad** icon, and open app windows. Unpinned windows disappear when they close and use a Windows fallback icon when original artwork is unavailable. Turn this off under **Behaviour → Show unpinned apps while open**. Tray icons stay in the top menu bar.
- **Behaviour → Auto-hide the Windows taskbar while LiteDock runs** uses Windows' own auto-hide. It defaults to on, leaves an already auto-hidden taskbar alone, and restores the prior setting when LiteDock exits normally. A force-stop can bypass restoration.
- **Completely hide Windows taskbar on the Dock display (experimental)** is on by default for new configurations. Existing saved choices are preserved. It leaves Explorer running and hides only the taskbar on the selected display. A separate process restores the taskbar if LiteDock exits or is force-stopped. Use **Show Windows taskbar** in the system menu or the empty Dock context menu to restore it for the current session. The native tray and its overflow may be unavailable while their Windows taskbar is hidden. On multi-monitor systems this mode does not change global auto-hide to reclaim work area, so Windows may still reserve space on the affected display.
- **Drag any icon to reorder it**, including apps that are only running (they get
  pinned where you drop them). Drag a pinned icon off the dock to remove it. The
  Apps page in the settings window also moves, adds and removes apps.
- **Dock apps → Choose Icon** sets a custom Windows `.ico` for a pinned app. **Use Default Icon** restores the shell icon, which also appears when the custom file is missing.
- Right-click the dock to add a separator at the pointer, or add one before the selected entry in Dock apps. Drag separators to reorder them. Recycle Bin stays at the trailing end by default, after other dock items; Appearance lets it move with pinned apps instead.
- **One dot per open window** under each app (up to four), and red attention badges.
- **Window previews:** hover an app with open windows to see live thumbnails of each
  one. Hover a thumbnail to spotlight that window without activating it; move away to restore
  the normal desktop. Click to switch to that window; middle-click or press × to close it.
  Turn off Window preview spotlight in Behaviour if preferred.
- Scroll over an icon to step through that app's windows.
- Drop a file on an app to open it there; drop an app or folder on the dock to pin it.
- Pinned folders such as Downloads can open as stacks; Recycle Bin opens in Explorer.
- Right-click an app for open windows, launch/close actions and Dock Options for its icon. Apps with an identifiable Windows AppUserModelID can show local files and folders from their Windows Recent and Frequent categories. Windows does not expose custom categories, tasks or user-pinned Jump List entries through this API. VS Code additionally uses its own published local workspace history and offers a saved project-root picker. Project folders and .code-workspace files are listed by directory-entry modification time, with pages for long lists. The empty dock can pin an app, file or system shortcut. Right-click a separator to remove it, or the empty dock for position, hiding, magnification and Dock Settings. Startup is in Behaviour.
- Click like macOS: launch or bring forward; click the front app again to cycle its
  windows or minimise it.
- Icons bounce while an app opens and when it asks for attention.
- IntelliHide (on by default) moves the Dock aside only when the foreground window overlaps it. Hover at the edge to reveal it. Always auto-hide (Ctrl+Alt+D), reserved space, and full-screen behavior remain separate settings.

**Motion**
- Menus, panels and Launchpad open and close with a fade and a short slide that runs
  at the screen's own refresh rate (60, 120, 144 Hz…). Moving frames only change a
  window's position and opacity, which the graphics card composes, so the processor
  is not redrawing pixels. Launchpad pages are separate layers that slide on the GPU,
  and they follow your finger or mouse when you drag them.
- Open and close speeds for menus and Launchpad are in Settings → Animation.

**Launcher**
- The grid includes apps Windows publishes to Start, shortcuts on the user and public desktops, and Steam games registered in Windows with an existing install folder. Recognized Steam, Epic and GOG desktop shortcuts are included under **Games**. This is not a scan of every installed store library or drive.
- Add a specific local game folder such as `D:\Games` with **Add game folder**; add utility folders in Launchpad settings. Folder discovery runs outside the UI, skips junctions, and has depth and entry limits. Add a specific subfolder if a wider library does not expose its launcher.
- The home grid shows every visible app across pages. Pins come first, then the most recently launched apps. Dock uses the latest launch time from Windows when tracking is enabled and keeps up to 32 recent launcher entries in memory for the current session. Without history, apps appear alphabetically. Pins are shared with the category grid.
- Left-click opens an app. Right-click opens its actions, including **Move to category** and **Automatic** to undo an override. Rename **Projects** and **Favorites** under Launchpad settings. Category assignments are stored per app in `dock.ini`. Right-click empty space for categories, folder shortcuts and refresh.
- The Dock icon, magnifier and **Alt+Space** open the same grid. Use the arrows to select an app, **Enter** to open it and **Ctrl+P** to pin or unpin. Scroll, use the page arrows or press **Page Up/Page Down** to browse. Type to search **All** across apps, enabled file search and Windows actions. **Tab** changes scope. Clear the query to return to the grid. **Ctrl+G** opens the category grid. **Ctrl+K**, **Shift+F10**, and right-click show the selected result's actions, including the native Windows menu where available. **Ctrl+Enter** shows files and folders in Explorer. **Show removed** can restore hidden results.

- The Dock shows the hovered app name before showing a preview. The preview delay is configurable and defaults to 1,250 ms from hover.

**Menu bar** (same process, same exe)
- **Drive connection banners** show a small notification when a local volume becomes available. Open the drive from its banner, or turn the feature off in Menu bar settings. **Menu bar → Notifications → Preview Notification** shows a sample email without reading an inbox. Up to three banners stack from the selected screen edge. The position, slide direction and optional chime settings apply to each banner. No network volumes are announced and no drive is opened automatically.
- The **notification bell** opens the Windows notification center when there is no connected Dock Notifications companion and no local Dock history. Right-click the bell for Dock's history and setup. With [Dock Notifications](extras/notification-companion/README.md) connected, the bell opens the mirrored list.
- Across the top of the selected screen; maximised windows stop below it. Height and
  text size are adjustable, and it can hide itself until the pointer reaches the top.
- Every item opens Dock's own menu or glass panel, not a Windows flyout:
  - **System menu:** About This PC, System Settings, Task Manager, Sleep, Restart,
    Shut Down, Lock, Sign Out.
  - **The front app's icon, name and menus:** its real menus for classic Windows apps,
    and File / Edit / View / Window menus that send the usual shortcuts for others.
    Hover across the menus to switch between them, like macOS.
  - **Activity:** A dedicated memory pane shows usage history and the working set of top processes. Temperatures shows supported GPU readings and labels unavailable sensors.
  - **Control Center:** Wi-Fi, Bluetooth, dark mode, Night Shift (warmer colours),
    display brightness, volume and output device, and media keys.
  - **Network:** shows the connection you actually use. Ethernet first, with its
    name and speed; Wi-Fi below it, marked *off in hardware* when the adapter is
    disabled. Wi-Fi networks can be joined from the same page.
  - **Bluetooth:** on and off, and the paired devices.
  - **Sound:** volume, mute and the output device.
  - **Battery** (on laptops): charge, time left and power mode.
  - **Keyboard language:** switch between installed layouts.
  - **Weather:** now, hourly and the next days, for a city you search by name or for
    exact latitude and longitude.
  - **Clock:** a month calendar, with the Persian (Solar Hijri) calendar as an option.
- Text turns light or dark depending on what is behind the bar, like macOS.

**Usage monitor**
- **Activity panel:** processor, memory, graphics, disk and network, each with a
  percentage, a one-minute graph and green / orange / red colours by load.
- In the **menu bar** as percentages, slim coloured bars, both, or a percent inside a fill meter, or open the
  **Activity** panel in Control Center. Click CPU or Memory and open **Display** to
  choose a text label, icon, or both independently.
- Each metric, the colours, the style and the refresh interval can be set in
  Settings → Usage monitor. The readings run on one low-priority thread, only while
  something shows them.

**Menu bar customization.** Choose **Clear** to let the wallpaper show through, and
set icon contrast, spacing, and which controls are visible. In **Status item order**,
list the enabled right-hand items from left to right:
`tray, input, stats, weather, battery, wifi, volume, search, control, date, clock`.
Unrecognized entries or duplicate names do not hide anything.

**Windows tray apps.** Visible third-party tray items appear as a group in the menu
bar, without moving or hiding the Windows taskbar. Change their position using
`tray`, limit the number of icons or turn the mirror off in **Menu bar**.
The mirror uses Windows UI Automation to refresh the list of live notification
area icons. On Windows 11, the tray's XAML accessibility tree can remain available
while the Windows taskbar is hidden. Dock uses screen artwork when the original
icon is visible. When it is hidden or covered, Dock can use Explorer's last
image if it matches a single live button. Those images may lag changes such as
mute badges. Other accessible buttons use their last captured artwork or a
generic icon. Activation requires a native default
action exposed by the app. The overflow arrow asks Windows to open its own
hidden-icons panel; it does not copy those icons into LiteDock. Native app-specific
right-click menus are opened only after a real right-click and only at a verified
Windows tray location. No Explorer injection or process-memory reading is used.

**Weather and clock** controls Gregorian/Solar Hijri/both dates, date length, the
weekday, numeral script, and 12/24-hour time or Windows defaults. The popup month
grid can follow that selection or use an independent calendar. Right-click the
date or clock to open these settings.
For custom dates, set a separate template per calendar (for example,
`{year}/{month}/{day}` or Persian `{day_words} {month_name}`).
You can add literal text or separators and use `{weekday}`. A blank template
uses the preset format. Date text also has an optional Orange or custom colour.
 The Persian month grid starts on Saturday
and reads right to left. The settings affect Dock only, not the Windows clock.

Right-click the menu bar's usage strip for each metric's display mode; Usage Settings has a
colour picker. Amount means equivalent busy logical CPU cores, RAM in use, VRAM in use
(where the driver provides it), or used space on the Windows drive. Disk % still means
disk activity. Network shows either transfer rate or adapter totals. See
[temperature and hardware support](docs/TELEMETRY.md).

**File search in Launcher** (Alt+Space, or the magnifier in the menu bar)

Enable **Open Launcher with the Windows key** in Search settings to toggle the launcher when you release either Windows key alone. Windows shortcuts and the configured keyboard shortcut stay available. Turn the option off to restore Start.
- Finds apps and every file and folder on your drives as you type, ranked by how well
  the name matches. Dock loads its file index when a query settles in **All** or **Files**. It checks a fresh cache first and can refresh it if a file query has no matches. Browsing and searching in **Apps** works without loading the file index.
- The first index is built in the background at low priority, then saved
  (`%LOCALAPPDATA%\LiteDock\index.bin`) so the next start is instant. Changes are
  followed live as files are created, renamed and deleted.
- Up / Down to choose, Enter to open, Ctrl+Enter to show the file in File Explorer.
- Browse with **Ctrl+0** All, **Ctrl+1** Apps, **Ctrl+2** Files, and **Ctrl+3** Windows settings actions. **Ctrl+R** cycles recent successful searches; history stays in memory and can be cleared in the search box.
- Settings → Search: every drive or only your user folder, hidden files, folders to
  skip (Windows, `node_modules`, `.git`… by default) and the shortcut
  (Alt+Space, Ctrl+Space, Ctrl+Alt+Space or none).

**Hot corners**
- Each screen corner can open Launchpad, show the desktop, open Task View or the
  Control Center, lock the screen or start the screen saver.

**Settings window**
- Drawn like macOS System Settings: its own title bar with traffic-light buttons, a
  sidebar with coloured icons, and grouped rows with switches, pop-up buttons and
  sliders. Every change shows at once.
- Pages: Appearance, Glass, Magnification, Animation, Behaviour, Menu bar, Weather and
  clock, Hot corners, Dock apps, Launchpad, Usage monitor and Search.

**Menus**
- macOS-style menus and submenus everywhere: 22-pixel rows, consistent typography, shortcuts
  written as ⌃ ⌥ ⇧ ⌘ symbols, and typing a letter jumps to the matching item.


Theme selection (Follow Windows, Light or Dark) is shared. The Dock and menu bar have independent material selections. A menu bar popup uses the bar's material, and Clear applies to the bar itself. Liquid Glass and Frosted glass group the bar's app controls, clock and system controls into floating surfaces. In Automatic contrast, each group uses the lightness of its own background to choose text and icons. Liquid Glass defaults to 14% tint, with extra tint where the backdrop would make text hard to read. Windows blur and acrylic are also available as separate styles.

Dock uses solid surfaces when Windows transparency effects are off or a contrast theme is enabled. The selected materials take effect again when transparency is available.

The shared text renderer uses the built-in Inter, falling back to the system UI font, and the bundled Vazirmatn family for Persian when font selection is Automatic. Choosing an installed font applies it across Dock, the bar, and settings. Persian and mixed-language text use the reading direction of the first strong character. Long text uses Windows' directional ellipsis within the available width.

The system and Launchpad power menus share the same capabilities check. MinGW headers that do not name Windows’ Modern Standby byte still use the documented [power-capability structure layout](https://learn.microsoft.com/windows/win32/api/winnt/ns-winnt-system_power_capabilities).

## Download

Every push to `main` is built on GitHub's Windows machines and published as the
[latest release](https://github.com/Nishef1/dock/releases/latest): download
`dock.exe` and run it. The build also runs the dock on a Windows desktop and saves
screenshots on the run's page under **Actions**. Pushing a tag like `v2.0.0`
publishes a versioned release.

## Build

Dock uses CMake 3.20+ and fetches its two libraries (inih and cJSON) at configure time.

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
icon_size   = 36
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

[stats]
menubar     = 1          ; usage in the menu bar
style       = bars       ; bars | percent | both

[search]
enabled     = 1
hotkey      = alt+space  ; alt+space | ctrl+space | ctrl+alt+space | none
scope       = drives     ; drives | folders
exclude     = C:\Windows|$Recycle.Bin|System Volume Information|node_modules|.git|__pycache__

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
  coordinates you chose are sent; Dock never looks up your location from your IP.
- Badges show when an app asks for attention (a flashing taskbar button); Windows
  does not share unread counts with other programs.
- Liquid Glass copies the screen behind the bar a few times a second at most, and
  only when something changed. If Windows will not let Dock leave its own windows
  out of that copy, it switches to the Windows blur style by itself.
- The blur and acrylic styles use a long-stable but undocumented Windows API
  (`SetWindowCompositionAttribute`); so does the dark-mode switch in the Control Center.
- When pinned, the Recycle Bin refreshes on Windows shell changes, with an occasional fallback check. Its contents are queried off the drawing and application-scanning paths. A right-click tray request checks the original item and pointer; the context menu stays where Windows or the owning app places it.

- Only one copy runs at a time; starting `dock.exe` again opens the settings
  (`dock.exe --launchpad` opens **Apps** and `dock.exe --search` opens **All** in the Launcher).
- The first search index of a whole drive can take a minute or two; Spotlight shows
  apps straight away and says *Indexing your files…* until it is done. The index of
  a PC with about a million files uses roughly 30 MB of memory.
- Graphics load comes from Windows' GPU performance counters (Windows 10 1709 and
  later); temperatures are not shown, because Windows has no standard way to read them
  without a driver.

**Batteries:** The menu bar shows the computer battery when Windows reports one and it is not a UPS. Bluetooth shows a battery level only when Windows supplies it through the standard Battery Service; some device makers do not expose it. **Menu bar items → Show Bluetooth accessory batteries** can also show the levels of up to three connected accessories.

**Now Playing** appears during playback and stays for up to six seconds after a pause. A stopped or finished item disappears. Click **×** to hide the current item from the bar or click the title to open its player. Long titles scroll within the bar when motion is enabled. The player and Control Center share artwork, controls and the Windows timeline. **Menu bar items → Show Now Playing in the center** controls this shortcut.

**Use your own UI icons:** Open **Appearance → Open custom icon folder**, then copy your local outline SVGs into that folder and restart LiteDock. The loader recognizes the previous export names (for example, `sfSpeakerWave3Fill.svg` and `sfMagnifyingglass.svg`) and numbered files such as `E721.svg` from `res/icons.list`. Files stay on your PC. Only the open-license default icons are bundled; missing or invalid local icons fall back to those defaults.

**AI app icons:** The Codex quota uses the installed ChatGPT icon, and Claude uses the installed Claude desktop icon. To select your own local icons, use `ChatGPT.ico` and `Claude.ico` in the custom icon folder. Existing `Codex.ico` files remain a fallback. If no artwork is available, the bar uses an unbranded symbol. The ChatGPT artwork does not make the ring a ChatGPT web quota indicator.

**AI subscriptions** shows a ring and the tightest fresh quota for each supported provider detected on this PC. Click a ring to see all available windows and reset times. Undetected sources are hidden, and unavailable or expired readings are shown without a percentage. A short sound marks a drop to 15% remaining or below, or a refill confirmed by a fresh provider reading. **Menu bar items** controls visibility and lets you turn off **Play AI quota alerts**.

- **Codex** reads the signed-in CLI's account limits through [Codex App Server](https://learn.chatgpt.com/docs/app-server). The background check uses the known per-user installation at most once every five minutes. A standalone executable found only on PATH must be connected by pressing Refresh first; this permission lasts for the current Dock session.
- **Claude Code** can send its [status line](https://code.claude.com/docs/en/statusline) JSON to `dock.exe --claude-usage-status`. Set that executable and argument as the status line command, with an absolute path and forward slashes on Windows. If you already use a status line, pipe a copy of its input to the Dock command and keep the original output. Claude Code supplies the limits after an API response on an eligible plan. The Dock command saves only the time and quota numbers. The panel links to [Claude Usage](https://claude.ai/settings/usage), the signed-in account view. LiteDock does not read browser cookies or fetch private web endpoints.
- **Other services** can be added with a UTF-8 `ai-usage.json` in the folder opened by **Open usage folder**. Include up to two providers and up to three windows per provider. `observedAt` and `resetsAt` are Unix seconds. Replace the example timestamps with the time of your reading and its next reset.

```json
{
  "providers": [
    {
      "name": "Gemini",
      "observedAt": 1800000000,
      "windows": [{ "usedPercent": 25, "windowDurationMins": 1440, "resetsAt": 1800086400 }]
    }
  ]
}
```

**What Windows does not let a separate program do** (so these are not in Dock):
- Turn Focus / Do Not Disturb, airplane mode or the built-in Night light on and off.
  The Control Center's Night Shift is Dock's own colour filter instead.
- Connect a Bluetooth device from the list; the Bluetooth switch works, and the list
  opens Windows' Bluetooth page.
- Change the brightness of an external monitor that does not support DDC/CI.
