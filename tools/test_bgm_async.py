#!/usr/bin/env python3
"""BGM sem congelar (§30): render da faixa em fundo, host livre.

Casos (headless, sem dispositivo de áudio):
  a) fixture sintética: bench assíncrono vs síncrono (hash/frames
     idênticos, start/poll sem bloqueio relevante) + stress
     troca rápida/stop/quit durante o render
  b) faixa real M011 (só com arquivos do jogo): mesmo bench — o
     render síncrono anterior bloqueava o host por segundos — e
     stress M011->M014->M004

O cenário de timbre vem de TRUELOVE_SOUNDFONT (portão --soundfont):
sem ele vale a detecção automática; com none/inexistente, o modelo.
Uso: python3 tools/test_bgm_async.py
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
FIXTURE_MIDI = os.path.join(ROOT, "tests", "audio_midi_archive")
MIDI = os.path.join(LAB, "MIDI")


def run(cmd):
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-20:]))
    return cond


def parse(out, tag):
    m = re.search(tag + r" (.*)", out)
    if not m:
        return {}
    return dict(kv.split("=", 1) for kv in m.group(1).split()
                if "=" in kv)


def bench(archive, track):
    rc, out = run([BIN, "--bgm-async", archive, track])
    d = parse(out, "BGM_ASYNC")
    print(" ", out.strip().splitlines()[-1] if out.strip() else "")
    return rc, out, d


def stress(archive, tracks):
    rc, out = run([BIN, "--bgm-async-stress", archive] + tracks)
    d = parse(out, "BGM_ASYNC_STRESS")
    print(" ", out.strip().splitlines()[-1] if out.strip() else "")
    return rc, out, d


def main():
    results = []
    rc, out, d = bench(FIXTURE_MIDI, "M004.MID")
    results.append(check(
        "fixture: async hash/frames = síncrono",
        rc == 0 and d.get("igual") == "1" and
        d.get("hash") == d.get("sync_hash") and
        int(d.get("frames", "0")) > 0, out))
    results.append(check(
        "fixture: start/poll não bloqueiam o host",
        float(d.get("start_ms", "9999")) < 1000 and
        float(d.get("max_poll_ms", "9999")) < 250, out))
    rc, out, d = stress(FIXTURE_MIDI, ["M004.MID"] * 3)
    results.append(check(
        "fixture: troca rápida/stop/quit sem crash nem entrega obsoleta",
        rc == 0 and d.get("ok") == "1" and d.get("stop_ok") == "1" and
        float(d.get("dtor_ms", "9999")) < 2000, out))

    if not os.path.exists(MIDI):
        print("SKIP casos com arquivos do jogo (ausentes)")
        print(f"{sum(results)}/{len(results)} (casos reais pulados)")
        return 0 if all(results) else 1

    rc, out, d = bench(MIDI, "M011.MID")
    results.append(check(
        "M011 real: async hash/frames = render completo síncrono",
        rc == 0 and d.get("igual") == "1" and
        d.get("hash") == d.get("sync_hash"), out))
    results.append(check(
        "M011 real: troca de faixa não congela (start/poll em ms, "
        "síncrono em s)",
        float(d.get("start_ms", "9999")) < 1000 and
        float(d.get("max_poll_ms", "9999")) < 250 and
        float(d.get("sync_ms", "0")) > 1000, out))
    rc, out, d = stress(MIDI, ["M011.MID", "M014.MID", "M004.MID"])
    results.append(check(
        "M011->M014->M004: só a última entrega; stop/quit limpos",
        rc == 0 and d.get("ok") == "1" and
        d.get("delivered") == "M004.MID" and
        float(d.get("max_switch_ms", "9999")) < 1000 and
        float(d.get("dtor_ms", "9999")) < 2000, out))
    print(f"{sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
