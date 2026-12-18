@echo off
rem LiteDock - build on Windows with CMake (Visual Studio, or MinGW gcc + Ninja)
rem   build.bat          -> build\dock.exe   (needs CMake 3.20+ on PATH)
setlocal
where ninja >nul 2>nul && where gcc >nul 2>nul && (
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
  cmake --build build || exit /b 1
  goto done
)
cmake -S . -B build -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1
copy /y build\Release\dock.exe build\dock.exe >nul
:done
echo Built build\dock.exe
