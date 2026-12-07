TATSUNOKO VS. CAPCOM - native PC port
=====================================

PLAY
  Double-click Play.bat.

CONTROLLERS
  DualSense / DualShock 4, Xbox and Switch Pro work out of the box (no extra programs).
  Layout like the Wii Classic Controller:
    Square / X / Y(Switch)    = Light attack
    Triangle / Y / X(Switch)  = Medium attack
    Circle / B / A(Switch)    = Heavy attack  (OK in menus)
    Cross / A / B(Switch)     = Partner / switch  (Back in menus)
    R1 / RB / R  = L+M+H      L2 / LT / ZL = Heavy attack      L1 / LB / L = Taunt
  Menu icons follow the connected controller (tvc.ini: pads=auto|ps|xbox|switch).
  If you change the buttons inside the game, "DEFAULT SETTINGS" goes back to this layout.

  Keyboard P1: arrows, A S D F (attacks), Q W E, Enter = Start.
  Keyboard P2: numeric keypad.

OPTIONS MENU
  F1 (or the controller's Select/View/Create button) opens the menu: resolution, fullscreen,
  antialiasing, filters, language, etc. The game pauses while it is open.

SCREENSHOTS
  F12 saves a screenshot in the screenshots folder.

HD TEXTURES
  Dolphin packs go in the textures folder.

144/165 Hz DISPLAYS
  refresh=1 (default) switches the display to 120 Hz while you play so it runs smoothly.
  If Windows is already at 60/120/240 Hz nothing is changed.

STUTTERING
  Play with Play_Diagnostics.bat; it writes diag.txt with performance information.

FILES
  tvc.ini       settings (can be edited with Notepad)
  game\DATA     game data
  game\nand     save data
  (older installs use the juego folder; it is still used when there is no game folder)