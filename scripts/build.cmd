@echo off
rem Build helper: sets up the VS 2022 x64 environment and runs CMake/Ninja.
rem Usage: scripts\build.cmd [target]   (default target: all)
setlocal
set ROOT=%~dp0..
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set PATH=%ROOT%\.venv\Scripts;C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64;%PATH%
cmake -S "%ROOT%" -B "%ROOT%\build\release" -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
if "%~1"=="" (cmake --build "%ROOT%\build\release") else (cmake --build "%ROOT%\build\release" --target %1)
