@echo off
rem LiteDock - build with MinGW-w64 gcc on Windows (MSYS2, w64devkit, WinLibs...)
setlocal
if not exist build mkdir build
windres -I res res\dock.rc -O coff -o build\dock.res.o || exit /b 1
gcc -O2 -std=c11 -Wall -Wextra -municode -DUNICODE -D_UNICODE -ffunction-sections -fno-ident ^
    src\main.c src\render.c src\icons.c src\apps.c src\config.c build\dock.res.o ^
    -municode -mwindows -s -Wl,--gc-sections -static-libgcc -o build\dock.exe ^
    -luser32 -lgdi32 -lshell32 -lole32 -ldwmapi -lversion -ladvapi32 || exit /b 1
echo Built build\dock.exe
