TrueLove — Windows port (unofficial) 0.1.37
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
Resumo em portugues
-------------------
Port nativo do True Love (1995) para Windows, mesmo motor do
port Linux. Nenhum arquivo do jogo acompanha o pacote: copie
os seus arquivos legitimos (DATE, DATG, MRS, MIDI, EFF) para a
pasta "gamefiles" e clique duas vezes em TrueLove.exe. O
seletor oferece English / Portugues (BR) / Deutsch; a traducao
PT-BR propria ja vem incluida. Nao copie SAVE/END: o save
nasce em %APPDATA%\TrueLove na primeira execucao e so e
escrito la; os originais nunca sao alterados. Controles:
mouse clica e avanca o dialogo, clique direito cancela/abre o
menu, Enter/Espaco confirma, Esc cancela, Ctrl+Q sai, F11
tela cheia, M mudo. Musica MIDI pelo sintetizador FM/OPL
proprio do port, sem soundfont. O executavel nao e assinado:
o SmartScreen pode avisar na primeira execucao.
