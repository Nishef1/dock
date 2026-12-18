@echo off
rem LiteDock - build with Visual Studio (run from a "x64 Native Tools Command Prompt")
setlocal
if not exist build mkdir build
rc /nologo /i res /fo build\dock.res res\dock.rc || exit /b 1
cl /nologo /O2 /std:c11 /W3 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS ^
   /Fobuild\ /Febuild\dock.exe src\*.c build\dock.res ^
   /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup /MANIFEST:NO ^
   user32.lib gdi32.lib shell32.lib ole32.lib dwmapi.lib version.lib advapi32.lib uuid.lib || exit /b 1
echo Built build\dock.exe
