#!/usr/bin/env python3
"""Generate synthetic fixtures to test multi-member switching (0x50/0x51/0x52/0x92).

Generates linux_port/tests/ctx_archive, a DATE-format container with minimal
hand-written members. Each member has a single event (anchor 0) and uses only
opcodes already implemented by ScriptVM, to isolate the test on context
switching. No 0x1A byte appears in the bytecode (it is the record terminator).

Members:
  MAIN.DAT   SET_FLAG[1]=7; 0x52 ALT; SET_FLAG[2]=9; FF
             (A -> B -> A; the return must execute SET_FLAG[2])
  ALT.DAT    SET_FLAG[3]=5; 0x52 ALT2; SET_FLAG[4]=6; 0x92; FF
             (nesting A -> B -> C -> B -> A)
  ALT2.DAT   SET_FLAG[5]=3; 0x92; FF
  ALT3.DAT   SET_FLAG[6]=2; 0x91; FF
             (0x91 with an empty CALL stack: proves 0x50/0x51 cleared it)
  NOPE.DAT   SET_FLAG[1]=1; 0x52 MISSING; FF
             (missing member: the original loader returns 0 -> end of script)
  ORPHAN.DAT 0x92; FF
             (0x92 with no preceding 0x52: explicit error, no jump to a stale PC)
  RESET.DAT  0x50 ALT3; FF
  RESET51.DAT 0x51 ALT3; FF

Usage: python3 tools/make_ctx_fixtures.py
Output: tests/ctx_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "ctx_archive")


def make_member(bytecode):
    """Build a minimal .DAT: base, 1 anchor (0), 'ver 1.17', 1 plain record."""
    anchors = [0]
    base = 2 + (len(anchors) + 1) * 2 + 8
    assert 0x1A not in bytecode, "bytecode contains 0x1A (record terminator)"
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode
    out += b"\x1a"
    return out


def make_archive(members, path):
    """members: list of (name, bytes). DATE container: u16LE TOC + entries."""
    # Real container: [name12][u32LE absolute start] + nameless
    # sentinel at EOF (correction, report §18).
    toc_size = 16 * (len(members) + 1)
    data_start = 2 + toc_size
    toc = b""
    data = b""
    offset = data_start
    for name, blob in members:
        toc += name.encode()[:12].ljust(12, b"\x00") + struct.pack("<I", offset)
        data += blob
        offset += len(blob)
    toc += b"\x00" * 12 + struct.pack("<I", offset)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<H", toc_size) + toc + data)
    return path


MEMBERS = [
    ("MAIN.DAT", make_member(bytes([
        0x4D, 0x02, 0x01, 0x07,              # SET_FLAG FLAG[1]=7
        0x52, 0x05, 0x41, 0x4C, 0x54, 0, 0,  # 0x52 "ALT"
        0x4D, 0x02, 0x02, 0x09,              # SET_FLAG FLAG[2]=9
        0xFF,                                # halt
    ]))),
    ("ALT.DAT", make_member(bytes([
        0x4D, 0x02, 0x03, 0x05,                    # SET_FLAG FLAG[3]=5
        0x52, 0x06, 0x41, 0x4C, 0x54, 0x32, 0, 0,  # 0x52 "ALT2"
        0x4D, 0x02, 0x04, 0x06,                    # SET_FLAG FLAG[4]=6
        0x92, 0x00,                                # 0x92 returns to MAIN
        0xFF,
    ]))),
    ("ALT2.DAT", make_member(bytes([
        0x4D, 0x02, 0x05, 0x03,  # SET_FLAG FLAG[5]=3
        0x92, 0x00,              # 0x92 returns to ALT
        0xFF,
    ]))),
    ("ALT3.DAT", make_member(bytes([
        0x4D, 0x02, 0x06, 0x02,  # SET_FLAG FLAG[6]=2
        0x91, 0x00,              # 0x91 with empty CALL stack -> error
        0xFF,
    ]))),
    ("NOPE.DAT", make_member(bytes([
        0x4D, 0x02, 0x01, 0x01,                          # SET_FLAG FLAG[1]=1
        0x52, 0x09, 0x4D, 0x49, 0x53, 0x53, 0x49, 0x4E,  # 0x52 "MISSING"
        0x47, 0, 0,
        0xFF,
    ]))),
    ("ORPHAN.DAT", make_member(bytes([
        0x92, 0x00,  # 0x92 with no saved context -> error
        0xFF,
    ]))),
    ("RESET.DAT", make_member(bytes([
        0x50, 0x06, 0x41, 0x4C, 0x54, 0x33, 0, 0,  # 0x50 "ALT3"
        0xFF,
    ]))),
    ("RESET51.DAT", make_member(bytes([
        0x51, 0x06, 0x41, 0x4C, 0x54, 0x33, 0, 0,  # 0x51 "ALT3"
        0xFF,
    ]))),
    # Raw nametable (95 97 + ROR-2 labels) and a member that tries to switch
    # to it: the loader accepts the bytes, but it is not an executable script.
    ("NAME.DAT", bytes([0x95, 0x97]) + b"\x00\x00"),
    ("NOLOAD.DAT", make_member(bytes([
        0x52, 0x06, 0x4E, 0x41, 0x4D, 0x45, 0, 0,  # 0x52 "NAME"
        0xFF,
    ]))),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("generated:", path, os.path.getsize(path), "bytes, members:",
          ", ".join(n for n, _ in MEMBERS))
    # The MAIN member also as a loose .DAT file, to test the behavior
    # without a loader (ContextChange, as before).
    raw = os.path.join(HERE, "..", "tests", "ctx_main.dat")
    with open(raw, "wb") as f:
        f.write(dict(MEMBERS)["MAIN.DAT"])
    print("generated:", raw)
