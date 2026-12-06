@echo off
cd /d "%~dp0"
set "GD=game"
if not exist "game\DATA\sys\main.dol" if exist "juego\DATA\sys\main.dol" set "GD=juego"
start "" tvc.exe "%GD%\DATA\sys"
