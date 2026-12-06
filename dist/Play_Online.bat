@echo off
cd /d "%~dp0"
title TvC - Online
set "GD=game"
if not exist "game\DATA\sys\main.dol" if exist "juego\DATA\sys\main.dol" set "GD=juego"
netsh advfirewall firewall show rule name="TvC Stars online" >nul 2>&1
if not errorlevel 1 goto menu
echo.
echo   First time: Windows will ask for permission so the game can connect
echo   over the internet (firewall rule). Accept the window that appears.
powershell -NoProfile -Command "Start-Process netsh -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList ('advfirewall firewall add rule name=\"TvC Stars online\" dir=in action=allow protocol=UDP enable=yes profile=any program=\"' + (Resolve-Path 'tvc.exe').Path + '\"')"
:menu
echo.
echo   TATSUNOKO VS CAPCOM - ONLINE
echo   ============================
echo   1. Host a match (you will be player 1)
echo   2. Join a match (you will be player 2)
echo.
set /p op="  Choose 1 or 2: "
if "%op%"=="1" goto host
if "%op%"=="2" goto join
echo   Invalid option.
pause
goto :eof
:host
echo.
echo   Give your opponent the room code shown below.
tvc.exe "%GD%\DATA\sys" --host 2>online_log.txt
goto fin
:join
echo.
set /p code="  Type the room code: "
tvc.exe "%GD%\DATA\sys" --join %code% 2>online_log.txt
:fin
pause
