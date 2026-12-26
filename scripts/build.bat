@echo off
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"
pushd "%ROOT%\resources"
windres lightmonitor.rc -O coff -o "%ROOT%\build\lightmonitor.res"
if errorlevel 1 (popd & exit /b 1)
popd
gcc -O2 -Wall -Wextra -mwindows -o "%ROOT%\build\LightMonitor.exe" "%ROOT%\src\lightmonitor.c" "%ROOT%\src\lightlink.c" "%ROOT%\build\lightmonitor.res" -lcomctl32 -lgdi32 -luser32 -lshell32 -ladvapi32 -lole32 -luuid
if errorlevel 1 exit /b 1
gcc -O2 -Wall -Wextra -o "%ROOT%\build\LightMonitor-cli.exe" "%ROOT%\src\lightmonitor-cli.c"
if errorlevel 1 exit /b 1
if "%~1"=="app-only" goto :done

windres -I "%ROOT%\src" -I "%ROOT%\resources" "%ROOT%\resources\LightMonitorSetup.rc" -O coff -o "%ROOT%\build\lightmonitorsetup.res"
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -I"%ROOT%\src" -I"%ROOT%\src\setup\ui" -municode -mwindows -specs="%ROOT%\scripts\no-default-manifest.specs" -static-libgcc -static-libstdc++ -o "%ROOT%\build\LightMonitorSetup.exe" "%ROOT%\src\setup\setup.cpp" "%ROOT%\src\setup\ui\theme.cpp" "%ROOT%\src\setup\ui\text.cpp" "%ROOT%\src\setup\ui\gfx.cpp" "%ROOT%\src\setup\ui\widgets.cpp" "%ROOT%\build\lightmonitorsetup.res" -lgdiplus -ldwrite -lgdi32 -luser32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -ladvapi32 -ldwmapi -lcomctl32
if errorlevel 1 exit /b 1
:done
echo BUILD_OK
