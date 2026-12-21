#!/usr/bin/env python3
"""True slot 2 chain with correct names (report §19).

Uses disposable SAVE/END copies in a temporary directory; the lab
originals are never touched. Cases:
  a) full slot 2 load + tests/slot2_inputs.txt queue:
     MENU -> MAIN (bit 239) -> 930 -> MAIN list -> MAYUMI present
     -> ENDING -> MAIN new game -> TITLE poll (queue exhausted, exit 3)
  b) "I love you too!" branch in 930: 2 clicks to ENDING/TITLE
  c) slot 0 item 0 reaches the agenda loop (MENU 0x193b); slot 2 does not
  d) MAIN --entry boot: TITLE autosave slot 8/7 as turn end,
     LOAD_PAGE NAME_L resolved (44 labels), title poll
  e) deterministic replay of chain (a): byte-identical UI_TRACE

Usage: python3 tools/test_slot2_chain.py
"""
import os
import shutil
import subprocess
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
DATE = os.path.join(LAB, "DATE")
QUEUE = os.path.join(ROOT, "tests", "slot2_inputs.txt")


def run(args, queue_text=None):
    with tempfile.TemporaryDirectory() as td:
        save = os.path.join(td, "SAVE_run")
        end = os.path.join(td, "END_run")
        shutil.copyfile(os.path.join(LAB, "SAVE"), save)
        shutil.copyfile(os.path.join(LAB, "END"), end)
        queue = QUEUE
        if queue_text is not None:
            queue = os.path.join(td, "queue.txt")
            with open(queue, "w") as f:
                f.write(queue_text)
        cmd = [BIN, DATE] + args + ["--ui-trace", "--input-file", queue,
               "--save-file", save, "--save-end", end,
               "--max-steps", "40000"]
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-25:]))
    return cond


def main():
    if skip_without_game():
        return 77
    for path in (BIN, DATE, QUEUE):
        if not os.path.exists(path):
            print("not found:", path)
            return 1
    results = []

    # a) canonical slot 2 chain
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    markers = [
        "LOAD_GAME slot 2 -> MENU (entry 0x200; selector 1)",
        "label=menu_item0 result=item_select",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN; PC restored (frames remaining=0) @0x129f",
        "SWITCH_ALT_SCRIPT -> 930",
        "label=escolha_930_amigos result=item_select",
        "label=lista_mayumi result=item_select",
        "SWITCH_ALT_SCRIPT -> MAYUMI",
        "label=presente_item0 result=item_select",
        "SWITCH_ALT_SCRIPT -> ENDING",
        "VM_RETURN with an empty stack; PC kept at the next instruction",
        "SWITCH_ALT_SCRIPT -> TITLE",
        "SAVE_GAME slot 8 written; ends the turn (C!=0)",
        "PAGE_RESOLVED resource=NAME_L.DAT page=20 nametable=1 labels=44",
        "INPUT_QUEUE_EXHAUSTED poll 0xad member=TITLE pc=0x5a6",
        "agenda_polls=0",
    ]
    results.append(check("slot2 full chain MENU->930->MAYUMI->ENDING->TITLE",
                         rc == 3 and all(m in out for m in markers), out))

    # b) love branch in 930
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"],
                  queue_text="click 272,112 menu_item0\n"
                             "click 184,352 escolha_930_amor\n")
    results.append(check("slot2 love branch 930->ENDING->TITLE",
                         rc == 3 and "SWITCH_ALT_SCRIPT -> ENDING" in out
                         and "member=TITLE" in out, out))

    # c) agenda: slot 0 reaches it, slot 2 does not
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "0"],
                  queue_text="click 272,112 menu_item0\n")
    results.append(check("slot0 item0 reaches agenda loop MENU 0x193b",
                         "INPUT_QUEUE_EXHAUSTED poll 0xad member=MENU pc=0x193b" in out,
                         out))

    # d) boot MAIN --entry
    rc, out = run(["--member", "MAIN.DAT", "--flow", "0", "--entry",
                   "--restore-slot", "2"],
                  queue_text="")
    results.append(check("boot MAIN->TITLE autosave turn end + NAME_L",
                         rc == 3
                         and "SAVE_GAME slot 8 written; ends the turn" in out
                         and "SAVE_GAME slot 7 written; ends the turn" in out
                         and "LOAD_GAME slot 8: stores restored; ends the turn" in out
                         and "labels=44" in out, out))

    # e) deterministic replay
    _, out1 = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    _, out2 = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    trace1 = [l for l in out1.splitlines() if l.startswith("UI_TRACE")]
    trace2 = [l for l in out2.splitlines() if l.startswith("UI_TRACE")]
    results.append(check("replay UI_TRACE byte-identical",
                         trace1 == trace2 and len(trace1) > 20))

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
