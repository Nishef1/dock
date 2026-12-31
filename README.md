# Dock

Dock is a personal Windows project: a macOS-inspired dock and menu bar built in C with the Win32 API.

- **Dock:** Pinned and running apps, magnification, window previews, and app context menus.
- **Menu bar:** Clock and calendar, weather, system tray, and a repeating work and break timer (25 minutes of work, 2 minutes of break, and 15 minutes after every fourth round by default) that chimes at each change. The calendar highlights official Iranian holidays and shows U.S. federal holidays as text in the day details.
- **Launcher and search:** Search apps and files, with shared pins and recently opened apps.
- **Control Center:** Dock appearance and system controls.

See [Architecture](docs/ARCHITECTURE.md) for implementation details.

## Portable icons

The build embeds the SVG family in `res/icons` into `dock.exe`, so local and GitHub builds show the same icons on every computer. Phosphor supplies missing entries. Set `-DDOCK_ICON_DIR=path/to/icons` in CMake to choose another build folder or `-DDOCK_ICON_DIR=` to use only Phosphor. SVG files in `%LOCALAPPDATA%\Dock\Icons` on the destination still take priority.

## License

All rights reserved. This is a personal project and is not licensed for use or redistribution without permission. See [LICENSE](LICENSE) and [Third-Party Notices](THIRD_PARTY_NOTICES.md).
