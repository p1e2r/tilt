@echo off
rem Builds Tilt on Windows. Needs CMake 3.20+ and Visual Studio 2022 (Desktop C++ workload).
cd /d "%~dp0"
cmake -S . -B build
if errorlevel 1 exit /b 1
cmake --build build --config Release
if errorlevel 1 exit /b 1
build\Release\tilt_solve.exe
echo.
echo Built: build\Release\Tilt.exe
