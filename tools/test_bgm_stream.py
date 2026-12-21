#!/usr/bin/env python3
"""BGM em streaming (§62): primeiro som sem esperar a faixa inteira.

Casos (headless, sem dispositivo de áudio):
  a) fixture sintética: stream vs render inteiro (hash/frames
     idênticos), primeiro pedaço <300 ms, wrap do loop exato,
     cache de sessão imediato + stress troca rápida/stop/quit
  b) faixa real M011 (só com arquivos do jogo): mesmo bench — o
     primeiro som saía após ~4,1 s (soundfont) / ~5,1 s (modelo)
     de render — e stress M011->M014->M004

O cenário de timbre vem de TRUELOVE_SOUNDFONT (portão --soundfont):
sem ele vale a detecção automática; com none/inexistente, o modelo.
Uso: python3 tools/test_bgm_stream.py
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
    rc, out = run([BIN, "--bgm-stream", archive, track])
    d = parse(out, "BGM_STREAM")
    print(" ", out.strip().splitlines()[-1] if out.strip() else "")
    return rc, out, d


def stress(archive, tracks):
    rc, out = run([BIN, "--bgm-stream-stress", archive] + tracks)
    d = parse(out, "BGM_STREAM_STRESS")
    print(" ", out.strip().splitlines()[-1] if out.strip() else "")
    return rc, out, d


def bench_checks(label, rc, out, d, results):
    results.append(check(
        f"{label}: stream concatenado = render inteiro (hash/frames)",
        rc == 0 and d.get("igual") == "1" and
        d.get("hash") == d.get("sync_hash") and
        int(d.get("frames", "0")) > 0, out))
    results.append(check(
        f"{label}: primeiro som <300 ms (antes: render inteiro)",
        0 <= float(d.get("first_ms", "9999")) < 300 and
        float(d.get("start_ms", "9999")) < 1000, out))
    results.append(check(
        f"{label}: loop sem emenda (wrap exato, sem amostra extra)",
        d.get("loop_ok") == "1", out))
    results.append(check(
        f"{label}: produtor à frente do tempo real (sem underrun)",
        float(d.get("min_ahead_frames", "-1")) >= 0, out))
    results.append(check(
        f"{label}: cache de sessão imediato no replay",
        0 <= float(d.get("cache_first_ms", "9999")) < 300, out))
    results.append(check(
        f"{label}: leitura de callback rápida",
        float(d.get("max_read_ms", "9999")) < 50, out))


def main():
    results = []
    rc, out, d = bench(FIXTURE_MIDI, "M004.MID")
    bench_checks("fixture", rc, out, d, results)
    rc, out, d = stress(FIXTURE_MIDI, ["M004.MID"] * 3)
    results.append(check(
        "fixture: troca rápida/stop/quit sem entrega obsoleta",
        rc == 0 and d.get("ok") == "1" and d.get("stop_ok") == "1" and
        d.get("prefix_ok") == "1" and
        float(d.get("dtor_ms", "9999")) < 2000, out))

    if not os.path.exists(MIDI):
        print("SKIP casos com arquivos do jogo (ausentes)")
        print(f"{sum(results)}/{len(results)} (casos reais pulados)")
        return 0 if all(results) else 1

    rc, out, d = bench(MIDI, "M011.MID")
    bench_checks("M011 real", rc, out, d, results)
    results.append(check(
        "M011 real: render inteiro levava segundos (sync_ms)",
        float(d.get("sync_ms", "0")) > 1000, out))
    rc, out, d = stress(MIDI, ["M011.MID", "M014.MID", "M004.MID"])
    results.append(check(
        "M011->M014->M004: só a última entrega; stop/quit limpos",
        rc == 0 and d.get("ok") == "1" and
        d.get("delivered") == "M004.MID" and
        float(d.get("max_switch_ms", "9999")) < 1000 and
        float(d.get("first_ms", "9999")) < 300 and
        float(d.get("dtor_ms", "9999")) < 2000, out))
    print(f"{sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
