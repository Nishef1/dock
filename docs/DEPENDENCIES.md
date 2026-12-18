# Dependencies

LiteDock keeps its dependency list short on purpose: it should start in a blink and
use almost no memory. Where a well-known library does a job well, we use it instead
of writing our own; where Windows already ships the piece, we use Windows.

## Fetched at build time

| Library | Version | What it does here | License |
|---|---|---|---|
| [inih](https://github.com/benhoyt/inih) | r63 (`523093e`) | Parses `dock.ini` | BSD-3-Clause |

CMake downloads it with `FetchContent` (see `CMakeLists.txt`) and compiles only
`ini.c`, with `INI_MAX_LINE=2048` and `INI_ALLOW_NO_VALUE=1` so a bare
`separator =` line is accepted. Nothing is vendored into this repository. The
BSD-3 license asks binary releases to carry its notice, so
[`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md) ships next to `dock.exe` in
`LiteDock.zip`.

## Windows system libraries

These come with Windows (and with the MinGW-w64 / Visual Studio SDK headers), so
there is nothing to install or redistribute.

| Library | Used for |
|---|---|
| `user32`, `gdi32` | Windows, input, layered-window drawing, text rendering |
| `dwmapi` | Frame pacing (`DwmFlush`), window attributes, blur backdrop |
| `shell32`, `ole32`, `uuid` | Shell icons, `shell:` folders, app IDs, Recycle Bin, app bars |
| `comctl32`, `uxtheme` | Settings window controls (sliders, lists, check boxes) |
| `version` | App names from an exe's version info |
| `advapi32` | "Start with Windows" (the `Run` registry key) |
| `powrprof` | Sleep from the menu bar (loaded on demand with `LoadLibrary`) |

## Considered and not used

| Option | Why not |
|---|---|
| Direct2D / DirectComposition | `d2d1.h` is a C++ API; using it from C means hand-written vtables. The CPU rasterizer in `src/render/` draws the dock in well under a millisecond, and the glass needs per-pixel work anyway. |
| stb_image_resize2 | Icons only need an exact area downscale from a mip chain, which is a few lines (`blit_scaled`). The stb resize header now lives in stb's `deprecated/` folder. |
| A GUI toolkit (Qt, GTK, Dear ImGui…) | Each would multiply the exe size and memory use for one settings window; plain Win32 controls look native and cost nothing. |
| A JSON/TOML config | INI is what Windows users expect to hand-edit, and inih is tiny and battle-tested. |
