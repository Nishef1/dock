cmake_minimum_required(VERSION 3.20)
project(LiteDock VERSION 2.0.0 LANGUAGES C RC)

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
  src/menubar/menubar.c
  src/settings/settings.c
  res/dock.rc)

add_executable(dock WIN32 ${LITEDOCK_SOURCES})
target_include_directories(dock PRIVATE src res)
target_compile_definitions(dock PRIVATE UNICODE _UNICODE)
target_link_libraries(dock PRIVATE inih
  user32 gdi32 shell32 ole32 dwmapi version advapi32 comctl32 uxtheme uuid)

if(MSVC)
  target_compile_options(dock PRIVATE /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
  target_compile_options(inih PRIVATE /D_CRT_SECURE_NO_WARNINGS)
  target_link_options(dock PRIVATE /ENTRY:wWinMainCRTStartup /MANIFEST:NO)
  set_property(TARGET dock inih PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  target_compile_options(dock PRIVATE -Wall -Wextra -municode -ffunction-sections)
  target_link_options(dock PRIVATE -municode -mwindows -Wl,--gc-sections -static-libgcc
                      $<$<CONFIG:Release>:-s>)
endif()
