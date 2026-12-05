@echo off
cd /d "%~dp0"
set TVC_PROF=1
set TVC_FPS=1
tvc.exe "juego\DATA\sys" 2> diag.txt
