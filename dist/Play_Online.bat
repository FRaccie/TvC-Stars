@echo off
cd /d "%~dp0"
title TvC - Online
set "GD=game"
if not exist "game\DATA\sys\main.dol" if exist "juego\DATA\sys\main.dol" set "GD=juego"
netsh advfirewall firewall show rule name="TvC Stars online" >nul 2>&1
if not errorlevel 1 goto menu
echo.
echo   Primera vez: Windows pedira permiso para que el juego pueda conectarse
echo   por internet (regla del cortafuegos). Acepta la ventana que aparecera.
powershell -NoProfile -Command "Start-Process netsh -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList ('advfirewall firewall add rule name=\"TvC Stars online\" dir=in action=allow protocol=UDP enable=yes profile=any program=\"' + (Resolve-Path 'tvc.exe').Path + '\"')"
:menu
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
tvc.exe "%GD%\DATA\sys" --host 2>online_log.txt
goto fin
:join
echo.
set /p code="  Escribe el codigo de sala: "
tvc.exe "%GD%\DATA\sys" --join %code% 2>online_log.txt
:fin
pause
