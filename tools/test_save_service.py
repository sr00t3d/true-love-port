#!/usr/bin/env python3
"""Check Phase E: LOAD_GAME/SAVE_GAME wired to the SAVE service.

Runs truelove_dat_inspect --flow over tests/save_archive (synthetic
fixtures) and tests/save_real_archive (real MAIN/TITLE + LOADER), with
--save-file/--save-end pointing at copies in a temporary directory.
The user's original SAVE is never touched: all tests use copies or
new files in tempfile.mkdtemp.

Semantics verified in the pseudocode (FUN_0040a6b0 / FUN_0040a980 /
FUN_0040a160 / FUN_0040acd0 / FUN_00409c00):
  the slot's pcA/pcB are the loop addresses saved by 0x14, not the
  current PC; 0x24 resumes execution AT THE ENTRY of the loaded member,
  guided by the restored stores; pcC is the 0x52 return.

Cases:
  roundtrip_c1   save (0x23, C=0) + load (0x24, C=1) in the same flow;
                 stores restored, FLAG NOT restored (original quirk:
                 FUN_0040a980 skips the FLAG block), loop addresses
                 restored, END (pre-existing) persisted by 0x53 mode1
                 with the other boot-refresh bytes preserved, backup +
                 atomic write, slot validated by save_edit.py.
  continue_c0    save in one run, load in another (0x24 C=0): loads the
                 member at its entry, re-saves along the way and returns
                 via 0x92 to the return PC (pcC).
  save_c1        save with C=1 (0x23): writes the slot and ends the turn;
                 with no 0x14 or 0x52, pcA=pcB=pcC=0.
  empty_slot     load of a never-written slot: explicit error, no jump.
  no_service     without --save-file, 0x23/0x24 keep emitting requests.
  real_save      load of the real slot 7 (SAVE copy): TITLE at entry
                 0x4f8, pcC=0x1009 restored. The real TITLE's first
                 instruction is SAVE_GAME slot 8 (autosave), so the copy
                 changes only in slot 8. (Before the container start_abs
                 correction, report §18, this case ran the TAKARA member
                 labeled TITLE and expected 0x3e.)
  regression     test_ctx_switch.py (7/7), test_encoded_flow.py (9/9) and
                 sweep_regression.py (234 members byte-identical).

Usage: python3 tools/make_save_fixtures.py   # (re)generates the fixtures
       cmake --build build -j2
       python3 tools/test_save_service.py
Output: PASS/FAIL per case plus a summary. Exit 0 if everything passes.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "save_archive")
REAL_ARCHIVE = os.path.join(ROOT, "tests", "save_real_archive")
SAVE_EDIT = os.path.join(ROOT, "..", "scripts", "save_edit.py")
if not os.path.exists(SAVE_EDIT):
    SAVE_EDIT = os.path.join(HERE, "save_edit.py")
REAL_SAVE = os.path.join(ROOT, "..", "SAVE")


def run(args, timeout=120):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def flow(archive, member, save=None, end=None):
    args = [BIN, archive, "--member", member, "--flow", "0", "--skip-ui"]
    if save:
        args += ["--save-file", save]
    if end:
        args += ["--save-end", end]
    return run(args)


def state_dump(out):
    """Extract the trace's 'final state' block into a dict."""
    m = re.search(r"final state: member=(\S+) pc=0x([0-9a-f]+) alt=(\d+) frames=(\d+)",
                  out)
    if not m:
        return None
    d = {"member": m.group(1), "pc": int(m.group(2), 16),
         "alt": int(m.group(3)), "frames": int(m.group(4))}
    for key in ("var", "stat", "flag", "sysvar1", "sysvar2"):
        mm = re.search(r"\n  %s=\[([0-9, ]*)\]" % key, out)
        if mm:
            d[key] = [int(x) for x in mm.group(1).split(",") if x.strip()]
    mm = re.search(r'saved: pcA=0x([0-9a-f]+) pcB=0x([0-9a-f]+) pcC=0x([0-9a-f]+) '
                   r'nameA="([^"]*)" nameB="([^"]*)" selector=(\d+)', out)
    if mm:
        d["saved"] = {"pcA": int(mm.group(1), 16), "pcB": int(mm.group(2), 16),
                      "pcC": int(mm.group(3), 16), "nameA": mm.group(4),
                      "nameB": mm.group(5), "selector": int(mm.group(6))}
    mm = re.search(r"\n  loopA=0x([0-9a-f]+) loopB=0x([0-9a-f]+)", out)
    if mm:
        d["loopA"] = int(mm.group(1), 16)
        d["loopB"] = int(mm.group(2), 16)
    return d


def save_slot_json(save_path, slot):
    rc, out = run([sys.executable, SAVE_EDIT, save_path, "--json"])
    if rc != 0:
        raise RuntimeError("save_edit.py --json failed: " + out[:300])
    data = json.loads(out)
    slots = data["slots"] if isinstance(data, dict) and "slots" in data else data
    return slots[slot]


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + ((" — " + detail) if detail and not ok else ""))
    return ok


def case_roundtrip_c1(tmp):
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    # Pre-existing END: the original opens with OPEN_EXISTING (FUN_00409f70)
    # and never creates the file; the ctor loads its savebuf from it.
    open(end, "wb").write(bytes([0x5A] * 256))
    rc, out = flow(ARCHIVE, "MAIN2.DAT", save, end)
    ok = True
    for needle in ("SAVE_GAME slot 0 written", "LOAD_GAME slot 0"):
        if needle not in out:
            print("FAIL roundtrip_c1: missing %r" % needle)
            ok = False
    st = state_dump(out)
    if st is None:
        print("FAIL roundtrip_c1: no 'final state' block")
        return False
    # Stores restored from slot 0...
    for label, got, want in (("VAR[7]", st["var"][7], 0x1234),
                             ("STAT[3]", st["stat"][3], 5),
                             ("SYSVAR2[2]", st["sysvar2"][2], 0x40),
                             ("member", st["member"], "MENU2"),
                             ("pc", st["pc"], 40),
                             ("loopA", st["loopA"], 0x1F),
                             ("loopB", st["loopB"], 0x13)):
        if got != want:
            print("FAIL roundtrip_c1: %s=%r, expected %r" % (label, got, want))
            ok = False
    # ...except FLAG, which the original does NOT restore (FUN_0040a980 skips the block).
    if st["flag"][3] != 0:
        print("FAIL roundtrip_c1: FLAG[3]=%r, expected 0 (quirk: load does not restore FLAG)"
              % st["flag"][3])
        ok = False
    # Slot validated by the reference serializer (byte-identical reencode).
    rc2, out2 = run([sys.executable, SAVE_EDIT, save, "--verify"])
    if rc2 != 0:
        print("FAIL roundtrip_c1: save_edit.py --verify failed: " + out2[:300])
        ok = False
    slot = save_slot_json(save, 0)
    # pcA/pcB are the 0x14 loop addresses (MAIN2 @0x1f, MENU2 @0x13);
    # pcC is the 0x52 return (after the 0x52 in MAIN2, @0x2a).
    for label, got, want in (("nameA", slot["nameA"], "MAIN2"),
                             ("nameB", slot["nameB"], "MENU2"),
                             ("sel", slot["sel"], 1),
                             ("pcA", slot["pcA"], 31),
                             ("pcB", slot["pcB"], 19),
                             ("pcC", slot["pcC"], 42)):
        if got != want:
            print("FAIL roundtrip_c1: tail %s=%r, expected %r" % (label, got, want))
            ok = False
    # END persisted by MENU2's 0x53 mode1 (not by 0x23): [0]=0xAA
    # and the other bytes are the boot refresh's (0x5A preserved).
    if not os.path.exists(end) or os.path.getsize(end) != 256:
        print("FAIL roundtrip_c1: END missing or wrong size")
        ok = False
    elif open(end, "rb").read()[0] != 0xAA or open(end, "rb").read()[1] != 0x5A:
        print("FAIL roundtrip_c1: unexpected END[0]/END[1]")
        ok = False
    # First write: no .bak (there was no file) and no leftover .tmp.
    if os.path.exists(save + ".bak") or os.path.exists(save + ".tmp"):
        print("FAIL roundtrip_c1: unexpected .bak/.tmp on the first write")
        ok = False
    # Second write: .bak == previous contents, no leftover .tmp.
    before = open(save, "rb").read()
    rc, out = flow(ARCHIVE, "MAIN2.DAT", save, end)
    if not os.path.exists(save + ".bak"):
        print("FAIL roundtrip_c1: .bak missing after the second write")
        ok = False
    elif open(save + ".bak", "rb").read() != before:
        print("FAIL roundtrip_c1: .bak is not equal to the previous SAVE")
        ok = False
    if os.path.exists(save + ".tmp") or os.path.exists(end + ".tmp"):
        print("FAIL roundtrip_c1: leftover .tmp after the second write")
        ok = False
    return check("roundtrip_c1", ok)


def case_continue_c0(tmp):
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    open(end, "wb").write(bytes([0x5A] * 256))
    rc, out1 = flow(ARCHIVE, "MAIN3.DAT", save, end)
    ok = True
    for needle in ("SAVE_GAME slot 1 written", "RESTORE_NAMED_SCRIPT_CONTEXT"):
        if needle not in out1:
            print("FAIL continue_c0 (run 1): missing %r" % needle)
            ok = False
    st1 = state_dump(out1)
    if st1 is None or st1["flag"][7] != 1:
        print("FAIL continue_c0 (run 1): FLAG[7] not set after the return")
        ok = False
    # MENU3 wrote the savebuf with 0x53 mode1: END is persisted there,
    # not in the following SAVE_GAME (FUN_0040a6b0 does not call FUN_00409f70).
    if not os.path.exists(end) or os.path.getsize(end) != 256:
        print("FAIL continue_c0 (run 1): END missing or wrong size")
        ok = False
    elif open(end, "rb").read()[0] != 0xAA or open(end, "rb").read()[1] != 0x5A:
        print("FAIL continue_c0 (run 1): unexpected END[0]/END[1]")
        ok = False
    slot = save_slot_json(save, 1)
    for label, got, want in (("nameA", slot["nameA"], "MAIN3"),
                             ("nameB", slot["nameB"], "MENU3"),
                             ("sel", slot["sel"], 1),
                             ("pcA", slot["pcA"], 31),
                             ("pcB", slot["pcB"], 19),
                             ("pcC", slot["pcC"], 42)):
        if got != want:
            print("FAIL continue_c0 (run 1): tail %s=%r, expected %r" % (label, got, want))
            ok = False
    rc, out2 = flow(ARCHIVE, "LOADR.DAT", save, end)
    # The load resumes MENU3 AT ITS ENTRY (0x0e), not at pcB (0x13).
    for needle in ("LOAD_GAME slot 1", "MENU3", "entry 0xe"):
        if needle not in out2:
            print("FAIL continue_c0 (run 2): missing %r" % needle)
            ok = False
    st2 = state_dump(out2)
    if st2 is None:
        print("FAIL continue_c0 (run 2): no 'final state' block")
        return False
    for label, got, want in (("member", st2["member"], "MAIN3"),
                             ("FLAG[7]", st2["flag"][7], 1),
                             ("VAR[7]", st2["var"][7], 0x1234),
                             ("loopA", st2["loopA"], 0x1F),
                             ("loopB", st2["loopB"], 0x13)):
        if got != want:
            print("FAIL continue_c0 (run 2): %s=%r, expected %r" % (label, got, want))
            ok = False
    return check("continue_c0", ok)


def case_save_c1(tmp):
    save = os.path.join(tmp, "SAVE")
    rc, out = flow(ARCHIVE, "SAVE1.DAT", save)
    ok = True
    for needle in ("SAVE_GAME slot 3 written", "ends the turn (C!=0)"):
        if needle not in out:
            print("FAIL save_c1: missing %r" % needle)
            ok = False
    slot = save_slot_json(save, 3)
    for label, got, want in (("nameA", slot["nameA"], "SAVE1"),
                             ("nameB", slot["nameB"], ""),
                             ("sel", slot["sel"], 0),
                             ("pcA", slot["pcA"], 0),
                             ("pcB", slot["pcB"], 0),
                             ("pcC", slot["pcC"], 0),
                             ("var7", slot["var"][7], 0x1234),
                             ("stat3", slot["stat"][3], 5)):
        if got != want:
            print("FAIL save_c1: %s=%r, expected %r" % (label, got, want))
            ok = False
    return check("save_c1", ok)


def case_empty_slot(tmp):
    save = os.path.join(tmp, "SAVE")
    open(save, "wb").write(b"\x00" * (9 * 1324))
    rc, out = flow(ARCHIVE, "EMPTY.DAT", save)
    ok = "empty (no member saved in the SAVE)" in out
    if not ok:
        print("FAIL empty_slot: output does not mention an empty slot:\n" + out[-500:])
    # Truncated file: the load fails explicitly, with no jump or write.
    trunc = os.path.join(tmp, "SAVE_TRUNC")
    open(trunc, "wb").write(b"\x00" * 100)
    rc, out = flow(ARCHIVE, "EMPTY.DAT", trunc)
    if "did not read slot" not in out:
        print("FAIL empty_slot: truncated file did not produce 'did not read slot':\n"
              + out[-500:])
        ok = False
    if os.path.getsize(trunc) != 100:
        print("FAIL empty_slot: truncated file was modified by the load")
        ok = False
    return check("empty_slot", ok)


def case_no_service(tmp):
    rc, out = flow(ARCHIVE, "MAIN2.DAT")
    ok = ("SAVE_GAME requests writing" in out and "SAVE service not connected" in out)
    if not ok:
        print("FAIL no_service: no explicit request:\n" + out[-500:])
    return check("no_service", ok)


def case_real_save(tmp):
    save = os.path.join(tmp, "SAVE")
    shutil.copyfile(REAL_SAVE, save)
    before = hashlib.sha256(open(save, "rb").read()).hexdigest()
    rc, out = flow(REAL_ARCHIVE, "LOADR7.DAT", save)
    ok = True
    # The load resumes TITLE AT ITS ENTRY (0x4f8); pcC=0x1009 is the 0x52 return.
    for needle in ("LOAD_GAME slot 7", "TITLE", "entry 0x4f8", "pcC=0x1009"):
        if needle not in out:
            print("FAIL real_save: missing %r" % needle)
            ok = False
    st = state_dump(out)
    if st is None:
        print("FAIL real_save: no 'final state' block")
        return False
    if st["saved"]["pcC"] != 0x1009 or st["saved"]["nameB"] != "TITLE":
        print("FAIL real_save: saved context != TITLE/pcC=0x1009: %r" % (st["saved"],))
        ok = False
    after_bytes = open(save, "rb").read()
    before_bytes = open(REAL_SAVE, "rb").read()
    touched = sorted({i // 1324 for i in range(len(before_bytes))
                      if before_bytes[i] != after_bytes[i]})
    # §19: SAVE_GAME C!=0 is a turn end (op=-1), not a stop: the TITLE
    # flow writes slot 8 and then slot 7 before the poll.
    if touched != [7, 8]:
        print("FAIL real_save: TITLE autosave touched slots %r (expected [7, 8])"
              % touched)
        ok = False
    return check("real_save", ok)


def case_regression():
    ok = True
    for tool in ("test_ctx_switch.py", "test_encoded_flow.py"):
        rc, out = run([sys.executable, os.path.join(HERE, tool)])
        if rc != 0:
            print("FAIL regression: %s exit %d\n%s" % (tool, rc, out[-500:]))
            ok = False
    if not (os.path.exists(os.path.join(ROOT, "..", "DATE")) and
            os.path.exists(os.path.join(ROOT, "..", "DATG"))):
        print("SKIP regression/sweep (game files missing)")
        return check("regression", ok)
    rc, out = run([sys.executable, os.path.join(HERE, "sweep_regression.py")])
    if rc != 0:
        print("FAIL regression: sweep_regression.py exit %d\n%s" % (rc, out[-500:]))
        ok = False
    return check("regression", ok)


def main():
    for path, label in ((BIN, "binary"), (ARCHIVE, "save_archive")):
        if not os.path.exists(path):
            print("not found: %s (%s)" % (path, label))
            return 1
    tmp = tempfile.mkdtemp(prefix="tlsave_")
    results = []
    try:
        results.append(case_roundtrip_c1(tmp))
        results.append(case_continue_c0(tmp))
        results.append(case_save_c1(tmp))
        results.append(case_empty_slot(tmp))
        results.append(case_no_service(tmp))
        if os.path.exists(REAL_ARCHIVE) and os.path.exists(REAL_SAVE):
            results.append(case_real_save(tmp))
        else:
            print("SKIP real_save (real save_real_archive/SAVE outside the "
                  "distribution package)")
        results.append(case_regression())
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    passed = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
