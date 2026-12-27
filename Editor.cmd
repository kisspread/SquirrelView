@echo off
setlocal
pushd "%~dp0" || exit /b 1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "Scripts\Start.ps1" Editor %*
set "status=%errorlevel%"
popd
if not "%status%"=="0" echo SquirrelView failed. See the output above or Saved\Logs.
exit /b %status%
