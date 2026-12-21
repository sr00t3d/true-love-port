#!/usr/bin/env python3
"""Check the real interactive UI layer (Phase G).

Events in WINDOW coordinates enter through UiService (640x400
letterbox) and reach the VM through the same points as the scripted queue.
Cases:
  a) agenda (slot 0): CHOICE_WINDOW options collected, real hover+click
     select and confirm (var230=1), same outcome as the queue
  b) slot 2 chain with real clicks (1280x800 window, scale 2):
     same outcome as the scripted queue (ENDING -> TITLE, agenda 0)
  c) letterbox/resize/focus: click on the bar ignored, paused click
     ignored, after resize the same game point matches again
  d) keyboard: Enter confirms, Esc cancels (WAIT fixture)
  e) 0xac origin: mouse (10,10) only matches with the origin applied
  f) parent producer: CHOICE_WINDOW pushes a return, 0x13 comes back
  g) 0xab warp: request recorded and consumed by the service
  h) wait timeout: a long tick signals timeout with no VM jump
  i) SDL adapter (if the binary exists): events injected via
     SDL_PushEvent with the dummy driver reach the same outcome
  j) 0xad poll items exposed to the host (control/focus): rectangles
     and enabled of the current wait, without changing the outcome

Usage: python3 tools/test_ui_service.py
"""
import os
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
ARCHIVE = os.path.join(ROOT, "tests", "ui_archive")
DATE = os.path.join(LAB, "DATE")


def run_events(archive, member, events, extra=None, use_save=False):
    with tempfile.TemporaryDirectory() as td:
        ev = os.path.join(td, "events.txt")
        with open(ev, "w") as f:
            f.write(events)
        cmd = [BIN, archive, "--member", member, "--flow", "0",
               "--ui-events", ev, "--max-steps", "40000"]
        if use_save:
            save = os.path.join(td, "SAVE_run")
            end = os.path.join(td, "END_run")
            shutil.copyfile(os.path.join(LAB, "SAVE"), save)
            shutil.copyfile(os.path.join(LAB, "END"), end)
            cmd += ["--save-file", save, "--save-end", end]
        if extra:
            cmd += extra
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    for path in (BIN, ARCHIVE):
        if not os.path.exists(path):
            print("not found:", path)
            return 1
    results = []

    if not skip_without_game():
        # a) slot 0 agenda, 1280x800 window (scale 2)
        rc, out = run_events(DATE, "MENU.DAT",
            "window 1280 800\nclick 544 224\nmove 256 192\nclick 256 192\n",
            extra=["--load-slot", "0"], use_save=True)
        results.append(check("a) agenda with real events + options collected",
            "UI_CHOICES count=3" in out and "ART_LEARNING" in out
            and "result=hover_item" in out and "result=confirm_p1" in out
            and "agenda_confirm=1" in out and "var230=1" in out, out))

        # j) poll items exposed (control focus): the agenda
        # waits in a poll with enabled items before the click.
        results.append(check("j) 0xad poll items exposed (agenda)",
            "UI_POLL_ITEMS count=" in out and "enabled=1" in out, out))

        # b) slot 2: same clicks as the queue, in x2 window coordinates
        rc, out = run_events(DATE, "MENU.DAT",
            "window 1280 800\nclick 544 224\nclick 368 736\n"
            "click 176 176\nclick 368 704\n",
            extra=["--load-slot", "2"], use_save=True)
        results.append(check("b) slot 2 chain with real clicks = queue",
            "SWITCH_ALT_SCRIPT -> 930" in out
            and "SWITCH_ALT_SCRIPT -> MAYUMI" in out
            and "SWITCH_ALT_SCRIPT -> ENDING" in out
            and "agenda_polls=0" in out, out))

    # c) 800x800 letterbox (scale 1.25, y offset 150), focus and resize.
    # game (128,96) = window (160,270); y=10 is the black bar.
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 800 800\nclick 160 10\nfocus lost\nclick 160 270\n"
        "focus gained\nmove 160 270\nresize 1280 800\nclick 256 192\n")
    # A click with lost focus unpauses (clicking the window returns
    # focus in the WM; ignoring it left input dead after alt-tab —
    # bug on the name screen).
    results.append(check("c) letterbox/focus/resize",
        "why=outside_letterbox" in out
        and "why=click_regains_focus" in out
        and "result=hover_item" in out and "result=confirm_p1" in out
        and "flag=[0, 1, 1," in out, out))

    # d) keyboard on the WAIT fixture (640x400 window, scale 1)
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\nmove 128 96\nkey enter\n")
    results.append(check("d) Enter confirms",
        "result=confirm_p1" in out and "flag=[0, 1, 1," in out, out))
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\nmove 128 96\nkey escape\n")
    # flag[2]=0: real movement no longer selects (bug,
    # accumulated hover navigated the menus without a click).
    results.append(check("d2) Esc cancels",
        "result=cancel_p2" in out and "flag=[0, 2, 0," in out
        and "state=waiting_input->cancelled" in out, out))

    # e) 0xac origin
    rc, out = run_events(ARCHIVE, "BOUNDS.DAT",
        "window 640 400\nclick 10 10\n")
    results.append(check("e) 0xac origin applied in the hit-test",
        "kind=bounds_origin" in out and "match=1" in out
        and "flag=[0, 1," in out, out))

    # f) parent producer + 0x13 return (no events: runs straight through)
    rc, out = run_events(ARCHIVE, "PARENT.DAT", "window 640 400\n")
    results.append(check("f) parent push and 0x13 return",
        "parent_push" in out and "POP_PARENT_CTX" in out
        and "var=[0, 2," in out and "flag=[0, 0, 2," in out, out))

    # g) warp 0xab
    rc, out = run_events(ARCHIVE, "WARP.DAT", "window 640 400\n")
    results.append(check("g) cursor warp requested and consumed",
        "kind=cursor_warp" in out
        and "UI_SERVICE cursor_warp game=100,50" in out
        and "flag=[0, 1," in out, out))

    # h) timeout: 2s tick in a wait with a 1s timeout
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\ntick 2000\n",
        extra=["--ui-timeout-ms", "1000"])
    results.append(check("h) timeout signals with no VM jump",
        "state=waiting_input->timeout" in out and rc == 3, out))

    # i) SDL adapter with dummy driver (only where SDL2 exists)
    if os.path.exists(SDL_BIN) and not skip_without_game():
        with tempfile.TemporaryDirectory() as td:
            ev = os.path.join(td, "events.txt")
            with open(ev, "w") as f:
                f.write("window 1280 800\nclick 544 224\n"
                        "move 256 192\nclick 256 192\nquit\n")
            save = os.path.join(td, "SAVE_run")
            end = os.path.join(td, "END_run")
            shutil.copyfile(os.path.join(LAB, "SAVE"), save)
            shutil.copyfile(os.path.join(LAB, "END"), end)
            env = dict(os.environ, SDL_VIDEODRIVER="dummy",
                       SDL_AUDIODRIVER="dummy")
            p = subprocess.run(
                [SDL_BIN, DATE, "--member", "MENU.DAT", "--load-slot", "0",
                 "--save-file", save, "--save-end", end,
                 "--events", ev, "--max-frames", "200"],
                capture_output=True, text=True, timeout=120, env=env)
            out = p.stdout + p.stderr
            results.append(check("i) SDL adapter (dummy) agenda",
                p.returncode == 0 and "choice_option" in out
                and "UI_SUMMARY" in out, out))
    else:
        print("SKIP i) truelove_ui not built (no SDL2 in this environment)")

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
