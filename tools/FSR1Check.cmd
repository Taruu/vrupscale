@echo off
setlocal
"%~dp0StereoCheck.exe" --fsr
set "rc=%errorlevel%"
pause
exit /b %rc%
