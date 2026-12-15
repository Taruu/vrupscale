@echo off
setlocal
pushd "%~dp0" || exit /b 2
set "report=%TEMP%\VRUpscaleNext-check-%RANDOM%-%RANDOM%.txt"
start "" /wait "%CD%\vrupscale.exe" --preflight --report "%report%"
set "rc=%errorlevel%"
if "%rc%"=="0" type "%report%"
if "%rc%"=="8" type "%report%"
if not "%rc%"=="0" if not "%rc%"=="8" echo Could not finish the check. Exit code %rc%
popd
if /I not "%~1"=="--quiet" pause
exit /b %rc%
