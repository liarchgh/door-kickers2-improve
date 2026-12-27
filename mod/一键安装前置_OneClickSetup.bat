@echo off
chcp 65001 >nul
setlocal
set "SCRIPT=%~dp0setup\one_click_setup.ps1"
if not exist "%SCRIPT%" (
    echo [Error] Setup script not found: %SCRIPT%
    pause
    exit /b 1
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%SCRIPT%"
exit /b %errorlevel%
