@echo off
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"
pushd "%ROOT%\resources"
windres lightmonitor.rc -O coff -o "%ROOT%\build\lightmonitor.res"
if errorlevel 1 (popd & exit /b 1)
popd
gcc -O2 -Wall -Wextra -mwindows -o "%ROOT%\build\LightMonitor.exe" "%ROOT%\src\lightmonitor.c" "%ROOT%\build\lightmonitor.res" -lcomctl32 -lgdi32 -luser32 -lshell32 -ladvapi32 -lole32 -luuid
if errorlevel 1 exit /b 1
gcc -O2 -Wall -Wextra -o "%ROOT%\build\LightMonitor-cli.exe" "%ROOT%\src\lightmonitor-cli.c"
if errorlevel 1 exit /b 1
echo BUILD_OK
