@echo off
cd /d "%~dp0"
set TVC_PROF=1
set TVC_FPS=1
set "GD=game"
if not exist "game\DATA\sys\main.dol" if exist "juego\DATA\sys\main.dol" set "GD=juego"
tvc.exe "%GD%\DATA\sys" 2> diag.txt
