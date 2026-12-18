# Dependencies

LiteDock keeps its dependency list short on purpose: it should start in a blink and
use almost no memory. Where a well-known library does a job well, we use it instead
of writing our own; where Windows already ships the piece, we use Windows.

## Fetched at build time

| Library | Version | What it does here | License |
|---|---|---|---|
| [inih](https://github.com/benhoyt/inih) | r63 (`523093e`) | Parses `dock.ini` | BSD-3-Clause |
| [cJSON](https://github.com/DaveGamble/cJSON) | v1.7.18 | Reads the weather and city-search answers | MIT |
| [stb_truetype](https://github.com/nothings/stb) | `2186693` | Draws text with the built-in Inter font | MIT or public domain |
| [NanoSVG](https://github.com/memononen/nanosvg) | `239e102` | Turns the Phosphor SVG icons into anti-aliased masks | zlib |
| [fzy](https://github.com/jhawthorn/fzy) | 1.1 (`match.c` only) | Ranks file names in Spotlight as you type | MIT |
| [Phosphor Icons](https://phosphoricons.com/) | 2.1.1 | Every icon in the menu bar, panels and settings | MIT |
| [Inter](https://rsms.me/inter/) | 4.1 | The interface font, close in spirit to Apple's SF Pro | SIL OFL 1.1 |

CMake downloads all of them with `FetchContent` (see `CMakeLists.txt`). For inih it compiles
only `ini.c`, with `INI_MAX_LINE=2048` and `INI_ALLOW_NO_VALUE=1` so a bare
`separator =` line is accepted; for cJSON only `cJSON.c`; for fzy only `match.c`.
The icons listed in `res/icons.list` and the Inter Regular, Medium and SemiBold
faces are embedded into the exe at build time (a generated C file and resource script,
see `CMakeLists.txt`), so nothing has to
be installed. Nothing is vendored into this repository. The
licenses ask binary releases to carry their notices, so
[`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md) ships next to `dock.exe` in
`LiteDock.zip`.

## Windows system libraries

These come with Windows (and with the MinGW-w64 / Visual Studio SDK headers), so
there is nothing to install or redistribute.

| Library | Used for |
|---|---|
| `user32`, `gdi32` | Windows, input, layered-window drawing, text rendering, gamma (Night Shift) |
| `dwmapi` | Frame pacing (`DwmFlush`), window attributes, blur backdrop, window previews |
| `shell32`, `ole32`, `uuid` | Shell icons, `shell:` folders, app IDs, Recycle Bin, app bars |
| `comctl32`, `uxtheme` | Common controls initialisation |
| `comdlg32` | The "Add App…" and "Add Folder…" pickers in the settings window |
| `iphlpapi` | Which network is up (Ethernet or Wi-Fi) and the bytes it moves |
| `pdh` | Graphics and disk load for the usage monitor |
| `winhttp` | Downloading the weather and searching cities |
| Core Audio (`mmdevapi`, through COM) | Volume, mute and the output device |
| `combase` (loaded on demand) | Wi-Fi and Bluetooth radios through Windows.Devices.Radios |
| `wlanapi` (loaded on demand) | Nearby Wi-Fi networks and joining one |
| `bluetoothapis` (loaded on demand) | The list of paired Bluetooth devices |
| `dxva2` (loaded on demand) | Brightness of external monitors over DDC/CI |
| `version` | App names from an exe's version info |
| `advapi32` | "Start with Windows" (the `Run` registry key) |
| `powrprof` (loaded on demand) | Sleep, laptop screen brightness and power mode |

## Online data

| Service | Used for | Terms |
|---|---|---|
| [Open-Meteo](https://open-meteo.com/) | Weather forecast and city search | Free for non-commercial use, no key; data under CC BY 4.0, credited in the weather panel |

Only the coordinates of the place chosen in the settings (or a city name you type in
the search box) are sent. Nothing is sent when the weather item is turned off.

## Why Apple's own icons and font are not used

Apple's SF Symbols and SF Pro may only be used in apps for Apple's own platforms, so
LiteDock cannot ship them on Windows. Phosphor (MIT) and Inter (OFL) are open
alternatives drawn in a very similar style, and they look the same on every PC
because they are built into the exe instead of borrowed from Windows.

## Considered and not used

| Option | Why not |
|---|---|
| Direct2D / DirectComposition | `d2d1.h` is a C++ API; using it from C means hand-written vtables. The CPU rasterizer in `src/render/` draws the dock in well under a millisecond, and the glass needs per-pixel work anyway. |
| stb_image_resize2 | Icons only need an exact area downscale from a mip chain, which is a few lines (`blit_scaled`). The stb resize header now lives in stb's `deprecated/` folder. |
| A GUI toolkit (Qt, GTK, Dear ImGui…) | Each would multiply the exe size and memory use for one settings window; plain Win32 controls look native and cost nothing. |
| A bigger JSON library (Jansson, json-c…) | cJSON is one C file and reads the two small weather answers just fine. |
| IP-based location for the weather | It would send the user's IP to another service without asking; picking a city or coordinates is explicit. |
| Windows Search (the indexer) | It may be turned off or slow, and the request was for a search of our own. LiteDock keeps its own small index (`src/search/`). |
| Everything SDK / reading the NTFS change journal | Fast, but the journal needs administrator rights; LiteDock runs as a normal user. |
| A JSON/TOML config | INI is what Windows users expect to hand-edit, and inih is tiny and battle-tested. |
