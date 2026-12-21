#!/usr/bin/env python3
"""Check audio (Phase I).

Cases:
  a) AUDIO fixture: volume 500, LOAD_MIDI M004+play, WAV slot3,
     SE_SETUP/SE_START SE_010, STOP; deterministic offline render
  b) GATED fixture: FLAG[7]/[14]=0 -> gated_off, no sound
  c) MISSING fixture: typed failures without crash
  d) LOOP fixture: loopByte!=0 + success does not end the turn
  e) real slot 2 chain: M004 -> M014 -> M015 -> M011 in order,
     render summary and hash stable across runs
  f) SDL adapter (if present): dummy video+audio, SDL2_mixer opens
     and the slot 2 chain plays through the real backend with no device
  g) soundfont (§29): --soundfont /inexistente and none force the
     model with the same hash; automatic detection reports
     backend=soundfont|modelo and, if GM is present, the hash differs from the model

Usage: python3 tools/test_audio_service.py
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")

GAME_FILES = [os.path.join(LAB, n) for n in ("DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END")]
def skip_without_game():
    """The distribution package ships no game files: cases that need
    them skip with an explicit warning (they never count as passed)."""
    if all(os.path.exists(p) for p in GAME_FILES):
        return False
    print("SKIP cases with game files (missing; provide them in the "
          "parent folder or run in the lab)")
    return True
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
SDL_BIN = os.path.join(ROOT, "build", "truelove_ui")
FIXTURE = os.path.join(ROOT, "tests", "audio_archive")
MIDI = os.path.join(LAB, "MIDI")
EFF = os.path.join(LAB, "EFF")
DATE = os.path.join(LAB, "DATE")


def run(cmd, env=None):
    e = dict(os.environ)
    if env:
        e.update(env)
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=180, env=e)
    return p.returncode, p.stdout + p.stderr


FIXTURE_MIDI = os.path.join(ROOT, "tests", "audio_midi_archive")
FIXTURE_EFF = os.path.join(ROOT, "tests", "audio_eff_archive")


def fixture(member, render=None, soundfont=None):
    # Synthetic archives: the fixture does not depend on the game files.
    cmd = [BIN, FIXTURE, "--member", member, "--flow", "0",
           "--midi-archive", FIXTURE_MIDI, "--eff-archive", FIXTURE_EFF]
    if render:
        cmd += ["--audio-render", render]
    if soundfont:
        cmd += ["--soundfont", soundfont]
    return run(cmd)


def slot2(render=None):
    td = tempfile.mkdtemp()
    save = os.path.join(td, "SAVE_run")
    end = os.path.join(td, "END_run")
    shutil.copyfile(os.path.join(LAB, "SAVE"), save)
    shutil.copyfile(os.path.join(LAB, "END"), end)
    cmd = [BIN, DATE, "--member", "MENU.DAT", "--flow", "0", "--ui-trace",
           "--input-file", os.path.join(ROOT, "tests", "slot2_inputs.txt"),
           "--save-file", save, "--save-end", end, "--load-slot", "2",
           "--max-steps", "40000", "--midi-archive", MIDI,
           "--eff-archive", EFF]
    if render:
        cmd += ["--audio-render", render]
    return run(cmd)


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    results = []

    # a) full fixture + render determinism
    td = tempfile.mkdtemp()
    wav1 = os.path.join(td, "mix1.wav")
    wav2 = os.path.join(td, "mix2.wav")
    rc, out = fixture("AUDIO.DAT", wav1 + ":3")
    rc2, out2 = fixture("AUDIO.DAT", wav2 + ":3")
    h = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest() \
        if os.path.exists(p) else ""
    results.append(check("AUDIO fixture full sequence",
        "kind=midi_volume volume=500" in out and
        "kind=midi_load name=M004.MID play=1" in out and
        "kind=midi_play name=M004.MID" in out and
        "kind=wav_load name=SE_009.WAV slot=3" in out and
        "kind=wav_play name=SE_009.WAV slot=3" in out and
        "kind=se_setup name=SE_010.WAV" in out and
        "kind=se_start name=SE_010.WAV" in out and
        "kind=midi_stop name=M004.MID was_playing=1" in out and
        "failures=0" in out, out))
    results.append(check("deterministic offline render (hash+WAV)",
        h(wav1) and h(wav1) == h(wav2) and
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out) and
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out).group(1) ==
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out2).group(1), out))

    # g) soundfont: forced fallback = exact model; automatic
    # reports the backend and, with GM present, changes the timbre (hash).
    wav_none = os.path.join(td, "mix_none.wav")
    wav_bad = os.path.join(td, "mix_bad.wav")
    rc, out_none = fixture("AUDIO.DAT", wav_none + ":3",
                           soundfont="none")
    rc, out_bad = fixture("AUDIO.DAT", wav_bad + ":3",
                          soundfont="/inexistente")
    results.append(check(
        "soundfont none/missing -> model, identical hash",
        "backend=modelo" in out_none and
        "timbre=modelo=disabled" in out_none and
        "timbre=modelo=file-missing:/inexistente" in out_bad and
        h(wav_none) and h(wav_none) == h(wav_bad), out_bad))
    # The fixture mix ends without music (stop), so timbre is
    # proven on the synthetic track's --midi-render: with GM the hash
    # differs from the model, without GM it is the same render.
    sf_wav = os.path.join(td, "track_auto.wav")
    md_wav = os.path.join(td, "track_modelo.wav")
    rc, out_sf = run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                      sf_wav + ":1"])
    rc, out_md = run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                      md_wav + ":1", "--soundfont", "none"])
    m = re.search(r"kind=midi_play .*backend=(soundfont|modelo)", out)
    results.append(check(
        "backend reported in the log (soundfont if GM present)",
        bool(m) and "backend=modelo" in out_md and
        ((m.group(1) == "soundfont" and "backend=soundfont" in out_sf
          and h(sf_wav) != h(md_wav)) or
         (m.group(1) == "modelo" and h(sf_wav) == h(md_wav))),
        out_sf + out_md))

    # b) gates
    rc, out = fixture("GATED.DAT")
    results.append(check("gates FLAG[7]/[14] switch off with no sound",
        out.count("kind=gated_off") == 3 and "midi_load name" not in out and
        "gated_off=3" in out, out))

    # c) missing
    rc, out = fixture("MISSING.DAT")
    results.append(check("missing asset typed, no crash",
        "kind=midi_load_failed name=NOPE" in out and
        "kind=wav_load_failed name=SE_999" in out and
        "kind=se_setup_failed name=SE_999" in out and
        "kind=se_start_failed" in out, out))

    # d) loop does not end the turn
    rc, out = fixture("LOOP.DAT")
    results.append(check("loopByte!=0 success without TurnEnd (0x64/0x65)",
        "[TURN_END" not in out and
        "kind=wav_play name=SE_009.WAV slot=1 loop=1" in out, out))

    # e) real slot 2 chain (only with game files)
    if not skip_without_game():
        pass
    else:
        print(f"{sum(results)}/{len(results)} (real cases skipped)")
        return 0 if all(results) else 1
    rc, out = slot2(os.path.join(td, "slot2.wav") + ":5")
    loads = re.findall(r"kind=midi_load name=(\S+)", out)
    results.append(check("slot 2: M004->M014->M015->M011 in order",
        loads == ["M004.MID", "M014.MID", "M015.MID", "M011.MID"] and
        "AUDIO_SUMMARY requests=10" in out and "failures=0" in out and
        "music=M011.MID playing=1" in out, out))
    rc2, out2 = slot2(os.path.join(td, "slot2b.wav") + ":5")
    results.append(check("slot 2 replay audio byte-identical",
        [l for l in out.splitlines() if l.startswith("AUDIO")
         and "AUDIO_RENDER" not in l] ==
        [l for l in out2.splitlines() if l.startswith("AUDIO")
         and "AUDIO_RENDER" not in l], out2))

    # f) SDL dummy + mixer
    if os.path.exists(SDL_BIN):
        td2 = tempfile.mkdtemp()
        events = os.path.join(td2, "events.txt")
        with open(events, "w") as f:
            f.write("window 1280 800\ntick\ntick\ntick\n")
        # AUDIO fixture: the real chain on SDL would require dialogue
        # clicks between polls (waitOnClickTargets); the fixture proves
        # the mixer backend with MIDI+WAV+SE and no device.
        rc, out = run([SDL_BIN, FIXTURE, "--member", "AUDIO.DAT",
                       "--midi-archive", MIDI,
                       "--eff-archive", EFF, "--events", events,
                       "--max-frames", "200"],
                      env={"SDL_VIDEODRIVER": "dummy",
                           "SDL_AUDIODRIVER": "dummy"})
        results.append(check("SDL dummy + SDL2_mixer plays MIDI/WAV/SE",
            "backend=SDL2_mixer open=1" in out and
            "kind=midi_load name=M004.MID" in out and
            "kind=se_start name=SE_010.WAV" in out and
            "AUDIO_SUMMARY" in out, out))
    else:
        print("SKIP SDL (binary missing on this machine)")

    print(f"{sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
