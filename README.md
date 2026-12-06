# TvC Stars

Port nativo para PC (Windows) de **Tatsunoko vs. Capcom: Ultimate All-Stars** (Wii) mediante recompilación estática.
El código PowerPC del juego se traduce a C y se compila como un `.exe` de Windows que corre de forma nativa,
con un runtime propio (gráficos Vulkan / DirectX 11 / OpenGL, audio, mandos, guardado). No es un emulador.

> **Este repositorio no contiene ningún archivo del juego.** Necesitas tu propia copia del disco
> (versión PAL, `STKP08`). El código del juego se genera en tu PC a partir de tu disco durante la compilación.

*Native Windows port of Tatsunoko vs. Capcom: Ultimate All-Stars via static recompilation. No game files are included:
you need your own PAL (STKP08) disc; the game code is generated locally from it at build time.*

## Características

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
- Menú de opciones en el juego (**F1**), capturas de pantalla (**F12**).
- Packs de texturas HD en formato Dolphin (carpeta `textures`) y volcado de texturas.
- Partidas guardadas normales (carpeta `juego\nand`).
- Bajo consumo de CPU: el hilo del juego duerme cuando no tiene trabajo.

## Requisitos

- Windows 10/11 de 64 bits y una GPU con Vulkan 1.3, DirectX 11 u OpenGL 4.3.
- Tu disco de Tatsunoko vs. Capcom: Ultimate All-Stars **PAL (STKP08)** volcado a ISO/WBFS/RVZ.
- Con el instalador no hace falta nada más. Para compilar a mano:
  - [Python 3](https://www.python.org/)
  - [CMake](https://cmake.org/) 3.20+ y [Ninja](https://ninja-build.org/)
  - [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (clang para Windows, versión `ucrt-x86_64`), en el `PATH`

## Instalación (recomendada)

Descarga `TvC_Stars_Instalador_vX.exe` de [Releases](https://github.com/kensaiken/TvC-Stars/releases), ábrelo, elige tu
copia del juego (ISO, RVZ o WBFS) y la carpeta, y pulsa **Instalar**. Lleva dentro todo lo necesario (compilador, Python,
DolphinTool): extrae el disco, traduce el código y compila en tu PC (10-25 minutos). Crea accesos directos y desde el mismo
instalador se puede **actualizar** (descarga la última release) o **desinstalar**.

## Compilar a mano

1. **Extrae la partición de datos del disco.** Con Dolphin: clic derecho en el juego → *Propiedades* →
   *Sistema de archivos* → clic derecho en la partición de datos → *Extraer toda la partición*.
   Debe quedar una carpeta (por ejemplo `C:\Juegos\TvC\DATA`) con `sys\main.dol` y `files\` dentro.
   También sirve `wit extract`.
2. **Compila:**
   ```
   build.bat "C:\Juegos\TvC\DATA"
   ```
   El script comprueba que `main.dol` es la versión soportada, genera el código C del juego (`gen\`),
   compila `tvc.exe` y monta la carpeta lista para jugar en `build\TvC_Stars` (copia también los datos del juego).
3. **Juega:** `build\TvC_Stars\Jugar.bat`. Puedes mover esa carpeta donde quieras.

Los motores Vulkan y DirectX 11 necesitan estas dependencias en `third_party/` (sin ellas se compila solo con OpenGL):
```
git clone --depth 1 https://github.com/KhronosGroup/Vulkan-Headers third_party/Vulkan-Headers
git clone --depth 1 https://github.com/KhronosGroup/glslang third_party/glslang
git clone --depth 1 https://github.com/KhronosGroup/SPIRV-Cross third_party/SPIRV-Cross
```
El instalador se genera con `tools/pack_installer.sh <carpeta herramientas> <salida.exe>`.

### Compilación optimizada (opcional: PGO, LTO, -march)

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

*Optional build options: `TVC_PGO` (`gen` or a `.profdata` path), `TVC_LTO` (`thin`/`full`), `TVC_MARCH`. No PGO profile
is shipped; record one with a `TVC_PGO=gen` build (steps above). For online play both players must use the same
`TVC_MARCH`, since float results can differ between `-march` levels.*

## Controles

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

## Configuración (`tvc.ini`)

| Clave | Valores |
|---|---|
| `scale` | Resolución interna (1 = Wii, 2, 3, 4…) |
| `msaa` | Antialiasing: 0, 2, 4, 8 |
| `aniso` | Filtrado anisotrópico: 1–16 |
| `filter` / `sharpness` | 0 ninguno, 1 nitidez, 2 CRT / intensidad 0–100 |
| `outline` | Grosor del contorno (100 = como en Wii) |
| `widescreen` | 1 = 16:9, 0 = 4:3 |
| `language` | 1 inglés, 3 alemán, 4 francés, 5 español, 6 italiano |
| `refresh` | 1 = pasar pantallas de 144/165 Hz a 120 Hz mientras juegas |
| `pads` | `auto`, `ps`, `xbox`, `switch` (iconos de los menús) |
| `hires` / `dumptex` | Cargar texturas HD / volcar texturas del juego |

## Estado

Versión 0.1.0: el juego completo es jugable (arcade, versus, entrenamiento, supervivencia, galería, vídeos, guardado).
Si notas bajones, juega con `Jugar_diagnostico.bat` y adjunta el `diag.txt` en un *issue*.

## Cómo funciona

- `tools/emit.py` traduce cada función PowerPC de `main.dol` a C (`gen/rc_*.c`); `tools/postpatch.py` aplica los parches a mano.
- `runtime/` implementa el hardware y el sistema de la Wii a alto nivel: GX (`gx.c`, `render.c`, `tex.c`) con shaders comunes (`gx_shaders.c`) y motores `rb_vk.c` (Vulkan 1.3), `rb_dx.c` (DirectX 11) y `rb_gl.c` (OpenGL 4.3),
  audio DSP/AX (`ax.c`), mandos SI (`si.c`), IOS/NAND/disco (`ios.c`), hilos y temporizadores del SO (`os.c`), menú (`menu.cpp`).
- `symbols.txt`, `funcs.txt` y `hle.txt` contienen solo direcciones y nombres de funciones.

## Apoya el proyecto

- Twitch: [ilesraider](https://www.twitch.tv/ilesraider)
- Patreon: [ilesraider](https://www.patreon.com/cw/ilesraider/membership)

## Aviso legal

Proyecto de fans sin ánimo de lucro, sin relación con Capcom, Tatsunoko Production ni Nintendo.
Tatsunoko vs. Capcom y todos sus personajes son marcas de sus respectivos propietarios.
No se distribuye ningún código, imagen, sonido ni otro dato del juego: hace falta una copia legal propia.
