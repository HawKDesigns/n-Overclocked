@echo off
rem Builds NPlusLauncher.exe in this folder. Run it once; the launcher does the rest.
rem Needs Visual Studio 2026 (or 2022) with "Desktop development with C++".
setlocal enableextensions

set "ROOT=%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo Visual Studio Installer not found. Install Visual Studio with "Desktop development with C++".
  pause & exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
  echo No Visual Studio with the C++ x64 tools was found.
  pause & exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul || (echo vcvars64.bat failed & pause & exit /b 1)

where cmake >nul 2>nul || (echo CMake not found - it ships with the C++ workload. & pause & exit /b 1)
where ninja >nul 2>nul || (echo Ninja not found - it ships with the C++ workload. & pause & exit /b 1)

rem The launcher itself builds with MSVC; the game build (run from the launcher) uses Clang 20+.
cmake -S "%ROOT%launcher" -B "%ROOT%launcher\build" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl || (pause & exit /b 1)
cmake --build "%ROOT%launcher\build" || (pause & exit /b 1)

echo.
echo Built %ROOT%NPlusLauncher.exe
echo 1. Put the N+ XBLA zip in   %ROOT%game
echo 2. Put the level pack zips in %ROOT%dlc
echo 3. Run NPlusLauncher.exe and press Build.
start "" "%ROOT%NPlusLauncher.exe"
endlocal
