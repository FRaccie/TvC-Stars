TvC Stars - native PC port of Tatsunoko vs. Capcom: Ultimate All-Stars
======================================================================

This package does NOT include the game. You need your own original copy
(European STKP08, American STKE08 or Japanese STKJ08 version) as an ISO,
RVZ or WBFS file.

1. INSTALL
   Open "TvC_Stars_Installer.exe", choose your copy of the game (or drag it
   onto the window) and the folder, and press INSTALL. It takes 10-25 minutes:
   it extracts the game, translates it and compiles it on your PC.
   Nothing else needs to be installed: everything is included.
   "Update" and "Uninstall" are in the game's launcher.

2. PLAY
   The "TvC Stars" shortcut on the desktop opens the launcher: PLAY,
   Update (tells you when there is a new version), Uninstall and links.
   To start without the launcher: folder TvC_Stars -> Play.bat.
   F1 = options menu, F11 = fullscreen, F12 = screenshot.

3. PLAY ONLINE WITH ROLLBACK (against a friend)
   In the game's main menu choose "ONLINE ROLLBACK".
   - One player chooses "Create match": the window shows room codes.
   - The other chooses "Join with code" and types one (keyboard or Ctrl+V).
   - If it does not connect over the internet, the joining player's screen
     shows a "reply code": the player who created the match presses OK
     and types it.
   - In "Name" you can set your nickname (your opponent will see it).
   Once connected, both games restart in online mode.
   Both of you need the same version installed (and the same region
   of the game).
   If you still cannot connect: both install Radmin VPN (free), join the
   same network and use the code marked "(Radmin VPN)". Hamachi or
   ZeroTier also work, or forward UDP port 7777 on the router of the
   player who creates the match.
   The first time you create a match, Windows asks for firewall
   permission: allow it.

4. OPTIONAL: HIGH-QUALITY VIDEOS
   "Enhance_Videos.bat" AI-upscales the game videos (needs a modern
   graphics card, 30-90 minutes). In the game, F9 switches between the
   enhanced and the original video.

Included tools (all free): LLVM/Clang (llvm-mingw), CMake, Ninja, Python,
DolphinTool (Dolphin Emulator, GPLv2), FFmpeg (GPL), Real-ESRGAN ncnn (BSD).
Their licenses are in the tools folder.