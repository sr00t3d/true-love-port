#!/usr/bin/env python3
"""Generate synthetic fixtures for savebuf/END (0x53/0x54, FUN_00409e00/409f70).

Semantics pinned down in the pseudocode + E8 caller scan of the binary:
  END refresh (FUN_00409e00): VM ctor (0x409166), 0x53 mode!=1,2
    (0x40c711) and 0x54 mode 0 (0x40c7bf). LOAD_GAME does no refresh.
  END write (FUN_00409f70): sole caller 0x40c75e, at the end of the
    0x53 handler (all modes, except a failed refresh in mode!=1,2).
    SAVE_GAME never writes END. OPEN_EXISTING: a missing END is not created.

Members (tests/savebuf_archive), base varies with the anchor count:
  BOOT54.DAT  0x54 mode1 idx5 exp0x77 -> anchor1 (FLAG[2]=1); else FLAG[1]=1
  REF54.DAT   same with 0x54 mode0 (refresh before comparing)
  W53M0/M1/M2/M3.DAT  0x53 mode N idx5 value; FF
  SAVE23.DAT  0x23 slot0 C=0; FF
  LOAD24.DAT  0x24 slot0 C=1; FF
  KEEPBUF.DAT 0x53 mode1 idx7=0x5A; 0x24 slot0 C=1; FF

Usage: python3 tools/make_savebuf_fixtures.py
Output: tests/savebuf_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
OUT = os.path.join(ROOT, "tests", "savebuf_archive")


def make_member(bytecode, anchors=(0,)):
    assert 0x1A not in bytecode, "bytecode contains 0x1A (terminator)"
    base = 2 + (len(anchors) + 1) * 2 + 8
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode
    out += b"\x1a"
    return out


def make_archive(members, path):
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


def branch54(mode):
    # 0x54 (7B) -> anchor1 @12; FLAG[1]=1 (4B) @7; FF @11; FLAG[2]=1 @12; FF
    return make_member(bytes([
        0x54, 0x05, mode, 0x05, 0x77, 0x00, 0x01,
        0x4D, 0x02, 0x01, 0x01,
        0xFF,
        0x4D, 0x02, 0x02, 0x01,
        0xFF,
    ]), anchors=(0, 12))


MEMBERS = [
    ("BOOT54.DAT", branch54(1)),
    ("REF54.DAT", branch54(0)),
    ("W53M0.DAT", make_member(bytes([0x53, 0x03, 0x00, 0x05, 0x11, 0xFF]))),
    ("W53M1.DAT", make_member(bytes([0x53, 0x03, 0x01, 0x05, 0x22, 0xFF]))),
    ("W53M2.DAT", make_member(bytes([0x53, 0x03, 0x02, 0x05, 0x33, 0xFF]))),
    ("W53M3.DAT", make_member(bytes([0x53, 0x03, 0x03, 0x05, 0x44, 0xFF]))),
    ("SAVE23.DAT", make_member(bytes([0x23, 0x03, 0x01, 0x01, 0x00, 0xFF]))),
    ("LOAD24.DAT", make_member(bytes([0x24, 0x03, 0x01, 0x01, 0x01, 0xFF]))),
    ("KEEPBUF.DAT", make_member(bytes([
        0x53, 0x03, 0x01, 0x07, 0x5A,
        0x24, 0x03, 0x01, 0x01, 0x01,
        0xFF,
    ]))),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("generated:", path, os.path.getsize(path), "bytes, members:",
          [m[0] for m in MEMBERS])
