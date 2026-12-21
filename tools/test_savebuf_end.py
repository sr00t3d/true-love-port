#!/usr/bin/env python3
"""Check savebuf refresh + the END write trigger.

Engine evidence: pseudocode FUN_0040c6d0 (0x53), FUN_0040c780 (0x54),
FUN_00409e00 (refresh), FUN_00409f70 (write), FUN_0040a6b0 (0x23),
FUN_0040a980 (0x24) + E8 caller scan of T_LOVE95.EXE:
  refresh: 0x409166 (ctor), 0x40c711 (0x53), 0x40c7bf (0x54 mode 0)
  write: only 0x40c75e (end of 0x53) — 0x23 never writes END,
         0x24 never refreshes, a missing END is not created
         (OPEN_EXISTING), a failed refresh in 0x53 mode!=1,2 aborts
         without persisting and in 0x54 mode 0 is ignored.

All cases use copies/new files in tempfile; the original SAVE/END
are never touched.

Usage: python3 tools/make_savebuf_fixtures.py
     cmake --build build -j2
     python3 tools/test_savebuf_end.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "savebuf_archive")


def run(args, timeout=60):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def flow(member, save=None, end=None):
    args = [BIN, ARCHIVE, "--member", member, "--flow", "0", "--skip-ui"]
    if save:
        args += ["--save-file", save]
    if end:
        args += ["--save-end", end]
    return run(args)


def pattern():
    b = bytearray((i * 7 + 3) & 0xFF for i in range(256))
    b[5] = 0x77
    b[6] = 0x66
    return bytes(b)


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def flags(out):
    m = re.search(r"\n  flag=\[([0-9, ]*)\]", out)
    return [int(x) for x in m.group(1).split(",")] if m else None


def savebuf(out):
    m = re.search(r"\n  savebuf=\[([0-9, ]*)\]", out)
    return [int(x) for x in m.group(1).split(",")] if m else None


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name +
          ((" — " + detail) if detail and not ok else ""))
    return ok


def case_boot_and_refresh54(tmp):
    ok = True
    for member, note in (("BOOT54.DAT", "ctor"), ("REF54.DAT", "0x54 mode0")):
        end = os.path.join(tmp, "END_" + member)
        write(end, pattern())
        rc, out = flow(member, end=end)
        fl = flags(out)
        if not fl or fl[2] != 1 or fl[1] != 0:
            print("FAIL boot_and_refresh54 %s: flag=%r" % (note, fl)); ok = False
        if read(end) != pattern() or os.path.exists(end + ".bak"):
            print("FAIL boot_and_refresh54 %s: END modified by 0x54" % note); ok = False
    # REF54 without END: refresh fails, is ignored, compares a zeroed buffer.
    end = os.path.join(tmp, "END_absent")
    rc, out = flow("REF54.DAT", end=end)
    fl = flags(out)
    if not fl or fl[1] != 1 or "refresh=failed-ignored" not in out:
        print("FAIL boot_and_refresh54 missing: flag=%r" % (fl,)); ok = False
    if os.path.exists(end):
        print("FAIL boot_and_refresh54 missing: END was created"); ok = False
    return check("boot_and_refresh54", ok)


def case_write53_modes(tmp):
    ok = True
    for member, want5, note in (("W53M0.DAT", 0x11, "mode0 refresh+write"),
                                ("W53M1.DAT", 0x22, "mode1 write"),
                                ("W53M3.DAT", 0x44, "mode3 refresh+write")):
        end = os.path.join(tmp, "END_" + member)
        write(end, pattern())
        rc, out = flow(member, end=end)
        data = read(end)
        if data[5] != want5 or data[6] != 0x66 or len(data) != 256:
            print("FAIL write53_modes %s: END[5]=%#x END[6]=%#x len=%d"
                  % (note, data[5], data[6], len(data))); ok = False
        if not os.path.exists(end + ".bak") or read(end + ".bak") != pattern():
            print("FAIL write53_modes %s: .bak != previous END" % note); ok = False
        if "END persisted" not in out:
            print("FAIL write53_modes %s: no 'END persisted'" % note); ok = False
    # mode2 commit-only: RAM intact, but END is rewritten (.bak proves it).
    end = os.path.join(tmp, "END_W53M2")
    write(end, pattern())
    rc, out = flow("W53M2.DAT", end=end)
    if read(end) != pattern():
        print("FAIL write53_modes mode2: END changed"); ok = False
    if not os.path.exists(end + ".bak") or read(end + ".bak") != pattern():
        print("FAIL write53_modes mode2: no rewrite (.bak missing)"); ok = False
    if "commit-only" not in out or "END persisted" not in out:
        print("FAIL write53_modes mode2: unexpected detail"); ok = False
    return check("write53_modes", ok)


def case_write53_absent(tmp):
    ok = True
    # mode1/mode2 without END: persistence fails (OPEN_EXISTING), nothing created.
    for member, want_buf in (("W53M1.DAT", 0x22), ("W53M2.DAT", 0x77)):
        end = os.path.join(tmp, "END_abs_" + member)
        rc, out = flow(member, end=end)
        if os.path.exists(end):
            print("FAIL write53_absent %s: END created" % member); ok = False
        if "END not persisted" not in out:
            print("FAIL write53_absent %s: no diagnostic" % member); ok = False
        sb = savebuf(out)
        # mode1 writes to RAM (0x22); mode2 does not (zeroed buffer, not 0x77)
        want = want_buf if member == "W53M1.DAT" else 0
        if not sb or sb[5] != want:
            print("FAIL write53_absent %s: savebuf[5]=%r expected %r"
                  % (member, sb[5] if sb else None, want)); ok = False
    # mode0/mode3 without END: refresh fails -> aborts without writing/persisting.
    for member in ("W53M0.DAT", "W53M3.DAT"):
        end = os.path.join(tmp, "END_abs_" + member)
        rc, out = flow(member, end=end)
        if os.path.exists(end):
            print("FAIL write53_absent %s: END created" % member); ok = False
        if "END refresh failed" not in out or "aborts without writing" not in out:
            print("FAIL write53_absent %s: no abort diagnostic" % member); ok = False
        sb = savebuf(out)
        if not sb or sb[5] != 0:
            print("FAIL write53_absent %s: savebuf[5] written despite the abort" % member)
            ok = False
    return check("write53_absent", ok)


def case_save23_load24(tmp):
    ok = True
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    write(end, pattern())
    rc, out = flow("SAVE23.DAT", save=save, end=end)
    if "SAVE_GAME slot 0 written" not in out:
        print("FAIL save23_load24: slot not written"); ok = False
    if read(end) != pattern() or os.path.exists(end + ".bak"):
        print("FAIL save23_load24: 0x23 wrote END"); ok = False
    # 0x23 with a missing END does not create it either.
    end2 = os.path.join(tmp, "END2")
    rc, out = flow("SAVE23.DAT", save=save, end=end2)
    if os.path.exists(end2):
        print("FAIL save23_load24: 0x23 created a missing END"); ok = False
    # LOAD24: neither writes nor refreshes END.
    rc, out = flow("LOAD24.DAT", save=save, end=end)
    if read(end) != pattern() or os.path.exists(end + ".bak"):
        print("FAIL save23_load24: 0x24 touched END"); ok = False
    # The in-memory savebuf survives the load (no refresh/zero in 0x24):
    # END missing, 0x53 mode1 puts 0x5A in RAM, load ends the turn.
    end3 = os.path.join(tmp, "END3")
    rc, out = flow("KEEPBUF.DAT", save=save, end=end3)
    sb = savebuf(out)
    if not sb or sb[7] != 0x5A:
        print("FAIL save23_load24: savebuf[7]=%r after load, expected 0x5A"
              % (sb[7] if sb else None,)); ok = False
    if os.path.exists(end3):
        print("FAIL save23_load24: END created in KEEPBUF"); ok = False
    return check("save23_load24_no_end", ok)


def case_truncated_end(tmp):
    ok = True
    end = os.path.join(tmp, "END")
    write(end, pattern()[:10])
    rc, out = flow("BOOT54.DAT", end=end)
    fl = flags(out)
    if not fl or fl[2] != 1:
        print("FAIL truncated_end: partial refresh did not read END[5]"); ok = False
    rc, out = flow("W53M0.DAT", end=end)
    data = read(end)
    if len(data) != 256 or data[5] != 0x11 or data[6] != 0x66 or data[10] != 0:
        print("FAIL truncated_end: len=%d [5]=%#x [6]=%#x [10]=%#x"
              % (len(data), data[5], data[6], data[10])); ok = False
    return check("truncated_end", ok)


def main():
    for path, label in ((BIN, "binary"), (ARCHIVE, "savebuf_archive")):
        if not os.path.exists(path):
            print("not found: %s (%s) — run make_savebuf_fixtures.py and build"
                  % (path, label))
            return 1
    tmp = tempfile.mkdtemp(prefix="tlsavebuf_")
    results = []
    try:
        results.append(case_boot_and_refresh54(tmp))
        results.append(case_write53_modes(tmp))
        results.append(case_write53_absent(tmp))
        results.append(case_save23_load24(tmp))
        results.append(case_truncated_end(tmp))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    passed = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
