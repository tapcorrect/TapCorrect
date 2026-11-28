@echo off
rem Double-click: build, unit tests and every typing suite in Windows Sandbox,
rem with a short summary (scripts\check.ps1). Keyboard and mouse stay yours.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\check.ps1" %*
echo.
pause
