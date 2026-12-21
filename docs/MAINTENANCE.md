# Maintenance, compatibility and support

## Compatibility matrix

| Environment | Status |
|---|---|
| Arch Linux / CachyOS, SDL2 2.32 (sdl2-compat), SDL2_mixer 2.8.2 | Tested: clean build, full suite, game played through |
| Other Linux distributions with SDL2/SDL2_mixer | Expected to work; not tested |
| Without SDL2 | Only the inspector and the headless selftest build |
| Without SDL2_mixer | The game runs silent (explicit fallback) |
| With libfluidsynth + the system FluidR3 GM | MIDI timbre via soundfont (automatic detection or `--soundfont`); tested on the notebook |
| Without libfluidsynth/soundfont | Model MIDI timbre (explicit fallback, `backend=modelo` in the log) |
| BGM (0.1.32) | Streaming in chunks from a producer thread on both backends: first sound within a few ms (previously 4.1-5.1 s on the longest track), looping by wraparound with no seam, switching/stop/quit cancel by generation; regression tools/test_bgm_stream.py 15/15 |
| Windows/macOS | Not tested; no support promised |
| DATE (English) and DATG (German) scripts | Both selectable and tested through the title/scenes |

The game files always come from the user's own legitimate copy
(`--game-dir`); the package neither contains nor downloads them.

## Support policy

A preservation project, with no warranty and no official support
channel. Useful reports include: the version
(`truelove --version`), the distribution and the SDL2/SDL2_mixer
versions, the exact command, and the stretch of log around the
failure — **without** attaching game files, screenshots or saves.

## Updating the ISA (when new evidence appears)

1. Record the evidence (pseudo/disassembly of the executable or a
   trace of the original) before changing semantics; without
   evidence, the behaviour stays marked as a model.
2. Implement the handler in `src/script_vm.cpp` and name the opcode
   in `src/opcode_names.hpp`.
3. Add a synthetic fixture and a test case in `tools/` covering
   the handler; cases with real scenes skip without the game files.
4. Run the full gate: `python3 tools/run_all_tests.py --fuzz`.
   The regression sweep over the real scripts must stay
   byte-identical to the reference; if it changes, the change needs
   a recorded justification and a new reference.
5. Update the known limitations in the README and the CHANGELOG.

## Updating and uninstalling

Updating means replacing the binary (or rebuilding); the player's
state in `~/.local/share/truelove` is never touched by installing,
updating or removing the binary. To delete the progress as well,
remove that directory manually.

## Fixtures

The fixtures in `tests/` are synthetic. The generators in
`tools/make_*_fixtures.py` regenerate them; the SAVE fixture ships
ready-made because the original generator also extracted real
members for an optional test that is not part of this package.
