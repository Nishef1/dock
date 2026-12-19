cmake_minimum_required(VERSION 3.20)
project(LiteDock VERSION 3.1.0 LANGUAGES C RC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------- third-party ----------
include(FetchContent)
# inih: small INI parser (BSD-3-Clause). Only ini.c is compiled.
FetchContent_Declare(inih
  GIT_REPOSITORY https://github.com/benhoyt/inih.git
  GIT_TAG        523093ea012a3591550a676f9d811557a1243ee0 # r63
  GIT_SHALLOW    FALSE)
# inih ships no CMakeLists.txt, so this only downloads it
FetchContent_MakeAvailable(inih)

add_library(inih STATIC ${inih_SOURCE_DIR}/ini.c)
target_include_directories(inih PUBLIC ${inih_SOURCE_DIR})
target_compile_definitions(inih PUBLIC INI_MAX_LINE=2048 INI_ALLOW_NO_VALUE=1 INI_STOP_ON_FIRST_ERROR=0)

# cJSON: small JSON parser (MIT), for the weather. Only cJSON.c is compiled.
FetchContent_Declare(cjson
  GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
  GIT_TAG        v1.7.18
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  do-not-build)   # skip its own CMakeLists; we build one file
FetchContent_MakeAvailable(cjson)

add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

# stb_truetype (public domain / MIT): draws text from the bundled Inter font,
# unhinted like macOS text. Header-only; compiled once in src/render/font.c.
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7
  GIT_SHALLOW    FALSE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(stb)

# NanoSVG (zlib): parses and rasterises the icon set. Header-only; compiled once
# in src/ui/icons.c.
FetchContent_Declare(nanosvg
  GIT_REPOSITORY https://github.com/memononen/nanosvg.git
  GIT_TAG        239e102ec2c691f2902e20ace2ed36ee4a35cfe6
  GIT_SHALLOW    FALSE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(nanosvg)

# fzy (MIT): the fuzzy matcher behind Spotlight-style search. Only match.c.
FetchContent_Declare(fzy
  GIT_REPOSITORY https://github.com/jhawthorn/fzy.git
  GIT_TAG        1.1
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(fzy)
configure_file(${fzy_SOURCE_DIR}/src/config.def.h ${fzy_SOURCE_DIR}/config.h COPYONLY)
add_library(fzy STATIC ${fzy_SOURCE_DIR}/src/match.c)
target_include_directories(fzy PUBLIC ${fzy_SOURCE_DIR}/src)
if(MSVC)
  target_include_directories(fzy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/shim)
endif()

# Phosphor Icons (MIT): the SVG icons. Only the ones listed in res/icons.list
# are compiled in, as strings in a generated C file.
FetchContent_Declare(phosphor
  URL      https://registry.npmjs.org/@phosphor-icons/core/-/core-2.1.1.tgz
  URL_HASH SHA256=313332be6190b724da24107addd781799b48bf76b13963f24501112ffe1baadd
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(phosphor)

# Inter (SIL OFL 1.1): the UI font, a close match for Apple's San Francisco.
# Three weights are bundled as resources; nothing is installed on the PC.
FetchContent_Declare(inter
  URL      https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
  URL_HASH SHA256=9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(inter)

# Vazirmatn (SIL OFL 1.1): the Persian font, for the Arabic-script text Inter
# cannot show. Three weights are bundled as resources, unpacked to %TEMP% and
# registered privately at run time; nothing is installed on the PC.
FetchContent_Declare(vazirmatn
  URL      https://github.com/rastikerdar/vazirmatn/releases/download/v33.003/vazirmatn-v33.003.zip
  URL_HASH SHA256=0a9afd41967e6f57096a56a181a23f81a2b999b62f1f2a4e4b26736580854fdb
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(vazirmatn)

# generated: icons_data.c (the SVGs) and assets.rc (the fonts)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${GEN})
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/res/icons.list ICON_LINES REGEX "^[0-9A-Fa-f]+ +[a-z]")
set(ICON_C "/* generated from res/icons.list - do not edit */\n#include \"ui/icons_data.h\"\nconst IconSvg kIconSvgs[] = {\n")
foreach(line IN LISTS ICON_LINES)
  string(REGEX MATCH "^([0-9A-Fa-f]+) +([a-z]+)/([a-z0-9-]+)" _ "${line}")
  set(icon_code ${CMAKE_MATCH_1})
  set(svg_file ${phosphor_SOURCE_DIR}/assets/${CMAKE_MATCH_2}/${CMAKE_MATCH_3}.svg)
  if(NOT EXISTS ${svg_file})
    message(FATAL_ERROR "icon not found: ${CMAKE_MATCH_2}/${CMAKE_MATCH_3}")
  endif()
  file(READ ${svg_file} svg)
  string(REGEX REPLACE "[\r\n]+" " " svg "${svg}")
  string(REPLACE "\"" "\\\"" svg "${svg}")
  string(APPEND ICON_C "  { 0x${icon_code}, \"${svg}\" },\n")
endforeach()
string(APPEND ICON_C "};\nconst int kIconSvgCount = (int)(sizeof kIconSvgs / sizeof kIconSvgs[0]);\n")
file(CONFIGURE OUTPUT ${GEN}/icons_data.c CONTENT "${ICON_C}" @ONLY)
set(INTER_TTF ${inter_SOURCE_DIR}/extras/ttf)
set(VAZIR_TTF ${vazirmatn_SOURCE_DIR}/fonts/ttf)
file(CONFIGURE OUTPUT ${GEN}/assets.rc CONTENT
"201 RCDATA \"${INTER_TTF}/Inter-Regular.ttf\"
202 RCDATA \"${INTER_TTF}/Inter-Medium.ttf\"
203 RCDATA \"${INTER_TTF}/Inter-SemiBold.ttf\"
204 RCDATA \"${VAZIR_TTF}/Vazirmatn-Regular.ttf\"
205 RCDATA \"${VAZIR_TTF}/Vazirmatn-Medium.ttf\"
206 RCDATA \"${VAZIR_TTF}/Vazirmatn-SemiBold.ttf\"
" @ONLY)

# ---------- LiteDock ----------
set(LITEDOCK_SOURCES
  src/app/main.c
  src/core/config.c
  src/core/calendar.c
  src/core/platform.c
  src/render/canvas.c
  src/render/glass.c
  src/render/icon_source.c
  src/shell/apps.c
  src/shell/folders.c
  src/shell/icons.c
  src/dock/dock.c
  src/dock/preview.c
  src/app/edges.c
  src/menubar/menubar.c
  src/menubar/panels.c
  src/launchpad/launchpad.c
  src/settings/settings.c
  src/ui/ui.c
  src/ui/popup.c
  src/ui/notice.c
  src/ui/menu.c
  src/system/audio.c
  src/system/media.c
  src/system/radios.c
  src/system/wifi.c
  src/system/display.c
  src/system/power.c
  src/system/input.c
  src/system/weather.c
  src/system/tray_mirror.c
  src/system/tray_pixels.c
  src/render/font.c
  src/ui/icons.c
  src/system/net.c
  src/system/stats.c
  src/search/index.c
  src/search/spotlight.c
  ${GEN}/icons_data.c
  ${GEN}/assets.rc
  res/dock.rc)

add_executable(dock WIN32 ${LITEDOCK_SOURCES})
target_include_directories(dock PRIVATE src res ${stb_SOURCE_DIR} ${nanosvg_SOURCE_DIR}/src)
target_compile_definitions(dock PRIVATE UNICODE _UNICODE)
target_link_libraries(dock PRIVATE inih cjson fzy winhttp iphlpapi pdh
  user32 gdi32 shell32 ole32 oleaut32 dwmapi version advapi32 comctl32 comdlg32 uxtheme uuid winmm)

if(MSVC)
  target_compile_options(dock PRIVATE /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(inih PRIVATE /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(cjson PRIVATE /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(fzy PRIVATE /D_CRT_SECURE_NO_WARNINGS /W0)
  target_link_options(dock PRIVATE /ENTRY:wWinMainCRTStartup /MANIFEST:NO)
  set_property(TARGET dock inih cjson fzy PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  target_compile_options(fzy PRIVATE -w)
  target_compile_options(dock PRIVATE -Wall -Wextra -municode -ffunction-sections)
  target_link_options(dock PRIVATE -municode -mwindows -Wl,--gc-sections -static-libgcc
                      $<$<CONFIG:Release>:-s>)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(customization-test ci/customization-test.c src/core/config.c src/core/platform.c)
  target_include_directories(customization-test PRIVATE src)
  target_link_libraries(customization-test PRIVATE inih user32 gdi32 shell32 ole32 dwmapi advapi32)
  if(MSVC)
    target_compile_options(customization-test PRIVATE /D_CRT_SECURE_NO_WARNINGS)
    set_property(TARGET customization-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME customization COMMAND customization-test)
  add_executable(calendar-test ci/calendar-test.c src/core/calendar.c)
  target_include_directories(calendar-test PRIVATE src)
  if(MSVC)
    set_property(TARGET calendar-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME calendar COMMAND calendar-test)
  add_executable(tray-render-test ci/tray-render-test.c src/system/tray_pixels.c)
  target_include_directories(tray-render-test PRIVATE src)
  if(MSVC)
    set_property(TARGET tray-render-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME tray-render COMMAND tray-render-test)
  add_executable(icon-alpha-test ci/icon-alpha-test.c)
  target_include_directories(icon-alpha-test PRIVATE src)
  if(MSVC)
    set_property(TARGET icon-alpha-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME icon-alpha COMMAND icon-alpha-test)
  add_executable(notice-model-test ci/notice-model-test.c)
  target_include_directories(notice-model-test PRIVATE src)
  add_test(NAME notice-model COMMAND notice-model-test)
  add_executable(dock-hide-test ci/dock-hide-test.c)
  target_include_directories(dock-hide-test PRIVATE src)
  add_test(NAME dock-hide COMMAND dock-hide-test)
  add_executable(sound-motion-test ci/sound-motion-test.c)
  target_include_directories(sound-motion-test PRIVATE src)
  if(NOT MSVC)
    target_link_libraries(sound-motion-test PRIVATE m)
  endif()
  add_test(NAME sound-motion COMMAND sound-motion-test)
  add_executable(media-model-test ci/media-model-test.c)
  target_include_directories(media-model-test PRIVATE src)
  add_test(NAME media-model COMMAND media-model-test)
  add_executable(settings-model-test ci/settings-model-test.c)
  target_include_directories(settings-model-test PRIVATE src)
  add_test(NAME settings-model COMMAND settings-model-test)
  add_executable(launchpad-queue-test ci/launchpad-queue-test.c)
  target_include_directories(launchpad-queue-test PRIVATE src)
  add_test(NAME launchpad-queue COMMAND launchpad-queue-test)
  add_executable(menu-geometry-test ci/menu-geometry-test.c)
  target_include_directories(menu-geometry-test PRIVATE src)
  add_test(NAME menu-geometry COMMAND menu-geometry-test)
  add_executable(icon-win-test ci/icon-win-test.c src/render/icon_source.c)
  target_include_directories(icon-win-test PRIVATE src)
  target_link_libraries(icon-win-test PRIVATE user32 gdi32)
  if(MSVC)
    set_property(TARGET icon-win-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME icon-win COMMAND icon-win-test)
  add_executable(layered-animation-test ci/layered-animation-test.c src/render/canvas.c src/render/font.c)
  target_include_directories(layered-animation-test PRIVATE src ${stb_SOURCE_DIR})
  target_link_libraries(layered-animation-test PRIVATE user32 gdi32)
  if(MSVC)
    target_compile_options(layered-animation-test PRIVATE /D_CRT_SECURE_NO_WARNINGS)
    set_property(TARGET layered-animation-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME layered-animation COMMAND layered-animation-test)
endif()
