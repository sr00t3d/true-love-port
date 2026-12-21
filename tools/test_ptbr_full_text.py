#!/usr/bin/env python3
"""pt-br full-text layer (section 66): real headless route.

The room route (list slot -> MAIN) draws the "meu quarto" choice
(MAIN pc=0x1179), one of the 229 shortened bodies: in pt-br the
layer substitutes it for display (RENDER ptbr_full log); in
English, German and the SekaiVN translation (--translation-dir
lang/pt-br) the layer does not trigger. A SAVE written on the pt-br
route loads in English at the same point and vice versa, and the
SAVE bytes after the same route are identical across languages (the
layer never touches VM/script/SAVE). Originals intact, temporary state.

Usage: python3 tools/test_ptbr_full_text.py
"""
import glob
import hashlib
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")
BIN = os.path.join(ROOT, "build", "truelove")

EV_ROOM = ("window 1280 800\nclick 640 700\nclick 640 376\n"
           "click 640 376\nclick 400 280\nclick 544 224\n"
           "click 640 700\nclick 544 224\nclick 640 700\n"
           "click 544 224\nquit\n")
EV_AGENDA = ("window 1280 800\nclick 544 224\nmove 256 192\n"
             "click 256 192\nquit\n")


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def run_app(state, events, extra=()):
    with tempfile.NamedTemporaryFile("w", suffix=".txt",
                                     delete=False) as f:
        f.write(events)
        ev = f.name
    cap = os.path.join(state, "cap")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy",
               SDL_AUDIODRIVER="dummy")
    try:
        p = subprocess.run(
            [BIN, "--game-dir", LAB, "--state-dir", state,
             "--events", ev, "--capture-prefix", cap] + list(extra),
            capture_output=True, text=True, timeout=120, env=env)
    finally:
        os.unlink(ev)
    return p.returncode, p.stdout + p.stderr, \
        sorted(glob.glob(cap + "*.png"))


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-25:]))
    return cond


def main():
    game = [os.path.join(LAB, n) for n in
            ("DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END")]
    if not all(os.path.exists(p) for p in game):
        print("SKIP no game files")
        return 77
    if not os.path.exists(BIN):
        print("not found (build without SDL2?):", BIN)
        return 1
    orig = {n: sha(os.path.join(LAB, n)) for n in
            ("DATE", "DATG", "SAVE", "END")}
    results = []
    with tempfile.TemporaryDirectory() as td:
        # pt-br: layer triggers on the room choice.
        st_pt = os.path.join(td, "pt")
        rc, out_pt, caps_pt = run_app(
            st_pt, EV_ROOM, extra=["--language", "pt-br"])
        results.append(check(
            "pt-br room route: ptbr_full MAIN meu quarto",
            rc == 0 and "RENDER ptbr_full member=MAIN pc=4473" in out_pt
            and "text=meu_quarto" in out_pt and len(caps_pt) >= 1,
            out_pt))
        # en/de: same route, layer never triggers.
        st_en = os.path.join(td, "en")
        rc, out_en, _ = run_app(st_en, EV_ROOM,
                                extra=["--language", "en"])
        results.append(check(
            "en room route: no layer, my room",
            rc == 0 and "ptbr_full" not in out_en
            and "text=my_room" in out_en, out_en))
        rc, out_de, _ = run_app(os.path.join(td, "de"), EV_ROOM,
                                extra=["--language", "de"])
        results.append(check(
            "de room route: no layer",
            rc == 0 and "ptbr_full" not in out_de, out_de))
        # SekaiVN (lang/pt-br): expected text does not match, no layer.
        sekai = os.path.join(LAB, "lang", "pt-br")
        if os.path.exists(os.path.join(sekai, "Datebr")):
            rc, out_sk, _ = run_app(
                os.path.join(td, "sk"), EV_ROOM,
                extra=["--language", "pt-br",
                       "--translation-dir", sekai])
            results.append(check(
                "SekaiVN room route: no layer",
                rc == 0 and "ptbr_full" not in out_sk, out_sk))
        # SAVE after the same route: identical bytes pt-br vs en.
        save_pt = os.path.join(st_pt, "SAVE")
        save_en = os.path.join(st_en, "SAVE")
        results.append(check(
            "SAVE same route identical pt-br/en",
            os.path.exists(save_pt) and os.path.exists(save_en)
            and sha(save_pt) == sha(save_en)))
        # A save made in pt-br loads in en at the same point (agenda
        # slot 0 confirms), and the en one loads in pt-br.
        rc, out_cross_en, _ = run_app(
            st_pt, EV_AGENDA,
            extra=["--language", "en", "--load-slot", "0"])
        results.append(check(
            "save pt-br -> en agenda slot 0",
            rc == 0 and "poll_confirm" in out_cross_en
            and "var230=1" in out_cross_en
            and "ptbr_full" not in out_cross_en, out_cross_en))
        rc, out_cross_pt, _ = run_app(
            st_en, EV_AGENDA,
            extra=["--language", "pt-br", "--load-slot", "0"])
        results.append(check(
            "save en -> pt-br agenda slot 0",
            rc == 0 and "poll_confirm" in out_cross_pt
            and "var230=1" in out_cross_pt, out_cross_pt))
    results.append(check(
        "originals intact",
        all(sha(os.path.join(LAB, n)) == h for n, h in orig.items())))
    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
