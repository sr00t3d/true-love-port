TrueLove — Windows port (unofficial) 0.1.38
==========================================

A native Windows reimplementation of the 1995 visual novel
True Love engine. No emulator, no Wine. Linux port by
Percio Castelo; this is the same engine compiled for Windows.

NO GAME DATA IS INCLUDED. You must supply the original game
files from your own legitimate copy.

How to play
-----------
1. Copy your own game files into the "gamefiles" folder:
       DATE   DATG   MRS   MIDI   EFF
   (DATE = English script, DATG = German script. Portuguese
   (BR) uses the translation included in lang\pt-br-propria.)
   The files may also sit next to TrueLove.exe instead.
2. Double-click TrueLove.exe.
3. Pick a language on the selector (English / Portugues (BR) /
   Deutsch, depending on the files present). It remembers
   your last choice.

Do NOT copy SAVE or END: your save is created by the game on
first run in  %APPDATA%\TrueLove  (SAVE, END, language.txt)
and only written there. Your original files are never modified.

Controls
--------
- Mouse: click options, advance dialogue; right-click cancels /
  opens the menu where the script allows it.
- Enter / Space: confirm.  Esc: cancel.  Ctrl+Q: quit.
- F11: fullscreen.  M: mute.

Sound
-----
Music is MIDI rendered by the port's built-in FM/OPL-style
synth (a class approximation of 1995 sound-card FM; the
original only called the Windows MCI sequencer, so there is
no single exact 1995 timbre). No soundfont is included or
needed. Sound effects are the original WAV effects via
SDL2_mixer.

Command line (optional): TrueLove.exe --help
  --game-dir DIR, --language en|de|pt-br, --fullscreen,
  --volume 0-100, --mute, --timbre fm-opl|modelo|auto

This build is unsigned: Windows SmartScreen may warn on first
run ("More info" -> "Run anyway"). SDL2.dll and
SDL2_mixer.dll must stay next to TrueLove.exe.

Legal: unofficial fan port, not affiliated with the game's
rights holders. The included PT-BR translation is a derivative
work of the original script; rights over the original text
belong to its holders (see the project NOTICE).

----------------------------------------------------------------
Summary
-------
Native Windows port of True Love (1995), same engine as the
Linux port. No game file ships with the package: copy your own
legitimate files (DATE, DATG, MRS, MIDI, EFF) into the
"gamefiles" folder and double-click TrueLove.exe. The selector
offers English / Portugues (BR) / Deutsch; the own PT-BR
translation is already included. Do not copy SAVE/END: the save
is born in %APPDATA%\TrueLove on first run and is only written
there; the originals are never modified. Controls: the mouse
clicks and advances the dialogue, right-click cancels/opens the
menu, Enter/Space confirms, Esc cancels, Ctrl+Q quits, F11
fullscreen, M mute. MIDI music through the port's own FM/OPL
synth, no soundfont. The executable is not signed: SmartScreen
may warn on first run.
