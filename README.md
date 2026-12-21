# Dock

Dock is a personal Windows project: a macOS-inspired dock and menu bar built in C with the Win32 API.

- **Dock:** Pinned and running apps, magnification, window previews, and app context menus.
- **Menu bar:** Clock and calendar, weather, and system tray. The calendar highlights official Iranian holidays and shows U.S. federal holidays as text in the day details.
- **Launcher and search:** Search apps and files, with shared pins and recently opened apps.
- **Control Center:** Dock appearance and system controls.

See [Architecture](docs/ARCHITECTURE.md) for implementation details.

## Portable icons

The build embeds matching SVG aliases from `%LOCALAPPDATA%\LiteDock\Icons` into `build\dock.exe`. Phosphor supplies missing entries. Set `-DDOCK_ICON_DIR=path/to/icons` in CMake to choose another build folder or `-DDOCK_ICON_DIR=` to use only Phosphor. Local overrides on the destination still take priority.

## License

All rights reserved. This is a personal project and is not licensed for use or redistribution without permission. See [LICENSE](LICENSE) and [Third-Party Notices](THIRD_PARTY_NOTICES.md).
