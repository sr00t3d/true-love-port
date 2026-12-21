# True Love: native port (Linux, Windows, PS3 and PS4)

A clean-room native port of the 1995 visual novel *True Love*
(`T_LOVE95.EXE`), built by reverse engineering the original executable
and reimplementing its engine in C++17. No emulator, no Wine: the
original script bytecode runs on a reimplemented virtual machine, with
native rendering, input and audio. The same core runs on four
platforms, **Linux**, **Windows**, **PlayStation 3** and
**PlayStation 4**, at version **0.1.37**.

> **No game data is included.** This repository contains only the port
> source code. You must supply the original game files from your own
> legitimate copy. See [Legal](#legal).

*Resumo em português no fim deste README.*

Project page: [English](https://perciocastelo.com.br/projetos/en/truelove-port.html) · [Português](https://perciocastelo.com.br/projetos/br/truelove-port.html)

## Gameplay video

https://github.com/user-attachments/assets/264acddc-463e-4d00-becf-257e7bd012f0

Language selector, new game, opening, schedule, shopping, a
blackjack hand, end of day and the music room, played with mouse
input, in English and with audio (3:29, about 8 MB). The same file
is in the repository at
[`docs/media/truelove_gameplay_en.mp4`](https://github.com/sr00t3d/true-love-port/raw/main/docs/media/truelove_gameplay_en.mp4)
if you want to download it.

## Start here: playing without building anything

You need **your own legitimate copy of the original game files**
(`DATE`, `DATG`, `MRS`, `MIDI` and `EFF`). Nothing from the game is
included here or in the files below, for copyright reasons: each one
asks where your copy is, checks the files by size and SHA-256, and
stops with a clear error if anything is missing or does not match.
Nothing is downloaded and nothing is sent anywhere. The game is easy
to find preserved on the Internet Archive:
[True Love (Windows)](https://archive.org/details/truelovewin).
A quick Google search also turns it up easily.

Three ready-made files do the work for you. They are in the
**root of this repository**, right next to this README (sources and
full instructions in [`distribuicao/`](distribuicao/README.md)):

| You are on | File | What it does |
|---|---|---|
| Linux | [`TrueLove-Linux-instalar.sh`](TrueLove-Linux-instalar.sh) | Builds a ready-to-play folder with your game files, a `jogar-truelove.sh` launcher and a menu shortcut. No sudo. |
| Windows, want PS3/PS4 | [`TrueLove-Converter-Pkg-PS3-PS4.exe`](TrueLove-Converter-Pkg-PS3-PS4.exe) | Double-click, choose `1` (PS3) or `2` (PS4), point at your game folder: it generates the `.pkg` on your computer, with your game files inside the package it creates. Nothing to install. |
| Windows | [`TrueLove-Atualizar-Engine-Windows.exe`](TrueLove-Atualizar-Engine-Windows.exe) | Builds the `TrueLove-Nova` folder with the new engine, the PT-BR translation and your game files in `gamefiles\`, ready for double-click. |

Step by step:

1. Keep the folder with your original game files at hand.
2. Run the file for your platform from the table above.
3. Point it at that folder when asked (and at where the result
   should go). If a file is missing or is not the expected one, it
   tells you and stops. It never downloads the game.
4. Play: on Linux use the **TrueLove** menu shortcut or
   `jogar-truelove.sh`; on Windows double-click `TrueLove.exe`
   inside `TrueLove-Nova`; on PS3/PS4 install the generated `.pkg`
   on the unlocked console (HEN/CFW on PS3, GoldHEN on PS4) or in
   the emulator.
5. On opening, choose English, Português (BR) or Deutsch. The
   Portuguese translation made for this port is included; German
   uses the `DATG` from your copy.

Where your save lives (it is never shipped with the game and never
overwritten by installing or updating): Linux
`~/.local/share/truelove`, Windows `%APPDATA%\TrueLove`, PS3
`USRDIR/save/` on the console, PS4 `/data/truelove/save/` (or the
USB equivalent). Your original files are never modified.

Platform details: [Windows](windows/README.md) ·
[PS3](ps3/README.md) · [PS4](ps4/README.md) ·
[distribution files](distribuicao/README.md) ·
[PT-BR translation](lang/pt-br-propria/README.md).

What is tested, and what is not: the Linux installer, the Windows
build and both `.exe` files, and the PS3/PS4 `.pkg` files generated
by the converter are tested in a clean Windows 11 virtual machine
and in the RPCS3/shadPS4 emulators (language selector, title, name
entry, opening, schedule in English and Portuguese, SYSTEM
save/load, main menu). **Real PS3/PS4 hardware and SmartScreen
behaviour for a downloaded unsigned executable remain unproven**.
Emulators and the VM are test benches, not the consoles. See [Known limitations](#known-limitations).

## What was reverse engineered

- **Script VM**, the game's bytecode ISA (~100 opcodes) mapped from
  the executable: control flow, member switching, encoded records
  (XOR/ROR-2/NOT logical buffer), choice windows, save/load opcodes,
  and the dispatcher's turn-end pacing, audited opcode by opcode.
- **Containers**, `DATE`/`DATG` script archives (118 members each),
  `MRS` sprite archive (299 sprites, indexed palette, FX animation
  records), `MIDI` and `EFF` (WAV effects) archives.
- **Rendering**, five indexed display surfaces, palette-indexed
  blits with transparent-index copies, effect steppers (wipes,
  dissolves, interlace), FX blink animation, and the window text
  mini-ISA, reproduced in a 640×400 framebuffer presented letterboxed
  by SDL2. Title screen measured pixel-identical to the original
  running under Wine; in-game scenes above 98.9%.
- **Audio**, MIDI playback (the files carry a header quirk: 18 tracks
  declared, 19 chunks present) streamed chunk by chunk from a
  background producer thread, so music starts in a few
  milliseconds instead of after the whole track renders (0.1.32),
  through an optional system GM soundfont via libfluidsynth, a
  built-in model synth fallback, or an opt-in 2-operator FM
  synth in OPL3 style (`--timbre fm-opl`, a class approximation
  of 1995 sound-card FM, see Known limitations); WAV sound
  effects via SDL2_mixer.
- **Save system**, the 9-slot `SAVE`/`END` format, autosaves,
  atomic writes with backup, player state kept outside the game
  directory (`~/.local/share/truelove`) so originals are never
  written.

The port was validated by playing it end to end in automated
background sessions: a full route from July 1 to September 30 through
to the ending credits, save/load in all six menu slots, SYSTEM
options, and the CG and MUSIC rooms in full. That covers the route, and it is not a claim of perfect
fidelity. See
[Known limitations](#known-limitations).

## Screenshots

Captured from this port running on Linux, in English, at 1280x800
(2x integer scale of the original 640x400 frame). Screenshots show
the port only; no game files are included in this repository, and
you still supply your own legitimate copy (see [Legal](#legal)).

| | |
|---|---|
| ![Title menu](docs/media/02_title_menu_en.png) | ![Opening dialogue](docs/media/06_opening_name_en.png) |
| Title menu | Opening dialogue (protagonist in warm yellow) |
| ![Room and main menu](docs/media/07_room_menu_en.png) | ![Daily schedule](docs/media/08_agenda_en.png) |
| Room and main menu | Daily schedule (agenda) |
| ![Music room](docs/media/14_music_room_en.png) | ![Blackjack](docs/media/17_blackjack_win_en.png) |
| Music room | Back-streets blackjack |

More screenshots (language selector, name entry, calendar, CG room
and the rest of the route) are in
[`docs/media/`](docs/media/).

## Requirements (building the Linux version from source)

- Linux, CMake 3.10+, a C++17 compiler
- SDL2 (window, input, presentation)
- SDL2_mixer (optional; without it the game runs silent)
- libfluidsynth + a system GM soundfont (optional; without them a
  built-in model synth is used). Arch/CachyOS:
  `pacman -S soundfont-fluid`; Debian/Ubuntu:
  `apt install fluid-soundfont-gm` plus the libfluidsynth
  development package to build the support.
- Your own copy of the original game files (`DATE`, `DATG`, `MRS`,
  `MIDI`, `EFF`, `SAVE`, `END`)

## Build

```bash
cmake -S . -B build
cmake --build build -j2
```

This builds `truelove` (the game), `truelove_dat_inspect` (script
inspector) and `truelove_vm_selftest`.

## Play

```bash
./build/truelove --game-dir /path/to/your/game/files
```

On interactive startup a language selector appears before boot
(English / Português (BR) / Deutsch, depending on what is
available); it remembers your last choice. `--language en|de|pt-br`
skips the selector, `--no-selector` reuses the last choice.

English uses the original `DATE`, German the original `DATG`, 
originals are never modified. The Brazilian Portuguese translation
made for this port **is included in the distribution** (there is
no other usable translation, the old SekaiVN one is outdated and
buggy, and it is not included):

```
lang/
  pt-br-propria/
    Datebr     the port's own PT-BR translation, included here
```

Portuguese works out of the box: the selector finds the bundled
`lang/pt-br-propria/Datebr` relative to the executable (tarball
and AppImage), or in the game directory when present there. A
different translation can still be referenced without copying or
renaming anything: place it at `lang/pt-br/Datebr` inside the
game directory, or point `--translation-dir` at its folder
(e.g. `--translation-dir lang/pt-br` for the old SekaiVN file,
which is never distributed here).
The included translation is a derivative work of the original
script: rights over the original text belong to its holders,
this project is not affiliated with them, and the translation is
**not** covered by the port's MIT license, see
[`NOTICE`](NOTICE). Latin-1 accents are rendered by the embedded
font, and panel labels are translated by a display overlay.
Since 0.1.36 the 229 lines that had to be shortened to fit the
original script bodies are shown in full by a display-only layer
keyed by member+pc and checked against the shortened text: the
script file, saves (absolute PCs), placeholders, speaker and
coordinates are untouched, and English/German/other translations
never trigger it.

### Controls

- Mouse: click options, advance dialogue; right-click cancels / opens
  the menu where the script allows it
- Enter / Space: confirm · Esc: cancel · Ctrl+Q: quit
- F11: fullscreen · M: mute
- Options: `--fullscreen`, `--integer-scale`, `--volume 0-100`,
  `--mute`, `--soundfont PATH|none`,
  `--timbre auto|soundfont|modelo|fm-opl`, `--help`

Player state (saves, language choice) lives in
`~/.local/share/truelove`, seeded once from your originals and never
overwritten by installation or updates.

## Tests

```bash
python3 tools/run_all_tests.py
```

Builds and runs the full suite: synthetic-fixture tests for the VM,
UI, rendering, audio, save service and the playable app, plus a
regression sweep over the script archives. Cases that need the
original game files are skipped explicitly (with a warning) when
they are absent, a skip is never counted as a pass. All fixtures in
`tests/` are synthetic; generators live in `tools/make_*_fixtures.py`.

## Known limitations

- There is no single exact 1995 MIDI timbre to reproduce: the
  original only called the Windows MCI sequencer
  (`mciSendCommandA`/`midiOutGetDevCapsA` are its only MIDI
  imports), so the sound belonged to each player's
  mapper/driver/hardware, OPL FM on most 1995 cards, wavetable
  with a daughterboard/module, Microsoft GS Wavetable from
  Windows 98 (a licensed asset, not included). Options here:
  a system GM soundfont via libfluidsynth, the built-in model
  synth, or `--timbre fm-opl`, a 2-operator FM class
  approximation with original parameters (not the Windows 95
  FM driver bank, not register-level YMF262 emulation). The
  default is unchanged (`auto`); `--soundfont PATH|none` and
  `--timbre auto|soundfont|modelo|fm-opl` choose.
- The mouse cursor is the system cursor, which matches the original
  (the engine's custom-cursor opcodes are unused by this game).
- The schedule calendar (July/August/September, weekdays and
  school events) is translated in Portuguese since 0.1.35,
  drawn by the port over the presented frame like the other
  panel labels. Since 0.1.37 five legible scene signs in
  perspective are also translated (hotel front MG100, CG050
  banner, BG060 card, warped by homography with a sign-colour
  mask) and so is the back-streets blackjack table
  (PONTOS/VENCEU!/PERDEU/EMPATE; the draw label has no captured
  drawn game yet). Illegible lettering, cut hiragana and
  licence plates stay as drawn.
- Transition effects animate phase by phase since 0.1.34 (one
  phase per >17 ms display tick, as in the original), with a
  byte-identical final frame; intermediate phases are measured
  by copied-pixel fraction, not pixel-compared against the
  original frame by frame. (The window shake does move the SDL
  window since 0.1.33, restoring the exact previous position;
  the original re-centered it.)
- The embedded font is a legibility choice (Open Sans Condensed
  SemiBold), not the exact Windows 95 font mapper result; dialogue
  reflows accordingly.
- One full route to one ending was played end to end; other routes
  and endings are covered by the script sweep and scene tests, not
  by full playthroughs.
- Windows is proven in a clean Windows 11 virtual machine
  (selector, title, name, opening, schedule EN/PT, SYSTEM
  save/load, FM/OPL audio path, state in `%APPDATA%\TrueLove`);
  a real Windows machine, real audio/video drivers, SmartScreen
  and antivirus facing an unsigned downloaded executable,
  performance, is still unproven. The executable is not signed.
  macOS is untested.
- PS3 and PS4 are proven only on the emulator benches (RPCS3 and
  shadPS4). Real hardware, installing the `.pkg` via HEN/CFW or
  GoldHEN, physical controllers and touchpad, picture and sound on
  a TV, performance, USB/`/data` behaviour, suspend/resume, is
  unproven until it runs on the consoles themselves.

Maintenance notes, compatibility matrix and support policy:
[`docs/MAINTENANCE.md`](docs/MAINTENANCE.md). Version history:
[`CHANGELOG.md`](CHANGELOG.md).

## Method and AI assistance

This port was directed by Percio Castelo: project direction,
technical decisions, playtesting and final approval were his. AI
systems assisted with decompilation analysis, implementation,
testing and translation under that direction; claims were checked
against the executable, script corpus, automated tests, captures
and hashes before being accepted.

AI assistance declared by the author:

- Gemini Hydrogen
- OpenCode with GLM 5.3 Flash
- OpenCode with Hy4
- Muse
- Google Colab (DeepSeek)
- Google Colab (GLM 5.3)

The author also declares that the initial decompilation was done
entirely through OpenCode with GLM 5.3 Fast Flash. The lab records
confirm OpenCode sessions, a GLM session model, REA/Ghidra static
analysis, Wine/Xvfb dynamic validation, Python analysis scripts,
and Colab-hosted Qwen3-Coder work; the current OpenCode
configuration also lists `opencode/glm-5.3-flash-free`. The records
do not independently confirm every model name above, or that the
initial decompilation was entirely the declared model, so those
specifics are author-declared rather than independently verified.

The reverse-engineering tools came from the author's REA package
and workflow, as declared by him; the lab records use REA for that
consolidated reverse-engineering work and specifically show
Ghidra, Wine/Xvfb and the project's Python analysis tools. No game
data is included here: use your own legitimate copy, and this
unofficial project is not affiliated with the rights holders.

## Legal

The port source code is MIT licensed, Copyright (c) 2026
Percio Castelo. The MIT license covers **only this port's code**
(VM, services, app, inspector, tools, tests and synthetic
fixtures). It grants no rights over the original game, its files,
images, music or text, none of which are included here. Rights to
the original game belong to their respective holders; this is an
unofficial preservation project and is not affiliated with them.
Third-party components keep their own licenses (SDL2/SDL2_mixer
zlib, embedded Open Sans glyphs SIL OFL 1.1, optional libfluidsynth
LGPL-2.1-or-later, optional system soundfont not included), see
[`LICENSE`](LICENSE), [`NOTICE`](NOTICE) and
[`THIRD_PARTY/`](THIRD_PARTY/).

---

## Resumo em português

Página do projeto: [perciocastelo.com.br/projetos/br/truelove-port.html](https://perciocastelo.com.br/projetos/br/truelove-port.html)

Port nativo do visual novel *True Love* (1995) para **Linux,
Windows, PS3 e PS4** (versão 0.1.37, mesmo núcleo), feito por
engenharia reversa do executável original: VM de script própria,
renderização fiel às superfícies indexadas do original, áudio
MIDI/EFF, sistema de save compatível, controle como padrão nos
consoles e seletor de idiomas na abertura (inglês, alemão e
português brasileiro). A tradução PT-BR própria feita para este
port **acompanha a distribuição** (a tradução antiga da SekaiVN é
velha e bugada e não acompanha). **Nenhum arquivo do jogo acompanha este
repositório**: você usa a sua cópia legítima (`DATE`, `DATG`,
`MRS`, `MIDI`, `EFF`), por direitos autorais. O jogo é facilmente
encontrado preservado no archive.org:
[True Love (Windows)](https://archive.org/details/truelovewin).
Pesquisando no Google também acha fácil.

Jeito fácil, sem compilar nada (detalhe em
[`distribuicao/`](distribuicao/README.md)): no Linux rode
`TrueLove-Linux-instalar.sh`; no Windows,
`TrueLove-Atualizar-Engine-Windows.exe` monta a pasta da engine
nova pronta para duplo clique e
`TrueLove-Converter-Pkg-PS3-PS4.exe` gera o `.pkg` de PS3 ou PS4
com os seus arquivos. Os três conferem a sua cópia por tamanho e
SHA-256 e param com erro claro se faltar algo; nada é baixado nem
enviado. O save nasce fora da pasta do jogo
(`~/.local/share/truelove` no Linux, `%APPDATA%\TrueLove` no
Windows, no console no PS3/PS4) e nunca é apagado ao instalar ou
atualizar; os seus originais nunca são modificados.

Testado: instalador Linux e jogo aberto do resultado; Windows e
os dois `.exe` numa VM Windows 11 limpa (seletor, título, nome,
abertura, agenda EN/PT, save/load); pkg PS3 do conversor
instalado e iniciado no RPCS3; pkg PS4 do
conversor extraído e iniciado no shadPS4 até o menu principal.
**Hardware real de PS3/PS4 e SmartScreen em download seguem sem
prova.** O código do port é MIT (Copyright Percio Castelo); a
tradução é obra derivada do texto original, cujos direitos
pertencem aos seus detentores, sem afiliação, e não está sob a
MIT. Build e uso nos comandos acima; limites honestos na seção
*Known limitations*.

## AppImage

For most Linux players the installer above
(`TrueLove-Linux-instalar.sh`) is the easier path. The raw
`TrueLove-0.1.37-x86_64.AppImage` is a single-file build: put it in
the same folder as your own game files (DATE, DATG, MRS, MIDI, EFF,
SAVE, END) and run it, or point it at the folder:

```bash
./TrueLove-0.1.37-x86_64.AppImage
./TrueLove-0.1.37-x86_64.AppImage --game-dir /path/to/game
```

No game assets or soundfont are inside the AppImage. The port's
own PT-BR translation is embedded
(`usr/share/truelove/lang/pt-br-propria/Datebr`), so Portuguese works without hunting for an
external file; a translation in `lang/pt-br-propria/` or
`lang/pt-br/` next to the game files is still detected first by
the language selector. Packaging lives in
`packaging/appimage/`.

Em português: coloque o AppImage na mesma pasta dos arquivos do
jogo e execute, ou use `--game-dir`. Nenhum asset do jogo vai
dentro do AppImage; a tradução PT-BR própria vai embutida.

The AppImage icon is extracted statically from your own
`T_LOVE95.EXE` at build time (`packaging/appimage/extract_icon.py`);
the icon itself is a game asset and is not in this repository.

Dialogue text is normalized at display time (spacing around
punctuation, no padding holes in choices, clipped to the text
box). The protagonist's lines are shown in warm yellow and NPC
lines in white, using the speaker id carried by the script's
window text stream; narration and prompts stay white.
