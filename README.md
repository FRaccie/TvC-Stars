# TvC Stars

**English** | [Español](#español)

> **Fork (FRaccie/TvC-Stars):** folder, script and UI names are in English (`game`, `Play.bat`, ...).
> See [docs/FORK.md](docs/FORK.md). Upstream: [kensaiken/TvC-Stars](https://github.com/kensaiken/TvC-Stars).

Native PC (Windows) port of **Tatsunoko vs. Capcom: Ultimate All-Stars** (Wii) through static recompilation.
The game's PowerPC code is translated to C and compiled into a Windows `.exe` that runs natively, with its own
runtime (Vulkan / DirectX 11 / OpenGL graphics, audio, controllers, saves). It is not an emulator.

> **This repository contains no game files.** You need your own copy of the disc
> (PAL `STKP08`, NTSC-U `STKE08` or Japanese NTSC-J `STKJ08` version). The game code is generated on your PC from your disc at build time.

## Features

- Stable 60 fps and smooth pacing (on 144/165 Hz displays it switches to 120 Hz while you play).
- Three renderers: **Vulkan** (default), **DirectX 11** and **OpenGL**, selectable in the F1 menu.
- Configurable internal resolution (up to 4x or more), MSAA antialiasing, anisotropic filtering.
- Sharpen filter (CAS) or CRT filter; adjustable character outline.
- 16:9 widescreen or 4:3.
- Intro and gallery videos with audio and bicubic scaling.
- Native controllers: **Xbox (XInput), DualSense/DualShock 4 and Switch Pro**, without DS4Windows or Steam.
- Menu icons follow the connected controller (PlayStation, Xbox or Switch).
- Default layout: □ light, △ medium, ○ heavy, ✕ partner.
- Keyboard for two players, buttons remappable in `tvc.ini`.
- In-game options menu (**F1**), screenshots (**F12**, `screenshots` folder).
- Dolphin-format HD texture packs (`textures` folder) and texture dumping.
- Normal save data (`game\nand` folder; older installs keep using `juego\nand`).
- Low CPU use: the game thread sleeps when it has no work.

## Requirements

- 64-bit Windows 10/11 and a GPU with Vulkan 1.3, DirectX 11 or OpenGL 4.3.
- Your Tatsunoko vs. Capcom: Ultimate All-Stars **PAL (STKP08)**, **NTSC-U (STKE08)** or **Japanese (STKJ08)** disc dumped to ISO/WBFS/RVZ.
- With the installer nothing else is needed. To build by hand:
  - [Python 3](https://www.python.org/)
  - [CMake](https://cmake.org/) 3.20+ and [Ninja](https://ninja-build.org/)
  - [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (clang for Windows, `ucrt-x86_64` build), on the `PATH`

## Installation (recommended)

Download `TvC_Stars_Installer_<version>.exe` from the fork's [Releases](https://github.com/FRaccie/TvC-Stars/releases),
open it, choose your copy of the game (ISO, RVZ or WBFS) and the folder, and press **INSTALL**. It carries everything it
needs (compiler, Python, DolphinTool): it extracts the disc, translates the code and compiles on your PC (10-25 minutes).
It creates shortcuts, and the same installer can **update** (downloads the latest fork release) or **uninstall**.

## Building by hand

1. **Extract the disc's data partition.** In Dolphin: right-click the game → *Properties* →
   *Filesystem* → right-click the data partition → *Extract Entire Partition*.
   You should end up with a folder (for example `C:\Games\TvC\DATA`) with `sys\main.dol` and `files\` inside.
   `wit extract` works too.
2. **Build:**
   ```
   build.bat "C:\Games\TvC\DATA"
   ```
   The script checks that `main.dol` is a supported version (PAL, NTSC-U or Japanese, detected automatically), generates the game's C code (`gen\`),
   compiles `tvc.exe` and assembles the ready-to-play folder in `build\TvC_Stars` (it also copies the game data).
3. **Play:** `build\TvC_Stars\Play.bat`. You can move that folder anywhere.

The Vulkan and DirectX 11 renderers need these dependencies in `third_party/` (without them it builds with OpenGL only):
```
git clone --depth 1 https://github.com/KhronosGroup/Vulkan-Headers third_party/Vulkan-Headers
git clone --depth 1 https://github.com/KhronosGroup/glslang third_party/glslang
git clone --depth 1 https://github.com/KhronosGroup/SPIRV-Cross third_party/SPIRV-Cross
```
The installer is built with `tools/pack_installer.sh <tools folder> <output.exe>` (stub: `tools/installer.cpp`).

## Regions

| | PAL `STKP08` | NTSC-U `STKE08` | Japan `STKJ08` |
|---|---|---|---|
| Save data | `game\nand\title\00010000\53544b50` | `game\nand\title\00010000\53544b45` | `game\nand\title\00010000\53544b4a` |
| Virtual console | PAL (60 Hz) | NTSC (60 Hz) | NTSC (60 Hz), Japanese console |

- The installer and `build.bat` accept all three versions; the region is detected automatically.
- `tvc.exe` only runs the disc it was built from. To switch regions, reinstall or run `build.bat` again with the copy of the other region:
  `game\DATA` (or `juego\DATA` in older installs) is replaced and the saves of each region are kept separately.
- For online play both players need the same region (checked when connecting).
- The `language` option is meant for the PAL version (five languages); with NTSC-U the game uses the languages on its disc.
- The Japanese version only uses the Japanese data on its disc (Japanese text): `language` does not apply and the virtual console is set to Japanese.
- Online with rollback: on the Japanese version the Nintendo Wi‑Fi Connection entry keeps its own label (the ONLINE ROLLBACK label is built from English letters); open the online lobby with **F2**. F2 works in every version.
- All three regions build from the same sources; the region is detected from `main.dol` (SHA-1). PAL is the reference:
  NTSC-U and Japanese addresses for the hand patches and runtime hooks are in `tools/region.py` and `runtime/region.c`,
  and `tools/regionmap.py` derives them by pairing functions between the executables.

## Optimized build (optional: PGO, LTO, -march)

`CMakeLists.txt` has three options; without them the build is the usual one (neither `build.bat` nor the installer uses them):

| Option | Values |
|---|---|
| `TVC_PGO` | `OFF` (default), `gen` (instrumented exe that records a profile) or the path of a `.profdata` |
| `TVC_LTO` | `OFF` (default), `thin` or `full` |
| `TVC_MARCH` | empty (default, generic x86-64) or a `-march` value, e.g. `x86-64-v3` (does not start on older CPUs) |

**Online:** both players have to use exes built with the same `TVC_MARCH` (simplest: both without it).
With another `-march` the compiler uses other instructions and floating-point results can differ:
the online match desyncs even though the connection accepts both players.

The repository ships no PGO profile: it depends on the code generated from your disc (region and version of
`tools/emit.py`) and on the compiler. To record one, after generating `gen\` (`tools\emit.py` + `tools\postpatch.py`):
1. Build the instrumented exe:
   ```
   cmake -S . -B build-pgogen -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DTVC_PGO=gen
   cmake --build build-pgogen
   ```
2. Copy `build-pgogen\tvc.exe` to a game folder and play: boot → menus → Versus → character select →
   a fight of a couple of minutes. The instrumented exe rewrites `tvc-<pid>.profraw` next to the exe every 5 s. Scripted
   input with `TVC_INPUT` / `TVC_INPUT2` works too (format `presses:keys,...`, see `runtime/si.c`).
3. Merge the profiles (`llvm-profdata` comes with llvm-mingw): `llvm-profdata merge -o pgo\tvc.profdata tvc-*.profraw`
4. Build with the profile (in PowerShell the `-D` argument needs the quotes):
   ```
   cmake -S . -B build-pgo -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "-DTVC_PGO=pgo/tvc.profdata" -DTVC_LTO=thin
   cmake --build build-pgo
   ```
Record the profile again when you change region, compiler or port version (otherwise clang warns that it does not
match and makes little use of it). `pgo/` and the `.profraw` files are in `.gitignore`.

## Online with rollback

In the main menu, the Nintendo Wi‑Fi Connection option is now called **ONLINE ROLLBACK** (the label is put together in the game itself from letters of the other menu labels; no graphics are distributed).

- One player chooses **Create match**: the window shows **room codes** (the IP encoded, never the plain IP): one for the local network / VPN and one for the internet (STUN).
- The other chooses **Join with code** and types it (keyboard, Ctrl+V or controller).
- If the routers block the first packet, the joining player sees a **reply code**; the host types it in, which opens the way (UDP hole punching).
- **Name**: your nickname, which your opponent will see.
- Both games restart in online mode. The netcode is GGPO-style rollback: prediction, a snapshot per frame, resimulation of up to 8 frames and pace synchronisation.

If you still cannot connect, use **Radmin VPN**, Hamachi or ZeroTier (the Radmin code is marked), or forward UDP port 7777 to the player who creates the match.
`tools/lobby/lobby_server.c` is an optional room server (matchmaking, NAT punch and relay); it is enabled with `lobby=servidor` in `tvc.ini`.

## Controls

| Action | PlayStation | Xbox | Switch Pro | Keyboard P1 |
|---|---|---|---|---|
| Light attack | □ | X | Y | A |
| Medium attack | △ | Y | X | S |
| Heavy attack (OK) | ○ | B | A | D |
| Partner / switch (Back) | ✕ | A | B | F |
| L+M+H | R1 | RB | R | Q |
| Start | Options | Menu | + | Enter |
| Options menu | Create | View | − | F1 |

Player 2 uses the second controller or the numeric keypad. Everything can be changed in `tvc.ini`.

## Settings (`tvc.ini`)

| Key | Values |
|---|---|
| `scale` | Internal resolution (1 = Wii, 2, 3, 4…) |
| `msaa` | Antialiasing: 0, 2, 4, 8 |
| `aniso` | Anisotropic filtering: 1–16 |
| `filter` / `sharpness` | 0 none, 1 sharpen, 2 CRT / strength 0–100 |
| `outline` | Outline thickness (100 = like on the Wii) |
| `widescreen` | 1 = 16:9, 0 = 4:3 |
| `language` | 1 English, 3 German, 4 French, 5 Spanish, 6 Italian (Japanese version: always Japanese) |
| `refresh` | 1 = switch 144/165 Hz displays to 120 Hz while playing |
| `pads` | `auto`, `ps`, `xbox`, `switch` (menu icons) |
| `hires` / `dumptex` | Load HD textures / dump the game's textures |

## Status

Version 0.4.2: the whole game is playable (arcade, versus, training, survival, gallery, videos, saving) and online with rollback.
If you notice slowdowns, play with `Play_Diagnostics.bat` and attach the `diag.txt` to an *issue*.

## How it works

- `tools/emit.py` translates every PowerPC function of `main.dol` to C (`gen/rc_*.c`); `tools/postpatch.py` applies the hand-made patches.
- `runtime/` implements the Wii hardware and system at a high level: GX (`gx.c`, `render.c`, `tex.c`) with shared shaders (`gx_shaders.c`) and the `rb_vk.c` (Vulkan 1.3), `rb_dx.c` (DirectX 11) and `rb_gl.c` (OpenGL 4.3) back ends,
  DSP/AX audio (`ax.c`), SI controllers (`si.c`), IOS/NAND/disc (`ios.c`), OS threads and timers (`os.c`), menu (`menu.cpp`).
- `symbols.txt`, `funcs.txt` and `hle.txt` only contain function addresses and names (PAL; the NTSC-U and Japanese ones are in `regions/STKE08/` and `regions/STKJ08/`).
- `tools/regionmap.py` pairs another region's functions with the PAL ones (byte signature without relocations) and translates addresses.

## Support the project

- Twitch: [ilesraider](https://www.twitch.tv/ilesraider)
- Patreon: [ilesraider](https://www.patreon.com/cw/ilesraider/membership)

## Legal notice

Non-profit fan project, not affiliated with Capcom, Tatsunoko Production or Nintendo.
Tatsunoko vs. Capcom and all its characters are trademarks of their respective owners.
No code, image, sound or other game data is distributed: you need your own legal copy.

---

## Español

[English](#tvc-stars) | **Español**

> El texto en español de esta sección es el del README original del proyecto
> ([kensaiken/TvC-Stars](https://github.com/kensaiken/TvC-Stars)), con los nombres de carpetas y scripts actualizados.
> Las partes nuevas de este fork, marcadas con †, se han traducido con un servicio de traducción (IA).

> † **Fork (FRaccie/TvC-Stars):** los nombres de carpetas, scripts y de la interfaz están en inglés (`game`, `Play.bat`, ...).
> Más información (en inglés) en [docs/FORK.md](docs/FORK.md).

Port nativo para PC (Windows) de **Tatsunoko vs. Capcom: Ultimate All-Stars** (Wii) mediante recompilación estática.
El código PowerPC del juego se traduce a C y se compila como un `.exe` de Windows que corre de forma nativa,
con un runtime propio (gráficos Vulkan / DirectX 11 / OpenGL, audio, mandos, guardado). No es un emulador.

> **Este repositorio no contiene ningún archivo del juego.** Necesitas tu propia copia del disco
> (versión PAL `STKP08`, NTSC-U `STKE08` o japonesa NTSC-J `STKJ08`). El código del juego se genera en tu PC a partir de tu disco durante la compilación.

### Características

- 60 fps estables y ritmo suave (en pantallas de 144/165 Hz pone 120 Hz mientras juegas).
- Tres motores gráficos: **Vulkan** (por defecto), **DirectX 11** y **OpenGL**, elegibles en el menú F1.
- Resolución interna configurable (hasta 4x o más), antialiasing MSAA, filtrado anisotrópico.
- Filtro de nitidez (CAS) o filtro CRT; contorno de personajes ajustable.
- Pantalla panorámica 16:9 o 4:3.
- Vídeos de la intro y la galería con audio y escalado bicúbico.
- Mandos nativos: **Xbox (XInput), DualSense/DualShock 4 y Switch Pro**, sin DS4Windows ni Steam.
- Los iconos de los menús se adaptan al mando conectado (PlayStation, Xbox o Switch).
- Disposición por defecto: □ flojo, △ medio, ○ fuerte, ✕ ayudante.
- Teclado para dos jugadores, botones reasignables en `tvc.ini`.
- Menú de opciones en el juego (**F1**), capturas de pantalla (**F12**, carpeta `screenshots`).
- Packs de texturas HD en formato Dolphin (carpeta `textures`) y volcado de texturas.
- Partidas guardadas normales (carpeta `game\nand`; † las instalaciones anteriores siguen usando `juego\nand`).
- Bajo consumo de CPU: el hilo del juego duerme cuando no tiene trabajo.

### Requisitos

- Windows 10/11 de 64 bits y una GPU con Vulkan 1.3, DirectX 11 u OpenGL 4.3.
- Tu disco de Tatsunoko vs. Capcom: Ultimate All-Stars **PAL (STKP08)**, **NTSC-U (STKE08)** o **japonés (STKJ08)** volcado a ISO/WBFS/RVZ.
- Con el instalador no hace falta nada más. Para compilar a mano:
  - [Python 3](https://www.python.org/)
  - [CMake](https://cmake.org/) 3.20+ y [Ninja](https://ninja-build.org/)
  - [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (clang para Windows, versión `ucrt-x86_64`), en el `PATH`

### Instalación (recomendada)

† Descarga `TvC_Stars_Installer_<versión>.exe` de las [Releases](https://github.com/FRaccie/TvC-Stars/releases) del fork,
ábrelo, elige tu copia del juego (ISO, RVZ o WBFS) y la carpeta, y pulsa **INSTALL**. Lleva dentro todo lo necesario
(compilador, Python, DolphinTool): extrae el disco, traduce el código y compila en tu PC (10-25 minutos). Crea accesos
directos y desde el mismo instalador se puede **actualizar** (descarga la última release del fork) o **desinstalar**.

### Compilar a mano

1. **Extrae la partición de datos del disco.** Con Dolphin: clic derecho en el juego → *Propiedades* →
   *Sistema de archivos* → clic derecho en la partición de datos → *Extraer toda la partición*.
   Debe quedar una carpeta (por ejemplo `C:\Games\TvC\DATA`) con `sys\main.dol` y `files\` dentro.
   También sirve `wit extract`.
2. **Compila:**
   ```
   build.bat "C:\Games\TvC\DATA"
   ```
   El script comprueba que `main.dol` es una versión soportada (PAL, NTSC-U o japonesa, se detecta sola), genera el código C del juego (`gen\`),
   compila `tvc.exe` y monta la carpeta lista para jugar en `build\TvC_Stars` (copia también los datos del juego).
3. **Juega:** `build\TvC_Stars\Play.bat`. Puedes mover esa carpeta donde quieras.

Los motores Vulkan y DirectX 11 necesitan estas dependencias en `third_party/` (sin ellas se compila solo con OpenGL):
```
git clone --depth 1 https://github.com/KhronosGroup/Vulkan-Headers third_party/Vulkan-Headers
git clone --depth 1 https://github.com/KhronosGroup/glslang third_party/glslang
git clone --depth 1 https://github.com/KhronosGroup/SPIRV-Cross third_party/SPIRV-Cross
```
El instalador se genera con `tools/pack_installer.sh <carpeta tools> <salida.exe>` (stub: `tools/installer.cpp`).

### † Regiones

| | PAL `STKP08` | NTSC-U `STKE08` | Japón `STKJ08` |
|---|---|---|---|
| Partidas guardadas | `game\nand\title\00010000\53544b50` | `game\nand\title\00010000\53544b45` | `game\nand\title\00010000\53544b4a` |
| Consola virtual | PAL (60 Hz) | NTSC (60 Hz) | NTSC (60 Hz), consola japonesa |

- El instalador y `build.bat` aceptan las tres versiones; la región se detecta sola.
- `tvc.exe` solo funciona con el disco con el que se compiló. Para cambiar de región, vuelve a instalar o a ejecutar `build.bat`
  con la copia de la otra región: se sustituye `game\DATA` (o `juego\DATA` en instalaciones anteriores) y las partidas de cada región se conservan por separado.
- Para jugar online los dos jugadores necesitan la misma región (se comprueba al conectar).
- La opción `language` está pensada para la versión PAL (cinco idiomas); con NTSC-U el juego usa los idiomas de su disco.
- La versión japonesa solo usa los datos japoneses de su disco (textos en japonés): `language` no se aplica y la consola virtual se configura en japonés.
- † Online con rollback: en la versión japonesa la opción Nintendo Wi‑Fi Connection conserva su propio rótulo (el rótulo ONLINE ROLLBACK se forma con letras en inglés); abre el lobby online con **F2**. F2 funciona en todas las versiones.
- Las tres regiones se compilan con las mismas fuentes; la región se detecta por `main.dol` (SHA-1). PAL es la referencia:
  las direcciones NTSC-U y japonesas de los parches a mano y de los ganchos del runtime están en `tools/region.py` y `runtime/region.c`,
  y `tools/regionmap.py` las obtiene emparejando las funciones de los ejecutables.

### † Compilación optimizada (opcional: PGO, LTO, -march)

`CMakeLists.txt` tiene tres opciones; sin ellas la compilación es la de siempre (ni `build.bat` ni el instalador las usan):

| Opción | Valores |
|---|---|
| `TVC_PGO` | `OFF` (por defecto), `gen` (exe instrumentado que graba un perfil) o la ruta de un `.profdata` |
| `TVC_LTO` | `OFF` (por defecto), `thin` o `full` |
| `TVC_MARCH` | vacío (por defecto, x86-64 genérico) o un valor de `-march`, p. ej. `x86-64-v3` (no arranca en CPUs más antiguas) |

**Online:** los dos jugadores tienen que usar exes compilados con el mismo `TVC_MARCH` (lo más sencillo: los dos sin él).
Con otro `-march` el compilador usa otras instrucciones y los cálculos de coma flotante pueden dar resultados distintos:
la partida online se desincroniza aunque la conexión acepte a los dos jugadores.

El repositorio no incluye ningún perfil PGO: depende del código generado a partir de tu disco (región y versión de
`tools/emit.py`) y del compilador. Para grabar uno, tras generar `gen\` (`tools\emit.py` + `tools\postpatch.py`):
1. Compila el exe instrumentado:
   ```
   cmake -S . -B build-pgogen -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DTVC_PGO=gen
   cmake --build build-pgogen
   ```
2. Copia `build-pgogen\tvc.exe` a una carpeta de juego y juega: arranque → menús → Versus → selección de personajes →
   un combate de un par de minutos. El exe instrumentado reescribe `tvc-<pid>.profraw` cada 5 s junto al exe. También
   sirve la entrada automática con `TVC_INPUT` / `TVC_INPUT2` (formato `pulsaciones:teclas,...`, ver `runtime/si.c`).
3. Une los perfiles (`llvm-profdata` viene con llvm-mingw): `llvm-profdata merge -o pgo\tvc.profdata tvc-*.profraw`
4. Compila con el perfil (en PowerShell el argumento `-D` necesita las comillas):
   ```
   cmake -S . -B build-pgo -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "-DTVC_PGO=pgo/tvc.profdata" -DTVC_LTO=thin
   cmake --build build-pgo
   ```
Vuelve a grabar el perfil si cambias de región, de compilador o de versión del port (si no, clang avisa de que no
coincide y lo aprovecha poco). `pgo/` y los `.profraw` están en `.gitignore`.

### Online con rollback

En el menú principal, la opción de Nintendo Wi‑Fi Connection se llama ahora **ONLINE ROLLBACK** (el rótulo se compone en el propio juego con letras de los otros rótulos del menú; no se distribuye ningún gráfico).

- Uno elige **Crear partida**: la ventana muestra **códigos de sala** (la IP cifrada, nunca la IP en claro): uno de red local / VPN y uno de internet (STUN).
- El otro elige **Unirse con código** y lo escribe (teclado, Ctrl+V o mando).
- Si los routers bloquean el primer paquete, el que se une ve un **código de respuesta**; el anfitrión lo escribe y abre camino (UDP hole punching).
- **Nombre**: tu nick, que verá el rival.
- Los dos juegos se reinician en modo online. El netcode es rollback estilo GGPO: predicción, instantánea por fotograma, resimulación de hasta 8 fotogramas y sincronización de ritmo.

Si aun así no conectáis, usad **Radmin VPN**, Hamachi o ZeroTier (el código de Radmin sale marcado), o abrid el puerto UDP 7777 de quien crea la partida.
`tools/lobby/lobby_server.c` es un servidor de salas opcional (emparejamiento, NAT punch y puente); se activa con `lobby=servidor` en `tvc.ini`.

### Controles

| Acción | PlayStation | Xbox | Switch Pro | Teclado J1 |
|---|---|---|---|---|
| Golpe flojo | □ | X | Y | A |
| Golpe medio | △ | Y | X | S |
| Golpe fuerte (OK) | ○ | B | A | D |
| Ayudante / cambio (Atrás) | ✕ | A | B | F |
| L+M+H | R1 | RB | R | Q |
| Start | Options | Menu | + | Enter |
| Menú de opciones | Create | View | − | F1 |

El jugador 2 usa el segundo mando o el teclado numérico. Todo se puede cambiar en `tvc.ini`.

### Configuración (`tvc.ini`)

| Clave | Valores |
|---|---|
| `scale` | Resolución interna (1 = Wii, 2, 3, 4…) |
| `msaa` | Antialiasing: 0, 2, 4, 8 |
| `aniso` | Filtrado anisotrópico: 1–16 |
| `filter` / `sharpness` | 0 ninguno, 1 nitidez, 2 CRT / intensidad 0–100 |
| `outline` | Grosor del contorno (100 = como en Wii) |
| `widescreen` | 1 = 16:9, 0 = 4:3 |
| `language` | 1 inglés, 3 alemán, 4 francés, 5 español, 6 italiano (versión japonesa: siempre japonés) |
| `refresh` | 1 = pasar pantallas de 144/165 Hz a 120 Hz mientras juegas |
| `pads` | `auto`, `ps`, `xbox`, `switch` (iconos de los menús) |
| `hires` / `dumptex` | Cargar texturas HD / volcar texturas del juego |

### Estado

Versión 0.4.2: el juego completo es jugable (arcade, versus, entrenamiento, supervivencia, galería, vídeos, guardado) y online con rollback.
Si notas bajones, juega con `Play_Diagnostics.bat` y adjunta el `diag.txt` en un *issue*.

### Cómo funciona

- `tools/emit.py` traduce cada función PowerPC de `main.dol` a C (`gen/rc_*.c`); `tools/postpatch.py` aplica los parches a mano.
- `runtime/` implementa el hardware y el sistema de la Wii a alto nivel: GX (`gx.c`, `render.c`, `tex.c`) con shaders comunes (`gx_shaders.c`) y motores `rb_vk.c` (Vulkan 1.3), `rb_dx.c` (DirectX 11) y `rb_gl.c` (OpenGL 4.3),
  audio DSP/AX (`ax.c`), mandos SI (`si.c`), IOS/NAND/disco (`ios.c`), hilos y temporizadores del SO (`os.c`), menú (`menu.cpp`).
- `symbols.txt`, `funcs.txt` y `hle.txt` contienen solo direcciones y nombres de funciones (PAL; los de NTSC-U y Japón están en `regions/STKE08/` y `regions/STKJ08/`).
- `tools/regionmap.py` empareja las funciones de otra región con las de PAL (firma de bytes sin reubicaciones) y traduce direcciones.

### Apoya el proyecto

- Twitch: [ilesraider](https://www.twitch.tv/ilesraider)
- Patreon: [ilesraider](https://www.patreon.com/cw/ilesraider/membership)

### Aviso legal

Proyecto de fans sin ánimo de lucro, sin relación con Capcom, Tatsunoko Production ni Nintendo.
Tatsunoko vs. Capcom y todos sus personajes son marcas de sus respectivos propietarios.
No se distribuye ningún código, imagen, sonido ni otro dato del juego: hace falta una copia legal propia.
