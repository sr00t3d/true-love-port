#!/usr/bin/env python3
"""Streaming BGM (§62): first sound without waiting for the whole track.

Cases (headless, no audio device):
  a) synthetic fixture: stream vs full render (identical hash/frames),
     first chunk <300 ms, exact loop wrap,
     immediate session cache + fast switch/stop/quit stress
  b) real M011 track (only with game files): same bench — the
     first sound used to come after ~4.1 s (soundfont) / ~5.1 s (model)
     of rendering — and M011->M014->M004 stress

The timbre scenario comes from TRUELOVE_SOUNDFONT (--soundfont gate):
without it automatic detection applies; with none/missing, the model.
Usage: python3 tools/test_bgm_stream.py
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
        f"{label}: concatenated stream = full render (hash/frames)",
        rc == 0 and d.get("equal") == "1" and
        d.get("hash") == d.get("sync_hash") and
        int(d.get("frames", "0")) > 0, out))
    results.append(check(
        f"{label}: first sound <300 ms (before: full render)",
        0 <= float(d.get("first_ms", "9999")) < 300 and
        float(d.get("start_ms", "9999")) < 1000, out))
    results.append(check(
        f"{label}: seamless loop (exact wrap, no extra sample)",
        d.get("loop_ok") == "1", out))
    results.append(check(
        f"{label}: producer ahead of real time (no underrun)",
        float(d.get("min_ahead_frames", "-1")) >= 0, out))
    results.append(check(
        f"{label}: immediate session cache on replay",
        0 <= float(d.get("cache_first_ms", "9999")) < 300, out))
    results.append(check(
        f"{label}: fast callback read",
        float(d.get("max_read_ms", "9999")) < 50, out))


def main():
    results = []
    rc, out, d = bench(FIXTURE_MIDI, "M004.MID")
    bench_checks("fixture", rc, out, d, results)
    rc, out, d = stress(FIXTURE_MIDI, ["M004.MID"] * 3)
    results.append(check(
        "fixture: fast switch/stop/quit with no stale delivery",
        rc == 0 and d.get("ok") == "1" and d.get("stop_ok") == "1" and
        d.get("prefix_ok") == "1" and
        float(d.get("dtor_ms", "9999")) < 2000, out))

    if not os.path.exists(MIDI):
        print("SKIP cases with game files (missing)")
        print(f"{sum(results)}/{len(results)} (real cases skipped)")
        return 0 if all(results) else 1

    rc, out, d = bench(MIDI, "M011.MID")
    bench_checks("real M011", rc, out, d, results)
    results.append(check(
        "real M011: full render took seconds (sync_ms)",
        float(d.get("sync_ms", "0")) > 1000, out))
    rc, out, d = stress(MIDI, ["M011.MID", "M014.MID", "M004.MID"])
    results.append(check(
        "M011->M014->M004: only the last one is delivered; clean stop/quit",
        rc == 0 and d.get("ok") == "1" and
        d.get("delivered") == "M004.MID" and
        float(d.get("max_switch_ms", "9999")) < 1000 and
        float(d.get("first_ms", "9999")) < 300 and
        float(d.get("dtor_ms", "9999")) < 2000, out))
    print(f"{sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
