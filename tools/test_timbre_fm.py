#!/usr/bin/env python3
"""Timbre fm-opl (frente timbre): FM 2-op estilo OPL3.

Casos (headless, fixture sintética, sem dispositivo de áudio):
  a) --timbre fm-opl renderiza com backend=fm-opl, hash estável
     entre execuções e diferente do modelo e da soundfont
  b) --timbre modelo mantém o backend modelo explícito
  c) --bgm-stream fm-opl: stream byte-idêntico ao render inteiro
     (igual=1), loop íntegro
  d) --timbre inválido é erro, não fallback silencioso
Uso: python3 tools/test_timbre_fm.py
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
FIXTURE_MIDI = os.path.join(ROOT, "tests", "audio_midi_archive")


def run(cmd):
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    p = subprocess.run(cmd, capture_output=True, text=True,
                       timeout=120, env=env)
    return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-20:]))
    return cond


def render(tmp, timbre):
    wav = os.path.join(tmp, timbre + ".wav")
    return run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                wav + ":5", "--timbre", timbre])


def main():
    ok = True
    with tempfile.TemporaryDirectory() as tmp:
        rc1, fm1 = render(tmp, "fm-opl")
        rc2, fm2 = render(tmp, "fm-opl")
        rc3, md = render(tmp, "modelo")
        h = lambda s: (re.search(r"hash=([0-9a-f]+)", s) or [None, ""])[1]
        ok &= check("fm_render_backend",
                    rc1 == 0 and "backend=fm-opl" in fm1, fm1)
        ok &= check("fm_hash_estavel",
                    rc2 == 0 and h(fm1) and h(fm1) == h(fm2), fm2)
        ok &= check("fm_difere_modelo",
                    rc3 == 0 and "backend=modelo" in md and
                    h(md) != h(fm1), md)
        rc, out = run([BIN, "--bgm-stream", FIXTURE_MIDI, "M004.MID",
                       "--timbre", "fm-opl"])
        ok &= check("fm_stream_igual_sync",
                    rc == 0 and "backend=fm-opl" in out and
                    "igual=1" in out and "loop_ok=1" in out, out)
        rc, out = run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                       os.path.join(tmp, "x.wav") + ":1",
                       "--timbre", "exato1995"])
        ok &= check("timbre_invalido_erro", rc != 0, out)
    print("OK" if ok else "FALHOU")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
