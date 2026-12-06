@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" (
  echo Uso: build.bat "C:\Juegos\TvC\DATA"
  echo   La carpeta DATA es la particion de datos extraida de tu disco ^(PAL STKP08, NTSC-U STKE08 o NTSC-J STKJ08^): debe contener sys\main.dol y files\
  exit /b 1
)
set "DATA=%~f1"
if not exist "%DATA%\sys\main.dol" ( echo No encuentro "%DATA%\sys\main.dol" & exit /b 1 )
python tools\checkdol.py "%DATA%\sys\main.dol" || exit /b 1
echo [1/3] Recompilando main.dol a C...
python tools\emit.py "%DATA%\sys\main.dol" gen >nul || exit /b 1
python tools\postpatch.py gen || exit /b 1
echo [2/3] Compilando...
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ >nul || exit /b 1
cmake --build build || exit /b 1
echo [3/3] Montando build\TvC_Stars ...
xcopy /e /i /y /q dist build\TvC_Stars >nul
copy /y build\tvc.exe build\TvC_Stars\ >nul
rem tvc.exe only runs the disc it was built from: replace a copied DATA folder of the other region (saves in juego\nand are kept)
if exist build\TvC_Stars\juego\DATA\sys\boot.bin python -c "import sys;sys.exit(open(sys.argv[1],'rb').read(6)!=open(sys.argv[2],'rb').read(6))" "%DATA%\sys\boot.bin" build\TvC_Stars\juego\DATA\sys\boot.bin || ( echo Los datos copiados son de otra region: se sustituyen... & rmdir /s /q build\TvC_Stars\juego\DATA )
if not exist build\TvC_Stars\juego\DATA ( echo Copiando datos del juego... & xcopy /e /i /y /q "%DATA%" build\TvC_Stars\juego\DATA >nul )
echo.
echo Listo. Ejecuta build\TvC_Stars\Jugar.bat
