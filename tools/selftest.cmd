@echo off
setlocal
pushd "%~dp0" || exit /b 2
set "VRUPSCALE_FORCE=1"
set "VRUPSCALE_TEST_SCENE="
set "VRUPSCALE_TEST_ONLY="
set "VRUPSCALE_TEST_SERVE="
set "VRUPSCALE_BENCH_SECONDS="
set "VRUPSCALE_TEST_QUALITY_ONLY="
set "VRUPSCALE_TEST_PERF_ONLY="
set "VRUPSCALE_INI="
set "VRUPSCALE_CONTROL="
set "VRUPSCALE_LOG=%CD%\test.log"
set "VRUPSCALE_TEST_DEFERRED=0"
echo Running the immediate D3D11 suite. Results are saved next to this file.
selftest.exe >immediate.txt 2>&1
set "rc=%errorlevel%"
findstr /c:"RESULT:" /c:"  FAIL " immediate.txt
set "VRUPSCALE_TEST_DEFERRED=1"
echo Running the deferred D3D11 suite.
selftest.exe >deferred.txt 2>&1
if errorlevel 1 set "rc=1"
findstr /c:"RESULT:" /c:"  FAIL " deferred.txt
echo Finished with exit code %rc%.
popd
if /I not "%~1"=="--quiet" pause
exit /b %rc%
