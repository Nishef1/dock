# How LiteDock is organised

LiteDock is one process with one UI thread. It owns three top-level windows: the
dock, the menu bar and (when open) the settings window. Each lives in its own module;
they share the config, the renderer and the shell helpers.

```
CMakeLists.txt          build: C11 + Win32, fetches inih
cmake/mingw-w64.cmake   toolchain file for cross-compiling from Linux/macOS
res/                    version info and the DPI-aware manifest
src/
  app/        main.c        entry point, message loop, frame pacing, config file watch,
                            event hooks, single instance, shared App state (app.h)
  core/       common.h      Windows headers, small helpers
              config.[ch]   the settings schema, dock.ini load/save (uses inih)
              item.h        one dock item (pinned app, running app, separator)
              platform.[ch] DPI, theme, backdrop, input helpers, the animate() spring
  render/     image.h       Image / Mask / Rgba types
              canvas.[ch]   anti-aliased rounded rects, shadows, icons, text masks,
                            UpdateLayeredWindow presentation
              glass.[ch]    Liquid Glass: background capture, blur, refraction,
                            dispersion and specular rims
  shell/      icons.c       large shell icons as mip chains with soft shadows
              apps.c        running windows, app matching (exe and AppUserModelID),
                            launch, activate, close
              folders.c     shell: folders, Recycle Bin
  dock/       dock.[ch]     layout, magnification, positions, drag and drop, stacks,
                            menus, bounce, badges, auto-hide, app bar
  menubar/    menubar.[ch]  the top bar: system menu, front app and its menus,
                            status items, clock
  settings/   settings.[ch] the settings window, built from the schema
ci/smoke-test.ps1           runs the exe on the CI desktop and takes screenshots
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
- **Zero idle cost.** The loop in `app/main.c` only renders while something is
  moving (`dock_busy()`, `menubar_busy()`); otherwise it sleeps in
  `MsgWaitForMultipleObjectsEx`. Frames are paced to the display with `DwmFlush`.
- **Drawing.** Every window is a layered window drawn by `render/` into a
  premultiplied 32-bit DIB and pushed with `UpdateLayeredWindow`.
- **Glass.** `glass_capture()` copies the screen under a window, briefly leaving our
  own windows out of the copy (`WDA_EXCLUDEFROMCAPTURE`), and blurs it once.
  `glass_rrect()` then bends and tints that image per pixel. The copy is refreshed
  on window moves, focus changes, wallpaper changes and a slow timer. If Windows
  cannot leave our windows out, the dock falls back to the Windows blur backdrop.
- **Shell knowledge stays in `shell/`.** The dock and menu bar ask it for icons,
  windows and folders and never talk to the shell directly.
