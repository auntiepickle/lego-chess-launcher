@echo off
set "DO=%~1"
if "%DO%"=="" set "DO=play"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0lib\windows.ps1" -Do "%DO%"
exit /b %ERRORLEVEL%
