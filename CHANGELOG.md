# Changelog

## 0.1.38

- PS4 tested on real base-model hardware (GoldHEN console,
  installed through the Package Installer): the system splash is
  now dismissed by the app, the audio port opens as the system
  user when the initial user fails, frames are staged in cached
  RAM and copied to the VideoOut buffer with one memcpy (per-pixel
  writes into direct memory measured 43 ms/frame on hardware),
  buffers are 1280x720, presentation is paced just over vsync so
  the flip queue does not add cursor latency, the analogue cursor
  is faster, and all resources are decoded up front so the
  opening animation does not hitch on demand. Measured on
  hardware: about 59 fps, present 4-6 ms/frame, a small residual
  hitch in the opening animation. A debug log is written to
  /data/truelove/ps4-debug.log.

## 0.1.37

- Scene signs in perspective are now translated in Portuguese:
  five legible signs are redrawn warped by homography over the
  presented frame (Portuguese only, English byte-identical,
  0 px changed outside the signs) — the hotel front MG100
  (DESCANSO/PERNOITE, PRESENTES, LOJA DA MANIA; the HOTEL arch
  and logos stay as brand marks), the diagonal CG050 banner
  (PROMOÇÃO, masked so the character's hair is untouched) and
  the BG060 card (CARTÃO). Detection is scene tracking plus
  measured pixel probes, and a sign-colour mask guarantees only
  sign pixels are painted. Illegible lettering (MG091), cut
  hiragana (EG040) and licence plates (IG030/BG050) stay as
  drawn, with the reason recorded.
- The back-streets blackjack table (SHOP member, reached by the
  legitimate SHOPPING → back streets → play a game route) is
  translated: WIN POINT becomes PONTOS and the TRUMP2 balloons
  WIN!/LOSE/DRAW become VENCEU!/PERDEU/EMPATE, detected by the
  table/box geometry and each label's ink colour. Win and loss
  are proven by captures and by a new end-to-end regression
  (case v3); the draw label is proven by script, atlas and ink
  colour but no drawn game was captured. Cards and numbers are
  untouched.
- MIDI timbre: there is no single exact 1995 timbre to
  reproduce — proven in the original binary, whose only MIDI
  imports are `mciSendCommandA` and `midiOutGetDevCapsA`. The
  game handed the MIDI file to the Windows MCI sequencer, so
  the sound belonged to the player's mapper/driver/hardware
  (OPL2/OPL3 FM on most 1995 cards, GM/GS/XG wavetable with a
  daughterboard/module, Microsoft GS Wavetable from Windows 98
  — a licensed asset that is not included). The closest
  legitimate option without protected assets is a class
  approximation, now available as `--timbre fm-opl`
  (also `TRUELOVE_TIMBRE`): 2-operator FM in OPL3 style with
  original parameters, no third-party patch bank, no samples.
  It is not the Windows 95 FM driver bank nor register-level
  YMF262 emulation. `--timbre auto|soundfont|modelo|fm-opl`
  works in the app, the inspector and `truelove_ui`; the
  default (`auto`: system GM soundfont or the built-in model
  synth) is unchanged. New `tools/test_timbre_fm.py` (5/5) is
  part of the quality gate.

## 0.1.36

- The 229 Portuguese lines that had to be shortened to fit the
  original script bodies (same-size translation, so saves stay
  compatible across languages) are now shown in full. A
  display-only layer in the renderer substitutes the complete
  text, keyed by member+pc and verified byte for byte against
  the shortened text in the bundled translation; the script,
  saves, name/number placeholders, speaker and choice
  coordinates are untouched, and English, German and other
  translations never trigger it. The full texts are the
  pre-shortening translation reviewed line by line against the
  English and the glossary (17 curated fixes), generated into
  `src/ptbr_full_text.hpp` by `tools/gen_ptbr_full_text.py`.
  Proven by new selftest cases (quotes/speaker, interpolated
  name and VAR, choice coordinates, long-line reflow/paging)
  and a real-route regression (`tools/test_ptbr_full_text.py`):
  Portuguese fires, English/German/SekaiVN do not, saves are
  byte-identical across languages and cross-load at the same
  point.
- MIDI timbre limit recorded: the exact 1995 MCI synth is not
  reproducible in this port. The options remain a system GM
  soundfont via libfluidsynth or the built-in model synth
  (`--soundfont PATH|none`); no fidelity to the original timbre
  is promised.

## 0.1.35

- The schedule calendar is now translated in Portuguese. A full
  inventory of all 299 MRS sprites (labelled contact sheets)
  plus headless scene captures found no flat, legible, stable
  sign inside the MG* scene backgrounds: the bedroom wall
  calendar is a bare grid, the school gate plaque has no text,
  notice boards are blank and in perspective, and the hotel
  front (MG100) lettering is diagonal script and Japanese
  signs. CG lettering is likewise diagonal, cut by the
  character, or a perspective licence plate; title/logo art is
  a brand mark. The blackjack lettering (BJ_BG/TRUMP2, SHOP
  member) is flat but its scene was not reached with proof in
  this round and the atlas copy destinations are unproven, so
  it stays unpainted and is recorded as the next candidate.
- The one flat, stable, in-scene-proven sign still in English
  was the schedule calendar (CARENDA sprite): a 192x288 panel
  copied to (200,8) for July/August/September, proven by
  clicking through all three months. In Portuguese it now
  reads AGO./SET. in the header (JUL. is already Portuguese;
  current month white, neighbours on the salmon buttons),
  DOM./SEG./TER./QUA./QUI./SEX./SÁB. for the weekdays with
  Sunday in red as in the original, and the school events of
  all three months translated. Same presented-frame overlay
  as the other panel labels: Portuguese only, English and
  German byte-identical, detection by measured pixel probes
  with negative checks on agenda/room/title/menu/music/CG
  screens. Before/after captures for the three months measure
  0 px changed outside the panel and day/event numbers
  untouched; a new regression (case v2 in
  `tools/test_app_playable.py`) runs the real
  title-to-calendar flow in Portuguese and English.
- Full gate green in both soundfont scenarios (automatic
  detection and `--soundfont /nonexistent` fallback),
  app_playable 38/38, 236-member sweep byte-identical.

## 0.1.34

- Scene-transition effects (script opcode 0x36 steppers) are now
  animated phase by phase instead of applying the final frame
  instantly: one phase is copied per display tick (the original
  OnIdle gate of >17 ms, with the script's s3*17 ms delay between
  phases; the game's own transitions use 5 phases), so wipes and
  interlace reveals show their intermediate pixels. The VM stays
  frozen during the effect as in the original, and input queued
  during a transition only acts at the next wait. The final frame
  is byte-identical to before (verified on a real playthrough
  flow: identical log, 72/72 captures and final frame hash), and
  scripted/headless runs stay deterministic by finishing the
  effect at the next step. Phase captures of the two transitions
  the game actually uses (edges-to-centre and centre-to-edges)
  measure the copied fraction growing 0.35 -> 0.48 -> 0.61 ->
  0.74 -> 0.87 -> 1.0 of the final frame; a new regression
  (`tools/test_fx_anim.py`) covers phase fractions, delay pacing,
  scripted flushing and the real flow.

## 0.1.33

- The window shake (script opcode 0x3b) now moves the real SDL
  window. Parameters come from the script itself, as in the
  original executable (handler 0x40bca0 reads count/dx/dy; the
  display tick 0x40f719 oscillates the window between base-d
  and base+d, one step per >17 ms tick, for 2*count+2 ticks).
  The port clamps the shake inside the display's usable area,
  restores the exact previous position at the end (the original
  re-centered the window instead), never steals focus, follows
  a user drag mid-shake, and is a safe no-op in fullscreen,
  minimized/hidden, and headless/dummy-driver runs. Measured
  with a real SDL window on a virtual display (Xvfb): exact
  -d/+d steps and exact restore, corner clamp, and fullscreen
  and dummy no-ops, now part of the test gate
  (`tools/test_window_shake.py`).

## 0.1.32

- Background music now starts almost immediately instead of
  after the whole track renders: both backends (system GM
  soundfont via libfluidsynth and the built-in model synth)
  stream the track in chunks from a producer thread into a
  growing buffer consumed directly by the SDL2_mixer music
  hook. Measured on the longest track (9,068,521 frames):
  first chunk in 3.5–4.4 ms (soundfont) / 1.9 ms (model),
  down from 4.1 s / 5.1 s; the streamed audio is bit-identical
  to the previous whole-track render, looping wraps in the
  same output buffer with no new seam, and track switches,
  stop and quit cancel cleanly. Replay cache (4 tracks) kept.
- Fixed soundfont voices in release from a cancelled track
  leaking into the start of the next one: the synth is now
  flushed to exact silence before each render.

## 0.1.31

- Global indexed palette implemented: sprite palette banks per
  layer, saved bank, palette entry writes, apply/restore/copy,
  asynchronous palette fades with interpolation, fade to a solid
  colour, and the 0x32 black-then-fade-in transition. The
  presented frame now resolves palette indices 1..247 through
  the active palette, as the original AnimatePalette did.
- End-of-day room tone fixed: the bedroom (MG012 indices
  12..14) turns blue at "switch the light off", fades to black
  over 1.6 s while going to sleep, and returns to the warm
  morning palette at dawn. Regression measures the room colour
  at night, asleep and at dawn.

## 0.1.30

- Portuguese graphics overlay: status labels pushed inside the
  panel box with the same left gap as the English original
  (ink from x536, English from x537). The panel separator is
  redrawn at x584, using the empty black space before the
  number, so APARENCIA ends at x577 without touching the
  separator or the number. Date overlay unchanged.

- The port's own Brazilian Portuguese translation now ships with
  the distribution: included in
  the tarball, the clean AppImage
  (usr/share/truelove/lang/pt-br-propria/Datebr) and the
  repository (lang/pt-br-propria/Datebr), and found by the
  language selector relative to the executable, so Portuguese
  works without an external file. The old SekaiVN translation
  and all game assets remain excluded. The translation is a
  derivative work of the original text and is not under the
  MIT license — see NOTICE.
## 0.1.29

- Portuguese graphics overlay: status labels now fit entirely
  inside the black panel box (10 px font, no spill over the
  frame, separator or number).
- Date overlay completed from the MOJI atlas with source X+Y
  tracking: JUL/AGO/SET, DOM..SAB/FER and all day periods
  (MANHA CEDO/MANHA/DIA/TARDE/NOITE/MEIA-NOITE). August,
  Thursday-Saturday and midnight were previously wrong or
  untranslated.

## 0.1.28

- Fix Portuguese graphics overlay quality: label rectangles now
  cover the full original label extent (title rows step 16, not
  18), the original ink is erased by inpainting that preserves
  the panel pattern, and Portuguese text is drawn 1:1 with a
  dedicated small alpha font instead of OR-downscaling the
  dialogue glyphs, which deformed letters, accents and cedillas
  and left English residue between rows. Month mapping in the
  date box corrected (JUL/AGO/SET). Regression asserts zero
  residue pixels between title rows and left of the status bar.

## 0.1.27

- Portuguese graphics overlay: sprite-drawn panel labels (status,
  date/period, agenda, menu, title, name, system, load/save,
  sound, display, quit, CG/music rooms) are redrawn in Portuguese
  by the port when the language is pt-br. No game sprite or file
  is modified; English and German frames are unchanged.
  Background signs in scene art stay as drawn.

## 0.1.26

- Portuguese (BR) now prefers a user-supplied translation in
  `lang/pt-br-propria/` when present, falling back to
  `lang/pt-br/`, then `TRUELOVE_TRANSLATION_DIR`, then a loose
  Datebr next to the game. `--translation-dir lang/pt-br`
  explicitly selects the previous translation folder. No
  translation file is bundled; the original DATE is never
  touched. Help and README document the priority order.
- Regression: synthetic selector fixtures cover the new priority
  and the explicit fallback; the PT-BR day-1 test now points
  explicitly at the previous translation folder it asserts on.

## 0.1.25

- Fix day-action freeze (SD studying scene): a synchronous input
  poll with zero items is an animation loop; a click now confirms
  it even when a display op runs between the synthetic hover
  fallthrough and the return to the same poll. Regression covers
  the full first day in PT-BR (morning/afternoon classes to end
  of day) plus a synthetic poll fixture.
- PT-BR display normalization, only when Portuguese is selected:
  apostrophe-as-acute-accent in audited closed forms
  (e' -> é, so' -> só, pe'para -> pé para) and audited glued
  words (querosó -> quero só, oque -> o que). English/German
  apostrophes and names/quotes (Sonoko', Final VII') untouched.
  Script and translation files are never modified.

## 0.1.24

- Text fixes (scene 701 report): space advance 8px -> 4px,
  display-time normalization of spacing around punctuation
  (e.g. "Mentiroso!Você" -> "Mentiroso! Você", "Bem,Bem" ->
  "Bem, Bem"), padding spaces in choices collapsed so brackets
  close right after the text, choice lines compacted to the
  script's 16px pitch, dialogue clipped to the text box.
- Speech bodies no longer lose their first line to the initial
  newline op: two lines per page, no tiny remainder pages.
- Protagonist lines in warm yellow, NPC/narration white, from
  the speaker id in the script window stream (id 0 =
  protagonist; continuations inherit). No script or translation
  file is modified; normalization is display-only. Missing-space
  translation typos without punctuation (e.g. "vocêconhece")
  remain as written.

## 0.1.23

- Single-file AppImage (packaging/appimage/): AppRun finds the
  game folder next to the AppImage or via --game-dir, original
  icon, no embedded asset/translation/soundfont.

- Discreet credit in the language selector footer: "Linux port
  by Percio Castelo" and the repository URL, with no separate
  intro screen. Pixel regression on the credit strip.
- Repository prepared for publication: technical README,
  .gitignore covering game files, the user's translation,
  state and captures. No assets or translation included.

## 0.1.22

- Opcode 0x95 (MULTI_TARGET_WRITE): selectors 0/1 write to the
  real SYSVAR1/SYSVAR2 banks (previously dead banks with no getter).
  Choices whose item depends on a bit set by 0x95 — e.g. scene
  701, SYSVAR2 bits 200..203 — were
  unclickable; they now select as in the original. 2048-bit limit
  for selectors 0/1. Found in the full-game background test
  (complete PT-BR route through to the ENDING, save/load in the
  6 slots, complete CG/MUSIC ROOM).

## 0.1.21

- Language selector at startup (English/Português (BR)/
  Deutsch depending on availability, mouse or arrows+Enter,
  last choice remembered); `--language`/`--no-selector` skip it,
  `--selector` forces it.
## 0.1.20

- PT-BR language: `--language en|de|pt-br` and
  `--translation-dir DIR` reference the user's translated DATE
  (Datebr/datebr/Date/DATE, in both states of the translation
  installer) without renaming or overwriting the
  original; no translated file ships in the package. Readable
  error, exit 2, if the translation is missing or identical to the
  original DATE. The embedded font gains Latin-1 glyphs 160..255 in
  the same rasterization as font D, with the uppercase accent above
  the cap height without shifting the baseline.
- Dialogue box: the WINCTX 0x03 clear background is black again
  (filling with the configured colour, 15 in dialogue, left the
  first page white on white since 0.1.17).
  New regressions r/r2/r3 and a pixel measurement in case j.

## 0.1.19

- CG ROOM: Mikae's eye without its outline fixed. The FX
  slice blit skipped index 0 (the black outline), leaving the
  blink eyelid over the eye on reopening (132 px in
  AG020A); it now writes the slice verbatim, like the original
  blit. The empty lower box during AUTO is proven
  original: the script only emits location labels in the composed
  scenes, with no phone text in the slideshow. Regression q
  tightened with a black-outline pixel measurement.

## 0.1.18

- CG ROOM: "dancing" face fixed. The FX LUT is an 8 px cell
  index (loader FUN_00402960:
  off=(v/(W/2))*W+(v%(W/2))*8) and the delay is the next byte
  of the entry; the port used v as both pixel and delay, shifting
  the face slice 10/20 px in a loop. Now AG020A blinks
  (frames at x=0/80/160) with 60/120 tick pauses and a stable
  base. New regression in the playable app (case q) and selftest.

## 0.1.17

- CG ROOM AUTO/MANUAL fixed: the WINCTX 0x03 mini-ISA clears
  the text box before drawing (no overlapping lines),
  the FX 0x39 render pass turns off the effect registers (no
  duplicated/shifted portrait over the list after the slideshow),
  the VM freezes while the asynchronous display opcode is
  pending (AUTO shows each CG for ~3 s, as in the original) and
  the mode page tail does not leak into the MANUAL slideshow.
  New regressions in the playable app (cases n/o/p/p2) and selftest.

## 0.1.16

- MUSIC ROOM fixed: real indexed surfaces 0..4 and
  opcode 0x36 respecting b3=source/b4=destination. The CDPLAY2
  button atlas no longer leaks as a white rectangle over the
  CD player; play, track change and eject checked, CG ROOM
  too (surface chain 0->1->2->3->4->0).

## 0.1.15

- Schedule with no options when returning from the menu/BELONGINGS
  fixed: SYSVAR1 bit 251 ("options already drawn") is cleared on
  leaving the schedule for the panel, and the script redraws
  COLLEGE/ART LEARNING/PLEASURE on returning via
  TODAY'S ACTION. Regression in the playable app (case k).
- Cursor: proven that the original uses the system arrow
  (LoadCursor IDC_ARROW; the custom-cursor opcodes
  0xa8/0xa9 never appear in the DATE/DATG scripts). No
  visual change; the port's system cursor is faithful.

## 0.1.14

- Name screen: each letter's ink centred in the script's fixed
  8 px cell; the gap before the O in PERCIO is gone with the
  larger font (maximum gap 6 -> 3 px).
- Schedule: options leaked over the room proven faithful to the
  original (no panel; the black markers are the script's);
  regression recorded, no visual change.

## 0.1.14

- Fix for a bug reported while playing: the player's name did not
  appear in the dialogue (the opening stopped at "my name is"). The
  renderer stopped at the text segment terminator and erased
  the name interpolation and the rest of the sentence; now the
  segment end returns to the mini-ISA and interpolated values go
  through the pseudo's text loop. A dialogue page that overflows
  with the larger font stays pending and the advance click shows
  the continuation before advancing the game.

## 0.1.12

- Dialogue font: Open Sans Condensed SemiBold 19 px
  (variant D) under test. Larger, more
  legible letters; the dialogue reflows (opening 25 words/page
  versus 29), fixed texts (options, schedule, name) fit, as
  measured. Reversion to SemiBold 16 documented in the
  report §37. OFL 1.1 license in
  THIRD_PARTY/OpenSans-LICENSE.txt.

## 0.1.11

- Dialogue font: Open Sans Condensed SemiBold 16 px as the
  default, chosen among four samples rendered
  on the same screen (A Regular 17, B SemiBold 16, C Fira Sans
  Condensed 16, D SemiBold 19). Legibility without changing the
  pagination: the opening stays at 29 words/page, lines inside the
  box, the ink of 'i'/'l' doubled. OFL 1.1 license in
  THIRD_PARTY/OpenSans-LICENSE.txt (covers the SemiBold weight).

## 0.1.10

- Fix for a bug reported while playing: story/dialogue text
  illegible, letters cramped and merged (the "Choose the main
  character's type." screen). The 13/20 horizontal scale over
  Liberation Sans squeezed the glyphs; the embedded font is now
  Open Sans Condensed 17 px, with natural metrics close to those
  measured from the original under Wine (CreateFontA face=NULL, narrow
  mapper, "TODAY'S ACTION" 96 px, cap height 12 px), drawn
  1:1 unscaled. Measurement regression in the renderer.

## 0.1.9

- Fixes for bugs reported while playing on the DECIDE YOUR NAME screen:
  deleting with GO BACK painted a green background over the field (rect
  colour=5 resolved in a ramp with no global palette; it now resolves in
  the last MRS sprite's palette, where index 5 is the panel
  background); a click after focus loss unpauses instead of leaving
  the input dead; lowercase 'i' (and 'l'/apostrophe) drew zero
  pixels because of glyph sampling and now appears. Regressions
  in the playable app, the renderer and the UI.

## 0.1.8

- Fix for a bug reported while playing: on the DECIDE YOUR NAME screen,
  clicking the letters did not show the name. The redraw stores the
  letter as word 0x2050 in VAR[247] and the renderer required the word
  to be printable; the original uses the low byte (FUN_00407bc0 case
  0x0c). And in poll state 5 the synthetic hover + click
  selected the letter twice; state 5 now receives the
  click directly (one selection), while the synchronous poll keeps
  hover+confirmation (schedule). Regression in the playable app: name
  PERCIO by clicks, FINISH advances, GO BACK returns.


## 0.1.7

- Fix for a bug reported while playing: real mouse movements
  entered the input queue as hover and, accumulated, navigated
  the menus by themselves after a click — on the title screen, passing over
  QUIT and then over the confirmation closed the game with no new
  click. Movement now only updates the position; click/Enter
  injects a synthetic hover at the current position and the confirmation is only
  delivered if the VM returns to the same poll (schedule), never acting
  on the next screen. Regression test in the playable app.

## 0.1.6

- Port code license: **MIT**,
  Copyright (c) 2026 Percio Castelo.
  Explicit scope in `LICENSE`/`NOTICE`/README: the MIT license covers only the
  port code in this package; no rights over the original game
  or its files are granted, no game file
  accompanies the package, and third-party dependencies keep their
  licenses (SDL2/SDL2_mixer zlib, Liberation OFL 1.1,
  optional libfluidsynth LGPL-2.1-or-later, system soundfont
  not included). No change to the game's behaviour.

## 0.1.5

- BGM without freezing: rendering the whole track for the loop goes
  to a background thread on both backends (GM soundfont and
  model synth); track switching, stop and quit cancel by
  generation without stalling the host, effects continue over the music and the
  final PCM is identical to the previous synchronous render (headless
  proof `tools/test_bgm_async.py` + inspector `--bgm-async`).
  The first sound of a new track still waits for the render
  (seconds on long tracks); repeats come from the session cache.
- Effect steppers 0x36 with geometry read from the binary and a fixture
  per subop; the remaining 7 opcodes (0x1a/0x85/0x86/0xa7/0xa8/0xa9/
  0xaa) with a faithful handler and fixture (selftest 95 checks).
- Complete frame via boot/schedule: frame/HUD from the MAIN sprite and
  the 0x3a rectangle per surface — park 98.97% and room 99.54%
  identical to the original in the pixel-by-pixel comparison; the FX/0x3b
  animation tick modelled on the host with a virtual clock.

## 0.1.4

- MIDI timbre via the system GM soundfont: with libfluidsynth
  (optional at build time) and a detected FluidR3_GM.sf2, the music is
  rendered by the soundfont (offline, no device); without it,
  the previous model synth remains the exact fallback.
  Automatic detection (Arch/Debian/alternatives/user),
  `--soundfont PATH|none` in the app/inspector/ui and
  `TRUELOVE_SOUNDFONT`. The soundfont does NOT accompany the package:
  Arch/CachyOS `pacman -S soundfont-fluid`, Debian/Ubuntu
  `apt install fluid-soundfont-gm`. Log `backend=soundfont|modelo`,
  inspector `--midi-render` for offline proof, test gate
  with `--soundfont` for both scenarios.

## 0.1.3

- TurnEnd systematically fixed: audit of the 99 opcodes against the pseudos (76 unconditional, 16 conditional, 7 never set op=-1); `VmStep.turnEnd` and the TurnEnd kind in the unconditional handlers; branches 0x76 FLAG[4], 0x90 mode0/sub8 and 0xad synchronous closed. Outcome and traces identical, turn count faithful.


## 0.1.2

The rest of the partials: effects, pixel by pixel and fixtures.

- Geometry of the 0x16/0x17 effect steppers proven from the binary
  (phases, edge/centre direction, odd-height bug); dissolve
  0x1d and fades with duration; an asynchronous effect does not end the turn.
- Title screen 100.00% identical to the original in the pixel-by-pixel
  comparison; 9-slice window skin proven and fixed.
- Dedicated fixture for every opcode in the matrix (selftest
  70 checks); VAR_BLOCK_COPY fixed (operands and turn end).

## 0.1.1

Partials tackled with new evidence from the binary and visual comparison.

- The remaining 9 opcodes implemented (saved anchor/restore page,
  datafile write, reserved NOPs, open WAV container,
  extra display surfaces).
- Faithful state 5 completion: click/Enter with no item is fallthrough,
  not confirm; parent stack producer proven.
- The character's black outlines fixed (scene 99.96% identical to the
  original in the pixel-by-pixel comparison); font width adjusted to the
  original's measured metric.

## 0.1.0

First source-code package of the port.

- Own script VM with turn end faithful to the original engine,
  compatible SAVE/LOAD, writes only to the player's state.
- UI with real mouse/keyboard, 2D 640x400 rendering with sprites and
  text, MIDI/WAV audio with BGM loop.
- Playable end-to-end application: boot, title, new game,
  continue, schedule, dialogue, choices, save and reload;
  DATE and DATG scripts selectable.
- Quality: test suite with synthetic fixtures, robustness fuzzing,
  fullscreen/integer scale/volume/mute options.
- Distribution with no file or data from the original game;
  code license still pending.
