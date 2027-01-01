# How Dock is organised

Dock is one process with one UI thread. Its main windows are the dock, the menu
bar and (when open) the settings window; menus, panels, window previews and Launchpad
are short-lived layered windows on top. Each lives in its own module; they share the
config, the renderer, the UI kit and the shell and system helpers. Slow work (listing
apps, Wi-Fi scans, weather downloads, usage readings, the file index) runs on worker threads, which post a message back
to the UI thread when they finish.

```
CMakeLists.txt          build: C11 + Win32, fetches inih, cJSON, stb_truetype, NanoSVG,
                        fzy, Phosphor and Inter; embeds the icons and font
cmake/mingw-w64.cmake   toolchain file for cross-compiling from Linux/macOS
res/                    version info, the DPI-aware manifest, icons.list (the icons
                        compiled in)
src/
  app/        main.c        entry point, message loop, frame pacing, config file watch,
                            event hooks, single instance, shared App state (app.h)
              tray.[ch]     the usage icon in the notification area
              edges.[ch]    hot corners on every monitor, revealing the hidden menu bar
                            and moving the dock to another display (a 32 ms pointer
                            sample that runs only when one of them is in use); the
                            geometry is in edges_model.h
              keys.[ch]     the only keyboard watch: Windows key, volume keys and
                            layout switches, from one low-level hook on its own
                            thread. Do not add raw keyboard input: Windows then
                            skips the hook while a Dock window is in front
  core/       common.h      Windows headers, small helpers
              config.[ch]   the settings schema, dock.ini load/save (uses inih)
              item.h        one dock item (pinned app, running app, separator)
              platform.[ch] DPI, theme, backdrop, input helpers, the animate() spring
  render/     image.h       Image / Mask / Rgba types
              canvas.[ch]   anti-aliased rounded rects, shadows, icons, text masks,
                            UpdateLayeredWindow presentation, partial updates and
                            position-only moves for animation
              font.[ch]     text with the built-in Inter font (stb_truetype)
              glass.[ch]    Liquid Glass: background capture, blur, refraction,
                            dispersion and specular rims
  ui/         ui.[ch]       a small immediate-mode kit drawn with render/: text, icons,
                            buttons, toggles, sliders, lists, text fields, the glass
                            panel; the font choice
              icons.[ch]    Phosphor SVG icons rasterised with NanoSVG
              hover_region.h the area around the pointer where nothing under it
                            changes, so moving inside one button repaints nothing
              popup.[ch]    a glass popup window with its own modal loop; switching
                            between menu bar items while one is open
              menu.[ch]     shows any HMENU (an app's real menu or our own) as a
                            Dock menu, with submenus and keyboard navigation
  system/     system.h      one header for what the panels read and change
              audio.c       volume, mute, output devices, microphone mute (Core Audio)
              winrt.h       starting WinRT, calling its objects and waiting for results,
                            shared by media.c and notice_history.c
              notice_history.[ch] the notifications still in Windows' notification
                            center, read again only when Windows' journal changes. Ids the
                            bell has already shown are kept in notices.bin, and an entry
                            can be removed from Windows. With notice_replace on,
                            ui/notice.c hides Windows' popup as it uncloaks and shows a
                            Dock banner. Popups with buttons, reply boxes, alarms and
                            calls stay with Windows, because only Windows can answer them.
                            With notice_sound on as well, Windows' notification sounds
                            point to a copy of res/notice.wav that Windows' sandboxed
                            popup may read, while Dock runs; the earlier sounds
                            are kept beside them as DockPrevious and return on exit
              uia.h         the UI Automation client header with the ids Dock uses, once
                            for every file (the Windows SDK defines them per file)
              radios.c      Wi-Fi and Bluetooth on/off (Windows.Devices.Radios),
                            paired Bluetooth devices
              wifi.c        nearby networks and joining them (wlanapi, loaded on demand)
              display.c     brightness (powrprof, DDC/CI for monitors), Night Shift
                            (a gamma ramp), dark mode
              power.c       battery, power mode, battery saver
              input.c       keyboard layouts, media keys
              net.c         which network is up: Ethernet, Wi-Fi or none (iphlpapi), and
                            whether a firewall rejects outbound traffic. Windows still
                            reports internet access behind a VPN kill switch, so a
                            worker attempts one TCP connection to the reserved address
                            192.0.2.1 with a one-hop limit. Only an access-denied error
                            counts as blocked. A rule that blocks Dock alone looks the same.
              stats.c       CPU, memory, GPU, disk and network load with a short history
                            (PDH counters), on one low-priority thread
              badge_memory.h which status badge an app showed with each of its tray
                            icons, so a badge returns after Dock restarts without
                            the app sending it again; unclear pairs are not used
              weather.c     forecasts and city search from Open-Meteo (WinHTTP + cJSON)
  shell/      icons.c       large shell icons as mip chains with soft shadows
              icon_store.c  launcher icons kept on disk between openings
              apps.c        running windows, app matching (exe and AppUserModelID),
                            launch, activate, close
              folders.c     shell: folders, Recycle Bin
  dock/       dock.[ch]     layout, magnification, positions, drag and drop, stacks,
                            menus, bounce, badges, auto-hide, app bar
              drop_target.[ch] the OLE drop target that reports hovering files, so an
                            icon can spring open during a drag
              preview.[ch]  live window thumbnails above a hovered icon (DWM thumbnails)
  launchpad/  launchpad.[ch] the full-screen app grid: lists shell:AppsFolder and the
                            chosen folders on a worker thread, search and pages
  menubar/    menubar.[ch]  the top bar: layout, the front app and its menus, status
                            items, auto-hide
              app_menus.[ch] top-level menus of apps without a classic menu, read
                            through UI Automation on an on-demand worker
              layouts.[ch]  saved window layouts, kept in layouts.ini
              panels.[ch]   the panels behind the bar items: Control Center, Network,
                            sound, Bluetooth, battery, keyboard, weather, calendar,
                            Activity
  ui/         switcher.[ch] the Alt+Tab window switcher; ordering, filtering and
                            selection rules are in switcher_model.h
  search/     index.[ch]    Dock's own file index: a background scan, a cache file,
                            live updates (ReadDirectoryChangesW) and fuzzy queries (fzy)
              spotlight.[ch] the search window: apps from Launchpad, files from the index
              calculator.h  arithmetic, percentages, functions, number bases and unit
                            conversions for a typed query
              quicklook.[ch] the file preview popup; its text and key rules are in
                            quicklook_model.h
  settings/   settings.[ch] the settings window, drawn macOS-style with ui/ and built
                            from the schema
ci/smoke-test.ps1           runs the exe on the CI desktop, opens every panel and takes
                            screenshots
docs/                       this file and DEPENDENCIES.md
```

## Rules the modules follow

- **One schema.** Every setting is one row in `kSettings` (`core/config.c`): its INI
  key, type, default, range, unit, label and settings-window page. The INI reader,
  the INI writer and the settings window all read that table, so adding a setting is
  one line.
- **Live changes.** The settings window and the right-click menus call
  `app_set_config()`, which applies the change at once and saves `dock.ini` 400 ms
  later. Editing `dock.ini` by hand is picked up through a directory watch.
- **One place for state.** `dock.ini` and `launches.bin` (what was opened from the
  launcher, and when) live in `%LOCALAPPDATA%\Dock`, so every copy of the program
  shares them and a restart keeps them. The first run adopts a `dock.ini` found
  beside the program.
- **Zero idle cost.** The loop in `app/main.c` only renders while something is
  moving (`dock_busy()`, `menubar_busy()`); otherwise it sleeps in
  `MsgWaitForMultipleObjectsEx`. Every animating loop paces itself with `frame_sync()`
  in `core/platform.c`: it follows the display refresh through `DwmFlush`, or the
  lower rate the user locks with `frame_rate`. Redraws that only wait for data use
  `Ui.poll` and stay at about 30 per second.
- **Drawing.** Every window is a layered window drawn by `render/` into a
  premultiplied 32-bit DIB and pushed with `UpdateLayeredWindow`.
- **Glass.** `glass_capture()` copies the screen under a window, briefly leaving our
  own windows out of the copy (`WDA_EXCLUDEFROMCAPTURE`), and blurs it once.
  `glass_rrect()` then bends and tints that image per pixel. The copy is refreshed
  on window moves, focus changes, wallpaper changes and a slow timer. If Windows
  cannot leave our windows out, the dock falls back to the Windows blur backdrop.
- **Shell knowledge stays in `shell/`.** The dock and menu bar ask it for icons,
  windows and folders and never talk to the shell directly.
- **System knowledge stays in `system/`.** Panels call plain functions such as
  `audio_volume()` or `wifi_scan()`; optional Windows DLLs (`wlanapi`, `powrprof`,
  `dxva2`, `bluetoothapis`) are loaded on first use, so a PC without them still runs
  Dock and the matching control just says it is not available.
- **Moving between menus.** The closing popup hands its window to the fade list and
  the next one glides in from its side, so neither is drawn again while it moves.
  Dock and menu bar glass captures wait until popups settle, and frames that only
  move the menu bar highlight, volume or system icon reuse the last drawn glass.
  Captures that keep finding the same picture slow down to at most every two
  seconds, then every four; a window change brings the chosen rate back.
- **Settings that apply.** `setting_applies()` in `core/config.c` lists which
  settings depend on another one. The settings window hides a setting while its
  parent makes it ineffective; its stored value is kept.
- **One spacing and corner scale.** `ui/ui.h` holds it: 4 and 8 between things, 8 for a
  highlighted row, 12 for a card, 16 for text. Corners nest, so an outer radius is always
  the inner radius plus the gap between them (row 8 in a menu 12, card 12 in a panel 24).
  Reuse these names instead of adding another number.
- **Bar items sit in groups.** `menu_bar_item_gap` sets the distance: 1 to 1.25 spacing units
  inside a group and `[menubar] group_spacing` between groups. The groups are the tray, the usage meters, and
  the status and tool icons; the bell stands alone.
- **The tray host stays above the real taskbar.** Explorer raises its taskbar while apps
  register their icons, which sends the rest of the messages past Dock. `host_raise` takes
  the top place back after each message, and `recover_missing` asks an app to register again
  when Explorer still has an icon that Dock only saw removed.
- **Menus close the way they open.** With the Fluid easing, `popup_fade_tick` runs the opening
  path backwards into the control, with the same length and the same stagger between axes.
- **Panel pages share one glass sheet.** `popup_crossfade_from_current` keeps the old page, and
  `canvas_pages` resizes the glass while the old content leaves and the new content enters.
  Periodic glass captures wait until the move ends.
- **The dock grows only from an icon.** `hover_icon` starts magnification on the icon itself
  and, once started, keeps it up to the top of the grown icon. The rest of the dock window,
  such as its shadow, only keeps an auto-hidden dock open.
- **Minimizing pours the window into its tile.** `render/genie.c` cuts the live window into bands,
  each a shared DWM thumbnail in one DirectComposition tree, and bends them with perspective
  matrices. A thread paced by the compositor moves every band in one commit, so Dock repaints
  cannot stall it. When over a quarter of the frames are late, the next run uses half the bands,
  down to 16; over Remote Desktop the scale effect runs. The shared thumbnail call is undocumented; without it the scale effect runs.
  `quiet_system_minimize` turns off the Windows transition for the active window only, and gives
  it back when another window becomes active or Dock exits. Other windows keep the Windows effect.
- **Our own menus.** Every menu bar item opens a Dock popup (`ui/popup.c`), never
  a Windows flyout. An app's real menu bar is read with `GetMenu()` and shown through
  `ui/menu.c`; the chosen command is posted back to the app as `WM_COMMAND`.
- **Animation on the GPU.** While a popup or a Launchpad page moves, only its
  position and opacity change (`layered_move()`), which DWM composes on the graphics
  card; pixels are redrawn only when content changes, and then only the changed
  rectangle (`canvas_present_rect()`).
- **One motion model.** Springs, rubber-banding, momentum projection and the
  critically damped, momentum and elastic presets live in `core/motion.h`, which
  stays free of Windows calls so `ci/sound-motion-test.c` covers it. When Windows
  animation effects are off (`system_reduces_motion()`), springs stop overshooting,
  menus, banners and the auto-hiding dock fade briefly instead of travelling,
  and apps do not bounce. Reopening a menu that is still fading resumes from its
  current opacity.
- **Elastic menus.** With the Elastic animation style, the default, `ui/popup.c`
  grows a popup's glass out of the control that opened it on a spring, keeping
  its corners, while the content stays in place and fades in; closing draws the
  glass back into the control, and
  notification banners overshoot their resting place. Popups that carry live DWM
  thumbnails are not scaled. The top bar reserves only as far as it draws.
- **One window switcher.** The keyboard hook in `app/keys.c` takes Alt+Tab while
  `alt_tab` is on and hands every key to `ui/switcher.c` until Alt is released.
  A release before `alt_tab_delay` switches without drawing a panel. Window
  identity comes from `shell/apps.c`, icons from the dock where it has them, and
  live previews share `render/thumbnail.c` with the dock's hover previews. Tiles
  follow each window's shape and carry a close button on hover; a tile leaves only
  once its window is gone, so a save prompt keeps it listed. The
  switcher frees its thumbnails, icons and surfaces as soon as it closes. Windows
  run as administrator keep the Windows switcher, because Windows does not give
  their keys to Dock's hook. `alt_tab_mode = apps` groups windows by app and
  the down arrow shows one app's windows; Alt+backtick, matched by scan code so it
  works on every layout, cycles the front app's windows.
- **Minimized windows.** `minimized_windows` adds a dock tile for each minimized
  window beside the Recycle Bin. A tile shows the DWM thumbnail while Windows still
  holds the window's picture and the app icon otherwise.
- **One on-screen indicator.** Volume, keyboard layout, brightness, Caps Lock and
  media keys all use `ui/volume_hud.c`, drawn on the shared popup glass and sprung
  in from its current size. Brightness comes from a power-setting notification, so
  it covers built-in panels and nothing is polled; external monitors send none, and
  Windows still shows its own brightness flyout. `osd_indicators` turns the
  brightness, Caps Lock and media indicators off.
- **Window layouts.** The `Window` menu places windows from the monitor work area
  with `apps_place()`, which allows for the invisible resize border and leaves a
  window that cannot resize at its size. The rectangles are pure functions in
  `menubar/window_layout.h`. The menu also lists minimized windows. Saved layouts
  hold up to five snapshots; a window is matched by program and by a hash of its
  title, so titles are not written to disk. Restoring never starts an app.
- **Menus of modern apps.** When `GetMenu()` finds nothing, `menubar/app_menus.c`
  walks the front window's UI Automation tree with limits on time, elements and each
  call, and caches the titles per window. Choosing one opens the app's own menu in
  its window. Chromium and Firefox windows are skipped, because any UI Automation
  client makes them build a full accessibility tree. Those apps, and any app
  without a readable menu bar, keep the generic menus.
- **Full-screen suspension.** While `app.fullscreen` is set, `check_fullscreen()`
  stops the glass, clock, AI usage, Recycle Bin and pointer timers and the usage
  readings, and `index_pause()` holds the index scan and its change watchers. Leaving
  full screen restarts them; if Windows dropped file changes meanwhile, the watcher
  asks for a new scan.
- **Displays.** `follow_pointer` moves the dock and menu bar when the pointer rests on
  the dock's edge of another monitor; there is only ever one dock window. Control
  Center reads the brightness of further monitors over DDC/CI on a worker when it
  opens.
- **Launcher answers.** Arithmetic and unit conversions are evaluated from the query
  as it is typed, with no background work. Rows whose path starts with `dock://` are
  Dock commands; they run after the launcher has closed, and emptying the Recycle
  Bin keeps the Windows confirmation. Quick Look opens with `Space` once the arrow
  keys have picked a file, or with `Ctrl+Y`, so `Space` still types otherwise. Its
  picture comes from the shell thumbnail and is freed when it closes. With
  `global_quicklook` on, the keyboard hook also takes `Space` while a File Explorer or
  desktop file list has focus, but not within a second of typing, and gives it back
  when nothing is selected.
- **Sound sessions and icon styles.** The Sound panel reads per-app audio sessions
  only while it is open, at most once a second and never during a slider drag. The
  Dark and Tinted icon styles recolour the loaded artwork into the tile that
  replaces it, so no second icon set is kept.
- **Our own search.** `search/index.c` keeps every name once in a UTF-8 pool with a
  parent index per entry, so a million files take about 30 MB. The scan runs with
  `THREAD_MODE_BACKGROUND_BEGIN` (low disk and CPU priority); queries run on their own
  thread and never block the UI.

## Desktop integration references

- [Muelle's native tray provider](https://github.com/crafter-station/Muelle/blob/59122d47625ec46aa87954d2c5323f05a0599195/apps/dock/src/tray/native.rs)
  and [icon lookup](https://github.com/crafter-station/Muelle/blob/59122d47625ec46aa87954d2c5323f05a0599195/apps/dock/src/tray/registry.rs)
  informed the XAML bridge lookup and the match between a live button, its Shell
  rectangle and its cached image. Dock keeps live screen sampling for visible icons
  and uses cached images only for artwork. The accessibility tree owns membership.
- [Muelle's appearance selection](https://github.com/crafter-station/Muelle/blob/59122d47625ec46aa87954d2c5323f05a0599195/apps/dock/src/appearance.rs)
  separates the saved material choice from whether Windows allows translucency.
  [MacDock's typography](https://github.com/gadgetcue/MacDock/blob/592fb6f6be449c1e373a45598561fc2b193d8a65/mac-dock/Typography.cs)
  was compared with Dock's Inter and Vazirmatn pipeline. Dock uses its existing
  shared fonts and delegates width-limited shaping and ellipsis to Windows.
- [GlassDock's banner design](https://github.com/leemadov/OpenDock/blob/3dfbb595b7b56ee2115c9bda351812a81b258724/src/Notify.cs)
  informed Dock's bounded stack. The optional companion still uses the Windows
  permission prompt to read new application notifications.
- [Muelle's center island](https://github.com/crafter-station/Muelle/blob/59122d47625ec46aa87954d2c5323f05a0599195/apps/dock/src/menubar/render.rs)
  informed the Now Playing shortcut and its top-center player. Both share the
  Windows media-session worker with Control Center.
  [Muelle's spring model](https://github.com/crafter-station/Muelle/blob/59122d47625ec46aa87954d2c5323f05a0599195/crates/muelle-core/src/spring.rs)
  informed the frame-rate-independent cursor and window motion.

### Render and launcher memory

Glass and icon shadows keep the same six box-blur passes and pixel rounding. The
image and one temporary pixel buffer alternate between passes; no second
temporary image or initial full-image copy is needed. The launcher reserves
its maximum catalog capacity during discovery and compacts the final array
before publishing it to readers. If compaction fails, it keeps the complete
catalog. Neither optimization changes capture cadence, icon resolution, or UI
settings.

### Idle memory budget

The idle target is less than 20 MiB of resident private memory for the dock
and its own helper. The Windows smoke test also reports total working set
and private commit separately; those numbers are not interchangeable.
Measure both a cold launch and idle after using the launcher, preview, and
settings. The target is not a limit on live glass or open panels, and the
test does not discard Windows working-set pages to meet it.

The preview releases its off-screen canvas and native Peek windows on close.
Once the launcher or search has closed, the shared icon cache keeps the
recently used entries for quick reopening and frees old decoded images.
Neither cleanup changes the pixels, layout, or animation settings.

The first phased measurement showed the largest step after the launcher
workload. A trial with dedicated virtual allocations for large pixel buffers
did not improve warm private resident memory, so it was removed. The smoke
test isolates the compact launcher from the grid and checks both memory
and GUI resource counts after the existing icon-cache grace period.

The isolated launcher measurements found a large increase after the
grid, although GDI object counts returned to their starting level and the
dock released its old decoded icons. The grid asks Windows for the
256-pixel system icon list, which Windows maintains per process.
Launcher workers read the same icon pixels in short-lived child processes
so that Windows can release their system image lists when a batch ends.
The dock still owns and bounds its display icon cache. Child startup or
pipe failure falls back to the existing in-process decoder. The smoke
test checks child use, process exit, icon rendering and resident memory.

Asking Windows for an icon costs about 20 ms, so `shell/icon_store.c` keeps the
finished pixels of up to 256 icons per size in `icons-64.bin` and similar files
under `%LOCALAPPDATA%\Dock`. A stored icon needs no child process and no extra
resident memory, because only the requested pixels are read. An entry older than
its program or shortcut file is ignored. After a day an entry is still shown,
then decoded again in the background for the next time.

### AI indicators

The menu bar and its detail panel share one visibility rule: a provider
must be detected locally or have a fresh usage reading. Artwork alone
does not count as an installation. Grok and Google Antigravity are identified
by matching Windows Start entries or corresponding launchers on PATH. This does not
run the CLI, read browser sessions, or imply access to account quotas.
Without a valid reading the indicator shows a dash.

### Ending an app task

The Dock context menu separates graceful window closure from End Task.
End Task is offered only when the live windows map unambiguously to one
eligible process owned by the same user and session. The shell, known
shared Windows hosts, critical processes and the Dock itself are excluded.
The process identity is checked against the window, PID and creation time,
and the same process handle is kept through the default-Cancel dialog. The
action does not request elevated privileges or kill descendant processes.

### Animation measurements

The Windows smoke test sweeps the pointer through Dock magnification and
a Control Center panel. The opt-in trace counts successful layered-window
submissions, failed submissions, median and 95th-percentile frame gaps,
and the compositor's reported refresh rate. The temporary probe is
allocated only during a measurement. Submission FPS is not a measurement
of frames actually displayed on physical hardware or of pointer latency.

Popup closing uses the current presented opacity and window position.
Its travel follows the opening movement in reverse, while opacity fades
independently. A delayed render tick advances at most 25 ms, and a final
transparent submission is made before the surface is destroyed on the
next frame. Opening, glass parameters and the configured duration are
unchanged.

### Calendar occasions

Automatic popup mode shows the Solar Hijri grid first when both calendars
are enabled. The popup calendar switch preserves the selected civil day
and saves the explicitly chosen grid without changing the menu bar date
format. The ring denotes today, a tinted fill denotes selection, and
red is reserved for Iranian public holidays. Event names are shown below
the grid, with Persian details aligned to the right.

Iranian day markers are based on the main monthly tables of the official
[1405 Iranian calendar](https://www.avazehgostar.com/file/pdf/calendar_1405)
and [1406 Iranian calendar](https://kargozin.com/wp-content/uploads/2026/11/%D8%AA%D9%82%D9%88%DB%8C%D9%85-%D8%B1%D8%B3%D9%85%DB%8C-%D8%B3%D8%A7%D9%84-1406-%D9%87%D8%AC%D8%B1%DB%8C-%D8%B4%D9%85%D8%B3%DB%8C.pdf),
prepared by the University of Tehran Calendar Center. The data records
dates and normalized event labels, not unofficial closures or a projection
of lunar dates into unsupported years. The grid highlights Iran in either
calendar mode; selecting a date shows its event names. U.S. nationwide
federal holidays, including observed dates, follow
[OPM's federal calendar](https://www.opm.gov/policy-data-oversight/pay-leave/federal-holidays/).
U.S. federal and selected cultural occasions appear only in the text; state
and local holidays are not included.


### Settings and file actions

The Dock Settings window stays above ordinary windows until closed or
minimized. Rows allocate control width before laying out labels and
move controls below long titles when necessary. File Search uses Right
to enter the selected file's action grid, Left from its first column
to return to results, and Enter to invoke the focused action.

Zero blur and tint keep the dock and menu bar clear. Open Liquid Glass
panels keep a light blur and a subtle tint at zero, so background text
does not compete with menu content. Clear surfaces and popups share
edge refraction; text-bearing surfaces keep adaptive contrast. The current Windows
key preference is `[search] launcher_windows_key` and defaults to on;
the old `windows_key` entry no longer overrides that initial choice.


Settings sliders update their thumb and numeric label during mouse
capture. Visual settings also stage a coalesced Dock or menu bar preview
that does not change the stored configuration or reload application icons. They commit once on release, outside the draw pass, or discard
the pending change if capture is lost. Keyboard increments commit
immediately without waiting for a pointer event.
