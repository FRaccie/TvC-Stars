@echo off
setlocal EnableExtensions
chcp 65001 >nul
cd /d "%~dp0"
title TvC Stars - Preparar
set "BASE=%~dp0"
set "TC=%BASE%herramientas\toolchain"
set "PATH=%TC%\bin;%SystemRoot%\System32;%SystemRoot%;%SystemRoot%\System32\WindowsPowerShell\v1.0"
set "PY=%TC%\python\python.exe"
set "DT=%BASE%herramientas\dolphin\DolphinTool.exe"
set "WORK=%BASE%trabajo"
set "OUT=%BASE%TvC_Stars"
echo.
echo   TATSUNOKO VS CAPCOM - TvC Stars (port nativo para PC)
echo   =====================================================
echo   Este asistente monta el juego a partir de TU copia original
echo   (Tatsunoko vs. Capcom: Ultimate All-Stars, version europea).
echo   No necesita internet ni instalar nada.
echo.
set "JUEGO=%~1"
if not defined JUEGO set /p "JUEGO=  Arrastra aqui el archivo del juego (ISO, RVZ o WBFS) y pulsa Intro: "
set "JUEGO=%JUEGO:"=%"
if exist "%JUEGO%" goto juego_ok
echo.
echo   No encuentro el archivo: "%JUEGO%"
goto fallo
:juego_ok
echo.
echo [1/4] Extrayendo los archivos del juego...
if exist "%WORK%" rmdir /s /q "%WORK%"
mkdir "%WORK%"
"%DT%" extract -i "%JUEGO%" -o "%WORK%\disco" -q
if errorlevel 1 ( echo   No se pudo leer el archivo del juego. & goto fallo )
set "DATA="
if exist "%WORK%\disco\DATA\sys\main.dol" set "DATA=%WORK%\disco\DATA"
if not defined DATA if exist "%WORK%\disco\sys\main.dol" set "DATA=%WORK%\disco"
if not defined DATA ( echo   El archivo no parece un disco de Wii valido. & goto fallo )
pushd "%BASE%fuente"
"%PY%" tools\checkdol.py "%DATA%\sys\main.dol"
if errorlevel 1 ( popd & echo   Este no es el juego correcto: hace falta la version europea STKP08. & goto fallo )
echo [2/4] Traduciendo el codigo del juego a C...
if exist gen rmdir /s /q gen
"%PY%" tools\emit.py "%DATA%\sys\main.dol" gen >nul
if errorlevel 1 ( popd & goto fallo )
"%PY%" tools\postpatch.py gen
if errorlevel 1 ( popd & goto fallo )
echo [3/4] Compilando (puede tardar 10-20 minutos, es normal)...
cmake -S . -B "%WORK%\build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ >nul
if errorlevel 1 ( popd & goto fallo )
cmake --build "%WORK%\build"
if errorlevel 1 ( popd & goto fallo )
rmdir /s /q gen
popd
echo [4/4] Montando la carpeta del juego...
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\tvc.ini" copy /y "%OUT%\tvc.ini" "%WORK%\tvc.ini.keep" >nul
xcopy /e /i /y /q "%BASE%fuente\dist" "%OUT%" >nul
if exist "%WORK%\tvc.ini.keep" copy /y "%WORK%\tvc.ini.keep" "%OUT%\tvc.ini" >nul
copy /y "%WORK%\build\tvc.exe" "%OUT%\" >nul
if not exist "%OUT%\juego\DATA\sys\main.dol" (
  if not exist "%OUT%\juego" mkdir "%OUT%\juego"
  move "%DATA%" "%OUT%\juego\DATA" >nul
)
rmdir /s /q "%WORK%"
echo.
echo   =====================================================
echo   Listo. Abre la carpeta TvC_Stars y ejecuta Jugar.bat
echo   (o Jugar_online.bat para jugar por internet).
echo   Opcional: Mejorar_videos.bat reescala los videos con IA.
echo   =====================================================
echo.
pause
exit /b 0
:fallo
echo.
echo   No se pudo completar. Si el problema sigue, envia una captura de esta ventana.
pause
exit /b 1
