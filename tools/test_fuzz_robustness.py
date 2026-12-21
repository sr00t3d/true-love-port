#!/usr/bin/env python3
"""Robustness (Phase K): truncation/corruption fuzzing.

Feeds the inspector truncated and mutated variants (fixed seed) of the
DATE/DATG/MRS/MIDI/EFF containers and of SAVE/END. Criterion: no
crash, no signal, no sanitizer report — a typed error or partial
output is acceptable, UB is not. Run with the ASan/UBSan binary
for full coverage:

  cmake -S . -B build-asan -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
  cmake --build build-asan
  TRUELOVE_INSPECT=build-asan/truelove_dat_inspect python3 tools/test_fuzz_robustness.py

Usage: python3 tools/test_fuzz_robustness.py
"""
import os
import random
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
BIN = os.environ.get("TRUELOVE_INSPECT",
                     os.path.join(ROOT, "build", "truelove_dat_inspect"))
if not os.path.isabs(BIN):
    BIN = os.path.join(ROOT, BIN)

ARCHIVES = {
    "DATE": ["--member", "MENU.DAT", "--flow", "0", "--max-steps", "200"],
    "DATG": ["--member", "MENU.DAT", "--flow", "0", "--max-steps", "200"],
    "MRS": ["--resource", "MG080.MRS"],
    "MIDI": ["--resource", "M004.MID"],
    "EFF": ["--resource", "SE_009.WAV"],
}

failures = []
cases = 0
jobs = []  # (args, label); variant files are unique per job


def run(args, label):
    jobs.append((args, label))


def run_one(job):
    args, label = job
    try:
        p = subprocess.run([BIN] + args, capture_output=True, timeout=20)
    except subprocess.TimeoutExpired:
        return f"{label}: timeout"
    err = p.stderr.decode("utf-8", "replace")
    if p.returncode < 0:
        return f"{label}: signal {-p.returncode}"
    if "sanitizer" in err.lower() or "runtime error:" in err:
        return f"{label}: sanitizer: {err.strip().splitlines()[:2]}"
    return None


def variants(data, rng):
    n = len(data)
    cuts = [0, 1, 2, 3, 4, 8, 16, 32, 64, 128, 256, 512, 1024,
            n // 4, n // 2, (3 * n) // 4, n - 2, n - 1]
    for c in sorted({c for c in cuts if 0 <= c < n}):
        yield f"trunc{c}", data[:c]
    for i in range(int(os.environ.get("TRUELOVE_FUZZ_MUTATIONS","12"))):
        b = bytearray(data)
        for _ in range(rng.randint(1, 24)):
            b[rng.randrange(n)] = rng.randrange(256)
        yield f"mut{i}", bytes(b)
    # TOC/hostile headers: absurd sizes in the first bytes
    for i, head in enumerate([b"\xff\xff", b"\x00\x00", b"\xff\xff\xff\xff",
                              b"\x10\x00" + b"\xff" * 28]):
        yield f"head{i}", head + data[len(head):]


def main():
    if skip_without_game():
        return 77
    rng = random.Random(20261212)
    os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as tmp:
        for name, tail in ARCHIVES.items():
            with open(os.path.join(LAB, name), "rb") as f:
                data = f.read()
            for label, blob in variants(data, rng):
                path = os.path.join(tmp, f"{name}_{label}")
                with open(path, "wb") as f:
                    f.write(blob)
                run([path, "--list"], f"{name}/{label}/list")
                run([path] + tail, f"{name}/{label}/use")
        # SAVE: truncated/mutated slots via --save-slot and via the flow
        with open(os.path.join(LAB, "SAVE"), "rb") as f:
            save = f.read()
        with open(os.path.join(LAB, "END"), "rb") as f:
            end = f.read()
        for label, blob in variants(save, rng):
            spath = os.path.join(tmp, f"SAVE_{label}")
            with open(spath, "wb") as f:
                f.write(blob)
            run(["--save-slot", spath, "2"], f"SAVE/{label}/slot")
        for label, blob in variants(end, rng):
            epath = os.path.join(tmp, f"END_{label}")
            spath = os.path.join(tmp, f"SAVE_for_{label}")
            with open(epath, "wb") as f:
                f.write(blob)
            with open(spath, "wb") as f:
                f.write(save)
            run([os.path.join(LAB, "DATE"), "--member", "MENU.DAT",
                 "--flow", "0", "--max-steps", "500",
                 "--save-file", spath, "--save-end", epath,
                 "--load-slot", "2"], f"END/{label}/flow")
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(max_workers=4) as pool:
            for result in pool.map(run_one, jobs):
                if result:
                    failures.append(result)
    cases = len(jobs)
    print(f"fuzz: {cases} cases, {len(failures)} failures")
    for f in failures[:20]:
        print("FAIL", f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
