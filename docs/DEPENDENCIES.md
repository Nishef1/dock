# Dependencies

LiteDock keeps its dependency list short on purpose: it should start in a blink and
use almost no memory. Where a well-known library does a job well, we use it instead
of writing our own; where Windows already ships the piece, we use Windows.

## Fetched at build time

| Library | Version | What it does here | License |
|---|---|---|---|
| [inih](https://github.com/benhoyt/inih) | r63 (`523093e`) | Parses `dock.ini` | BSD-3-Clause |
| [cJSON](https://github.com/DaveGamble/cJSON) | v1.7.18 | Reads the weather and city-search answers | MIT |

CMake downloads both with `FetchContent` (see `CMakeLists.txt`). For inih it compiles
only `ini.c`, with `INI_MAX_LINE=2048` and `INI_ALLOW_NO_VALUE=1` so a bare
`separator =` line is accepted; for cJSON only `cJSON.c`. Nothing is vendored into this repository. Both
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
| `comctl32`, `uxtheme` | Settings window controls (sliders, lists, check boxes) |
| `comdlg32` | The "Add App…" file picker in the settings window |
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

## Considered and not used

| Option | Why not |
|---|---|
| Direct2D / DirectComposition | `d2d1.h` is a C++ API; using it from C means hand-written vtables. The CPU rasterizer in `src/render/` draws the dock in well under a millisecond, and the glass needs per-pixel work anyway. |
| stb_image_resize2 | Icons only need an exact area downscale from a mip chain, which is a few lines (`blit_scaled`). The stb resize header now lives in stb's `deprecated/` folder. |
| A GUI toolkit (Qt, GTK, Dear ImGui…) | Each would multiply the exe size and memory use for one settings window; plain Win32 controls look native and cost nothing. |
| A bigger JSON library (Jansson, json-c…) | cJSON is one C file and reads the two small weather answers just fine. |
| IP-based location for the weather | It would send the user's IP to another service without asking; picking a city or coordinates is explicit. |
| A JSON/TOML config | INI is what Windows users expect to hand-edit, and inih is tiny and battle-tested. |
