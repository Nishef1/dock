cmake_minimum_required(VERSION 3.20)
project(Dock VERSION 3.1.0 LANGUAGES C RC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
FetchContent_Declare(inih
  GIT_REPOSITORY https://github.com/benhoyt/inih.git
  GIT_TAG        523093ea012a3591550a676f9d811557a1243ee0
  GIT_SHALLOW    FALSE)
FetchContent_MakeAvailable(inih)

add_library(inih STATIC ${inih_SOURCE_DIR}/ini.c)
target_include_directories(inih PUBLIC ${inih_SOURCE_DIR})
target_compile_definitions(inih PUBLIC INI_MAX_LINE=2048 INI_ALLOW_NO_VALUE=1 INI_STOP_ON_FIRST_ERROR=0)

FetchContent_Declare(cjson
  GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
  GIT_TAG        v1.7.18
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(cjson)

add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

FetchContent_Declare(nanosvg
  GIT_REPOSITORY https://github.com/memononen/nanosvg.git
  GIT_TAG        239e102ec2c691f2902e20ace2ed36ee4a35cfe6
  GIT_SHALLOW    FALSE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(nanosvg)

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

FetchContent_Declare(phosphor
  URL      https://registry.npmjs.org/@phosphor-icons/core/-/core-2.1.1.tgz
  URL_HASH SHA256=313332be6190b724da24107addd781799b48bf76b13963f24501112ffe1baadd
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(phosphor)

FetchContent_Declare(vazirmatn
  URL      https://github.com/rastikerdar/vazirmatn/releases/download/v33.003/vazirmatn-v33.003.zip
  URL_HASH SHA256=0a9afd41967e6f57096a56a181a23f81a2b999b62f1f2a4e4b26736580854fdb
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(vazirmatn)

FetchContent_Declare(inter
  URL      https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
  URL_HASH SHA256=9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR  do-not-build)
FetchContent_MakeAvailable(inter)


set(GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${GEN})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/res/icons.list)
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/res/icons.list ICON_LINES REGEX "^[0-9A-Fa-f]+ +[a-z]")
set(ICON_C "/* generated from res/icons.list - do not edit */\n#include \"ui/icons_data.h\"\nconst IconSvg kIconSvgs[] = {\n")
set(DOCK_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/res/icons" CACHE PATH "SVG family to embed in dock.exe")
if(DOCK_ICON_DIR)
  file(GLOB family_files CONFIGURE_DEPENDS "${DOCK_ICON_DIR}/*.svg")
endif()
set(family_count 0)
foreach(line IN LISTS ICON_LINES)
  string(REGEX MATCH "^([0-9A-Fa-f]+) +([a-z]+)/([A-Za-z0-9-]+)( +([A-Za-z0-9_-]+))?$" _ "${line}")
  set(icon_code ${CMAKE_MATCH_1})
  set(icon_alias "${CMAKE_MATCH_5}")
  set(svg_file ${phosphor_SOURCE_DIR}/assets/${CMAKE_MATCH_2}/${CMAKE_MATCH_3}.svg)
  if(icon_alias AND DOCK_ICON_DIR AND EXISTS "${DOCK_ICON_DIR}/${icon_alias}.svg")
    set(svg_file "${DOCK_ICON_DIR}/${icon_alias}.svg")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${svg_file}")
    math(EXPR family_count "${family_count}+1")
  endif()
  if(NOT EXISTS "${svg_file}")
    message(FATAL_ERROR "icon not found: ${CMAKE_MATCH_2}/${CMAKE_MATCH_3}")
  endif()
  file(READ "${svg_file}" svg)
  string(REPLACE "\\" "\\\\" svg "${svg}")
  string(REGEX REPLACE "[\r\n]+" " " svg "${svg}")
  string(REPLACE "\"" "\\\"" svg "${svg}")
  string(APPEND ICON_C "  { 0x${icon_code}, \"${svg}\", L\"${icon_alias}\" },\n")
endforeach()
string(APPEND ICON_C "};\nconst int kIconSvgCount = (int)(sizeof kIconSvgs / sizeof kIconSvgs[0]);\n")
message(STATUS "Embedded ${family_count} icon entries from ${DOCK_ICON_DIR}")
file(CONFIGURE OUTPUT ${GEN}/icons_data.c CONTENT "${ICON_C}" @ONLY)
set(VAZIR_TTF ${vazirmatn_SOURCE_DIR}/fonts/ttf)
set(INTER_TTF ${inter_SOURCE_DIR}/extras/ttf)
file(CONFIGURE OUTPUT ${GEN}/assets.rc CONTENT
"204 RCDATA \"${VAZIR_TTF}/Vazirmatn-Regular.ttf\"
205 RCDATA \"${VAZIR_TTF}/Vazirmatn-Medium.ttf\"
206 RCDATA \"${VAZIR_TTF}/Vazirmatn-SemiBold.ttf\"
207 RCDATA \"${CMAKE_CURRENT_SOURCE_DIR}/res/notice.wav\"
208 RCDATA \"${INTER_TTF}/Inter-Regular.ttf\"
209 RCDATA \"${INTER_TTF}/Inter-Medium.ttf\"
210 RCDATA \"${INTER_TTF}/Inter-SemiBold.ttf\"
211 RCDATA \"${CMAKE_CURRENT_SOURCE_DIR}/res/flag-ir.png\"
" @ONLY)
set_source_files_properties(${GEN}/assets.rc PROPERTIES OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/res/notice.wav;${CMAKE_CURRENT_SOURCE_DIR}/res/flag-ir.png")

set(DOCK_SOURCES
  src/app/main.c
  src/core/config.c
  src/core/calendar.c
  src/core/calendar_events.c
  src/core/platform.c
  src/render/canvas.c
  src/render/glass.c
  src/render/icon_source.c
  src/render/genie.c
  src/render/thumbnail.c
  src/shell/apps.c
  src/shell/app_task.c
  src/shell/folders.c
  src/shell/icons.c
  src/shell/icon_store.c
  src/shell/icon_worker.c
  src/dock/dock.c
  src/dock/preview.c
  src/dock/drop_target.c
  src/app/edges.c
  src/app/keys.c
  src/menubar/app_menus.c
  src/menubar/layouts.c
  src/menubar/menubar.c
  src/menubar/panels.c
  src/launchpad/launchpad.c
  src/settings/settings.c
  src/ui/ui.c
  src/ui/popup.c
  src/ui/notice.c
  src/ui/menu.c
  src/ui/volume_hud.c
  src/ui/switcher.c
  src/ui/shelf.c
  src/ui/clipboard_hist.c
  src/ui/tools.c
  src/ui/timer_panel.c
  src/ui/disk_usage.c
  src/ui/flags.c
  src/system/audio.c
  src/system/media.c
  src/system/notice_history.c
  src/system/ai_usage.c
  src/system/radios.c
  src/system/wifi.c
  src/system/display.c
  src/system/power.c
  src/system/input.c
  src/system/weather.c
  src/system/tray_mirror.c
  src/system/tray_host.c
  src/system/tray_artwork.c
  src/system/tray_pixels.c
  src/render/font.c
  src/ui/icons.c
  src/system/net.c
  src/system/stats.c
  src/system/storage.c
  src/search/index.c
  src/search/spotlight.c
  src/search/quicklook.c
  ${GEN}/icons_data.c
  ${GEN}/assets.rc
  res/dock.rc)

add_executable(dock WIN32 ${DOCK_SOURCES})
target_include_directories(dock PRIVATE src res ${nanosvg_SOURCE_DIR}/src)
target_compile_definitions(dock PRIVATE UNICODE _UNICODE)
target_link_libraries(dock PRIVATE inih cjson fzy winhttp iphlpapi ws2_32 pdh
  user32 gdi32 shell32 ole32 oleaut32 dwmapi version advapi32 comctl32 comdlg32 uxtheme uuid winmm shlwapi windowscodecs setupapi cfgmgr32)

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
  add_executable(customization-test ci/customization-test.c src/core/config.c src/core/platform.c src/shell/folders.c)
  target_include_directories(customization-test PRIVATE src)
  target_link_libraries(customization-test PRIVATE inih cjson user32 gdi32 shell32 ole32 dwmapi advapi32 shlwapi uuid)
  if(MSVC)
    target_compile_options(customization-test PRIVATE /D_CRT_SECURE_NO_WARNINGS)
    set_property(TARGET customization-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME customization COMMAND customization-test)
  add_executable(calendar-test ci/calendar-test.c src/core/calendar.c src/core/calendar_events.c)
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
  add_executable(ai-usage-test ci/ai-usage-test.c)
  target_include_directories(ai-usage-test PRIVATE src)
  add_test(NAME ai-usage COMMAND ai-usage-test)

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
  add_executable(switcher-test ci/switcher-test.c)
  target_include_directories(switcher-test PRIVATE src)
  add_test(NAME switcher COMMAND switcher-test)
  add_executable(window-layout-test ci/window-layout-test.c)
  target_include_directories(window-layout-test PRIVATE src)
  add_test(NAME window-layout COMMAND window-layout-test)
  add_executable(calculator-test ci/calculator-test.c)
  target_include_directories(calculator-test PRIVATE src)
  add_test(NAME calculator COMMAND calculator-test)
  add_executable(edges-test ci/edges-test.c)
  target_include_directories(edges-test PRIVATE src)
  target_link_libraries(edges-test PRIVATE user32)
  add_test(NAME edges COMMAND edges-test)
  add_executable(quicklook-test ci/quicklook-test.c)
  target_include_directories(quicklook-test PRIVATE src)
  add_test(NAME quicklook COMMAND quicklook-test)
  add_executable(search-match-test ci/search-match-test.c)
  target_include_directories(search-match-test PRIVATE src)
  add_test(NAME search-match COMMAND search-match-test)
  add_executable(media-model-test ci/media-model-test.c)
  target_include_directories(media-model-test PRIVATE src)
  add_test(NAME media-model COMMAND media-model-test)
  add_executable(settings-model-test ci/settings-model-test.c)
  target_include_directories(settings-model-test PRIVATE src)
  add_test(NAME settings-model COMMAND settings-model-test)
  add_executable(launchpad-queue-test ci/launchpad-queue-test.c)
  target_include_directories(launchpad-queue-test PRIVATE src)
  add_test(NAME launchpad-queue COMMAND launchpad-queue-test)
  add_executable(app-task-test ci/app-task-test.c src/shell/app_task.c)
  target_include_directories(app-task-test PRIVATE src)
  target_link_libraries(app-task-test PRIVATE user32 advapi32)
  add_test(NAME app-task COMMAND app-task-test)
  add_executable(frame-probe-test ci/frame-probe-test.c)
  target_include_directories(frame-probe-test PRIVATE src)
  add_test(NAME frame-probe COMMAND frame-probe-test)
  add_executable(menu-geometry-test ci/menu-geometry-test.c)
  target_include_directories(menu-geometry-test PRIVATE src)
  add_test(NAME menu-geometry COMMAND menu-geometry-test)
  add_executable(icon-win-test ci/icon-win-test.c src/render/icon_source.c src/render/font.c src/ui/icons.c ${GEN}/icons_data.c)
  target_include_directories(icon-win-test PRIVATE src ${nanosvg_SOURCE_DIR}/src)
  target_link_libraries(icon-win-test PRIVATE user32 gdi32)
  if(MSVC)
    set_property(TARGET icon-win-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME icon-win COMMAND icon-win-test)
  add_test(NAME icon-embedded COMMAND icon-win-test --embedded)
  add_executable(layered-animation-test ci/layered-animation-test.c src/render/canvas.c src/render/font.c ${GEN}/assets.rc)
  target_include_directories(layered-animation-test PRIVATE src)
  target_link_libraries(layered-animation-test PRIVATE user32 gdi32)
  if(MSVC)
    target_compile_options(layered-animation-test PRIVATE /D_CRT_SECURE_NO_WARNINGS)
    set_property(TARGET layered-animation-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME layered-animation COMMAND layered-animation-test)
endif()
