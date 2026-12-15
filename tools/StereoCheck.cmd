@echo off
setlocal
pushd "%~dp0" || exit /b 2
"%CD%\StereoCheck.exe"
set "rc=%errorlevel%"
popd
pause
exit /b %rc%
