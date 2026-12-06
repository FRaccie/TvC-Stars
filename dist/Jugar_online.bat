@echo off
cd /d "%~dp0"
title TvC - Online
echo.
echo   TATSUNOKO VS CAPCOM - ONLINE
echo   ============================
echo   1. Crear partida (seras el jugador 1)
echo   2. Unirse a una partida (seras el jugador 2)
echo.
set /p op="  Elige 1 o 2: "
if "%op%"=="1" goto host
if "%op%"=="2" goto join
echo   Opcion no valida.
pause
goto :eof
:host
echo.
echo   Pasale a tu rival el codigo de sala que aparecera abajo.
tvc.exe "juego\DATA\sys" --host 2>online_log.txt
goto :eof
:join
echo.
set /p code="  Escribe el codigo de sala: "
tvc.exe "juego\DATA\sys" --join %code% 2>online_log.txt
pause
