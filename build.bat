@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" (
  echo Usage: build.bat "C:\Games\TvC\DATA"
  echo   The DATA folder is the data partition extracted from your disc: it must contain sys\main.dol and files  exit /b 1
)
set "DATA=%~f1"
if not exist "%DATA%\sys\main.dol" ( echo Cannot find "%DATA%\sys\main.dol" & exit /b 1 )
python tools\checkdol.py "%DATA%\sys\main.dol" || exit /b 1
echo [1/3] Recompiling main.dol to C...
python tools\emit.py "%DATA%\sys\main.dol" gen >nul || exit /b 1
python tools\postpatch.py gen || exit /b 1
echo [2/3] Compiling...
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ >nul || exit /b 1
cmake --build build || exit /b 1
echo [3/3] Assembling build\TvC_Stars ...
xcopy /e /i /y /q dist build\TvC_Stars >nul
copy /y build\tvc.exe build\TvC_Stars\ >nul
if not exist build\TvC_Stars\game\DATA if not exist build\TvC_Stars\juego\DATA ( echo Copying the game data... & xcopy /e /i /y /q "%DATA%" build\TvC_Stars\game\DATA >nul )
echo.
echo Done. Run build\TvC_Stars\Play.bat
