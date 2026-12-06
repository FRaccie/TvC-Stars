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
echo   AI-upscales the game videos (640x480 to 1920x1440).
echo   Uses the graphics card; takes 30 to 90 minutes and needs ~25 GB of free space temporarily.
echo.
if not exist "%THP%\0000.thp" ( echo   Install the game with the installer first. & pause & exit /b 1 )
if not exist "%OUT%" mkdir "%OUT%"
for %%F in ("%THP%\*.thp") do (
  if exist "%OUT%\%%~nF.mp4" (
    echo   %%~nF.mp4 already exists, skipped.
  ) else (
    echo   Video %%~nF: extracting...
    if exist "%TMP_V%" rmdir /s /q "%TMP_V%"
    mkdir "%TMP_V%\in" & mkdir "%TMP_V%\up"
    "%FF%" -v error -i "%%F" -fps_mode passthrough "%TMP_V%\in\%%06d.png"
    echo   Video %%~nF: AI upscaling...
    "%UP%" -i "%TMP_V%\in" -o "%TMP_V%\up" -n realesr-animevideov3 -s 3 -f png >nul 2>&1
    echo   Video %%~nF: encoding...
    "%FF%" -v error -y -framerate 30000/1001 -i "%TMP_V%\up\%%06d.png" -c:v libx264 -preset slow -crf 16 -pix_fmt yuv420p -movflags +faststart "%OUT%\%%~nF.mp4"
  )
)
if exist "%TMP_V%" rmdir /s /q "%TMP_V%"
echo.
echo   Done. The enhanced videos are in TvC_Stars\videos (F9 in the game turns them on/off).
pause
