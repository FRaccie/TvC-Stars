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
| `dist/Jugar_online.bat` | `dist/Play_Online.bat` (deleted since upstream online was switched off, see below) | launcher |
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
- `runtime/lobby.cpp` (upstream v0.4.0+): the in-game online lobby (menu rows, help lines, status messages, key hints).
  `runtime/config.c`: the default online nickname (`Player1234` instead of `Jugador1234`).
- `echo` / prompt lines of `Play_Online.bat`, `Enhance_Videos.bat` and `build.bat`.
- `dist/README.txt`, `dist/textures/README.txt`, `package/README.txt`.

Left in Spanish: stderr log lines such as `[gpu] preferencia ...`, the `tvc.ini` value `lobby=servidor` and the log file
name `ultimo_log.txt` (upstream v0.3.1+ writes it next to the exe when stderr is not redirected; players are asked for
it by that name in upstream issues).

## README

`README.md` is bilingual: English first, then the full Spanish text with a language link at the top of each part.
The Spanish part is upstream's own README text with the new names. Sentences the fork added in Spanish are marked
with † and a note at the top of that part says they were translated with a translation service. When upstream changes
its README, apply the change to the Spanish part and translate it into the English part.

## Compatibility with installs that use the old names

The runtime never names the game folder: it gets `<folder>\DATA\sys` on the command line and keeps the save next to
`DATA` (`<folder>\nand`, `<folder>\nand_online`). The data and the save therefore always stay together.

- `Play.bat`, `Play_Diagnostics.bat`: use `game\DATA\sys` when `game\DATA\sys\main.dol` exists,
  otherwise `juego\DATA\sys` if that exists. Nothing is moved, so an old install keeps its save in `juego\nand`.
- `Enhance_Videos.bat`: same lookup for the videos (`game\` then `juego\`) and for the tools
  (`tools\` then `herramientas\`).
- `build.bat`: copies the data to `build\TvC_Stars\game\DATA` only if neither `game\DATA` nor `juego\DATA` exists.
- Installer (install / update):
  - Reuses `TvC_Stars\juego\DATA` (and so `juego\nand`) in place when there is no `game\DATA`. New installs get `game\`.
  - Moves an old `herramientas\` to `tools\` before unpacking (it only holds bundled tools), then deletes what is left
    of `herramientas\`, `fuente\` and `trabajo\`.
  - Deletes the superseded launcher and note files it shipped before (`Jugar*.bat`, `LEEME.txt`,
    `Mejorar_videos.bat`) and the old Start menu shortcuts. Since v0.4.2 the desktop and Start menu `TvC Stars`
    shortcuts open the launcher (the installed stub), which starts `tvc.exe` with `game\DATA\sys` (or `juego\DATA\sys`);
    `TvC Stars (direct, no launcher)` runs `Play.bat`. The old `TvC Stars Online` shortcuts and a left-over
    `Play_Online.bat` are deleted (online play is TvC Ember Netplay, see below).
  - Never moves, copies over or deletes `juego\nand`, `juego\nand_online` or `capturas\`.
- Screenshots go to `screenshots\`. An existing `capturas\` folder is left as it is.

To move an old install to the new layout by hand: close the game and rename `TvC_Stars\juego` to `TvC_Stars\game`
(back up `juego\nand` first if you want a copy).

## Updater

The installer's updater and its GitHub link point at the fork (`GH_REPO` / `URL_GH` in `tools/installer.cpp`):
`https://api.github.com/repos/FRaccie/TvC-Stars/releases/latest`.

- A 404 (no release published yet) counts as "You have the latest version", not as an error.
- The download uses the release asset `TvC_Stars_Installer_<ver>.exe` (or `TvC_Stars_Installer_v<ver>.exe`) and falls
  back to the first `.exe` of the release. Name fork release assets that way, with a `v<ver>` tag.
- A fork installer never updates from upstream's releases. To take upstream changes, merge `origin/main`
  (see below) and publish a fork release.

## Fixes merged ahead of upstream

Since 2026-12-07 the fork is the primary base (upstream has not reacted to the pull requests). The fork's own pull
request branches stay based on `origin/main` and open upstream; `fork-main` merges them (merge commits, never rebased):

| Branch | Upstream PR / issue | What |
|---|---|---|
| `rb-ntsc` | #1 | NTSC-U (STKE08) support |
| `rb-jp` | #2 (stacked on #1) | Japanese (STKJ08) support |
| `rb-perf` | #3 | codegen (restrict Ctx, local memory base, inline psq), indirect-call table, `TVC_MARCH` / `TVC_LTO` / `TVC_PGO`, high-resolution pacing |
| `det-efb-stamp` | #4 (not updated any more) | `TVC_DET`: EFB-copy stamp written from the CPU thread. The PR branch stays on v0.3.0; the v0.4.2 version (CPU-side counter saved in `gx_state`, merged with upstream's display-list copy) exists only in `fork-main` |
| `fix/movie-replay-thread` | #7 (closed) | second movie playback. Superseded by upstream f0e4a21 (v0.4.1): the v0.4.2 merge took upstream's `hook_OSCreateThread` + thread-stack reuse and dropped the fork's fiber version |
| `fix/installer-ninja-dirty-fork` | issue #5 | installer extracts with `tar -m` ("build.ninja still dirty after 100 tries") |

Player-facing strings these branches add in Spanish are translated to English in the merge commit (installer region
messages, `checkdol.py`, `build.bat`, the region-mismatch message box, the F1 menu language value). When a branch gets
new commits, merge it again; when upstream merges a PR, the next `origin/main` merge brings the same change and git
resolves it as already present.

## Upstream online play (switched off)

Online play in this fork is provided by TvC Ember Netplay, a separate project. Upstream's own online stack (delay /
rollback netplay in `runtime/net.c`, the in-game lobby `runtime/lobby.cpp`, `--host` / `--join` / `--match`, save
transfer to `nand_online`, UPnP / STUN, the firewall-rule prompt, the main-menu label ONLINE ROLLBACK, F2) is switched
off by the CMake option `TVC_UPSTREAM_ONLINE` (default `OFF`; neither `build.bat` nor the installer sets it).
Upstream's files stay in the tree unchanged so `git merge origin/main` stays easy; only upstream's snapshot core
(`st_save` / `st_load` in `os.c`, thread switching, `TVC_RBTEST`, `TVC_DET`) is used, Ember brings its own netplay.

With `OFF`, `tvc.exe` opens no network socket, creates no firewall rule and ignores `--host` / `--join` / `--match`
(one `[online] ... ignored` log line). `-DTVC_UPSTREAM_ONLINE=ON` builds upstream's online play as before.

Guarded spots (all marked `fork: upstream online off`):

| File | What |
|---|---|
| `CMakeLists.txt` | the `option(TVC_UPSTREAM_ONLINE ...)` block after `target_link_options`: `OFF` marks `net.c` and `lobby.cpp` `HEADER_FILE_ONLY` (not compiled) and adds `runtime/net_off.c`; `ON` defines `TVC_UPSTREAM_ONLINE=1`. Upstream's `add_executable` source list is untouched. |
| `runtime/net_off.c` | fork-only: do-nothing versions of the symbols of `net.c` / `lobby.cpp` (`g_net` = 0, `g_nand` = `"nand"`, `net_init`, `net_frame`, `net_quit`, `net_desync`, `net_key`, `lobby_*`). |
| `runtime/hires.c` | `lbl_hook()` returns 0 at once: the Nintendo Wi-Fi Connection label keeps the game's own texture. |
| `runtime/si.c` | the main-menu block that opens the lobby when A/Start is pressed on that entry (the entry does what the game does). |
| `runtime/menu.cpp` | the F2 line in `menu_key()` (F2 is not taken). |
| `runtime/config.c` | appending `online_name=` to `tvc.ini` (the `lobby=` / `online_name=` keys are still read and ignored). |
| `runtime/region.c` | the `open the online lobby with F2` log line. |

Player entry points removed: `dist/Play_Online.bat` (the installer deletes a copy left by an older install), the
launcher's online hint (now "Online play: TvC Ember Netplay"), the online sections of `README.md` (both parts) and
`package/README.txt` (one line each now). There never was an online item in the F1 menu or an installer firewall step.

Merging upstream: a change to `net.c`, `lobby.cpp`, `lobby_proto.h` or `tools/lobby/` merges as usual (take upstream's
version; the fork's English strings in `net.c` / `lobby.cpp` are only seen with `ON`). If upstream adds a new non-static
function to `net.c` or `lobby.cpp` that other files call, add a stub to `net_off.c` (the `OFF` build fails to link
otherwise). A new online call site elsewhere (another menu hook, a new socket user) gets its own
`#ifdef TVC_UPSTREAM_ONLINE` with the marker comment and a row above. Upstream changes next to the guarded lines
conflict only on those few lines: keep upstream's code inside the guard. If upstream adds online text to its README or
`paquete/LEEME.txt`, leave it out of the fork's files. A new online file in `dist/` (launcher) is deleted in the fork.
Check after a merge: build with the default options, then

```powershell
git grep -n -E 'lobby_|net_init|WSAStartup|socket\(|netsh|LBL_WFC' -- runtime ':!runtime/net.c' ':!runtime/lobby.cpp' ':!runtime/net_off.c'
```

and confirm every hit is inside a `TVC_UPSTREAM_ONLINE` guard or calls a stub.

## Installer command line

Launchers (the Ember Games Launcher, later RecompLauncher) set the game up without the installer's window. Any of the
options below starts the command line mode: no window, no registry entries, no shortcuts, no updater. Progress goes to
stdout as lines that start with `@` (UTF-8, one per line); when started from a console the lines are printed there.

```
"TvC Stars Setup.exe" --prepare <disc image | extracted disc | -> <install folder>
                      [--tools <dir>] [--source <dir>] [--cmake -DNAME=value]... [--disc-ids STKP08,...] [--parent <pid>]
"TvC Stars Setup.exe" --probe <disc image | extracted disc> [--tools <dir>]
"TvC Stars Setup.exe" --play <install folder | game folder> [--wait] [-- <tvc.exe arguments>]
"TvC Stars Setup.exe" --vcruntime --tools <dir>
```

- `--prepare` does what the window's Install does, into `<install folder>\TvC_Stars`:
  - the disc can be an image (ISO, RVZ, WIA, WBFS, GCZ or CISO, read with DolphinTool) or an extracted data partition
    (the folder with `sys` and `files`, or the folder above its `DATA`). An extracted disc is copied, never moved or
    changed. ISO, RVZ, WIA, WBFS and CISO are identified by their header at once; a GCZ (and any other image) by
    `DolphinTool header -j`, so `--probe` needs `--tools` for those (`@disc - needs-tools`). NKit images
    (`@disc - nkit`, they can miss data) and split WBFS (`.wbf1` parts, `@disc - split`) are refused with what to do.
  - `-` builds again from the data the folder already has (an update or another source). The same disc as the one
    already there is not read again either.
  - `--tools` uses a toolchain folder in place (`toolchain\`, `dolphin\`), `--source` builds that source tree (copied to
    `<install folder>\source` first). Without them the installer's own payload is used, as in the window.
  - `--cmake` adds a `-DNAME=value` to the build's configure step (all builds of one release must use the same options).
  - `--disc-ids` limits the discs accepted (a build that only plays one region).
  - `--parent` ends the build (the installer and every tool it started, through a job object) when that process ends.
  - After a build, `TvC_Stars\tvcs-build.txt` says what it was built from (installer version, disc ID, options).
- Before it reads the disc, `--prepare` checks the Microsoft Visual C++ runtime (x64) that DolphinTool and TvC Ember's
  overlay need, 14.51 or later (`HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64`). Missing or older, it runs
  the tools' `vcredist\vc_redist.x64.exe /install /quiet /norestart` (Windows asks for permission; step `vcruntime`):
  0, 1638 (a newer one is there), 3010 and 1641 (restart later) go on, 1602 (cancelled) and other codes stop with
  `@error build`. Without the redistributable in the tools it stops only when a disc image is to be read.
  `TVCS_VCRT_FORCE=1` runs the redistributable even when the runtime is there (tests).
- `--vcruntime` does only that check (and install), for a launcher that skips the build; `@done vcruntime` or
  `@error vcruntime`.
- `--probe` only reads the disc and prints its `@disc` line.
- Build progress: the build is a row of phases with weights (their usual share of the time, measured with the release
  tools; `PHASES` in `tools/installer.cpp`): `tools` (the full installer's payload), `source`, `disc`, `check`,
  `translate`, `configure`, `compile`, `link`, `setup`. Phases that do not run leave the sum. `@progress` is the weighted
  overall fraction; the disc read follows the bytes written, the compile ninja's `[n/N]` lines (the recompiled game code,
  `gen\rc_*.c`, weighted heavier), the other phases their usual time at the speed this PC has shown so far. The ETA is
  the remaining weight at the speed so far, smoothed; -1 for the first 10 s. At the end `install.log` gets a
  `build times` line (each phase's seconds and share, the total, and the total predicted at 1:00); `TVCS_TIMING=1` also
  stamps each ninja line with its time. The window installer shows the same bar with the elapsed time and the time left.
- `--play` starts `tvc.exe <game|juego>\DATA\sys` from the game folder, as `Play.bat` does, and prints `@pid`.

Lines:

| Line | Meaning |
|---|---|
| `@tvcs 1 <version>` | protocol 1, installer version; always first |
| `@disc <ID or -> <ok, unsupported, not-tvc, not-wii, unreadable, nkit, split, needs-tools> <text>` | what the disc is |
| `@log <file>` | the build log (`install.log`) |
| `@step <id> <text>` | `tools`, `source`, `vcruntime`, `disc`, `check`, `translate`, `compile`, `setup` (`@phase` is finer) |
| `@progress <0.000 to 1.000, or -1>` | overall progress (weighted by phase during a build); -1 when it cannot be told |
| `@phase <id> <0.000 to 1.000> <elapsed s> <eta s, or -1>` | the build's phase, its own progress, seconds since the build started, seconds left (-1: still estimating); about twice a second. Older installers do not send it; readers ignore lines they do not know |
| `@times <phase> <s> s (<share>%), ... total <s> s[; predicted at 1:00: <s> s (<error>%)]` | once, when a build ends: what each phase took |
| `@detail <text>` | what is happening now (the file being compiled) |
| `@done <game folder>` | finished; the folder with `tvc.exe` |
| `@pid <pid>`, `@exit <code>` | `--play` (`@exit` with `--wait`) |
| `@error <code> <text>` | `usage`, `disc-unsupported`, `disc-not-tvc`, `disc-not-wii`, `disc-unreadable`, `no-data`, `no-tools`, `folder`, `build`, `cancelled`, `not-installed`, `start`, `vcruntime` |

Exit codes: 0 done, 1 error, 2 usage, 3 cancelled. Nothing of the game is in the installer or downloaded by it: the
game is always built from the player's own disc.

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

### Merge of upstream v0.4.2 (f323b74, 2026-12-07)

What upstream brought: own guest-thread stack switching (`fib_switch`, c3b0776) and snapshots (`st_save` / `st_load`,
`TVC_RBTEST`), GGPO-style rollback netplay, the in-game online lobby (`lobby.cpp`, F2 or the main-menu entry renamed
ONLINE ROLLBACK), GX display lists copied at call time (bebcd41) and the GX safety net, the Vulkan TDR fix, the launcher
stub, the power-throttling opt-out + high-resolution 1 ms tick.

Conflicts (10 files) and how they were resolved:

| File | Resolution |
|---|---|
| `runtime/os.c` | upstream's thread switching and `hook_OSCreateThread` (stack reuse) taken; the fork's Win32-fiber version of #7 dropped. `is_idle` keeps `g_region->idle` (NTSC-U/JP). The fork's `rt_sleep1` (waitable timer, PR #3) removed: upstream's `tick_sleep` + power-throttling opt-out do the same. `det_events` is upstream's (netplay slow-down cap). |
| `runtime/runtime.c` | one power-throttling opt-out (upstream's, inline in `main`); the fork's `rt_no_throttle` removed. Kept from the fork: `TVC_MODELOG` (region mode struct), the PGO profile writer (`TVC_PGO_GEN`), `region_init`. Upstream's `ultimo_log.txt` and `[au]`/`[wd]` watchdog lines taken. |
| `runtime/gx.c` | upstream's display-list copy moved into `dl_track()`, called for every byte that reaches the ring (also after a held det BP byte), so its ring positions stay right with the det stamp op `0x01` in the stream; `wgp_sh`/`wgp_s5` kept; `run_ok()` (GX safety net lookahead) knows op `0x01` in det mode. The EFB stamp is now a CPU-side counter `det_ec`; `gx_state` (snapshots) also saves `det_held`, `det_bpm`, `det_4b`, `det_ec`. |
| `runtime/render.c` | the det `efb_lookup` / `efb_det_next` kept, plus upstream's `g_wfc_seen` / `g_wfc_cnt`. |
| `runtime/net.c` | upstream's file, the ~30 English strings re-applied, and the save path from the disc's game ID (`sf_init`, `ios_title_dir`) instead of the hard-coded `53544b50`. |
| `tools/installer.cpp` | the fork's file with upstream's launcher changes ported and translated (PLAY / Update / Uninstall / Open folder / HD videos, new-version check on `GH_REPO`, HD-videos checkbox, stub copy retries, `-DCMAKE_SUPPRESS_REGENERATION=ON`). `play()` uses `game\DATA\sys` or the old `juego\DATA\sys`. Shortcuts: desktop / Start menu open the launcher, `TvC Stars (direct, no launcher)` runs `Play.bat`. |
| `runtime/si.c` (no conflict, fork change in the merge) | the `TVC_INPUT` / `TVC_INPUT2` script position moved to file scope and saved in `si_state`: without it upstream's `TVC_RBTEST` rolls the game back but not the scripted input, so a scripted run diverges at the first rollback after input starts (seen at f=780). |
| `tools/emit.py` | the fork's codegen (`RC_RESTRICT`, `MEMBASE`) and its own `hook` emission; upstream's identical hook emission dropped. |
| `CMakeLists.txt` | both file lists (`region.c` + `lobby.cpp`). |
| `README.md` | upstream's Spanish online section and version line in the Spanish part, translated into the English part. |
| `paquete/LEEME.txt` | modify/delete: upstream's text applied in English to `package/README.txt`; `paquete/` stays deleted. |

Region items (upstream added PAL-only addresses; `runtime/region.c` now has them per region):

| PAL | NTSC-U | NTSC-J | Use |
|---|---|---|---|
| `0x804770A4` | `0x80476CA4` | `0x80472B24` | main-menu object pointer (`si.c`, cursor id at +0x224) |
| `0x80428F18` | `0x80428B18` | `0x80424998` | word printed by the `TVC_INPUT` `M` dump (debug) |
| label hashes `LBL_SRC` / `LBL_WFC` | same as PAL (checked: an NTSC-U texture dump of the main menu has the same six source labels, and the WFC label was replaced) | none (0): the labels are Japanese text, the English letters cannot be cut from them | ONLINE ROLLBACK label (`hires.c`) |

The data addresses were mapped through nearby `lis`/`addi` references with `tools/regionmap.py` (constant offset
-0x400 for NTSC-U and -0x4580 for NTSC-J in that area, as for the mode struct). A region with `lbl_wfc = 0` does not
rename the label and logs `[region] ... open the online lobby with F2`; F2 opens the lobby in every region (all of this only with `TVC_UPSTREAM_ONLINE=ON`, see above).

### Merge of upstream v0.4.3 (5f1c52a, 2026-12-07)

What upstream brought: `rb->kick` (fb7e85c), an optional back-end call made in `r_copy` after the screenshot block and
before the pacer's wait: Vulkan submits the finished frame there (the present barrier included, `vk_swap` then only
presents; `TVC_GPULATE=1` logs how many frames were not done on the GPU at present time), OpenGL `glFlush`, Direct3D 11
`Flush`. `TVC_NOKICK=1` turns it off. One conflict: `README.md`'s version lines (the fork's wording kept, 0.4.3 in
both parts); upstream's `tools/instalador.cpp` version bump went to `tools/installer.cpp` by git's rename detection.
Rollback branches: the kick runs only where the swap follows in the same `r_copy` (not with split det GX, whose swap is
deferred to `r_swap_deferred`).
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
| `README.md` | the file is bilingual in the fork (English part + upstream's Spanish text). Upstream README changes always conflict: apply them to the Spanish part and translate them into the English part. |
| `.gitignore` | `game/` and `screenshots/` lines. |
| `runtime/menu.cpp` | (UI commit) the label / help / value string tables and key hints. A new upstream option adds a row to `label_of()` and `help_of()`: translate it. |
| `runtime/net.c` | (only built with `TVC_UPSTREAM_ONLINE=ON`) (UI commit) the `printf` / `fail()` / `MessageBoxA` lines; most are long one-liners, so any upstream change to the online code there conflicts. Easiest: take upstream's file, re-apply the strings (list in the v0.4.2 merge commit) and `sf_init()`. |
| `runtime/lobby.cpp` | (only built with `TVC_UPSTREAM_ONLINE=ON`) (UI) every `L"..."` the player sees; re-translate upstream's new lines. |
| `runtime/gx.c`, `runtime/render.c` | PR #4 (det EFB stamp) sits in `wgp_push` / `efb_lookup`; any upstream change to the FIFO write path conflicts. Keep `dl_track()` before every ring write. |
| `runtime/os.c`, `runtime/runtime.c` | `g_region` lookups (`is_idle`, `TVC_MODELOG`) and the PGO writer next to upstream's scheduling / pacing code. |
| `runtime/si.c`, `runtime/hires.c` | upstream adds raw PAL addresses / texture hashes here; move each into `Region` (`region.h` / `region.c`). |
| `tools/installer.cpp` | (UI commit) almost every status / error line; upstream wording changes conflict line by line. |
| `dist/*.txt`, `package/README.txt`, `.bat` echo lines | (UI commit) translated text; re-translate upstream's new lines. |

The rename and the UI translation are separate commits so either can be dropped or redone on its own. When merging,
resolve a conflict in a translated line by taking upstream's new code and translating its new strings again.

After a merge, check for new Spanish path names (the `juego` / `herramientas` / `fuente` / `trabajo` / `LEEME` /
`Jugar` / `Mejorar` hits in the fallback code of the `.bat` files and `tools/installer.cpp` are expected):

```powershell
git grep -n -E 'juego[\\/]|Jugar[_.]|capturas[\\/"]|herramientas|fuente[\\/"]|trabajo|paquete/|LEEME|Mejorar_|instalador\.cpp|instalacion\.log|Juegos[\\/]' -- ':!docs/FORK.md'
```
