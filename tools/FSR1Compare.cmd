@echo off
setlocal
"%~dp0StereoCheck.exe" --compare
set "rc=%errorlevel%"
pause
exit /b %rc%
