@echo off
setlocal
pushd "%~dp0" || exit /b 2
if /I "%~1"=="--uninstall" goto remove
set "action=--restore-resolution"
goto run
:remove
set "action=--uninstall"
:run
set "file=%TEMP%\VRUpscaleNext-restore-%RANDOM%-%RANDOM%.txt"
start "" /wait "%CD%\vrupscale.exe" %action% --report "%file%"
set "rc=%errorlevel%"
if exist "%file%" type "%file%"
echo.
if "%rc%"=="3" echo Close the VRUpscale Next controller first. It restores resolution on exit.
if "%rc%"=="4" echo Recovery is pending or another change was preserved. See the recovery guide.
if "%rc%"=="5" echo Check the SteamVR location and close SteamVR before removal.
if not "%rc%"=="0" echo Exit code %rc%
popd
if /I not "%~2"=="--quiet" if /I not "%~1"=="--quiet" pause
exit /b %rc%
