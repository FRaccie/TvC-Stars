@echo off
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"
title TvC Stars - Enhance videos
set "BASE=%~dp0"
set "TOOLS=%BASE%tools"
if not exist "%TOOLS%\ffmpeg\ffmpeg.exe" if exist "%BASE%herramientas\ffmpeg\ffmpeg.exe" set "TOOLS=%BASE%herramientas"
set "FF=%TOOLS%\ffmpeg\ffmpeg.exe"
set "UP=%TOOLS%\realesrgan\realesrgan-ncnn-vulkan.exe"
set "THP=%BASE%TvC_Stars\game\DATA\files\thp\us"
if not exist "%THP%\0000.thp" if exist "%BASE%TvC_Stars\juego\DATA\files\thp\us\0000.thp" set "THP=%BASE%TvC_Stars\juego\DATA\files\thp\us"
set "OUT=%BASE%TvC_Stars\videos"
set "TMP_V=%BASE%work_videos"
echo.
echo   Reescala con IA los videos del juego (640x480 a 1920x1440).
echo   Usa la tarjeta grafica; tarda entre 30 y 90 minutos y necesita ~25 GB libres temporalmente.
echo.
if not exist "%THP%\0000.thp" ( echo   Primero instala el juego con el instalador. & pause & exit /b 1 )
if not exist "%OUT%" mkdir "%OUT%"
for %%F in ("%THP%\*.thp") do (
  if exist "%OUT%\%%~nF.mp4" (
    echo   %%~nF.mp4 ya existe, se omite.
  ) else (
    echo   Video %%~nF: extrayendo...
    if exist "%TMP_V%" rmdir /s /q "%TMP_V%"
    mkdir "%TMP_V%\in" & mkdir "%TMP_V%\up"
    "%FF%" -v error -i "%%F" -fps_mode passthrough "%TMP_V%\in\%%06d.png"
    echo   Video %%~nF: reescalando con IA...
    "%UP%" -i "%TMP_V%\in" -o "%TMP_V%\up" -n realesr-animevideov3 -s 3 -f png >nul 2>&1
    echo   Video %%~nF: codificando...
    "%FF%" -v error -y -framerate 30000/1001 -i "%TMP_V%\up\%%06d.png" -c:v libx264 -preset slow -crf 16 -pix_fmt yuv420p -movflags +faststart "%OUT%\%%~nF.mp4"
  )
)
if exist "%TMP_V%" rmdir /s /q "%TMP_V%"
echo.
echo   Listo. Los videos mejorados estan en TvC_Stars\videos (F9 en el juego los activa/desactiva).
pause
