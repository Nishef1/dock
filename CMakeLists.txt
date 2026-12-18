cmake_minimum_required(VERSION 3.20)
project(LiteDock VERSION 3.0.0 LANGUAGES C RC)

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

# ---------- LiteDock ----------
set(LITEDOCK_SOURCES
  src/app/main.c
  src/core/config.c
  src/core/platform.c
  src/render/canvas.c
  src/render/glass.c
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
  src/ui/menu.c
  src/system/audio.c
  src/system/radios.c
  src/system/wifi.c
  src/system/display.c
  src/system/power.c
  src/system/input.c
  src/system/weather.c
  res/dock.rc)

add_executable(dock WIN32 ${LITEDOCK_SOURCES})
target_include_directories(dock PRIVATE src res)
target_compile_definitions(dock PRIVATE UNICODE _UNICODE)
target_link_libraries(dock PRIVATE inih cjson winhttp
  user32 gdi32 shell32 ole32 dwmapi version advapi32 comctl32 comdlg32 uxtheme uuid)

if(MSVC)
  target_compile_options(dock PRIVATE /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(inih PRIVATE /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(cjson PRIVATE /D_CRT_SECURE_NO_WARNINGS)
  target_link_options(dock PRIVATE /ENTRY:wWinMainCRTStartup /MANIFEST:NO)
  set_property(TARGET dock inih cjson PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  target_compile_options(dock PRIVATE -Wall -Wextra -municode -ffunction-sections)
  target_link_options(dock PRIVATE -municode -mwindows -Wl,--gc-sections -static-libgcc
                      $<$<CONFIG:Release>:-s>)
endif()
