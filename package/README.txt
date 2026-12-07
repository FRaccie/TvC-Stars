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
   "Update" and "Uninstall" are in the same installer and in
   Start -> TvC Stars -> "Update or uninstall TvC Stars".

2. PLAY
   "TvC Stars" shortcut on the desktop (or folder TvC_Stars -> Play.bat).
   F1 = options menu, F11 = fullscreen, F12 = screenshot.

3. PLAY ONLINE (against a friend)
   "TvC Stars Online" shortcut (or TvC_Stars -> Play_Online.bat)
   - One player chooses "Host a match" and gives the room code to the other.
   - The other chooses "Join" and types the code.
   Both of you need the same version installed (and the same region
   of the game).
   If your opponent cannot connect, the host must enable UPnP on the
   router or forward UDP port 7777 to their PC.

4. OPTIONAL: HIGH-QUALITY VIDEOS
   "Enhance_Videos.bat" AI-upscales the game videos (needs a modern
   graphics card, 30-90 minutes). In the game, F9 switches between the
   enhanced and the original video.

Included tools (all free): LLVM/Clang (llvm-mingw), CMake, Ninja, Python,
DolphinTool (Dolphin Emulator, GPLv2), FFmpeg (GPL), Real-ESRGAN ncnn (BSD).
Their licenses are in the tools folder.