@echo off
setlocal
"%~dp0StereoCheck.exe" --proxy-fsr
set "rc=%errorlevel%"
pause
exit /b %rc%
