@echo off
set "APP_DIR=%~dp0"
set "CONF_DIR=%APPDATA%\isalab"
set "CONF_FILE=%CONF_DIR%\isalab.conf"
if not exist "%CONF_FILE%" (
    if not exist "%CONF_DIR%" mkdir "%CONF_DIR%"
    copy /Y "%APP_DIR%dosbox-isa-lab.conf" "%CONF_FILE%" >nul
)
start "" notepad.exe "%CONF_FILE%"
