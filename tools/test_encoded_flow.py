#!/usr/bin/env python3
"""Check the logical buffer of encoded records (XOR/ROR-2/NOT).

Runs truelove_dat_inspect --flow 0 --skip-ui over tests/enc_archive and
checks that each encoded variant executes exactly like the plain oracle
(same SET_FLAG sequence, same translated jump PCs), that 0x52/0x92 context
switching works through encoded members and that a loose XOR member
(no archive) also executes. Usage:

    python3 tools/make_encoded_fixtures.py  # (re)generates tests/enc_archive
    python3 tools/test_encoded_flow.py      # runs the checks

Output: PASS/FAIL per case plus a summary. Exit 0 if everything passes.
"""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "enc_archive")
MANIFEST = os.path.join(ROOT, "tests", "enc_manifest.json")

FLAG_RE = re.compile(r"FLAG\[(\d+)\] <- (\d+)")


def run(args):
    p = subprocess.run(args, capture_output=True, text=True, timeout=60)
    return p.stdout + p.stderr


def flow(member, archive=ARCHIVE):
    return run([BIN, archive, "--member", member, "--flow", "0", "--skip-ui"])


def flag_sequence(out):
    return [(int(a), int(b)) for a, b in FLAG_RE.findall(out)]


def check(name, out, flags=None, must_contain=(), must_not_contain=("Error", "error")):
    ok = True
    if flags is not None:
        got = flag_sequence(out)
        if got != flags:
            print("FAIL %s: FLAGs %s != expected %s" % (name, got, flags))
            ok = False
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
        print("fixture not found:", ARCHIVE, "(run tools/make_encoded_fixtures.py)")
        return 1
    with open(MANIFEST) as f:
        mani = json.load(f)
    results = []
    # Plain variant A is the oracle; the 3 encoded ones must execute the same,
    # with the CALL landing on anchor 1's translated PC.
    oracle_flags = [(1, 7), (3, 5), (2, 9)]
    for member in ("PLAIN.DAT", "ENCX.DAT", "ENCR.DAT", "ENCN.DAT"):
        out = flow(member)
        target_pc = "0x%x" % mani[member]["anchor_pcs"][1]
        results.append(check("variant A (%s)" % member, out, flags=oracle_flags,
                             must_contain=["CALL anchor=1 @%s" % target_pc,
                                           "RETURN"]))
    # MIX: 0x28 jumps between plain -> XOR -> ROR-2 records.
    out = flow("MIX.DAT")
    results.append(check("mixed modes", out, flags=[(1, 7), (3, 5), (2, 9)],
                         must_contain=[
                             "JUMP anchor=1 @0x%x" % mani["MIX.DAT"]["anchor_pcs"][1],
                             "JUMP anchor=2 @0x%x" % mani["MIX.DAT"]["anchor_pcs"][2]]))
    # MAIN2 -> ENCX2 (XOR) -> MAIN2 via 0x92.
    out = flow("MAIN2.DAT")
    results.append(check("0x52/0x92 with XOR member", out, flags=[(4, 1), (6, 3), (5, 2)],
                         must_contain=[
                             "SWITCH_ALT_SCRIPT -> ENCX2; return to MAIN2 (frames=1)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN2; PC restored (frames remaining=0)"]))
    # NEST -> ENCX3 (XOR, 0x52 read from the decoded payload) -> ENCN2 (NOT).
    out = flow("NEST.DAT")
    results.append(check("nesting through encoded members", out,
                         flags=[(7, 1), (9, 3), (11, 5), (10, 4), (8, 2)],
                         must_contain=[
                             "SWITCH_ALT_SCRIPT -> ENCX3; return to NEST (frames=1)",
                             "SWITCH_ALT_SCRIPT -> ENCN2; return to ENCX3 (frames=2)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> ENCX3; PC restored (frames remaining=1)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> NEST; PC restored (frames remaining=0)"]))
    # Loose XOR member (no archive, no loader): executes the same.
    out = run([BIN, os.path.join(ROOT, "tests", "encx.dat"), "--flow", "0", "--skip-ui"])
    results.append(check("loose XOR member", out, flags=oracle_flags,
                         must_contain=["CALL anchor=1 @0x%x" % mani["ENCX.DAT"]["anchor_pcs"][1]]))
    # The inspector lists the record modes.
    out = run([BIN, ARCHIVE, "--member", "ENCX.DAT"])
    results.append(check("modes listed in the header", out, flags=None,
                         must_contain=["mode=xor"], must_not_contain=()))
    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
