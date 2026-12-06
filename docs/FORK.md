# TvC Stars fork (FRaccie/TvC-Stars)

## Why this fork exists

Upstream ([kensaiken/TvC-Stars](https://github.com/kensaiken/TvC-Stars)) uses Spanish names for the folders and
scripts a player sees (`juego`, `Jugar.bat`, `capturas`, ...). This fork renames them to English while it waits for
contact with the upstream developer. It still tracks upstream: the rename is kept small and isolated so that
`origin/main` can be merged in regularly.

The rename is fork-only. Pull requests meant for upstream are branched from `origin/main`, not from this fork.

## Rename mapping

| Upstream (Spanish) | Fork (English) | Kind |
|---|---|---|
| `juego\` (`juego\DATA`, `juego\nand`, `juego\nand_online`) | `game\` | installed game folder |
| `capturas\` | `screenshots\` | created at run time (F12) |
| `dist/Jugar.bat` | `dist/Play.bat` | launcher |
| `dist/Jugar_diagnostico.bat` | `dist/Play_Diagnostics.bat` | launcher |
| `dist/Jugar_online.bat` | `dist/Play_Online.bat` | launcher |
| `dist/LEEME.txt`, `dist/textures/LEEME.txt` | `README.txt` | player notes |
| `paquete/` | `package/` | installer payload sources |
| `paquete/Mejorar_videos.bat` | `package/Enhance_Videos.bat` | optional video upscaler |
| `paquete/LEEME.txt` | `package/README.txt` | installer notes |
| `tools/instalador.cpp` | `tools/installer.cpp` | installer source |
| `herramientas\` | `tools\` | install root: bundled toolchain, DolphinTool, FFmpeg |
| `fuente\` | `source\` | install root: source tree |
| `trabajo\`, `trabajo\disco\` | `work\`, `work\disc\` | install root: temporary build folder |
| `trabajo_videos\` | `work_videos\` | temporary folder of Enhance_Videos.bat |
| `instalacion.log` | `install.log` | installer log |
| `%USERPROFILE%\Juegos\TvC Stars` | `%USERPROFILE%\Games\TvC Stars` | default install folder (new installs only) |
| Start menu `Actualizar o desinstalar TvC Stars` | `Update or uninstall TvC Stars` | shortcut |
| `%TEMP%\TvC_Stars_Instalador_<ver>.exe` | `%TEMP%\TvC_Stars_Installer_<ver>.exe` | updater download |

Not renamed: `DATA`, `nand`, `nand_online`, `textures`, `videos`, `dump`, `pads`, `tvc.ini` and its keys, `TvC_Stars`,
C identifiers, comments and log text.

## UI translation

A separate commit after the rename translates the text the player sees to English. It only changes strings:

- `tools/installer.cpp`: window title, buttons, cards, progress and status lines, error messages, dialogs.
- `runtime/menu.cpp`: the F1 options menu (tabs, labels, values, help lines, key hints, restart banner). The language
  names stay in their own language (Español, Français, ...).
- `runtime/net.c`: online console messages and message boxes. `runtime/render.c`: the "no OpenGL/Vulkan" error box.
- `echo` / prompt lines of `Play_Online.bat`, `Enhance_Videos.bat` and `build.bat`.
- `dist/README.txt`, `dist/textures/README.txt`, `package/README.txt`.

Left in Spanish: `README.md` prose (only its path names were changed) and stderr log lines such as
`[gpu] preferencia ...`.

## Compatibility with installs that use the old names

The runtime never names the game folder: it gets `<folder>\DATA\sys` on the command line and keeps the save next to
`DATA` (`<folder>\nand`, `<folder>\nand_online`). The data and the save therefore always stay together.

- `Play.bat`, `Play_Diagnostics.bat`, `Play_Online.bat`: use `game\DATA\sys` when `game\DATA\sys\main.dol` exists,
  otherwise `juego\DATA\sys` if that exists. Nothing is moved, so an old install keeps its save in `juego\nand`.
- `Enhance_Videos.bat`: same lookup for the videos (`game\` then `juego\`) and for the tools
  (`tools\` then `herramientas\`).
- `build.bat`: copies the data to `build\TvC_Stars\game\DATA` only if neither `game\DATA` nor `juego\DATA` exists.
- Installer (install / update):
  - Reuses `TvC_Stars\juego\DATA` (and so `juego\nand`) in place when there is no `game\DATA`. New installs get `game\`.
  - Moves an old `herramientas\` to `tools\` before unpacking (it only holds bundled tools), then deletes what is left
    of `herramientas\`, `fuente\` and `trabajo\`.
  - Deletes the superseded launcher and note files it shipped before (`Jugar*.bat`, `LEEME.txt`,
    `Mejorar_videos.bat`) and the old Start menu shortcut. Desktop shortcuts are recreated for `Play.bat` /
    `Play_Online.bat`.
  - Never moves, copies over or deletes `juego\nand`, `juego\nand_online` or `capturas\`.
- Screenshots go to `screenshots\`. An existing `capturas\` folder is left as it is.

To move an old install to the new layout by hand: close the game and rename `TvC_Stars\juego` to `TvC_Stars\game`
(back up `juego\nand` first if you want a copy).

Known limit: the updater still checks upstream releases. An upstream installer run as an update over a fork install
that uses `game\` cannot find `juego\DATA` and stops with an error, without touching the save.

## Syncing upstream

Remotes: `origin` = kensaiken/TvC-Stars, `fork` = FRaccie/TvC-Stars.

Branches:

- `fork-main`: the fork's main branch = upstream + the rename commits + fork-only docs.
- `fork-english`: where the rename was made (merge it into `fork-main` once).
- Upstream PR branches: always from `origin/main`, never from `fork-main`.

Keep the fork changes as a few isolated commits (rename, UI translation, this document), so each is easy to see, redo or drop:

```powershell
git fetch origin
git checkout fork-main
git merge origin/main          # merge, do not rebase: fork-main is published
# fix conflicts (list below), then
git push fork fork-main
```

If the rename is ever dropped (upstream adopts English names), `git revert <rename commit>` and merge upstream.

### Expected conflicts

Upstream changes to these files touch the renamed names or lines next to them:

| File | Why |
|---|---|
| `dist/Jugar*.bat`, `dist/LEEME.txt`, `dist/textures/LEEME.txt` | renamed; git follows the rename if the content is still similar. Otherwise apply upstream's change to the `Play*.bat` / `README.txt` file by hand and keep the `game`/`juego` lookup lines. |
| `paquete/*` | renamed to `package/*`; same as above. A new file added under `paquete/` must be moved to `package/` and added to `tools/pack_installer.sh`. |
| `tools/instalador.cpp` | renamed to `tools/installer.cpp`. Conflicts in `extract_payload()`, `build()`, `finish_install()` and the default install folder. Keep the English folder names and the `juego` / `herramientas` fallbacks. |
| `tools/pack_installer.sh`, `tools/pack_src.sh` | payload folder names. |
| `build.bat` | the last two lines. |
| `runtime/render.c` | the F12 screenshot line (`screenshots` instead of `capturas`). It is one long line, so any upstream change to the screenshot code conflicts. |
| `README.md` | lines that name `juego\nand`, `Jugar.bat`, `Jugar_diagnostico.bat`, the screenshot folder and `pack_installer.sh`. |
| `.gitignore` | `game/` and `screenshots/` lines. |
| `runtime/menu.cpp` | (UI commit) the label / help / value string tables and key hints. A new upstream option adds a row to `label_of()` and `help_of()`: translate it. |
| `runtime/net.c` | (UI commit) the `printf` / `fail()` / `MessageBoxA` lines; most are long one-liners, so any upstream change to the online code there conflicts. |
| `tools/installer.cpp` | (UI commit) almost every status / error line; upstream wording changes conflict line by line. |
| `dist/*.txt`, `package/README.txt`, `.bat` echo lines | (UI commit) translated text; re-translate upstream's new lines. |

The rename and the UI translation are separate commits so either can be dropped or redone on its own. When merging,
resolve a conflict in a translated line by taking upstream's new code and translating its new strings again.

After a merge, check for new Spanish path names (the `juego` / `herramientas` / `fuente` / `trabajo` / `LEEME` /
`Jugar` / `Mejorar` hits in the fallback code of the `.bat` files and `tools/installer.cpp` are expected):

```powershell
git grep -n -E 'juego[\\/]|Jugar[_.]|capturas[\\/"]|herramientas|fuente[\\/"]|trabajo|paquete/|LEEME|Mejorar_|instalador\.cpp|instalacion\.log|Juegos[\\/]' -- ':!docs/FORK.md'
```
