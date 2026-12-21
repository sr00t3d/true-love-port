#!/usr/bin/env python3
"""Check the UI/mouse instrumentation: scripted input queue + UI_TRACE.

Cases:
  a) wait resolved by a scripted click (hover selects, click confirms)
  b) click/hover outside the region does not advance the selection (falls
     through to 0xae, loops back to the poll; isolated region with no
     match ends without FLAG)
  c) exhausted queue stops with an exact diagnostic (exit 3, INPUT_QUEUE_EXHAUSTED)
  d) deterministic replay: same queue = byte-identical UI_TRACE
  e) cancel with right click / confirm with Enter after hover
  f) state 5 path (display=4): clicking the item selects it

Usage:
    python3 tools/make_ui_fixtures.py
    python3 tools/test_ui_input.py
Output: PASS/FAIL per case plus a summary. Exit 0 if everything passes.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "ui_archive")


def run(member, inputs):
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        f.write("\n".join(inputs) + "\n")
        path = f.name
    try:
        p = subprocess.run(
            [BIN, ARCHIVE, "--member", member, "--flow", "0",
             "--ui-trace", "--input-file", path],
            capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout + p.stderr
    finally:
        os.unlink(path)


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-25:]))
    return cond


def main():
    if not os.path.exists(BIN):
        print("binary not found:", BIN, "(run cmake --build build)")
        return 1
    if not os.path.exists(ARCHIVE):
        print("fixture not found:", ARCHIVE,
              "(run tools/make_ui_fixtures.py)")
        return 1
    results = []

    # a) hover region 1 + click to confirm -> FLAG[1]=1, FLAG[2]=1
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1", "click 128,96 confirmar"])
    results.append(check("a) wait resolved by scripted click",
        rc == 0 and "result=hover_item" in out and "result=confirm_p1" in out
        and "flag=[0, 1, 1," in out and "inputs_consumed=2" in out, out))

    # b) hover outside (242,243) does not select; back to the poll; Esc cancels.
    rc, out = run("WAIT.DAT", ["hover 242,243 fora", "key escape cancelar"])
    results.append(check("b) hover outside loops and does not select",
        rc == 0 and "result=hover_miss_fallthrough" in out
        and out.count("match=0") >= 2 and "result=cancel_p2" in out
        and "flag=[0, 2, 0," in out, out))
    # b2) isolated region, click outside: no match, no FLAG.
    rc, out = run("REGION.DAT", ["click 242,243 fora"])
    results.append(check("b2) isolated region, outside does not advance",
        "match=0" in out and "flag=[0, 0," in out, out))
    # b3) isolated region, click inside: match consumes the entry.
    rc, out = run("REGION.DAT", ["click 128,96 dentro"])
    results.append(check("b3) isolated region, inside matches",
        "match=1" in out and "flag=[0, 1," in out
        and "input_idx=0" in out, out))

    # c) queue exhausted at the poll and at the region: exact diagnostic, exit 3.
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1"])
    results.append(check("c) queue exhausted at the poll stops with a diagnostic",
        rc == 3 and "INPUT_QUEUE_EXHAUSTED poll 0xad member=WAIT" in out
        and "result=queue_exhausted" in out, out))
    rc, out = run("REGION.DAT", [])
    results.append(check("c2) queue exhausted at the region stops with a diagnostic",
        rc == 3 and "INPUT_QUEUE_EXHAUSTED region 0xae member=REGION" in out,
        out))

    # d) deterministic replay: byte-identical UI_TRACE in two runs.
    inputs = ["hover 128,120 regiao2", "hover 128,96 regiao1",
              "click 128,96 confirmar"]
    _, out1 = run("WAIT.DAT", inputs)
    _, out2 = run("WAIT.DAT", inputs)
    trace1 = [l for l in out1.splitlines() if l.startswith("UI_TRACE")]
    trace2 = [l for l in out2.splitlines() if l.startswith("UI_TRACE")]
    results.append(check("d) deterministic replay (identical UI_TRACE)",
        trace1 == trace2 and len(trace1) >= 5, out1))

    # e) hover region 2 + Enter confirms; right click cancels.
    rc, out = run("WAIT.DAT", ["hover 128,120 regiao2", "key enter confirmar"])
    results.append(check("e) Enter confirms region 2 selection",
        rc == 0 and "result=confirm_p1" in out and "flag=[0, 1, 2," in out,
        out))
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1", "rclick 128,96 cancelar"])
    results.append(check("e2) right click cancels",
        rc == 0 and "result=cancel_p2" in out and "flag=[0, 2, 1," in out,
        out))

    # f) state 5 (conclusion extracted from the binary): clicking
    #    item 2 selects it; right click cancels to p2. Enter
    #    without hover and a click outside an item are fallthrough, not p1.
    rc, out = run("STATE5.DAT", ["click 128,120 item2", "rclick 128,120 cancelar"])
    results.append(check("f) state 5 click selects item",
        rc == 0 and "path=state5" in out and "result=item_select" in out
        and "result=cancel_p2" in out, out))
    rc, out = run("STATE5.DAT", ["click 10,10 fora", "rclick 10,10 cancelar"])
    results.append(check("f2) state 5 click outside is fallthrough",
        rc == 0 and "result=miss_fallthrough" in out
        and "result=confirm_p1" not in out, out))

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
