@echo off
cd /d "%~dp0"
start "" "%~dp0dosbox.exe" -conf "%~dp0dosbox-isa-lab.conf"
