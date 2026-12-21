#!/usr/bin/env python3
"""Check multi-member switching (0x50/0x51/0x52/0x92) on the synthetic fixtures.

Runs truelove_dat_inspect --flow 0 --skip-ui over tests/ctx_archive and checks
the expected event sequence in each member. Usage:

    python3 tools/make_ctx_fixtures.py   # (re)generates tests/ctx_archive
    python3 tools/test_ctx_switch.py     # runs the checks

Output: PASS/FAIL per case plus a summary. Exit 0 if everything passes.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "ctx_archive")


def flow(member):
    p = subprocess.run(
        [BIN, ARCHIVE, "--member", member, "--flow", "0", "--skip-ui"],
        capture_output=True, text=True, timeout=60)
    return p.stdout + p.stderr


def check(name, member, must_contain, must_not_contain=()):
    out = flow(member)
    ok = True
    for needle in must_contain:
        if needle not in out:
            print("FAIL %s: missing %r" % (name, needle))
            ok = False
    for needle in must_not_contain:
        if needle in out:
            print("FAIL %s: appeared %r (should not)" % (name, needle))
            ok = False
    print(("PASS " if ok else "FAIL ") + name)
    return ok


def main():
    if not os.path.exists(BIN):
        print("binary not found:", BIN, "(run cmake --build build)")
        return 1
    if not os.path.exists(ARCHIVE):
        print("fixture not found:", ARCHIVE, "(run tools/make_ctx_fixtures.py)")
        return 1
    results = []
    # A -> B -> C -> B -> A, with the 5 SET_FLAGs in order and the halt at the end.
    results.append(check("nesting MAIN->ALT->ALT2", "MAIN.DAT", [
        "SWITCH_ALT_SCRIPT -> ALT; return to MAIN (frames=1)",
        "FLAG[1] <- 7",
        "FLAG[3] <- 5",
        "SWITCH_ALT_SCRIPT -> ALT2; return to ALT (frames=2)",
        "FLAG[5] <- 3",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> ALT; PC restored (frames remaining=1)",
        "FLAG[4] <- 6",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN; PC restored (frames remaining=0)",
        "FLAG[2] <- 9",
    ]))
    # Missing member: end of script (original loader returns 0), not an error.
    results.append(check("missing member", "NOPE.DAT", [
        "SWITCH_ALT_SCRIPT failed to load member MISSING; end of script",
    ]))
    # 0x92 with no saved context: explicit error.
    results.append(check("orphan 0x92", "ORPHAN.DAT", [
        "RESTORE_NAMED_SCRIPT_CONTEXT without a saved context (no previous 0x52)",
    ]))
    # 0x50 switches member and clears the CALL stack: 0x91 in ALT3 errors.
    results.append(check("0x50 RESET", "RESET.DAT", [
        "RESET_SCRIPT_CONTEXT -> ALT3; stacks cleared",
        "FLAG[6] <- 2",
        "VM_RETURN with an empty stack; PC kept at the next instruction",
    ]))
    # Nametable as 0x52 target: end of script with an explicit reason.
    results.append(check("0x52 to nametable", "NOLOAD.DAT", [
        "SWITCH_ALT_SCRIPT: member NAME is a nametable or empty, not an executable script; end of script",
    ]))
    # 0x51: same observable behavior as 0x50 in the modeled state.
    results.append(check("0x51 REPLACE", "RESET51.DAT", [
        "REPLACE_SCRIPT_CONTEXT -> ALT3; stacks cleared",
        "FLAG[6] <- 2",
        "VM_RETURN with an empty stack; PC kept at the next instruction",
    ]))
    # Without a loader (loose .DAT file): ContextChange, as before.
    p = subprocess.run(
        [BIN, os.path.join(ROOT, "tests", "ctx_main.dat"), "--flow", "0", "--skip-ui"],
        capture_output=True, text=True, timeout=60)
    out = p.stdout + p.stderr
    ok = "SWITCH_ALT_SCRIPT requests member ALT; loader/context not yet connected" in out
    print(("PASS " if ok else "FAIL ") + "without loader (loose file)")
    results.append(ok)
    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
